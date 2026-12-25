#include "emberkv/emberkv.h"

const char *ember_version(void)
{
    return EMBER_VERSION_STRING;
}

const char *ember_status_string(ember_status status)
{
    switch (status) {
    case EMBER_OK:
        return "ok";
    case EMBER_NOT_FOUND:
        return "not found";
    case EMBER_INVALID_ARGUMENT:
        return "invalid argument";
    case EMBER_CORRUPT:
        return "data is corrupt";
    case EMBER_LOCKED:
        return "store is locked by another handle";
    case EMBER_IO_ERROR:
        return "input/output error";
    case EMBER_NO_MEMORY:
        return "out of memory";
    case EMBER_TOO_LARGE:
        return "key, value or batch is too large";
    case EMBER_READ_ONLY:
        return "store is open read-only";
    case EMBER_FAILED:
        return "store stopped accepting writes after an earlier failure";
    }
    return "unknown status";
}
