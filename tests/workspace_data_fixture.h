#ifndef CLEARTTY_TEST_WORKSPACE_DATA_FIXTURE_H
#define CLEARTTY_TEST_WORKSPACE_DATA_FIXTURE_H
#include <cleartty/workspace.h>
#include <tinytest.h>

/* Ordinary independent fixture construction. Allocation-failure cases pass
 * their selected allocator to the public factory directly instead. */
static cleartty_owned_bytes workspace_test_take(tstr temporary) {
    cleartty_owned_bytes data={0};
    check_not_null(temporary);
    cleartty_status status=cleartty_owned_bytes_copy(cleartty_heap_allocator(),tstr_to_v(temporary),CLEARTTY_WORKSPACE_MAX_BYTES,&data);
    tstr_free(temporary);
    check_equal(status,CLEARTTY_OK);
    return data;
}
#endif
