#include "commands.h"
#include "terminal.h"

#include <stdlib.h>
#include <string.h>

enum { KEY_SIZE = 16, BATCH_RECORDS = 100 };

typedef struct benchmark {
    const char *path;
    ember_db *db;
    ember_options options;
    uint64_t count;
    uint8_t *value;
    size_t value_size;
    uint64_t *latencies;
} benchmark;

typedef ember_status (*benchmark_operation)(benchmark *run, uint64_t index);

static void make_key(uint64_t index, char out[KEY_SIZE + 1])
{
    snprintf(out, KEY_SIZE + 1, "%016llx", (unsigned long long)index);
}

static uint64_t scatter(uint64_t index)
{
    index = (index ^ (index >> 30)) * 0xBF58476D1CE4E5B9ull;
    index = (index ^ (index >> 27)) * 0x94D049BB133111EBull;
    return index ^ (index >> 31);
}

static int compare_u64(const void *left, const void *right)
{
    uint64_t a = *(const uint64_t *)left;
    uint64_t b = *(const uint64_t *)right;
    return (a > b) - (a < b);
}

static void print_row(const char *name, uint64_t records, uint64_t elapsed, uint64_t *latencies, uint64_t samples)
{
    double seconds = (double)elapsed / 1e9;
    printf("  %-18s %s%12.0f%s records/s", name, terminal_begin(stdout, STYLE_EMBER),
           seconds > 0 ? (double)records / seconds : 0.0, terminal_end(stdout));
    if (samples > 0) {
        qsort(latencies, (size_t)samples, sizeof *latencies, compare_u64);
        printf("   p50 %9.1f us   p99 %9.1f us", (double)latencies[samples / 2] / 1e3,
               (double)latencies[samples * 99 / 100] / 1e3);
    } else {
        printf("   total %.1f ms", (double)elapsed / 1e6);
    }
    fputc('\n', stdout);
}

static ember_status measure(benchmark *run, const char *name, benchmark_operation operation, uint64_t operations,
                            uint64_t records_per_operation)
{
    uint64_t start = terminal_nanoseconds();
    uint64_t previous = start;
    for (uint64_t i = 0; i < operations; ++i) {
        ember_status status = operation(run, i);
        if (status != EMBER_OK) {
            return status;
        }
        uint64_t now = terminal_nanoseconds();
        run->latencies[i] = now - previous;
        previous = now;
    }
    print_row(name, operations * records_per_operation, previous - start, run->latencies, operations);
    return EMBER_OK;
}

static ember_status put_one(benchmark *run, uint64_t index)
{
    char key[KEY_SIZE + 1];
    make_key(index, key);
    return ember_put(run->db, key, KEY_SIZE, run->value, run->value_size);
}

static ember_status put_batch(benchmark *run, uint64_t index)
{
    ember_batch *batch;
    ember_status status = ember_batch_create(&batch);
    for (uint64_t i = 0; i < BATCH_RECORDS && status == EMBER_OK; ++i) {
        char key[KEY_SIZE + 1];
        make_key(index * BATCH_RECORDS + i, key);
        status = ember_batch_put(batch, key, KEY_SIZE, run->value, run->value_size);
    }
    if (status == EMBER_OK) {
        status = ember_write(run->db, batch);
    }
    ember_batch_destroy(batch);
    return status;
}

static ember_status get_random(benchmark *run, uint64_t index)
{
    char key[KEY_SIZE + 1];
    void *value;
    size_t size;
    make_key(scatter(index) % run->count, key);
    ember_status status = ember_get(run->db, key, KEY_SIZE, &value, &size);
    ember_free(value);
    return status;
}

static ember_status measure_scan(benchmark *run)
{
    ember_iterator *iterator;
    const void *key;
    const void *value;
    size_t key_size;
    size_t value_size;
    uint64_t records = 0;
    uint64_t start = terminal_nanoseconds();
    ember_status status = ember_iterator_create(run->db, NULL, 0, &iterator);
    while (status == EMBER_OK) {
        status = ember_iterator_next(iterator, &key, &key_size, &value, &value_size);
        records += status == EMBER_OK;
    }
    print_row("ordered scan", records, terminal_nanoseconds() - start, NULL, 0);
    ember_iterator_destroy(iterator);
    return status == EMBER_NOT_FOUND ? EMBER_OK : status;
}

