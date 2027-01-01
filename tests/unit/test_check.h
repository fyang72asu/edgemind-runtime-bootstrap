#pragma once
#include <cstdio>

namespace edgemind_test {

inline int& failure_count() {
    static int count = 0;
    return count;
}

inline int finish(const char* suite_name) {
    if (failure_count() != 0) {
        std::fprintf(stderr, "%s: %d check(s) failed\n", suite_name, failure_count());
        return 1;
    }
    std::printf("%s: all checks passed\n", suite_name);
    return 0;
}

} // namespace edgemind_test

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,     \
                         #cond);                                             \
            ++edgemind_test::failure_count();                                \
            return;                                                          \
        }                                                                    \
    } while (false)
