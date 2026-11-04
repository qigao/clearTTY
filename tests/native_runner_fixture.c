#include <tinytest.h>

suite("native runner process fixture") {
    after_each() {
        (void)fputs("fixture-cleanup-stdout\n", stdout);
        (void)fputs("fixture-cleanup-stderr\n", stderr);
    }
    it("successful assertion") {
        check_equal(1, 1);
    }
    it("intentional assertion failure") {
        check_equal(1, 2);
    }
}
