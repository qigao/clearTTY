#include <cleartty/status.h>

const char *gty_status_string(gty_status status) {
    switch (status) {
    case GTY_OK: return "ok";
    case GTY_INVALID_ARGUMENT: return "invalid argument";
    case GTY_OUT_OF_MEMORY: return "out of memory";
    case GTY_CAPACITY_EXCEEDED: return "capacity exceeded";
    case GTY_INVALID_DATA: return "invalid data";
    case GTY_INVALID_STATE: return "invalid state";
    case GTY_CALLBACK_ERROR: return "callback error";
    case GTY_IO_ERROR: return "I/O error";
    case GTY_CLOSED: return "closed";
    case GTY_TIMEOUT: return "timeout";
    case GTY_DEPENDENCY_ERROR: return "dependency error";
    default: return "unknown status";
    }
}