static ember_status measure_compaction(benchmark *run)
{
    uint64_t start = terminal_nanoseconds();
    ember_status status = ember_compact(run->db);
    if (status == EMBER_OK) {
        print_row("compact", run->count, terminal_nanoseconds() - start, NULL, 0);
    }
    return status;
}

static ember_status measure_reopen(benchmark *run)
{
    ember_status status = ember_close(run->db);
    run->db = NULL;
    if (status != EMBER_OK) {
        return status;
    }
    uint64_t start = terminal_nanoseconds();
    status = ember_open(run->path, &run->options, &run->db);
    if (status == EMBER_OK) {
        print_row("reopen (replay)", run->count, terminal_nanoseconds() - start, NULL, 0);
    }
    return status;
}

static ember_status run_phases(benchmark *run)
{
    uint64_t batches = run->count / BATCH_RECORDS;
    ember_status status = measure(run, "put", put_one, run->count, 1);
    if (status == EMBER_OK && batches > 0) {
        status = measure(run, "put, batch of 100", put_batch, batches, BATCH_RECORDS);
    }
    if (status == EMBER_OK) {
        status = measure(run, "get, random", get_random, run->count, 1);
    }
    if (status == EMBER_OK) {
        status = measure_scan(run);
    }
    if (status == EMBER_OK) {
        status = measure_compaction(run);
    }
    return status == EMBER_OK ? measure_reopen(run) : status;
}

static void print_setup(const benchmark *run)
{
    char processor[64];
    terminal_processor_name(processor, sizeof processor);
    printf("%sbench%s %s\n", terminal_begin(stdout, STYLE_EMBER), terminal_end(stdout), run->path);
    printf("  %s\n", processor);
    printf("  sync %s, %llu records, %d-byte keys, %zu-byte values\n\n",
           run->options.sync_mode == EMBER_SYNC_ALWAYS ? "always" : "none", (unsigned long long)run->count, KEY_SIZE,
           run->value_size);
}

static void fill_value(uint8_t *value, size_t size)
{
    for (size_t i = 0; i < size; ++i) {
        value[i] = (uint8_t)scatter(i);
    }
}

static exit_code run_benchmark(benchmark *run, const arguments *args)
{
    ember_status status = ember_open(run->path, &run->options, &run->db);
    if (status == EMBER_OK) {
        print_setup(run);
        status = run_phases(run);
        ember_status close_status = ember_close(run->db);
        status = status == EMBER_OK ? close_status : status;
        if (!args->keep && !terminal_remove_store(run->path)) {
            return report_status(EMBER_IO_ERROR, "could not remove the benchmark store");
        }
    }
    return report_status(status, run->path);
}

exit_code command_bench(const arguments *args)
{
    benchmark run = {0};
    if (args->operand_count != 0) {
        return report_usage("bench takes only a store and options");
    }
    if (terminal_path_exists(args->store)) {
        return report_usage("bench needs a path that does not exist yet");
    }
    ember_options_init(&run.options);
    run.options.sync_mode = args->has_sync_mode ? args->sync_mode : EMBER_SYNC_ALWAYS;
    if (args->segment_size > 0) {
        run.options.segment_size = args->segment_size;
    }
    run.path = args->store;
    run.count = args->count ? args->count : run.options.sync_mode == EMBER_SYNC_ALWAYS ? 2000 : 100000;
    run.value_size = (size_t)(args->value_size ? args->value_size : 100);
    if (run.value_size > EMBER_MAX_VALUE_SIZE || run.count > 100000000) {
        return report_usage("bench accepts values up to 256 MiB and up to 100000000 records");
    }
    run.value = malloc(run.value_size);
    run.latencies = calloc((size_t)run.count, sizeof *run.latencies);
    exit_code code = EXIT_CODE_FAILURE;
    if (run.value && run.latencies) {
        fill_value(run.value, run.value_size);
        code = run_benchmark(&run, args);
    } else {
        code = report_status(EMBER_NO_MEMORY, "bench");
    }
    free(run.value);
    free(run.latencies);
    return code;
}
