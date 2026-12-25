#include "terminal.h"

#include <windows.h>

#include <fcntl.h>
#include <io.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#if defined(_M_X64)
#include <intrin.h>
#endif

static bool output_has_color;
static bool error_has_color;

static bool enable_color(DWORD handle_id)
{
    DWORD mode;
    HANDLE handle = GetStdHandle(handle_id);
    if (GetEnvironmentVariableW(L"NO_COLOR", NULL, 0) > 1 || !GetConsoleMode(handle, &mode)) {
        return false;
    }
    return SetConsoleMode(handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
}

bool terminal_init(void)
{
    SetConsoleOutputCP(CP_UTF8);
    if (_setmode(_fileno(stdout), _O_BINARY) == -1 || _setmode(_fileno(stdin), _O_BINARY) == -1) {
        return false;
    }
    output_has_color = enable_color(STD_OUTPUT_HANDLE);
    error_has_color = enable_color(STD_ERROR_HANDLE);
    return true;
}

bool terminal_output_is_interactive(void)
{
    return _isatty(_fileno(stdout)) != 0;
}

static bool has_color(FILE *stream)
{
    return stream == stderr ? error_has_color : output_has_color;
}

const char *terminal_begin(FILE *stream, terminal_style style)
{
    static const char *const sequences[] = {
        "\x1b[38;2;242;84;45m", "\x1b[38;2;245;184;65m", "\x1b[38;2;150;140;130m",
        "\x1b[1m",              "\x1b[38;2;122;176;98m", "\x1b[38;2;226;62;62m",
    };
    return has_color(stream) ? sequences[style] : "";
}

const char *terminal_end(FILE *stream)
{
    return has_color(stream) ? "\x1b[0m" : "";
}

static char *narrow(const wchar_t *wide)
{
    int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, NULL, 0, NULL, NULL);
    char *text = size > 0 ? malloc((size_t)size) : NULL;
    if (text && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, text, size, NULL, NULL) != size) {
        free(text);
        return NULL;
    }
    return text;
}

static wchar_t *widen(const char *text)
{
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    wchar_t *wide = length > 0 ? calloc((size_t)length, sizeof *wide) : NULL;
    if (wide && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, wide, length) != length) {
        free(wide);
        return NULL;
    }
    return wide;
}

char **terminal_utf8_arguments(int count, wchar_t **wide)
{
    char **arguments = calloc((size_t)count + 1, sizeof *arguments);
    for (int i = 0; arguments && i < count; ++i) {
        arguments[i] = narrow(wide[i]);
        if (!arguments[i]) {
            return NULL;
        }
    }
    return arguments;
}

uint64_t terminal_nanoseconds(void)
{
    static LARGE_INTEGER frequency;
    LARGE_INTEGER now;
    if (frequency.QuadPart == 0) {
        QueryPerformanceFrequency(&frequency);
    }
    QueryPerformanceCounter(&now);
    uint64_t seconds = (uint64_t)(now.QuadPart / frequency.QuadPart);
    uint64_t remainder = (uint64_t)(now.QuadPart % frequency.QuadPart);
    return seconds * 1000000000u + remainder * 1000000000u / (uint64_t)frequency.QuadPart;
}

void terminal_processor_name(char *out, size_t size)
{
    snprintf(out, size, "unknown processor");
#if defined(_M_X64)
    int words[12];
    char brand[sizeof words + 1] = {0};
    __cpuid(words, (int)0x80000000);
    if ((unsigned)words[0] >= 0x80000004u) {
        for (int i = 0; i < 3; ++i) {
            __cpuid(words + i * 4, (int)(0x80000002u + (unsigned)i));
        }
        memcpy(brand, words, sizeof words);
        snprintf(out, size, "%s", brand + strspn(brand, " "));
    }
#endif
}

bool terminal_path_exists(const char *path)
{
    wchar_t *wide = widen(path);
    bool exists = wide && GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES;
    free(wide);
    return exists;
}

static bool belongs_to_store(const wchar_t *name)
{
    size_t length = wcslen(name);
    return wcscmp(name, L"LOCK") == 0 || wcscmp(name, L"MANIFEST") == 0 ||
           (length == 20 && wcscmp(name + 16, L".seg") == 0);
}

static void remove_store_files(const wchar_t *directory)
{
    WIN32_FIND_DATAW found;
    wchar_t path[MAX_PATH * 2];
    if (swprintf_s(path, MAX_PATH * 2, L"%s\\*", directory) < 0) {
        return;
    }
    HANDLE search = FindFirstFileW(path, &found);
    if (search == INVALID_HANDLE_VALUE) {
        return;
    }
    do {
        if (belongs_to_store(found.cFileName) &&
            swprintf_s(path, MAX_PATH * 2, L"%s\\%s", directory, found.cFileName) > 0) {
            DeleteFileW(path);
        }
    } while (FindNextFileW(search, &found));
    FindClose(search);
}

bool terminal_remove_store(const char *path)
{
    bool removed = false;
    wchar_t *wide = widen(path);
    if (wide && wcslen(wide) < MAX_PATH) {
        remove_store_files(wide);
        removed = RemoveDirectoryW(wide) != 0;
    }
    free(wide);
    return removed;
}

FILE *terminal_open_for_reading(const char *path)
{
    FILE *stream = NULL;
    wchar_t *wide = widen(path);
    if (wide && _wfopen_s(&stream, wide, L"rb") != 0) {
        stream = NULL;
    }
    free(wide);
    return stream;
}
