#include "commands.h"
#include "terminal.h"

#include <string.h>
#include <wchar.h>

typedef struct command_rule {
    const char *name;
    const char *usage;
    const char *summary;
    exit_code (*run)(const arguments *args);
} command_rule;

static const command_rule commands[] = {
    {"get", "<store> <key>", "print one value, byte for byte", command_get},
    {"put", "<store> <key> <value>...", "store one or more pairs atomically", command_put},
    {"del", "<store> <key>", "delete one key", command_delete},
    {"scan", "<store>", "list entries in key order", command_scan},
    {"stats", "<store>", "show size, live share and recovery state", command_stats},
    {"verify", "<store>", "check every checksum without changing anything", command_verify},
    {"compact", "<store>", "rewrite live entries and drop the rest", command_compact},
    {"repair", "<store>", "cut a damaged log back to its last good write", command_repair},
    {"bench", "<new-store>", "measure this machine with a temporary store", command_bench},
};

static const char *const option_lines[] = {
    "scan      --prefix <text>  --limit <n>  --keys-only",
    "put       --file <path>  --stdin  --segment-size <bytes>",
    "put, del  --sync always|none",
    "stats     --json",
    "verify    --json",
    "compact   --segment-size <bytes>",
    "repair    --discard-after-damage",
    "bench     --count <n>  --value-size <bytes>  --sync always|none  --segment-size <bytes>  --keep",
};

static void print_help(void)
{
    printf("%semberkv%s %s  %sa small store that keeps its word%s\n\n", terminal_begin(stdout, STYLE_EMBER),
           terminal_end(stdout), ember_version(), terminal_begin(stdout, STYLE_ASH), terminal_end(stdout));
    printf("%scommands%s\n", terminal_begin(stdout, STYLE_BOLD), terminal_end(stdout));
    for (size_t i = 0; i < sizeof commands / sizeof commands[0]; ++i) {
        printf("  %s%-8s%s %-26s %s\n", terminal_begin(stdout, STYLE_AMBER), commands[i].name, terminal_end(stdout),
               commands[i].usage, commands[i].summary);
    }
    printf("\n%soptions%s\n", terminal_begin(stdout, STYLE_BOLD), terminal_end(stdout));
    for (size_t i = 0; i < sizeof option_lines / sizeof option_lines[0]; ++i) {
        printf("  %s\n", option_lines[i]);
    }
    printf("\n%sexit codes%s\n", terminal_begin(stdout, STYLE_BOLD), terminal_end(stdout));
    printf("  0 ok   1 not found   2 usage   3 corrupt   4 locked   5 other failure\n");
    printf("\nUse -- before keys or values that start with two dashes.\n");
}

static exit_code run_command(const arguments *args)
{
    for (size_t i = 0; i < sizeof commands / sizeof commands[0]; ++i) {
        if (strcmp(commands[i].name, args->command) == 0) {
            return args->store ? commands[i].run(args) : report_usage("name the store directory");
        }
    }
    return report_usage("unknown command");
}

static bool wants_help(const arguments *args)
{
    return args->help || strcmp(args->command, "help") == 0 || strcmp(args->command, "--help") == 0;
}

int wmain(int argc, wchar_t **argv)
{
    arguments args;
    if (!terminal_init()) {
        return report_status(EMBER_IO_ERROR, "terminal");
    }
    char **values = terminal_utf8_arguments(argc, argv);
    if (!values) {
        return report_status(EMBER_INVALID_ARGUMENT, "command line");
    }
    if (!arguments_parse(argc, values, &args)) {
        return EXIT_CODE_USAGE;
    }
    if (wants_help(&args)) {
        print_help();
        return EXIT_CODE_OK;
    }
    if (strcmp(args.command, "--version") == 0 || strcmp(args.command, "version") == 0) {
        printf("emberkv %s\n", ember_version());
        return EXIT_CODE_OK;
    }
    exit_code code = run_command(&args);
    if (fflush(stdout) != 0 || ferror(stdout)) {
        return EXIT_CODE_FAILURE;
    }
    return code;
}
