#include "check.h"
#include "core/MemoryManager.h"

namespace {

MemoryManager fourFrames() {
    MemoryManager mem;
    mem.configure(256, 64);
    return mem;
}

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

}

TEST(page_in_counts) {
    MemoryManager mem = fourFrames();
    mem.addProcess(1, "a", 256);
    mem.pageIn(1, {0});
    CHECK(mem.resident(1, 0));
    CHECK(mem.pagesIn() == 1);
    CHECK(mem.usedFrames() == 1);
}

TEST(uninitialized_reads_zero) {
    MemoryManager mem = fourFrames();
    mem.addProcess(1, "a", 256);
    CHECK(mem.read16(1, 10) == 0);
}

TEST(write_then_read) {
    MemoryManager mem = fourFrames();
    mem.addProcess(1, "a", 256);
    mem.write16(1, 0x20, 42);
    CHECK(mem.read16(1, 0x20) == 42);
}

TEST(fifo_evicts_oldest) {
    MemoryManager mem = fourFrames();
    mem.addProcess(1, "a", 320);
    for (uint32_t page = 0; page < 4; ++page) mem.pageIn(1, {page});
    mem.pageIn(1, {4});
    CHECK(!mem.resident(1, 0));
    CHECK(mem.resident(1, 4));
    CHECK(mem.pagesOut() == 1);
}

TEST(evicted_data_survives) {
    MemoryManager mem = fourFrames();
    mem.addProcess(1, "a", 320);
    mem.write16(1, 0, 7);
    for (uint32_t page = 1; page < 5; ++page) mem.pageIn(1, {page});
    CHECK(!mem.resident(1, 0));
    CHECK(contains(mem.backingStoreText(), "pid=1 name=a page=0 :"));
    CHECK(mem.read16(1, 0) == 7);
}

TEST(zero_page_not_stored) {
    MemoryManager mem = fourFrames();
    mem.addProcess(1, "a", 320);
    for (uint32_t page = 0; page < 5; ++page) mem.pageIn(1, {page});
    CHECK(mem.pagesOut() == 1);
    CHECK(mem.backingStoreText().empty());
}

TEST(protected_pages_not_victims) {
    MemoryManager mem = fourFrames();
    mem.addProcess(1, "a", 320);
    for (uint32_t page = 0; page < 4; ++page) mem.pageIn(1, {page});
    mem.pageIn(1, {0, 4});
    CHECK(mem.resident(1, 0));
    CHECK(!mem.resident(1, 1));
    CHECK(mem.resident(1, 4));
}

TEST(remove_process_keeps_others) {
    MemoryManager mem = fourFrames();
    mem.addProcess(1, "a", 256);
    mem.addProcess(2, "b", 256);
    mem.write16(1, 0, 11);
    mem.write16(2, 0, 22);
    mem.write16(1, 64, 12);
    mem.write16(2, 64, 23);
    mem.write16(1, 128, 13);   // evicts (1,0)
    mem.write16(2, 128, 24);   // evicts (2,0)

    uint64_t before = mem.usedFrames();
    uint64_t ownFrames = mem.residentBytes(1) / mem.frameBytes();
    mem.removeProcess(1);
    CHECK(mem.usedFrames() == before - ownFrames);
    CHECK(!contains(mem.backingStoreText(), "pid=1 "));
    CHECK(mem.read16(2, 0) == 22);
    CHECK(mem.read16(2, 64) == 23);
    CHECK(mem.read16(2, 128) == 24);
}

TEST(cross_page_value) {
    MemoryManager mem = fourFrames();
    mem.addProcess(1, "a", 256);
    CHECK((mem.pagesFor(63) == std::vector<uint32_t>{0, 1}));
    mem.write16(1, 63, 0x1234);
    CHECK(mem.read16(1, 63) == 0x1234);
}

TEST(takeDirty_clears) {
    MemoryManager mem = fourFrames();
    mem.addProcess(1, "a", 320);
    mem.write16(1, 0, 5);
    for (uint32_t page = 1; page < 5; ++page) mem.pageIn(1, {page});
    CHECK(mem.takeDirty());
    CHECK(!mem.takeDirty());
}
