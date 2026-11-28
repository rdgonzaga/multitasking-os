#include "core/Process.h"

#include <algorithm>
#include <bit>
#include <random>

#include "core/MemoryManager.h"

namespace {

constexpr int MAX_FOR_DEPTH = 3;
// max-ins can be 2^32, so a process only ever holds this many instructions at once
constexpr uint64_t CHUNK = 128;
constexpr int GENERATED_VARS = 8;

std::mt19937_64& rng() {
    thread_local std::mt19937_64 engine{std::random_device{}()};
    return engine;
}

uint64_t randomBetween(uint64_t lo, uint64_t hi) {
    return std::uniform_int_distribution<uint64_t>(lo, hi)(rng());
}

uint8_t randomVar() { return static_cast<uint8_t>(randomBetween(0, GENERATED_VARS - 1)); }

uint16_t randomValue() { return static_cast<uint16_t>(randomBetween(0, 100)); }

// even and always in range, so generated processes don't crash
uint32_t randomAddr(uint64_t memSize) { return static_cast<uint32_t>(randomBetween(0, memSize / 2 - 1) * 2); }

Instruction randomArithmetic(OpCode op) {
    Instruction ins{op, randomVar(), LITERAL, LITERAL, randomValue(), randomValue()};
    if (randomBetween(0, 1)) ins.lhsVar = randomVar();
    if (randomBetween(0, 1)) ins.rhsVar = randomVar();
    return ins;
}

Instruction randomInstruction(uint64_t memSize) {
    switch (randomBetween(0, 6)) {
    case 0:  return {OpCode::Print, 0, LITERAL, LITERAL, 0, 0};
    case 1:  return {OpCode::Declare, randomVar(), LITERAL, LITERAL, randomValue(), 0};
    case 2:  return randomArithmetic(OpCode::Add);
    case 3:  return randomArithmetic(OpCode::Subtract);
    case 4: {
        Instruction ins{OpCode::Read, randomVar(), LITERAL, LITERAL, 0, 0};
        ins.addr = randomAddr(memSize);
        return ins;
    }
    case 5: {
        Instruction ins{OpCode::Write, 0, LITERAL, LITERAL, randomValue(), 0};
        if (randomBetween(0, 1)) ins.lhsVar = randomVar();
        ins.addr = randomAddr(memSize);
        return ins;
    }
    default: return {OpCode::Sleep, 0, LITERAL, LITERAL, static_cast<uint16_t>(randomBetween(1, 10)), 0};
    }
}

// Appends exactly `count` instructions, some of them unrolled FOR loops.
void generate(std::vector<Instruction>& out, uint64_t count, int depth, uint64_t memSize) {
    while (count > 0) {
        bool makeLoop = depth < MAX_FOR_DEPTH && count >= 2 && randomBetween(0, 9) == 0;
        if (!makeLoop) {
            out.push_back(randomInstruction(memSize));
            --count;
            continue;
        }

        uint64_t repeats = randomBetween(2, std::min<uint64_t>(5, count));
        uint64_t bodySize = randomBetween(1, std::min<uint64_t>(10, count / repeats));

        std::vector<Instruction> body;
        generate(body, bodySize, depth + 1, memSize);
        for (uint64_t r = 0; r < repeats; ++r) out.insert(out.end(), body.begin(), body.end());
        count -= bodySize * repeats;
    }
}

void fill(Process& p, uint64_t count) {
    if (!p.xCounter) {
        generate(p.code, count, 0, p.memSize);
        return;
    }
    for (uint64_t line = p.codeStart; line < p.codeStart + count; ++line) {
        if (line % 2 == 0) {
            p.code.push_back({OpCode::Print, 0, 0, LITERAL, 0, 0});
        } else {
            p.code.push_back({OpCode::Add, 0, 0, LITERAL, 0, static_cast<uint16_t>(randomBetween(1, 10))});
        }
    }
}

uint32_t slotAddr(const Process& p, uint8_t var) {
    return static_cast<uint32_t>(2 * p.slotOf[var]);
}

uint16_t operand(const Process& p, MemoryManager& mem, uint8_t var, uint16_t literal) {
    return var == LITERAL ? literal : mem.read16(p.id, slotAddr(p, var));
}

void setVar(const Process& p, MemoryManager& mem, uint8_t var, int value) {
    mem.write16(p.id, slotAddr(p, var), static_cast<uint16_t>(std::clamp(value, 0, 65535)));
}

// the variables an instruction reads or writes
std::vector<uint8_t> varsOf(const Instruction& ins) {
    std::vector<uint8_t> vars;
    auto use = [&](uint8_t v) {
        if (v != LITERAL && std::find(vars.begin(), vars.end(), v) == vars.end()) vars.push_back(v);
    };
    switch (ins.op) {
    case OpCode::Print:    use(ins.lhsVar); break;
    case OpCode::Declare:  use(ins.target); break;
    case OpCode::Add:
    case OpCode::Subtract: use(ins.target); use(ins.lhsVar); use(ins.rhsVar); break;
    case OpCode::Read:     use(ins.target); break;
    case OpCode::Write:    use(ins.lhsVar); break;
    case OpCode::Sleep:    break;
    }
    return vars;
}

void finishLine(Process& p) {
    if (++p.pc >= p.totalLines) {
        p.code.clear();
        p.code.shrink_to_fit();
    }
}

}

