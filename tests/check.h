#pragma once

#include <functional>
#include <string>
#include <vector>

struct TestCase {
    const char* name;
    std::function<void()> body;
};

std::vector<TestCase>& allTests();
void recordFailure(const char* file, int line, const char* expr);

struct TestRegistrar {
    TestRegistrar(const char* name, std::function<void()> body) { allTests().push_back({name, std::move(body)}); }
};

#define TEST(name)                                           \
    static void name();                                      \
    static TestRegistrar name##_registrar(#name, name);      \
    static void name()

#define CHECK(expr) \
    do { if (!(expr)) recordFailure(__FILE__, __LINE__, #expr); } while (0)
