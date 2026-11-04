#ifndef CLEARTTY_TEST_WORKSPACE_DATA_FIXTURE_H
#define CLEARTTY_TEST_WORKSPACE_DATA_FIXTURE_H
#include <cleartty/workspace.h>
#include <tinytest.h>

/* Ordinary independent fixture construction. Allocation-failure cases pass
 * their selected allocator to the public factory directly instead. */
static gty_owned_bytes workspace_test_take(tstr temporary) {
    gty_owned_bytes data={0};
    check_not_null(temporary);
    gty_status status=gty_owned_bytes_copy(gty_heap_allocator(),tstr_to_v(temporary),GTY_WORKSPACE_MAX_BYTES,&data);
    tstr_free(temporary);
    check_equal(status,GTY_OK);
    return data;
}
#endif
