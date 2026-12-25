#include "arguments.h"

#include "terminal.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

typedef enum option_kind {
    OPTION_FLAG,
    OPTION_TEXT,
    OPTION_NUMBER,
    OPTION_SYNC
} option_kind;

typedef struct option_rule {
    const char *name;
    option_kind kind;
    void *target;
    const char *commands;
} option_rule;

static bool fail(const char *message, const char *subject)
{
    fprintf(stderr, "%serror%s %s: %s\n", terminal_begin(stderr, STYLE_BAD), terminal_end(stderr), message, subject);
    return false;
}

static bool parse_number(const char *text, uint64_t *out)
{
    char *end;
    errno = 0;
    if (text[0] < '0' || text[0] > '9') {
        return false;
    }
    *out = strtoull(text, &end, 10);
    return errno == 0 && *end == '\0' && *out > 0;
}

static bool parse_sync(const char *text, arguments *out)
{
    out->has_sync_mode = true;
    out->sync_mode = strcmp(text, "none") == 0 ? EMBER_SYNC_NONE : EMBER_SYNC_ALWAYS;
    return strcmp(text, "none") == 0 || strcmp(text, "always") == 0;
}

static bool command_accepts(const char *commands, const char *command)
{
    size_t length = strlen(command);
    const char *found = strstr(commands, command);
    return found && (found[length] == ' ' || found[length] == '\0') && (found == commands || found[-1] == ' ');
}

static bool apply_option(const option_rule *rule, const char *value, arguments *out)
{
    switch (rule->kind) {
    case OPTION_FLAG:
        *(bool *)rule->target = true;
        return true;
    case OPTION_TEXT:
        *(const char **)rule->target = value;
        return true;
    case OPTION_NUMBER:
        return parse_number(value, rule->target) || fail("expected a positive number", value);
    case OPTION_SYNC:
        return parse_sync(value, out) || fail("sync mode must be always or none", value);
    }
    return false;
}

static bool parse_option(int count, char **values, int *position, arguments *out)
{
    const option_rule rules[] = {
        {"--help", OPTION_FLAG, &out->help, NULL},
        {"--prefix", OPTION_TEXT, &out->prefix, "scan"},
        {"--limit", OPTION_NUMBER, &out->limit, "scan"},
        {"--keys-only", OPTION_FLAG, &out->keys_only, "scan"},
        {"--json", OPTION_FLAG, &out->json, "stats verify"},
        {"--file", OPTION_TEXT, &out->file, "put"},
        {"--stdin", OPTION_FLAG, &out->read_stdin, "put"},
        {"--sync", OPTION_SYNC, NULL, "put del bench"},
        {"--segment-size", OPTION_NUMBER, &out->segment_size, "put compact bench"},
        {"--count", OPTION_NUMBER, &out->count, "bench"},
        {"--value-size", OPTION_NUMBER, &out->value_size, "bench"},
        {"--keep", OPTION_FLAG, &out->keep, "bench"},
        {"--discard-after-damage", OPTION_FLAG, &out->discard_after_damage, "repair"},
    };
    const char *name = values[*position];
    for (size_t i = 0; i < sizeof rules / sizeof rules[0]; ++i) {
        const option_rule *rule = &rules[i];
        if (strcmp(rule->name, name) != 0) {
            continue;
        }
        if (rule->commands && !command_accepts(rule->commands, out->command)) {
            return fail("this command does not take the option", name);
        }
        if (rule->kind != OPTION_FLAG && ++*position >= count) {
            return fail("option needs a value", name);
        }
        return apply_option(rule, values[*position], out);
    }
    return fail("unknown option", name);
}

bool arguments_parse(int count, char **values, arguments *out)
{
    memset(out, 0, sizeof *out);
    out->operands = values;
    out->command = count > 1 ? values[1] : "help";
    bool options_ended = false;
    for (int i = 2; i < count; ++i) {
        if (!options_ended && strcmp(values[i], "--") == 0) {
            options_ended = true;
        } else if (!options_ended && strncmp(values[i], "--", 2) == 0) {
            if (!parse_option(count, values, &i, out)) {
                return false;
            }
        } else if (!out->store) {
            out->store = values[i];
        } else {
            values[out->operand_count++] = values[i];
        }
    }
    return true;
}
