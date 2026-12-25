#include "commands.h"

#include "terminal.h"

#include <stdlib.h>
#include <string.h>

enum { FIELD_WIDTH = 14 };

static ember_status open_for_reading(const arguments *args, ember_db **out_db)
{
    ember_options options;
    ember_options_init(&options);
    options.read_only = true;
    return ember_open(args->store, &options, out_db);
}

static ember_status open_for_writing(const arguments *args, bool create, ember_db **out_db)
{
    ember_options options;
    ember_options_init(&options);
    options.create_if_missing = create;
    options.sync_mode = args->has_sync_mode ? args->sync_mode : EMBER_SYNC_ALWAYS;
    if (args->segment_size > 0) {
        options.segment_size = args->segment_size;
    }
    return ember_open(args->store, &options, out_db);
}

static exit_code finish(ember_db *db, ember_status status, const arguments *args, const char *subject)
{
    ember_status close_status = ember_close(db);
    if (status != EMBER_OK) {
        return report_status(status, subject);
    }
    return report_status(close_status, args->store);
}

exit_code command_get(const arguments *args)
{
    ember_db *db;
    void *value = NULL;
    size_t size = 0;
    if (args->operand_count != 1) {
        return report_usage("get needs a store and one key");
    }
    ember_status status = open_for_reading(args, &db);
    if (status != EMBER_OK) {
        return report_status(status, args->store);
    }
    const char *key = args->operands[0];
    status = ember_get(db, key, strlen(key), &value, &size);
    if (status == EMBER_OK) {
        if (fwrite(value, 1, size, stdout) != size) {
            status = EMBER_IO_ERROR;
        }
        if (terminal_output_is_interactive()) {
            fputc('\n', stdout);
        }
    }
    ember_free(value);
    return finish(db, status, args, key);
}

static bool read_stream(FILE *stream, uint8_t **out_data, size_t *out_size)
{
    size_t capacity = 65536;
    size_t size = 0;
    uint8_t *data = malloc(capacity);
    while (data) {
        size += fread(data + size, 1, capacity - size, stream);
        if (size < capacity || size > EMBER_MAX_VALUE_SIZE) {
            break;
        }
        capacity *= 2;
        uint8_t *grown = realloc(data, capacity);
        if (!grown) {
            free(data);
        }
        data = grown;
    }
    *out_data = data;
    *out_size = size;
    return data && !ferror(stream);
}

static ember_status put_from_stream(ember_db *db, const char *key, FILE *stream)
{
    uint8_t *data;
    size_t size;
    ember_status status = EMBER_IO_ERROR;
    if (read_stream(stream, &data, &size)) {
        status = ember_put(db, key, strlen(key), data, size);
    }
    free(data);
    return status;
}

static ember_status put_pairs(ember_db *db, const arguments *args)
{
    ember_batch *batch;
    ember_status status = ember_batch_create(&batch);
    for (int i = 0; i < args->operand_count && status == EMBER_OK; i += 2) {
        const char *key = args->operands[i];
        const char *value = args->operands[i + 1];
        status = ember_batch_put(batch, key, strlen(key), value, strlen(value));
    }
    if (status == EMBER_OK) {
        status = ember_write(db, batch);
    }
    ember_batch_destroy(batch);
    return status;
}

static exit_code put_stream_value(const arguments *args)
{
    ember_db *db;
    if (args->operand_count != 1 || (args->file && args->read_stdin)) {
        return report_usage("put with --file or --stdin needs exactly one key and one source");
    }
    FILE *stream = args->file ? terminal_open_for_reading(args->file) : stdin;
    if (!stream) {
        return report_status(EMBER_IO_ERROR, args->file);
    }
    ember_status status = open_for_writing(args, true, &db);
    exit_code code;
    if (status == EMBER_OK) {
        code = finish(db, put_from_stream(db, args->operands[0], stream), args, args->operands[0]);
    } else {
        code = report_status(status, args->store);
    }
    if (args->file) {
        fclose(stream);
    }
    return code;
}

exit_code command_put(const arguments *args)
{
    ember_db *db;
    if (args->file || args->read_stdin) {
        return put_stream_value(args);
    }
    if (args->operand_count == 0 || args->operand_count % 2 != 0) {
        return report_usage("put needs a store followed by key and value pairs");
    }
    ember_status status = open_for_writing(args, true, &db);
    return status == EMBER_OK ? finish(db, put_pairs(db, args), args, "put") : report_status(status, args->store);
}

