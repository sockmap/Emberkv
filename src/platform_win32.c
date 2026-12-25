#include "platform.h"

#include <windows.h>

#include <bcrypt.h>
#include <stdlib.h>
#include <wchar.h>

#define MAX_TRANSFER (64u * 1024u * 1024u)
#define SHARING_RETRY_LIMIT 40
#define SHARING_RETRY_DELAY_MS 25

static ember_status status_from_error(DWORD error)
{
    switch (error) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
        return EMBER_NOT_FOUND;
    case ERROR_NOT_ENOUGH_MEMORY:
    case ERROR_OUTOFMEMORY:
        return EMBER_NO_MEMORY;
    case ERROR_LOCK_VIOLATION:
        return EMBER_LOCKED;
    case ERROR_INVALID_NAME:
    case ERROR_BAD_PATHNAME:
    case ERROR_FILENAME_EXCED_RANGE:
        return EMBER_INVALID_ARGUMENT;
    default:
        return EMBER_IO_ERROR;
    }
}

static ember_status last_error_status(void)
{
    return status_from_error(GetLastError());
}

static ember_status widen(const char *text, wchar_t **out_wide)
{
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    if (length <= 0) {
        return EMBER_INVALID_ARGUMENT;
    }
    wchar_t *wide = calloc((size_t)length, sizeof *wide);
    if (!wide) {
        return EMBER_NO_MEMORY;
    }
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, wide, length) != length) {
        free(wide);
        return EMBER_INVALID_ARGUMENT;
    }
    *out_wide = wide;
    return EMBER_OK;
}

ember_status ekv_platform_create_directory(const char *path)
{
    wchar_t *wide;
    ember_status status = widen(path, &wide);
    if (status != EMBER_OK) {
        return status;
    }
    if (!CreateDirectoryW(wide, NULL)) {
        DWORD error = GetLastError();
        DWORD attributes = GetFileAttributesW(wide);
        bool exists = attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        status = exists ? EMBER_OK : status_from_error(error);
    }
    free(wide);
    return status;
}

