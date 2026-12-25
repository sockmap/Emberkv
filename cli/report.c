#include "commands.h"
#include "terminal.h"

exit_code report_status(ember_status status, const char *subject)
{
    if (status == EMBER_OK) {
        return EXIT_CODE_OK;
    }
    fprintf(stderr, "%serror%s %s: %s\n", terminal_begin(stderr, STYLE_BAD), terminal_end(stderr), subject,
            ember_status_string(status));
    switch (status) {
    case EMBER_NOT_FOUND:
        return EXIT_CODE_NOT_FOUND;
    case EMBER_INVALID_ARGUMENT:
    case EMBER_TOO_LARGE:
        return EXIT_CODE_USAGE;
    case EMBER_CORRUPT:
        fprintf(stderr, "%shint%s  run 'emberkv verify' to locate the damage\n", terminal_begin(stderr, STYLE_AMBER),
                terminal_end(stderr));
        return EXIT_CODE_CORRUPT;
    case EMBER_LOCKED:
        return EXIT_CODE_LOCKED;
    default:
        return EXIT_CODE_FAILURE;
    }
}

exit_code report_usage(const char *message)
{
    fprintf(stderr, "%serror%s %s\n", terminal_begin(stderr, STYLE_BAD), terminal_end(stderr), message);
    fprintf(stderr, "%shint%s  run 'emberkv help' for usage\n", terminal_begin(stderr, STYLE_AMBER),
            terminal_end(stderr));
    return EXIT_CODE_USAGE;
}

void format_bytes(uint64_t bytes, char *out, size_t size)
{
    static const char *const units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    double value = (double)bytes;
    size_t unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        ++unit;
    }
    snprintf(out, size, unit == 0 ? "%.0f %s" : "%.1f %s", value, units[unit]);
}