exit_code command_delete(const arguments *args)
{
    ember_db *db;
    if (args->operand_count != 1) {
        return report_usage("del needs a store and one key");
    }
    ember_status status = open_for_writing(args, false, &db);
    if (status != EMBER_OK) {
        return report_status(status, args->store);
    }
    const char *key = args->operands[0];
    return finish(db, ember_delete(db, key, strlen(key)), args, key);
}

static void print_escaped(const uint8_t *data, size_t size)
{
    for (size_t i = 0; i < size; ++i) {
        if (data[i] == '\\') {
            fputs("\\\\", stdout);
        } else if (data[i] >= 0x20 && data[i] < 0x7F) {
            fputc(data[i], stdout);
        } else {
            printf("\\x%02x", data[i]);
        }
    }
}

static ember_status print_entries(ember_iterator *iterator, const arguments *args)
{
    const void *key;
    const void *value;
    size_t key_size;
    size_t value_size;
    ember_status status = EMBER_OK;
    for (uint64_t shown = 0; args->limit == 0 || shown < args->limit; ++shown) {
        status = ember_iterator_next(iterator, &key, &key_size, &value, &value_size);
        if (status != EMBER_OK) {
            break;
        }
        fputs(terminal_begin(stdout, STYLE_AMBER), stdout);
        print_escaped(key, key_size);
        fputs(terminal_end(stdout), stdout);
        if (!args->keys_only) {
            fputc('\t', stdout);
            print_escaped(value, value_size);
        }
        fputc('\n', stdout);
    }
    return status == EMBER_NOT_FOUND ? EMBER_OK : status;
}

exit_code command_scan(const arguments *args)
{
    ember_db *db;
    ember_iterator *iterator;
    if (args->operand_count != 0) {
        return report_usage("scan takes only a store and options");
    }
    ember_status status = open_for_reading(args, &db);
    if (status != EMBER_OK) {
        return report_status(status, args->store);
    }
    status = ember_iterator_create(db, args->prefix, args->prefix ? strlen(args->prefix) : 0, &iterator);
    if (status == EMBER_OK) {
        status = print_entries(iterator, args);
        ember_iterator_destroy(iterator);
    }
    return finish(db, status, args, "scan");
}

static void print_field(const char *name, const char *value)
{
    printf("  %s%-*s%s %s\n", terminal_begin(stdout, STYLE_ASH), FIELD_WIDTH, name, terminal_end(stdout), value);
}

static void print_count(const char *name, uint64_t value)
{
    char text[32];
    snprintf(text, sizeof text, "%llu", (unsigned long long)value);
    print_field(name, text);
}

static void print_size(const char *name, uint64_t value)
{
    char text[32];
    format_bytes(value, text, sizeof text);
    print_field(name, text);
}

static void print_heading(const char *title, const char *subject)
{
    printf("%s%s%s %s\n", terminal_begin(stdout, STYLE_EMBER), title, terminal_end(stdout), subject);
}

static void print_live_bar(uint64_t live, uint64_t total)
{
    enum { CELLS = 30 };
    uint64_t filled = total == 0 ? 0 : (live * CELLS + total / 2) / total;
    printf("  %s%-*s%s ", terminal_begin(stdout, STYLE_ASH), FIELD_WIDTH, "live share", terminal_end(stdout));
    fputs(terminal_begin(stdout, STYLE_EMBER), stdout);
    for (uint64_t i = 0; i < CELLS; ++i) {
        fputs(i < filled ? "#" : ".", stdout);
    }
    printf("%s %.1f%%\n", terminal_end(stdout), total == 0 ? 0.0 : 100.0 * (double)live / (double)total);
}

static void print_stats(const char *store, const ember_stats *stats)
{
    print_heading("stats", store);
    print_count("keys", stats->keys);
    print_count("segments", stats->segments);
    print_size("on disk", stats->total_bytes);
    print_size("live", stats->live_bytes);
    print_live_bar(stats->live_bytes, stats->total_bytes);
    print_count("next sequence", stats->next_sequence);
    print_field("last close", stats->opened_after_clean_close ? "clean" : "interrupted");
    if (stats->discarded_tail_bytes > 0) {
        print_size("torn tail", stats->discarded_tail_bytes);
    }
}

static void print_stats_json(const ember_stats *stats)
{
    printf("{\"keys\":%llu,\"segments\":%llu,\"total_bytes\":%llu,\"live_bytes\":%llu,\"next_sequence\":%llu,"
           "\"torn_tail_bytes\":%llu,\"clean_close\":%s}\n",
           (unsigned long long)stats->keys, (unsigned long long)stats->segments,
           (unsigned long long)stats->total_bytes, (unsigned long long)stats->live_bytes,
           (unsigned long long)stats->next_sequence, (unsigned long long)stats->discarded_tail_bytes,
           stats->opened_after_clean_close ? "true" : "false");
}

