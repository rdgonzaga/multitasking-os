#include "check.h"
#include "core/MemoryManager.h"
#include "core/Process.h"

namespace {

// builds a Program by hand so these tests don't depend on the parser
struct Builder {
    Program program;

    uint8_t var(const std::string& name) {
        for (size_t i = 0; i < program.names.size(); ++i) {
            if (program.names[i] == name) return static_cast<uint8_t>(i);
        }
        program.names.push_back(name);
        return static_cast<uint8_t>(program.names.size() - 1);
    }

    Builder& declare(const std::string& v, uint16_t value) {
        Instruction ins{OpCode::Declare, var(v), LITERAL, LITERAL, value, 0};
        program.code.push_back(ins);
        return *this;
    }

    Builder& add(const std::string& t, const std::string& a, const std::string& b) {
        program.code.push_back({OpCode::Add, var(t), var(a), var(b), 0, 0});
        return *this;
    }

    Builder& addLiteral(const std::string& t, const std::string& a, uint16_t b) {
        program.code.push_back({OpCode::Add, var(t), var(a), LITERAL, 0, b});
        return *this;
    }

    Builder& subtractLiterals(const std::string& t, uint16_t a, uint16_t b) {
        program.code.push_back({OpCode::Subtract, var(t), LITERAL, LITERAL, a, b});
        return *this;
    }

    Builder& write(uint32_t addr, const std::string& v) {
        Instruction ins{OpCode::Write, 0, var(v), LITERAL, 0, 0};
        ins.addr = addr;
        program.code.push_back(ins);
        return *this;
    }

    Builder& writeLiteral(uint32_t addr, uint16_t value) {
        Instruction ins{OpCode::Write, 0, LITERAL, LITERAL, value, 0};
        ins.addr = addr;
        program.code.push_back(ins);
        return *this;
    }

    Builder& read(const std::string& v, uint32_t addr) {
        Instruction ins{OpCode::Read, var(v), LITERAL, LITERAL, 0, 0};
        ins.addr = addr;
        program.code.push_back(ins);
        return *this;
    }

    Builder& print(const std::string& text, const std::string& v) {
        Instruction ins{OpCode::Print, 0, var(v), LITERAL, 0, 0};
        ins.text = static_cast<uint16_t>(program.texts.size());
        program.texts.push_back(text);
        program.code.push_back(ins);
        return *this;
    }
};

Process userProcess(MemoryManager& mem, uint64_t memSize, const Builder& b) {
    Process p = makeUserProcess(1, "p", memSize, b.program);
    mem.addProcess(p.id, p.name, memSize);
    return p;
}

int run(Process& p, MemoryManager& mem, int limit = 1000) {
    int steps = 0;
    while (!p.finished() && steps < limit) {
        step(p, 0, mem);
        ++steps;
    }
    return steps;
}

uint16_t valueOf(Process& p, MemoryManager& mem, const std::string& name) {
    for (size_t i = 0; i < p.names.size(); ++i) {
        if (p.names[i] == name && p.slotOf[i] >= 0) return mem.read16(p.id, static_cast<uint32_t>(2 * p.slotOf[i]));
    }
    return 0xDEAD;
}

}

TEST(fault_then_runs) {
    MemoryManager mem;
    mem.configure(1024, 256);
    Process p = userProcess(mem, 256, Builder().declare("a", 10));

    CHECK(step(p, 0, mem).status == StepStatus::Fault);
    CHECK(p.pc == 0);
    CHECK(step(p, 0, mem).status == StepStatus::Ran);
    CHECK(p.pc == 1);
    CHECK(mem.read16(p.id, 0) == 10);
}

TEST(spec_example_result) {
    MemoryManager mem;
    mem.configure(4096, 256);
    Builder b;
    b.declare("varA", 10).declare("varB", 5).add("varA", "varA", "varB").write(0x500, "varA").read("varC", 0x500)
        .print("Result: ", "varC");
    Process p = userProcess(mem, 2048, b);

    run(p, mem);
    CHECK(p.finished());
    CHECK(!p.crashed);
    CHECK(p.logs.size() == 1);
    CHECK(!p.logs.empty() && printMessage(p, p.logs[0]) == "Result: 15");
}

TEST(violation_on_last_byte) {
    MemoryManager mem;
    mem.configure(1024, 256);
    Process p = userProcess(mem, 256, Builder().writeLiteral(0xFF, 1));

    StepResult result = step(p, 0, mem);
    CHECK(result.status == StepStatus::Violation);
    CHECK(p.crashed);
    CHECK(p.badAddr == 0xFF);
    CHECK(p.pc == 0);
    CHECK(p.finished());
}

