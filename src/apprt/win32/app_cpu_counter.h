#ifndef GTY_APP_CPU_COUNTER_H
#define GTY_APP_CPU_COUNTER_H

#include <atomic/atomic.h>

/* The typed atomic API declares a family of inline operations in a header. */
SALTS_ATOMIC_TYPE(gty_app_cpu_counter, uint64_t);

#endif
