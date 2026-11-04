#ifndef CLEARTTY_STATUS_H
#define CLEARTTY_STATUS_H

typedef enum gty_status {
    GTY_OK = 0,
    GTY_INVALID_ARGUMENT,
    GTY_OUT_OF_MEMORY,
    GTY_CAPACITY_EXCEEDED,
    GTY_INVALID_DATA,
    GTY_INVALID_STATE,
    GTY_CALLBACK_ERROR,
    GTY_IO_ERROR,
    GTY_CLOSED,
    GTY_TIMEOUT,
    GTY_DEPENDENCY_ERROR
} gty_status;

const char *gty_status_string(gty_status status);

#endif