Process makeProcess(int id, const std::string& name, uint64_t minIns, uint64_t maxIns, bool xCounter,
                    uint64_t memSize) {
    Process p;
    p.id = id;
    p.name = name;
    p.createdAt = std::time(nullptr);
    p.xCounter = xCounter;
    p.memSize = memSize;
    if (xCounter) {
        p.names = {"x"};
    } else {
        for (int i = 0; i < GENERATED_VARS; ++i) p.names.push_back("var" + std::to_string(i));
    }
    p.slotOf.assign(p.names.size(), -1);
    p.totalLines = randomBetween(minIns, maxIns);
    fill(p, std::min(CHUNK, p.totalLines));
    return p;
}

Process makeUserProcess(int id, const std::string& name, uint64_t memSize, Program program) {
    Process p;
    p.id = id;
    p.name = name;
    p.createdAt = std::time(nullptr);
    p.memSize = memSize;
    p.userDefined = true;
    p.code = std::move(program.code);
    p.names = std::move(program.names);
    p.texts = std::move(program.texts);
    p.slotOf.assign(p.names.size(), -1);
    p.totalLines = p.code.size();
    return p;
}

StepResult step(Process& p, int core, MemoryManager& mem) {
    if (!p.userDefined && p.pc - p.codeStart >= p.code.size()) {
        p.codeStart += p.code.size();
        p.code.clear();
        fill(p, std::min(CHUNK, p.totalLines - p.codeStart));
    }
    const Instruction ins = p.code[p.pc - p.codeStart];

    std::vector<uint8_t> vars = varsOf(ins);
    int newVars = 0;
    for (uint8_t v : vars) newVars += p.slotOf[v] < 0;
    bool touchesAddr = ins.op == OpCode::Read || ins.op == OpCode::Write;
    if (touchesAddr && uint64_t{ins.addr} + 1 >= p.memSize) {
        p.crashed = true;
        p.crashedAt = std::time(nullptr);
        p.badAddr = ins.addr;
        return {StepStatus::Violation, 0};
    }

    // no room in the symbol table: skip the line, same as a 33rd DECLARE
    if (p.slotsUsed + newVars > SYMBOL_SLOTS) {
        finishLine(p);
        return {StepStatus::Ran, 0};
    }

    // the symbol table always sits in page 0
    std::vector<uint32_t> pages;
    if (!vars.empty()) pages.push_back(0);
    if (touchesAddr) {
        for (uint32_t page : mem.pagesFor(ins.addr)) {
            if (std::find(pages.begin(), pages.end(), page) == pages.end()) pages.push_back(page);
        }
    }
    bool missing = std::any_of(pages.begin(), pages.end(), [&](uint32_t page) { return !mem.resident(p.id, page); });
    // fault once per instruction. if the pages were evicted again before it ran,
    // let it page in while executing so it doesn't keep faulting
    if (missing && !p.faulted && pages.size() <= mem.frameCount()) {
        mem.pageIn(p.id, pages);
        p.faulted = true;
        return {StepStatus::Fault, 0};
    }
    p.faulted = false;

    for (uint8_t v : vars) {
        if (p.slotOf[v] >= 0) continue;
        p.slotOf[v] = p.slotsUsed++;
        setVar(p, mem, v, 0);
    }

    uint8_t sleepTicks = 0;
    switch (ins.op) {
    case OpCode::Print: {
        bool hasValue = ins.lhsVar != LITERAL;
        uint16_t value = hasValue ? operand(p, mem, ins.lhsVar, 0) : 0;
        p.logs.push_back({std::time(nullptr), core, value, ins.text, hasValue});
        break;
    }
    case OpCode::Declare:
        setVar(p, mem, ins.target, ins.lhs);
        break;
    case OpCode::Add:
        setVar(p, mem, ins.target, operand(p, mem, ins.lhsVar, ins.lhs) + operand(p, mem, ins.rhsVar, ins.rhs));
        break;
    case OpCode::Subtract:
        setVar(p, mem, ins.target, operand(p, mem, ins.lhsVar, ins.lhs) - operand(p, mem, ins.rhsVar, ins.rhs));
        break;
    case OpCode::Sleep:
        sleepTicks = static_cast<uint8_t>(ins.lhs);
        break;
    case OpCode::Read:
        setVar(p, mem, ins.target, mem.read16(p.id, ins.addr));
        break;
    case OpCode::Write:
        mem.write16(p.id, ins.addr, operand(p, mem, ins.lhsVar, ins.lhs));
        break;
    }

    finishLine(p);
    return {StepStatus::Ran, sleepTicks};
}

uint64_t rollMemSize(uint64_t lo, uint64_t hi) {
    int low = std::countr_zero(lo);
    int high = std::countr_zero(hi);
    return uint64_t{1} << randomBetween(static_cast<uint64_t>(low), static_cast<uint64_t>(high));
}

std::string printMessage(const Process& p, const LogEntry& log) {
    if (p.userDefined) {
        std::string text = log.text == NO_TEXT ? "" : p.texts[log.text];
        return log.hasValue ? text + std::to_string(log.value) : text;
    }
    if (p.xCounter) return "Value from: " + std::to_string(log.value);
    return "Hello world from " + p.name + "!";
}

std::string timestamp(std::time_t time) {
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%m/%d/%Y %I:%M:%S%p", &local);
    return buffer;
}