static ember_status visit_found_name(const WIN32_FIND_DATAW *found, ekv_directory_visitor visit, void *context,
                                     bool *keep_going)
{
    char name[MAX_PATH * 3 + 1];
    if ((found->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return EMBER_OK;
    }
    if (WideCharToMultiByte(CP_UTF8, 0, found->cFileName, -1, name, (int)sizeof name, NULL, NULL) <= 0) {
        return EMBER_IO_ERROR;
    }
    *keep_going = visit(context, name);
    return EMBER_OK;
}

static ember_status list_matching(const wchar_t *pattern, ekv_directory_visitor visit, void *context)
{
    WIN32_FIND_DATAW found;
    HANDLE search = FindFirstFileW(pattern, &found);
    if (search == INVALID_HANDLE_VALUE) {
        return last_error_status();
    }
    ember_status status = EMBER_OK;
    bool keep_going = true;
    do {
        status = visit_found_name(&found, visit, context, &keep_going);
    } while (status == EMBER_OK && keep_going && FindNextFileW(search, &found));
    if (status == EMBER_OK && keep_going && GetLastError() != ERROR_NO_MORE_FILES) {
        status = EMBER_IO_ERROR;
    }
    FindClose(search);
    return status;
}

ember_status ekv_platform_list_directory(const char *path, ekv_directory_visitor visit, void *context)
{
    wchar_t *wide;
    ember_status status = widen(path, &wide);
    if (status != EMBER_OK) {
        return status;
    }
    size_t length = wcslen(wide);
    wchar_t *pattern = calloc(length + 3, sizeof *pattern);
    if (!pattern) {
        free(wide);
        return EMBER_NO_MEMORY;
    }
    wmemcpy(pattern, wide, length);
    wmemcpy(pattern + length, L"\\*", 3);
    status = list_matching(pattern, visit, context);
    free(pattern);
    free(wide);
    return status;
}

static bool is_sharing_conflict(DWORD error)
{
    return error == ERROR_SHARING_VIOLATION || error == ERROR_ACCESS_DENIED;
}

static HANDLE create_file_with_retry(const wchar_t *path, DWORD access, DWORD disposition)
{
    const DWORD sharing = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    for (int attempt = 0;; ++attempt) {
        HANDLE handle = CreateFileW(path, access, sharing, NULL, disposition, FILE_ATTRIBUTE_NORMAL, NULL);
        if (handle != INVALID_HANDLE_VALUE || GetLastError() != ERROR_SHARING_VIOLATION ||
            attempt == SHARING_RETRY_LIMIT) {
            return handle;
        }
        Sleep(SHARING_RETRY_DELAY_MS);
    }
}

static ember_status open_handle(const char *path, DWORD access, DWORD disposition, ekv_file *out_file)
{
    wchar_t *wide;
    out_file->handle = NULL;
    ember_status status = widen(path, &wide);
    if (status != EMBER_OK) {
        return status;
    }
    HANDLE handle = create_file_with_retry(wide, access, disposition);
    status = handle == INVALID_HANDLE_VALUE ? last_error_status() : EMBER_OK;
    free(wide);
    if (status == EMBER_OK) {
        out_file->handle = handle;
    }
    return status;
}

ember_status ekv_platform_open(const char *path, ekv_open_mode mode, ekv_file *out_file)
{
    DWORD access = mode == EKV_OPEN_READ ? GENERIC_READ : GENERIC_READ | GENERIC_WRITE;
    DWORD disposition = mode == EKV_OPEN_CREATE_NEW ? CREATE_NEW : OPEN_EXISTING;
    return open_handle(path, access, disposition, out_file);
}

void ekv_platform_close(ekv_file *file)
{
    if (file->handle) {
        CloseHandle(file->handle);
        file->handle = NULL;
    }
}

bool ekv_platform_is_open(const ekv_file *file)
{
    return file->handle != NULL;
}

ember_status ekv_platform_size(const ekv_file *file, uint64_t *out_size)
{
    LARGE_INTEGER size;
    if (!GetFileSizeEx(file->handle, &size)) {
        return last_error_status();
    }
    *out_size = (uint64_t)size.QuadPart;
    return EMBER_OK;
}

static OVERLAPPED overlapped_at(uint64_t offset)
{
    OVERLAPPED position = {0};
    position.Offset = (DWORD)offset;
    position.OffsetHigh = (DWORD)(offset >> 32);
    return position;
}

ember_status ekv_platform_read_at(const ekv_file *file, uint64_t offset, void *data, size_t size)
{
    uint8_t *bytes = data;
    while (size > 0) {
        DWORD wanted = size > MAX_TRANSFER ? MAX_TRANSFER : (DWORD)size;
        DWORD transferred = 0;
        OVERLAPPED position = overlapped_at(offset);
        if (!ReadFile(file->handle, bytes, wanted, &transferred, &position) || transferred == 0) {
            return EMBER_IO_ERROR;
        }
        bytes += transferred;
        offset += transferred;
        size -= transferred;
    }
    return EMBER_OK;
}

ember_status ekv_platform_write_at(const ekv_file *file, uint64_t offset, const void *data, size_t size)
{
    const uint8_t *bytes = data;
    while (size > 0) {
        DWORD wanted = size > MAX_TRANSFER ? MAX_TRANSFER : (DWORD)size;
        DWORD transferred = 0;
        OVERLAPPED position = overlapped_at(offset);
        if (!WriteFile(file->handle, bytes, wanted, &transferred, &position) || transferred == 0) {
            return EMBER_IO_ERROR;
        }
        bytes += transferred;
        offset += transferred;
        size -= transferred;
    }
    return EMBER_OK;
}

ember_status ekv_platform_truncate(const ekv_file *file, uint64_t size)
{
    FILE_END_OF_FILE_INFO end;
    end.EndOfFile.QuadPart = (LONGLONG)size;
    if (!SetFileInformationByHandle(file->handle, FileEndOfFileInfo, &end, sizeof end)) {
        return EMBER_IO_ERROR;
    }
    return EMBER_OK;
}

ember_status ekv_platform_flush(const ekv_file *file)
{
    return FlushFileBuffers(file->handle) ? EMBER_OK : EMBER_IO_ERROR;
}

static ember_status replace_with_retry(const wchar_t *from, const wchar_t *to)
{
    for (int attempt = 0;; ++attempt) {
        if (MoveFileExW(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return EMBER_OK;
        }
        if (!is_sharing_conflict(GetLastError()) || attempt == SHARING_RETRY_LIMIT) {
            return last_error_status();
        }
        Sleep(SHARING_RETRY_DELAY_MS);
    }
}

ember_status ekv_platform_replace(const char *from, const char *to)
{
    wchar_t *wide_from;
    wchar_t *wide_to;
    ember_status status = widen(from, &wide_from);
    if (status != EMBER_OK) {
        return status;
    }
    status = widen(to, &wide_to);
    if (status == EMBER_OK) {
        status = replace_with_retry(wide_from, wide_to);
        free(wide_to);
    }
    free(wide_from);
    return status;
}

ember_status ekv_platform_delete(const char *path)
{
    wchar_t *wide;
    ember_status status = widen(path, &wide);
    if (status != EMBER_OK) {
        return status;
    }
    status = DeleteFileW(wide) ? EMBER_OK : last_error_status();
    free(wide);
    return status;
}

ember_status ekv_platform_lock(const char *path, bool exclusive, bool create, ekv_file *out_file)
{
    DWORD access = exclusive ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ;
    ember_status status = open_handle(path, access, create ? OPEN_ALWAYS : OPEN_EXISTING, out_file);
    if (status != EMBER_OK) {
        return status;
    }
    DWORD flags = LOCKFILE_FAIL_IMMEDIATELY | (exclusive ? LOCKFILE_EXCLUSIVE_LOCK : 0u);
    OVERLAPPED position = {0};
    if (!LockFileEx(out_file->handle, flags, 0, 1, 0, &position)) {
        DWORD error = GetLastError();
        status = error == ERROR_IO_PENDING ? EMBER_LOCKED : status_from_error(error);
        ekv_platform_close(out_file);
    }
    return status;
}

ember_status ekv_platform_random(void *data, size_t size)
{
    NTSTATUS result = BCryptGenRandom(NULL, data, (ULONG)size, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return BCRYPT_SUCCESS(result) ? EMBER_OK : EMBER_IO_ERROR;
}

void ekv_rwlock_init(ekv_rwlock *lock)
{
    InitializeSRWLock((SRWLOCK *)&lock->state);
}

void ekv_rwlock_lock_shared(ekv_rwlock *lock)
{
    AcquireSRWLockShared((SRWLOCK *)&lock->state);
}

void ekv_rwlock_unlock_shared(ekv_rwlock *lock)
{
    ReleaseSRWLockShared((SRWLOCK *)&lock->state);
}

void ekv_rwlock_lock_exclusive(ekv_rwlock *lock)
{
    AcquireSRWLockExclusive((SRWLOCK *)&lock->state);
}

void ekv_rwlock_unlock_exclusive(ekv_rwlock *lock)
{
    ReleaseSRWLockExclusive((SRWLOCK *)&lock->state);
}
