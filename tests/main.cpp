#include <cstdio>

#include "check.h"

namespace {
bool currentFailed = false;
const char* currentName = "";
}

std::vector<TestCase>& allTests() {
    static std::vector<TestCase> tests;
    return tests;
}

void recordFailure(const char* file, int line, const char* expr) {
    std::printf("FAIL %s  %s:%d  %s\n", currentName, file, line, expr);
    currentFailed = true;
}

int main() {
    int passed = 0, failed = 0;
    for (const TestCase& t : allTests()) {
        currentName = t.name;
        currentFailed = false;
        t.body();
        currentFailed ? ++failed : ++passed;
    }
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
