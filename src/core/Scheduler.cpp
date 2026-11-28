#include "core/Scheduler.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <sstream>

#include "Config.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <timeapi.h>
#pragma comment(lib, "winmm.lib")
#endif

namespace {

const char* BACKING_STORE_FILE = "csopesy-backing-store.txt";

}

Scheduler::~Scheduler() {
    stop();
}

void Scheduler::start(const SystemConfig& config) {
    config_ = config;
    cores_.assign(config.numCpu, Core{});
    quit_ = false;
    quitting_ = false;
    sync_.emplace(static_cast<std::ptrdiff_t>(config.numCpu + 1));
    memory_.configure(config.maxOverallMem, config.memPerFrame);
    memory_.takeDirty();
    std::ofstream(BACKING_STORE_FILE, std::ios::trunc);

    // Windows rounds sleep_for up to ~15.6 ms by default, which would stretch a 10 ms tick
#if defined(_WIN32)
    timeBeginPeriod(1);
#endif

    for (int i = 0; i < static_cast<int>(config.numCpu); ++i) coreThreads_.emplace_back(&Scheduler::coreLoop, this, i);
    clock_ = std::thread(&Scheduler::clockLoop, this);
}

void Scheduler::stop() {
    if (!clock_.joinable()) return;
    quit_ = true;
    clock_.join();
    for (std::thread& t : coreThreads_) t.join();
    coreThreads_.clear();
#if defined(_WIN32)
    timeEndPeriod(1);
#endif
}

ProcessPtr Scheduler::spawn(const std::string& name, uint64_t memSize, std::optional<Program> program) {
    {
        std::lock_guard<std::mutex> lock(mtx);
        if (byName_.count(name)) return nullptr;
    }

    // generating thousands of instructions shouldn't stall the cores
    auto process = std::make_shared<Process>(
        program ? makeUserProcess(0, name, memSize, std::move(*program))
                : makeProcess(0, name, config_.minIns, config_.maxIns, config_.xCounter, memSize));

    std::lock_guard<std::mutex> lock(mtx);
    if (byName_.count(name)) return nullptr;
    process->id = nextId_++;
    memory_.addProcess(process->id, name, memSize);
    byName_[name] = process;
    ready_.push_back(process);
    return process;
}

ProcessPtr Scheduler::find(const std::string& name) {
    std::lock_guard<std::mutex> lock(mtx);
    auto it = byName_.find(name);
    if (it == byName_.end() || it->second->finished()) return nullptr;
    return it->second;
}

ProcessPtr Scheduler::crashed(const std::string& name) {
    std::lock_guard<std::mutex> lock(mtx);
    auto it = byName_.find(name);
    if (it == byName_.end() || !it->second->crashed) return nullptr;
    return it->second;
}

std::string Scheduler::report() {
    struct Row {
        std::string name;
        std::time_t createdAt;
        int core;
        uint64_t line;
        uint64_t totalLines;
        bool crashed;
    };
    std::vector<Row> running, finished;
    int used = 0;
    int total = 0;

    // copy under the lock and format after, so a long list doesn't stall the cores
    {
        std::lock_guard<std::mutex> lock(mtx);
        auto add = [](std::vector<Row>& rows, const Process& p, int core, uint64_t line) {
            rows.push_back({p.name, p.createdAt, core, line, p.totalLines, p.crashed});
        };

        total = static_cast<int>(cores_.size());
        for (int i = 0; i < total; ++i) {
            if (!cores_[i].process) continue;
            ++used;
            add(running, *cores_[i].process, i, cores_[i].process->pc);
        }
        // waiting or sleeping processes still count as running
        for (const ProcessPtr& p : ready_) add(running, *p, -1, p->pc);
        for (const Sleeper& s : sleeping_) add(running, *s.process, -1, s.process->pc);
        for (const ProcessPtr& p : finished_) add(finished, *p, -1, p->crashed ? p->pc : p->totalLines);
    }

    size_t width = 10;
    for (const Row& r : running) width = std::max(width, r.name.size());
    for (const Row& r : finished) width = std::max(width, r.name.size());

    std::ostringstream out;
    out << "CPU utilization: " << (total ? used * 100 / total : 0) << "%\n";
    out << "Cores used: " << used << "\n";
    out << "Cores available: " << total - used << "\n\n";
    out << "--------------------------------------\n";

    auto print = [&](const Row& r, const std::string& where) {
        out << std::left << std::setw(static_cast<int>(width) + 3) << r.name
            << "(" << timestamp(r.createdAt) << ")    "
            << std::setw(12) << where
            << r.line << " / " << r.totalLines << "\n";
    };

    out << "Running processes:\n";
    for (const Row& r : running) print(r, r.core < 0 ? "Core: -" : "Core: " + std::to_string(r.core));
    out << "\nFinished processes:\n";
    for (const Row& r : finished) print(r, r.crashed ? "Crashed" : "Finished");
    out << "--------------------------------------\n";
    return out.str();
}