exit_code command_stats(const arguments *args)
{
    ember_db *db;
    ember_stats stats;
    if (args->operand_count != 0) {
        return report_usage("stats takes only a store and options");
    }
    ember_status status = open_for_reading(args, &db);
    if (status != EMBER_OK) {
        return report_status(status, args->store);
    }
    status = ember_get_stats(db, &stats);
    if (status == EMBER_OK && args->json) {
        print_stats_json(&stats);
    } else if (status == EMBER_OK) {
        print_stats(args->store, &stats);
    }
    return finish(db, status, args, "stats");
}

static void print_verify_json(ember_status status, const ember_verify_report *report)
{
    printf("{\"ok\":%s,\"segments\":%llu,\"frames\":%llu,\"records\":%llu,\"total_bytes\":%llu,"
           "\"torn_tail_bytes\":%llu,\"clean_close\":%s,\"damaged_segment\":%llu,\"damaged_offset\":%llu}\n",
           status == EMBER_OK ? "true" : "false", (unsigned long long)report->segments,
           (unsigned long long)report->frames, (unsigned long long)report->records,
           (unsigned long long)report->total_bytes, (unsigned long long)report->torn_tail_bytes,
           report->clean_close ? "true" : "false", (unsigned long long)report->damaged_segment,
           (unsigned long long)report->damaged_offset);
}

static void print_verify(const char *store, ember_status status, const ember_verify_report *report)
{
    char text[96];
    bool sound = status == EMBER_OK;
    print_heading("verify", store);
    print_count("segments", report->segments);
    print_count("frames", report->frames);
    print_count("records", report->records);
    print_size("checked", report->total_bytes);
    if (report->torn_tail_bytes > 0) {
        print_size("torn tail", report->torn_tail_bytes);
    }
    if (!sound && report->damaged_segment == 0) {
        print_field("damage", "MANIFEST");
    } else if (!sound) {
        snprintf(text, sizeof text, "%016llx.seg at offset %llu", (unsigned long long)report->damaged_segment,
                 (unsigned long long)report->damaged_offset);
        print_field("damage", text);
    }
    printf("  %s%s%s\n", terminal_begin(stdout, sound ? STYLE_GOOD : STYLE_BAD),
           sound ? "all checksums match" : "store is damaged", terminal_end(stdout));
}

exit_code command_verify(const arguments *args)
{
    ember_verify_report report;
    if (args->operand_count != 0) {
        return report_usage("verify takes only a store and options");
    }
    ember_status status = ember_verify(args->store, &report);
    if (status != EMBER_OK && status != EMBER_CORRUPT) {
        return report_status(status, args->store);
    }
    if (args->json) {
        print_verify_json(status, &report);
    } else {
        print_verify(args->store, status, &report);
    }
    return status == EMBER_OK ? EXIT_CODE_OK : EXIT_CODE_CORRUPT;
}

exit_code command_compact(const arguments *args)
{
    ember_db *db;
    ember_stats before = {0};
    ember_stats after = {0};
    if (args->operand_count != 0) {
        return report_usage("compact takes only a store and options");
    }
    ember_status status = open_for_writing(args, false, &db);
    if (status != EMBER_OK) {
        return report_status(status, args->store);
    }
    status = ember_get_stats(db, &before);
    if (status == EMBER_OK) {
        status = ember_compact(db);
    }
    if (status == EMBER_OK) {
        status = ember_get_stats(db, &after);
    }
    if (status == EMBER_OK) {
        print_heading("compact", args->store);
        print_size("before", before.total_bytes);
        print_size("after", after.total_bytes);
        print_count("keys kept", after.keys);
    }
    return finish(db, status, args, "compact");
}

exit_code command_repair(const arguments *args)
{
    ember_db *db;
    ember_stats stats;
    ember_options options;
    if (args->operand_count != 0) {
        return report_usage("repair takes only a store and options");
    }
    if (!args->discard_after_damage) {
        return report_usage("repair drops every write after the damaged one; confirm with --discard-after-damage");
    }
    ember_options_init(&options);
    options.create_if_missing = false;
    options.recovery_mode = EMBER_RECOVER_PREFIX;
    ember_status status = ember_open(args->store, &options, &db);
    if (status != EMBER_OK) {
        return report_status(status, args->store);
    }
    status = ember_get_stats(db, &stats);
    if (status == EMBER_OK) {
        print_heading("repair", args->store);
        print_size("discarded", stats.discarded_tail_bytes);
        print_count("keys kept", stats.keys);
    }
    return finish(db, status, args, "repair");
}
