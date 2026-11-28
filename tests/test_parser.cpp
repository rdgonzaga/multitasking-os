#include "check.h"
#include "core/Parser.h"

namespace {

std::string repeat(const std::string& piece, int times) {
    std::string out;
    for (int i = 0; i < times; ++i) out += piece;
    return out;
}

}

TEST(parses_spec_example) {
    auto program = parseProgram(
        "DECLARE varA 10; DECLARE varB 5; ADD varA varA varB; WRITE 0x500 varA; READ varC 0x500; "
        "PRINT(\"Result: \" + varC)");
    CHECK(program.has_value());
    if (!program) return;

    const auto& code = program->code;
    CHECK(code.size() == 6);
    if (code.size() != 6) return;
    CHECK(code[0].op == OpCode::Declare && code[0].lhs == 10);
    CHECK(code[1].op == OpCode::Declare);
    CHECK(code[2].op == OpCode::Add && code[2].target == 0 && code[2].lhsVar == 0 && code[2].rhsVar == 1);
    CHECK(code[3].op == OpCode::Write && code[3].addr == 0x500 && code[3].lhsVar == 0);
    CHECK(code[4].op == OpCode::Read && code[4].target == 2 && code[4].addr == 0x500);
    CHECK(code[5].op == OpCode::Print && code[5].lhsVar == 2 && code[5].text == 0);
    CHECK((program->names == std::vector<std::string>{"varA", "varB", "varC"}));
    CHECK(program->texts.size() == 1 && program->texts[0] == "Result: ");
}

TEST(rejects_zero_and_51) {
    CHECK(!parseProgram(""));
    CHECK(!parseProgram("  ;  "));
    CHECK(!parseProgram(repeat("SLEEP 1;", 51)));
    CHECK(parseProgram(repeat("SLEEP 1;", 50)).has_value());
}

TEST(rejects_garbage) {
    CHECK(!parseProgram("DECLARE 5 x"));
    CHECK(!parseProgram("WRITE 500 1"));
    CHECK(!parseProgram("JUMP 1"));
    CHECK(!parseProgram("DECLARE a 70000"));
    CHECK(!parseProgram("ADD a b"));
    CHECK(!parseProgram("PRINT(\"unclosed)"));
    CHECK(!parseProgram("PRINT(\"a\" + )"));
}

TEST(semicolon_and_escape_in_print) {
    auto program = parseProgram("PRINT(\"a;b \\\"c\\\"\")");
    CHECK(program.has_value());
    if (!program) return;
    CHECK(program->code.size() == 1);
    CHECK(program->code[0].lhsVar == LITERAL);
    CHECK(program->texts.size() == 1 && program->texts[0] == "a;b \"c\"");
}

TEST(print_forms) {
    auto program = parseProgram("print(\"hi\"); PRINT(x); declare x 3; Sleep 300; SUBTRACT y x 1; WRITE 0x10 4");
    CHECK(program.has_value());
    if (!program) return;
    const auto& code = program->code;
    CHECK(code.size() == 6);
    if (code.size() != 6) return;
    CHECK(code[0].lhsVar == LITERAL && code[0].text == 0);
    CHECK(code[1].lhsVar == 0 && code[1].text == NO_TEXT);
    CHECK(code[3].op == OpCode::Sleep && code[3].lhs == 255);
    CHECK(code[4].op == OpCode::Subtract && code[4].rhsVar == LITERAL && code[4].rhs == 1);
    CHECK(code[5].lhsVar == LITERAL && code[5].lhs == 4 && code[5].addr == 0x10);
}

TEST(mem_size_rules) {
    CHECK(parseMemSize("64") == 64u);
    CHECK(parseMemSize("256") == 256u);
    CHECK(parseMemSize("65536") == 65536u);
    CHECK(!parseMemSize("63"));
    CHECK(!parseMemSize("100"));
    CHECK(!parseMemSize("131072"));
    CHECK(!parseMemSize("abc"));
    CHECK(!parseMemSize(""));
    CHECK(!parseMemSize("-64"));
}

TEST(split_screen_c) {
    std::string name, mem, instrs;
    CHECK(splitScreenC("p2 256 \"DECLARE a 1; PRINT(\\\"x\\\")\"", name, mem, instrs));
    CHECK(name == "p2");
    CHECK(mem == "256");
    CHECK(instrs == "DECLARE a 1; PRINT(\"x\")");

    CHECK(!splitScreenC("p2 256 DECLARE a 1", name, mem, instrs));
    CHECK(!splitScreenC("p2 256", name, mem, instrs));
}

TEST(split_screen_c_without_mem) {
    std::string name, mem, instrs;
    CHECK(splitScreenC("process2 \"DECLARE a 1; PRINT(\\\"x\\\")\"", name, mem, instrs));
    CHECK(name == "process2");
    CHECK(mem.empty());
    CHECK(instrs == "DECLARE a 1; PRINT(\"x\")");
}