std::string Scheduler::processSmi() {
    std::vector<std::pair<std::string, uint64_t>> rows;
    int used = 0;
    int total = 0;
    uint64_t usedBytes = 0;
    uint64_t totalBytes = 0;
    {
        std::lock_guard<std::mutex> lock(mtx);
        auto add = [&](const Process& p) { rows.emplace_back(p.name, memory_.residentBytes(p.id)); };

        total = static_cast<int>(cores_.size());
        for (const Core& core : cores_) {
            if (!core.process) continue;
            ++used;
            add(*core.process);
        }
        for (const ProcessPtr& p : ready_) add(*p);
        for (const Sleeper& s : sleeping_) add(*s.process);
        usedBytes = memory_.usedFrames() * memory_.frameBytes();
        totalBytes = memory_.frameCount() * memory_.frameBytes();
    }

    size_t width = 10;
    for (const auto& row : rows) width = std::max(width, row.first.size());

    const std::string line(48, '-');
    std::ostringstream out;
    out << line << "\n";
    out << "| PROCESS-SMI V01.00   Driver Version: 01.00   |\n";
    out << line << "\n";
    out << "CPU-Util: " << (total ? used * 100 / total : 0) << "%\n";
    out << "Memory Usage: " << usedBytes << "B / " << totalBytes << "B\n";
    out << "Memory Util: " << (totalBytes ? usedBytes * 100 / totalBytes : 0) << "%\n\n";
    out << std::string(48, '=') << "\n";
    out << "Running processes and memory usage:\n";
    out << line << "\n";
    for (const auto& [name, bytes] : rows) {
        out << std::left << std::setw(static_cast<int>(width) + 3) << name << bytes << "B\n";
    }
    out << line << "\n";
    return out.str();
}

std::string Scheduler::vmstat() {
    uint64_t total, used, idle, active, pagedIn, pagedOut;
    {
        std::lock_guard<std::mutex> lock(mtx);
        total = memory_.frameCount() * memory_.frameBytes();
        used = memory_.usedFrames() * memory_.frameBytes();
        idle = idleTicks_;
        active = activeTicks_;
        pagedIn = memory_.pagesIn();
        pagedOut = memory_.pagesOut();
    }

    std::ostringstream out;
    auto row = [&](uint64_t value, const char* suffix, const char* label) {
        out << std::right << std::setw(14) << (std::to_string(value) + suffix) << "  " << label << "\n";
    };
    row(total, " B", "total memory");
    row(used, " B", "used memory");
    row(total - used, " B", "free memory");
    row(idle, "", "idle cpu ticks");
    row(active, "", "active cpu ticks");
    row(idle + active, "", "total cpu ticks");
    row(pagedIn, "", "pages paged in");
    row(pagedOut, "", "pages paged out");
    return out.str();
}

void Scheduler::fillCores() {
    for (Core& core : cores_) {
        if (core.process || ready_.empty()) continue;
        core.process = ready_.front();
        core.ticksUsed = 0;
        ready_.pop_front();
    }
}

bool Scheduler::startBatches() {
    if (generating_) return false;
    sinceBatch_ = 0;
    generating_ = true;
    return true;
}

bool Scheduler::stopBatches() {
    return generating_.exchange(false);
}

