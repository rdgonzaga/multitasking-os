#pragma once

#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

class MemoryManager;

// the symbol table is the first 64 bytes of a process's memory: 32 uint16 slots
inline constexpr int SYMBOL_SLOTS = 32;
inline constexpr uint8_t LITERAL = 0xFF;
inline constexpr uint16_t NO_TEXT = 0xFFFF;

enum class OpCode : uint8_t { Print, Declare, Add, Subtract, Sleep, Read, Write };

// keep this small, every queued process holds a chunk of them
// target / lhsVar / rhsVar are variable name ids (index into Process::names).
// PRINT prints texts[text] then lhsVar; WRITE stores lhsVar (or lhs) at addr.
struct Instruction {
    OpCode op;
    uint8_t target;
    uint8_t lhsVar;
    uint8_t rhsVar;
    uint16_t lhs;
    uint16_t rhs;
    uint16_t text = NO_TEXT;
    uint32_t addr = 0;
};

// a user-defined program from screen -c
struct Program {
    std::vector<Instruction> code;
    std::vector<std::string> names;
    std::vector<std::string> texts;
};

struct LogEntry {
    std::time_t time;
    int core;
    uint16_t value;
    uint16_t text;
    bool hasValue;
};

struct Process {
    int id = 0;
    std::string name;
    std::time_t createdAt = 0;
    bool xCounter = false;
    uint64_t memSize = 0;
    // screen -c: code is the whole program and never gets refilled
    bool userDefined = false;

    // the next few instructions, starting at line codeStart; refilled as pc moves on
    std::vector<Instruction> code;
    uint64_t codeStart = 0;
    uint64_t pc = 0;
    uint64_t totalLines = 0;
    // busy-wait ticks left before the next instruction; survives preemption
    uint64_t delayLeft = 0;
    // the current instruction already took its page fault
    bool faulted = false;

    // variable values live in paged memory at 2 * slot
    std::vector<std::string> names;
    std::vector<int> slotOf;   // -1 until declared
    int slotsUsed = 0;
    std::vector<std::string> texts;
    std::vector<LogEntry> logs;

    bool crashed = false;
    std::time_t crashedAt = 0;
    uint32_t badAddr = 0;

    bool finished() const { return pc >= totalLines || crashed; }
};

enum class StepStatus { Ran, Fault, Violation };

struct StepResult {
    StepStatus status;
    uint8_t sleepTicks;
};

// FOR loops are unrolled, so totalLines lands exactly in [minIns, maxIns].
Process makeProcess(int id, const std::string& name, uint64_t minIns, uint64_t maxIns, bool xCounter,
                    uint64_t memSize);
Process makeUserProcess(int id, const std::string& name, uint64_t memSize, Program program);

// Runs the next instruction. A page fault loads the missing pages and uses up
// the tick without moving pc; the instruction runs again next time.
StepResult step(Process& p, int core, MemoryManager& mem);

// a power of 2 in [lo, hi], each exponent equally likely
uint64_t rollMemSize(uint64_t lo, uint64_t hi);

std::string printMessage(const Process& p, const LogEntry& log);

// MM/DD/YYYY hh:mm:ssAM, the format in the spec's mockups
std::string timestamp(std::time_t time);
