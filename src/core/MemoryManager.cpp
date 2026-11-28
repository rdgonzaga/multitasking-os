#include "core/MemoryManager.h"

#include <algorithm>

void MemoryManager::configure(uint64_t totalBytes, uint64_t frameBytes) {
    frameBytes_ = frameBytes;
    memory_.assign(totalBytes, 0);
    frames_.assign(totalBytes / frameBytes, Frame{});
    fifo_.clear();
    spaces_.clear();
    store_.clear();
    pagesIn_ = 0;
    pagesOut_ = 0;
    dirty_ = true;
}

void MemoryManager::addProcess(int pid, const std::string& name, uint64_t memBytes) {
    Space& space = spaces_[pid];
    space.name = name;
    space.memBytes = memBytes;
    space.pageTable.assign((memBytes + frameBytes_ - 1) / frameBytes_, -1);
}

void MemoryManager::removeProcess(int pid) {
    auto it = spaces_.find(pid);
    if (it == spaces_.end()) return;

    for (int frame : it->second.pageTable) {
        if (frame < 0) continue;
        frames_[frame].pid = -1;
        fifo_.erase(std::find(fifo_.begin(), fifo_.end(), frame));
    }
    auto first = store_.lower_bound({pid, 0});
    auto last = store_.lower_bound({pid + 1, 0});
    if (first != last) dirty_ = true;
    store_.erase(first, last);
    spaces_.erase(it);
}

std::vector<uint32_t> MemoryManager::pagesFor(uint32_t addr) const {
    uint32_t first = static_cast<uint32_t>(addr / frameBytes_);
    uint32_t second = static_cast<uint32_t>((uint64_t{addr} + 1) / frameBytes_);
    if (first == second) return {first};
    return {first, second};
}

bool MemoryManager::resident(int pid, uint32_t page) const {
    auto it = spaces_.find(pid);
    if (it == spaces_.end() || page >= it->second.pageTable.size()) return false;
    return it->second.pageTable[page] >= 0;
}

void MemoryManager::pageIn(int pid, const std::vector<uint32_t>& pages) {
    for (uint32_t page : pages) {
        if (resident(pid, page)) continue;
        int frame = pickFrame(pid, pages);
        if (frames_[frame].pid >= 0) evict(frame);
        load(frame, pid, page);
    }
}

int MemoryManager::pickFrame(int pid, const std::vector<uint32_t>& keep) const {
    for (size_t i = 0; i < frames_.size(); ++i) {
        if (frames_[i].pid < 0) return static_cast<int>(i);
    }
    for (int frame : fifo_) {
        const Frame& f = frames_[frame];
        bool kept = f.pid == pid && std::find(keep.begin(), keep.end(), f.page) != keep.end();
        if (!kept) return frame;
    }
    return fifo_.front();
}

void MemoryManager::evict(int frame) {
    Frame& f = frames_[frame];
    PageKey key{f.pid, f.page};
    auto begin = memory_.begin() + static_cast<std::ptrdiff_t>(frame * frameBytes_);
    auto end = begin + static_cast<std::ptrdiff_t>(frameBytes_);

    // an all-zero page reads back the same as one that was never stored
    if (std::any_of(begin, end, [](uint8_t b) { return b != 0; })) {
        StoredPage& stored = store_[key];
        stored.bytes.assign(begin, end);
        stored.line = "pid=" + std::to_string(f.pid) + " name=" + spaces_[f.pid].name +
                      " page=" + std::to_string(f.page) + " :";
        static const char HEX[] = "0123456789ABCDEF";
        for (uint8_t b : stored.bytes) {
            stored.line += ' ';
            stored.line += HEX[b >> 4];
            stored.line += HEX[b & 0xF];
        }
        stored.line += '\n';
        dirty_ = true;
    } else if (store_.erase(key)) {
        dirty_ = true;
    }

    spaces_[f.pid].pageTable[f.page] = -1;
    fifo_.erase(std::find(fifo_.begin(), fifo_.end(), frame));
    f.pid = -1;
    ++pagesOut_;
}

void MemoryManager::load(int frame, int pid, uint32_t page) {
    auto begin = memory_.begin() + static_cast<std::ptrdiff_t>(frame * frameBytes_);
    auto it = store_.find({pid, page});
    if (it == store_.end()) {
        std::fill(begin, begin + static_cast<std::ptrdiff_t>(frameBytes_), 0);
    } else {
        std::copy(it->second.bytes.begin(), it->second.bytes.end(), begin);
        store_.erase(it);
        dirty_ = true;
    }

    frames_[frame] = {pid, page};
    spaces_[pid].pageTable[page] = frame;
    fifo_.push_back(frame);
    ++pagesIn_;
}

uint8_t& MemoryManager::byteAt(int pid, uint32_t addr) {
    uint32_t page = static_cast<uint32_t>(addr / frameBytes_);
    pageIn(pid, {page});
    int frame = spaces_[pid].pageTable[page];
    return memory_[frame * frameBytes_ + addr % frameBytes_];
}

uint16_t MemoryManager::read16(int pid, uint32_t addr) {
    // byte by byte, so a value split across pages still works with a single frame
    uint16_t low = byteAt(pid, addr);
    uint16_t high = byteAt(pid, addr + 1);
    return static_cast<uint16_t>(low | (high << 8));
}

void MemoryManager::write16(int pid, uint32_t addr, uint16_t value) {
    byteAt(pid, addr) = static_cast<uint8_t>(value & 0xFF);
    byteAt(pid, addr + 1) = static_cast<uint8_t>(value >> 8);
}

uint64_t MemoryManager::residentBytes(int pid) const {
    auto it = spaces_.find(pid);
    if (it == spaces_.end()) return 0;
    const auto& table = it->second.pageTable;
    return frameBytes_ * static_cast<uint64_t>(std::count_if(table.begin(), table.end(), [](int f) { return f >= 0; }));
}

bool MemoryManager::takeDirty() {
    return std::exchange(dirty_, false);
}

std::string MemoryManager::backingStoreText() const {
    size_t size = 0;
    for (const auto& entry : store_) size += entry.second.line.size();
    std::string out;
    out.reserve(size);
    for (const auto& entry : store_) out += entry.second.line;
    return out;
}
