#include <cleartty/status.h>

const char *cleartty_status_string(cleartty_status status) {
    switch (status) {
    case CLEARTTY_OK: return "ok";
    case CLEARTTY_INVALID_ARGUMENT: return "invalid argument";
    case CLEARTTY_OUT_OF_MEMORY: return "out of memory";
    case CLEARTTY_CAPACITY_EXCEEDED: return "capacity exceeded";
    case CLEARTTY_INVALID_DATA: return "invalid data";
    case CLEARTTY_INVALID_STATE: return "invalid state";
    case CLEARTTY_CALLBACK_ERROR: return "callback error";
    case CLEARTTY_IO_ERROR: return "I/O error";
    case CLEARTTY_CLOSED: return "closed";
    case CLEARTTY_TIMEOUT: return "timeout";
    case CLEARTTY_DEPENDENCY_ERROR: return "dependency error";
    default: return "unknown status";
    }
}
