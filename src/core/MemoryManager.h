#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

// Demand paging over one block of physical memory, with FIFO replacement.
// The backing store lives in a map; the scheduler mirrors it to a file.
// Not thread-safe: the scheduler calls it with its own mutex held.
class MemoryManager {
public:
    // wipes every process, frame and stored page
    void configure(uint64_t totalBytes, uint64_t frameBytes);
    void addProcess(int pid, const std::string& name, uint64_t memBytes);
    // frees its frames and drops its stored pages
    void removeProcess(int pid);

    // the page(s) holding the 2 bytes at addr
    std::vector<uint32_t> pagesFor(uint32_t addr) const;
    bool resident(int pid, uint32_t page) const;
    // Loads each page that isn't resident. Victims come from outside `pages`
    // unless every frame holds one of them.
    void pageIn(int pid, const std::vector<uint32_t>& pages);

    // little-endian; page in whatever they touch
    uint16_t read16(int pid, uint32_t addr);
    void write16(int pid, uint32_t addr, uint16_t value);

    uint64_t frameBytes() const { return frameBytes_; }
    uint64_t frameCount() const { return frames_.size(); }
    uint64_t usedFrames() const { return fifo_.size(); }
    uint64_t residentBytes(int pid) const;
    uint64_t pagesIn() const { return pagesIn_; }
    uint64_t pagesOut() const { return pagesOut_; }

    // true if the store changed since the last call
    bool takeDirty();
    std::string backingStoreText() const;

private:
    struct Frame {
        int pid = -1;
        uint32_t page = 0;
    };

    struct Space {
        std::string name;
        uint64_t memBytes = 0;
        std::vector<int> pageTable;   // frame index, -1 if not resident
    };

    using PageKey = std::pair<int, uint32_t>;

    int pickFrame(int pid, const std::vector<uint32_t>& keep) const;
    void evict(int frame);
    void load(int frame, int pid, uint32_t page);
    uint8_t& byteAt(int pid, uint32_t addr);

    uint64_t frameBytes_ = 0;
    std::vector<uint8_t> memory_;
    std::vector<Frame> frames_;
    std::deque<int> fifo_;   // occupied frames, oldest load first
    std::map<int, Space> spaces_;
    struct StoredPage {
        std::vector<uint8_t> bytes;
        // its line in the backing-store file, formatted once when it's paged out
        std::string line;
    };
    std::map<PageKey, StoredPage> store_;
    uint64_t pagesIn_ = 0;
    uint64_t pagesOut_ = 0;
    bool dirty_ = false;
};
