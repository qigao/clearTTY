/* Native suites load platform modules whose process teardown happens after the
 * test runtime returns. Finish the test-owned streams before that boundary.
 * TINYTEST_NO_MAIN is set on the target, including every suite translation unit. */
#include <tinytest.h>

int main(int argc, char **argv) {
    int result = ttest_main__(argc, argv, TTEST_INVOKE_SPEC_ADAPTER__,
        TT_USE_COLOR != 0, TT_USE_TAP != 0, TTEST_IS_ATTY__() != 0,
        TTEST_PRINT_TRACE_DEFAULT__);
    /* Check both streams even when the first fails. A prior failed write can
     * leave an error indicator with nothing buffered for fflush to reject. */
    bool output_failed = ferror(stdout) != 0;
    if (fflush(stdout) != 0 || ferror(stdout) != 0) output_failed = true;
    if (ferror(stderr) != 0) output_failed = true;
    if (fflush(stderr) != 0 || ferror(stderr) != 0) output_failed = true;
    return result != 0 ? result : output_failed ? 1 : 0;
}