void Scheduler::clockLoop() {
    const auto tickLength = std::chrono::milliseconds(config::TICK_MS);
    auto nextTick = std::chrono::steady_clock::now();
    while (true) {
        ProcessPtr batch;
        if (generating_ && tick_ % config::CORE_TICKS_PER_SCHEDULER_TICK == 0 && ++sinceBatch_ >= config_.batchProcessFreq) {
            sinceBatch_ = 0;
            uint64_t memSize = rollMemSize(config_.minMemPerProc, config_.maxMemPerProc);
            batch = std::make_shared<Process>(
                makeProcess(0, "", config_.minIns, config_.maxIns, config_.xCounter, memSize));
        }

        {
            std::lock_guard<std::mutex> lock(mtx);
            ++tick_;

            if (batch) {
                // skip names already taken with screen -s
                do {
                    ++batchNo_;
                    batch->name = (batchNo_ < 10 ? "p0" : "p") + std::to_string(batchNo_);
                } while (byName_.count(batch->name));
                batch->id = nextId_++;
                memory_.addProcess(batch->id, batch->name, batch->memSize);
                byName_[batch->name] = batch;
                ready_.push_back(batch);
            }

            auto awake = std::stable_partition(sleeping_.begin(), sleeping_.end(),
                                               [this](const Sleeper& s) { return s.wakeTick > tick_; });
            for (auto it = awake; it != sleeping_.end(); ++it) ready_.push_back(it->process);
            sleeping_.erase(awake, sleeping_.end());
            fillCores();
        }

        // cores read quitting_ only after this wait, so they all agree with the clock
        quitting_ = quit_;
        sync_->arrive_and_wait();
        if (quitting_) return;
        sync_->arrive_and_wait();

        // grab the store under the lock, but write the file outside it; once per
        // scheduler tick is plenty, since the file can get to megabytes
        std::string store;
        bool storeChanged = false;
        {
            std::lock_guard<std::mutex> lock(mtx);
            storeChanged = tick_ % config::CORE_TICKS_PER_SCHEDULER_TICK == 0 && memory_.takeDirty();
            if (storeChanged) store = memory_.backingStoreText();
        }
        if (storeChanged) std::ofstream(BACKING_STORE_FILE, std::ios::trunc) << store;

        // sleep to a fixed deadline so the tick's own work doesn't stretch it;
        // after a long stall, start over instead of rushing to catch up
        nextTick += tickLength;
        auto now = std::chrono::steady_clock::now();
        if (nextTick < now) nextTick = now;
        std::this_thread::sleep_until(nextTick);
    }
}

void Scheduler::coreLoop(int index) {
    while (true) {
        sync_->arrive_and_wait();
        if (quitting_) return;
        runCore(index);
        sync_->arrive_and_wait();
    }
}

// finished or crashed: give its memory back and free the core
void Scheduler::retire(Core& core) {
    memory_.removeProcess(core.process->id);
    finished_.push_back(core.process);
    core.process = nullptr;
}

void Scheduler::runCore(int index) {
    std::lock_guard<std::mutex> lock(mtx);
    Core& core = cores_[index];
    if (!core.process) {
        ++idleTicks_;
        return;
    }

    Process& p = *core.process;
    ++core.ticksUsed;
    ++activeTicks_;

    if (p.delayLeft > 0) {
        --p.delayLeft;
    } else {
        // a page fault uses the tick but isn't an executed instruction, so no delay after it
        StepResult result = step(p, index, memory_);
        if (result.status == StepStatus::Ran) p.delayLeft = config_.delaysPerExec;

        if (p.finished()) {
            retire(core);
        } else if (result.sleepTicks > 0) {
            // the SLEEP itself used this tick; stay off the CPU for the next sleepTicks
            sleeping_.push_back({tick_ + result.sleepTicks + 1, core.process});
            core.process = nullptr;
        }
    }

    if (core.process && config_.scheduler == "rr" && core.ticksUsed >= config_.quantumCycles) {
        ready_.push_back(core.process);
        core.process = nullptr;
    }

    if (!core.process && !ready_.empty()) {
        core.process = ready_.front();
        core.ticksUsed = 0;
        ready_.pop_front();
    }
}
