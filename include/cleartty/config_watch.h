#ifndef CLEARTTY_CONFIG_WATCH_H
#define CLEARTTY_CONFIG_WATCH_H
#include <cleartty/status.h>
#include <stdint.h>
#include <stdbool.h>
enum { CLEARTTY_CONFIG_WATCH_MAX_DELAY_MS = 5000, CLEARTTY_CONFIG_WATCH_MAX_DIRECTORIES = 4096 };
/* One controller; value state initially {0}. A first change starts a finite,
 * nonextending deadline. Later changes coalesce; UI eligibility may defer delivery
 * beyond that deadline. No IO, allocation or retained data. tick commits state
 * and out_reload only on OK; backward clock/bad delay/NULL => INVALID_ARGUMENT,
 * deadline overflow=>CAPACITY_EXCEEDED. A delivered request consumes pending once;
 * caller invokes the existing reload exactly once and propagates any failure.
 * Example: tick(&s,now,200,changed,eligible,&reload). */
typedef struct cleartty_config_watch_state { uint64_t clock_ms, due_ms; bool pending; } cleartty_config_watch_state;
cleartty_status cleartty_config_watch_tick(cleartty_config_watch_state *state, uint64_t now_ms, uint32_t delay_ms,
    bool changed, bool eligible, bool *out_reload);
#endif