TEST(small_process_in_big_frame) {
    MemoryManager mem;
    mem.configure(1024, 256);
    Process p = userProcess(mem, 64, Builder().read("v", 0x80));

    CHECK(step(p, 0, mem).status == StepStatus::Violation);
    CHECK(p.badAddr == 0x80);
}

TEST(single_frame_no_livelock) {
    MemoryManager mem;
    mem.configure(64, 64);
    Builder b;
    b.declare("a", 1).write(0x100, "a").read("b", 0x100);
    Process p = userProcess(mem, 1024, b);

    CHECK(run(p, mem, 20) < 20);
    CHECK(p.finished());
    CHECK(valueOf(p, mem, "b") == 1);
}

TEST(thirty_third_declare_ignored) {
    MemoryManager mem;
    mem.configure(1024, 256);
    Builder b;
    for (int i = 0; i < 33; ++i) b.declare("v" + std::to_string(i), static_cast<uint16_t>(i));
    Process p = userProcess(mem, 256, b);

    run(p, mem);
    CHECK(p.finished());
    CHECK(p.slotsUsed == SYMBOL_SLOTS);
    CHECK(p.slotOf.back() == -1);
    CHECK(valueOf(p, mem, "v31") == 31);
}

TEST(violation_with_full_symbol_table) {
    MemoryManager mem;
    mem.configure(1024, 256);
    Builder b;
    for (int i = 0; i < 32; ++i) b.declare("v" + std::to_string(i), 1);
    b.read("extra", 0xFFFF);
    Process p = userProcess(mem, 256, b);

    run(p, mem);
    CHECK(p.crashed);
    CHECK(p.badAddr == 0xFFFF);
}

TEST(generated_print_touches_no_variable) {
    Process p = makeProcess(1, "gen", 1000, 1000, false, 128);
    for (const Instruction& ins : p.code) {
        if (ins.op == OpCode::Print) CHECK(ins.lhsVar == LITERAL);
    }
}

TEST(add_clamps) {
    MemoryManager mem;
    mem.configure(1024, 256);
    Builder b;
    b.declare("a", 65535).addLiteral("a", "a", 10).subtractLiterals("b", 0, 5);
    Process p = userProcess(mem, 256, b);

    run(p, mem);
    CHECK(valueOf(p, mem, "a") == 65535);
    CHECK(valueOf(p, mem, "b") == 0);
}

TEST(write_into_symbol_table) {
    MemoryManager mem;
    mem.configure(1024, 256);
    Builder b;
    b.declare("a", 5).writeLiteral(0x0, 9);
    Process p = userProcess(mem, 256, b);

    run(p, mem);
    CHECK(valueOf(p, mem, "a") == 9);
}

TEST(undeclared_variable_starts_at_zero) {
    MemoryManager mem;
    mem.configure(1024, 256);
    Builder b;
    b.writeLiteral(0x2, 77).addLiteral("a", "a", 1);
    Process p = userProcess(mem, 256, b);

    run(p, mem);
    CHECK(valueOf(p, mem, "a") == 1);
}

TEST(generated_never_violates) {
    MemoryManager mem;
    mem.configure(1024, 64);
    Process p = makeProcess(1, "gen", 500, 500, false, 128);
    mem.addProcess(p.id, p.name, 128);

    run(p, mem, 5000);
    CHECK(p.finished());
    CHECK(!p.crashed);
}

TEST(x_counter_prints_value) {
    MemoryManager mem;
    mem.configure(1024, 256);
    Process p = makeProcess(1, "x", 4, 4, true, 256);
    mem.addProcess(p.id, p.name, 256);

    run(p, mem);
    CHECK(p.logs.size() == 2);
    CHECK(!p.logs.empty() && printMessage(p, p.logs[0]) == "Value from: 0");
}

TEST(roll_mem_size_in_range) {
    for (int i = 0; i < 200; ++i) {
        uint64_t size = rollMemSize(256, 4096);
        CHECK(size >= 256 && size <= 4096 && (size & (size - 1)) == 0);
    }
    CHECK(rollMemSize(64, 64) == 64);
}

TEST(two_processes_one_frame_make_progress) {
    MemoryManager mem;
    mem.configure(64, 64);
    Builder b;
    b.declare("x", 1).addLiteral("x", "x", 1).print("v", "x");
    Process a = makeUserProcess(1, "a", 256, b.program);
    Process c = makeUserProcess(2, "c", 256, b.program);
    mem.addProcess(1, "a", 256);
    mem.addProcess(2, "c", 256);

    // two cores taking turns, each evicting the page the other just loaded
    for (int round = 0; round < 50 && !(a.finished() && c.finished()); ++round) {
        if (!a.finished()) step(a, 0, mem);
        if (!c.finished()) step(c, 1, mem);
    }
    CHECK(a.finished());
    CHECK(c.finished());
    CHECK(!a.logs.empty() && printMessage(a, a.logs[0]) == "v2");
}
