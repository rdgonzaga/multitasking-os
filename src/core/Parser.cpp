#include "core/Parser.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <sstream>
#include <vector>

namespace {

constexpr size_t MAX_INSTRUCTIONS = 50;

std::string trim(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    return s.substr(start, s.find_last_not_of(" \t\r\n") - start + 1);
}

std::string toUpper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// splits on ';' that aren't inside a string
std::vector<std::string> splitStatements(const std::string& text) {
    std::vector<std::string> pieces;
    std::string current;
    bool quoted = false;
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (quoted && c == '\\' && i + 1 < text.size()) {
            current += c;
            current += text[++i];
            continue;
        }
        if (c == '"') quoted = !quoted;
        if (c == ';' && !quoted) {
            pieces.push_back(current);
            current.clear();
            continue;
        }
        current += c;
    }
    pieces.push_back(current);
    return pieces;
}

std::optional<uint64_t> parseNumber(const std::string& s, int base) {
    uint64_t value = 0;
    auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), value, base);
    if (s.empty() || ec != std::errc() || end != s.data() + s.size()) return std::nullopt;
    return value;
}

bool isName(const std::string& s) {
    if (s.empty() || !(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_')) return false;
    return std::all_of(s.begin(), s.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}

class Builder {
public:
    Program program;

    bool addLine(const std::string& line) {
        std::string op = toUpper(line.substr(0, line.find_first_of(" \t(")));
        if (op == "PRINT") return addPrint(trim(line.substr(5)));

        std::istringstream in(line);
        std::vector<std::string> args;
        std::string token;
        in >> token;
        while (in >> token) args.push_back(token);

        Instruction ins{OpCode::Declare, 0, LITERAL, LITERAL, 0, 0};
        if (op == "DECLARE" && args.size() == 2) {
            return var(args[0], ins.target) && literal(args[1], ins.lhs) && push(ins);
        }
        if ((op == "ADD" || op == "SUBTRACT") && args.size() == 3) {
            ins.op = op == "ADD" ? OpCode::Add : OpCode::Subtract;
            return var(args[0], ins.target) && operand(args[1], ins.lhsVar, ins.lhs) &&
                   operand(args[2], ins.rhsVar, ins.rhs) && push(ins);
        }
        if (op == "SLEEP" && args.size() == 1) {
            ins.op = OpCode::Sleep;
            if (!literal(args[0], ins.lhs)) return false;
            ins.lhs = std::min<uint16_t>(ins.lhs, 255);
            return push(ins);
        }
        if (op == "READ" && args.size() == 2) {
            ins.op = OpCode::Read;
            return var(args[0], ins.target) && address(args[1], ins.addr) && push(ins);
        }
        if (op == "WRITE" && args.size() == 2) {
            ins.op = OpCode::Write;
            return address(args[0], ins.addr) && operand(args[1], ins.lhsVar, ins.lhs) && push(ins);
        }
        return false;
    }

private:
    bool push(const Instruction& ins) {
        program.code.push_back(ins);
        return true;
    }

    bool var(const std::string& name, uint8_t& id) {
        if (!isName(name)) return false;
        auto it = std::find(program.names.begin(), program.names.end(), name);
        if (it == program.names.end()) {
            if (program.names.size() >= LITERAL) return false;
            program.names.push_back(name);
            it = program.names.end() - 1;
        }
        id = static_cast<uint8_t>(it - program.names.begin());
        return true;
    }

    static bool literal(const std::string& s, uint16_t& out) {
        auto value = parseNumber(s, 10);
        if (!value || *value > 65535) return false;
        out = static_cast<uint16_t>(*value);
        return true;
    }

    bool operand(const std::string& s, uint8_t& varId, uint16_t& value) {
        if (literal(s, value)) {
            varId = LITERAL;
            return true;
        }
        return var(s, varId);
    }

    static bool address(const std::string& s, uint32_t& out) {
        if (s.size() < 3 || s.size() > 10 || s[0] != '0' || (s[1] != 'x' && s[1] != 'X')) return false;
        auto value = parseNumber(s.substr(2), 16);
        if (!value) return false;
        out = static_cast<uint32_t>(*value);
        return true;
    }

    // PRINT("text"), PRINT("text" + var) or PRINT(var)
    bool addPrint(const std::string& rest) {
        if (rest.size() < 2 || rest.front() != '(' || rest.back() != ')') return false;
        std::string inside = trim(rest.substr(1, rest.size() - 2));
        Instruction ins{OpCode::Print, 0, LITERAL, LITERAL, 0, 0};

        if (inside.empty() || inside[0] != '"') return var(inside, ins.lhsVar) && push(ins);

        std::string text;
        size_t i = 1;
        for (; i < inside.size() && inside[i] != '"'; ++i) {
            if (inside[i] == '\\' && i + 1 < inside.size()) ++i;
            text += inside[i];
        }
        if (i >= inside.size()) return false;

        std::string after = trim(inside.substr(i + 1));
        if (!after.empty()) {
            if (after[0] != '+' || !var(trim(after.substr(1)), ins.lhsVar)) return false;
        }
        ins.text = static_cast<uint16_t>(program.texts.size());
        program.texts.push_back(text);
        return push(ins);
    }
};

}

std::optional<Program> parseProgram(const std::string& text) {
    Builder builder;
    for (const std::string& piece : splitStatements(text)) {
        std::string line = trim(piece);
        if (line.empty()) continue;
        if (builder.program.code.size() >= MAX_INSTRUCTIONS || !builder.addLine(line)) return std::nullopt;
    }
    if (builder.program.code.empty()) return std::nullopt;
    return builder.program;
}

std::optional<uint64_t> parseMemSize(const std::string& text) {
    auto value = parseNumber(text, 10);
    if (!value || *value < 64 || *value > 65536 || (*value & (*value - 1)) != 0) return std::nullopt;
    return value;
}

bool splitScreenC(const std::string& args, std::string& name, std::string& mem, std::string& instrs) {
    std::istringstream in(args);
    if (!(in >> name)) return false;

    // the spec's own sample leaves the size out, so it's optional
    std::string rest;
    std::getline(in, rest);
    rest = trim(rest);
    mem.clear();
    if (!rest.empty() && rest.front() != '"') {
        size_t space = rest.find_first_of(" \t");
        if (space == std::string::npos) return false;
        mem = rest.substr(0, space);
        rest = trim(rest.substr(space));
    }
    if (rest.size() < 2 || rest.front() != '"' || rest.back() != '"') return false;

    instrs.clear();
    for (size_t i = 1; i + 1 < rest.size(); ++i) {
        if (rest[i] == '\\' && rest[i + 1] == '"' && i + 2 < rest.size()) ++i;
        instrs += rest[i];
    }
    return true;
}
