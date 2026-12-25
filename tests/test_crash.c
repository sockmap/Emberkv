#include "harness.h"
#include "support/fault.h"
#include "support/model.h"
#include "support/scratch.h"

#include <windows.h>

#include <string.h>

enum { ROUNDS = 40, MAX_VALUE = 60000, COMPACTION_INTERVAL = 80, SEED = 77, WRITE_CHUNK = 2048 };

typedef struct writer_process {
    PROCESS_INFORMATION process;
    HANDLE acknowledgements;
} writer_process;

static ember_db *open_store(const char *path, bool sync_always)
{
    ember_options options;
    ember_db *db;
    ember_options_init(&options);
    options.segment_size = 2u * 1024u * 1024u;
    options.sync_mode = sync_always ? EMBER_SYNC_ALWAYS : EMBER_SYNC_NONE;
    CHECK_STATUS(ember_open(path, &options, &db), EMBER_OK);
    return db;
}

static model_step step_at(uint64_t index)
{
    return model_make_step(SEED, index, MODEL_KEYS, MAX_VALUE, COMPACTION_INTERVAL);
}

static void write_until_killed(const char *path, uint64_t next_step, bool sync_always, bool chunked)
{
    HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    fault_set_write_chunk(chunked ? WRITE_CHUNK : 0);
    ember_db *db = open_store(path, sync_always);
    DWORD written = sizeof next_step;
    while (written == sizeof next_step) {
        model_step step = step_at(next_step);
        CHECK_STATUS(model_execute(db, &step), EMBER_OK);
        CHECK(WriteFile(output, &next_step, sizeof next_step, &written, NULL));
        ++next_step;
    }
}

static writer_process start_writer(const char *path, uint64_t next_step, bool sync_always, bool chunked)
{
    char program[MAX_PATH];
    char command[MAX_PATH * 3];
    writer_process writer = {0};
    HANDLE pipe_end;
    SECURITY_ATTRIBUTES inheritable = {sizeof inheritable, NULL, TRUE};
    CHECK(CreatePipe(&writer.acknowledgements, &pipe_end, &inheritable, 1 << 20));
    CHECK(SetHandleInformation(writer.acknowledgements, HANDLE_FLAG_INHERIT, 0));
    CHECK(GetModuleFileNameA(NULL, program, sizeof program) > 0);
    snprintf(command, sizeof command, "\"%s\" --writer \"%s\" %llu %d %d", program, path,
             (unsigned long long)next_step, sync_always, chunked);
    STARTUPINFOA startup = {0};
    startup.cb = sizeof startup;
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = pipe_end;
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    CHECK(CreateProcessA(NULL, command, NULL, NULL, TRUE, 0, NULL, NULL, &startup, &writer.process));
    CloseHandle(pipe_end);
    return writer;
}

static bool read_acknowledgement(const writer_process *writer, uint64_t expected_step)
{
    uint64_t step = 0;
    DWORD received = 0;
    if (!ReadFile(writer->acknowledgements, &step, sizeof step, &received, NULL) || received == 0) {
        return false;
    }
    CHECK(received == sizeof step && step == expected_step);
    return true;
}

static void spin_for(uint32_t microseconds)
{
    LARGE_INTEGER frequency;
    LARGE_INTEGER start;
    LARGE_INTEGER now;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&start);
    do {
        QueryPerformanceCounter(&now);
    } while ((now.QuadPart - start.QuadPart) * 1000000 / frequency.QuadPart < microseconds);
}

static uint64_t kill_mid_write(writer_process *writer, uint64_t next_step, uint32_t acknowledgements_to_wait,
                               uint32_t delay_microseconds)
{
    DWORD exit_code;
    for (uint32_t i = 0; i < acknowledgements_to_wait; ++i) {
        CHECK(read_acknowledgement(writer, next_step));
        ++next_step;
    }
    spin_for(delay_microseconds);
    CHECK(TerminateProcess(writer->process.hProcess, 9));
    CHECK(WaitForSingleObject(writer->process.hProcess, INFINITE) == WAIT_OBJECT_0);
    while (read_acknowledgement(writer, next_step)) {
        ++next_step;
    }
    CHECK(GetExitCodeProcess(writer->process.hProcess, &exit_code) && exit_code == 9);
    CloseHandle(writer->process.hProcess);
    CloseHandle(writer->process.hThread);
    CloseHandle(writer->acknowledgements);
    return next_step;
}

static bool check_survivors(const char *path, model *expected, uint64_t next_step, bool *out_torn)
{
    ember_stats stats;
    bool unacknowledged_step_landed = false;
    ember_db *db = open_store(path, true);
    CHECK_STATUS(ember_get_stats(db, &stats), EMBER_OK);
    CHECK(!stats.opened_after_clean_close);
    *out_torn = stats.discarded_tail_bytes > 0;
    if (!model_matches(expected, db)) {
        model_step in_flight = step_at(next_step);
        model_apply(expected, &in_flight);
        CHECK(model_matches(expected, db));
        unacknowledged_step_landed = true;
    }
    CHECK_STATUS(ember_close(db), EMBER_OK);
    return unacknowledged_step_landed;
}

static void acknowledged_writes_survive_a_killed_writer(void)
{
    char *path = scratch_path("crash");
    model expected = {0};
    random_source source = {GetTickCount64()};
    uint64_t next_step = 0;
    unsigned torn_tails = 0;
    unsigned landed = 0;
    CHECK_STATUS(ember_close(open_store(path, true)), EMBER_OK);
    for (unsigned round = 0; round < ROUNDS; ++round) {
        bool torn;
        writer_process writer = start_writer(path, next_step, round % 2 == 0, round % 4 >= 2);
        uint32_t wait_for = 1 + random_below(&source, 120);
        uint64_t acknowledged = kill_mid_write(&writer, next_step, wait_for, random_below(&source, 3000));
        for (; next_step < acknowledged; ++next_step) {
            model_step step = step_at(next_step);
            model_apply(&expected, &step);
        }
        if (check_survivors(path, &expected, next_step, &torn)) {
            ++next_step;
            ++landed;
        }
        torn_tails += torn;
    }
    printf("   %d kills, %llu steps, %u torn tails repaired, %u unacknowledged writes landed whole\n", ROUNDS,
           (unsigned long long)next_step, torn_tails, landed);
    CHECK(torn_tails > 0);
    scratch_reset(path);
    free(path);
}

int main(int argc, char **argv)
{
    if (argc == 6 && strcmp(argv[1], "--writer") == 0) {
        write_until_killed(argv[2], strtoull(argv[3], NULL, 10), atoi(argv[4]) != 0, atoi(argv[5]) != 0);
        return 1;
    }
    RUN(acknowledged_writes_survive_a_killed_writer);
    return 0;
}
