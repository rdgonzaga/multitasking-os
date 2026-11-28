#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "core/Process.h"

// nullopt if any instruction is malformed, or there are fewer than 1 or more than 50
std::optional<Program> parseProgram(const std::string& text);

// nullopt unless it's a power of 2 in [64, 65536]
std::optional<uint64_t> parseMemSize(const std::string& text);

// Splits the arguments of `screen -c` into name, memory size and the quoted
// instructions (outer quotes dropped, \" turned into "). The size may be left
// out, then mem comes back empty. False if malformed.
bool splitScreenC(const std::string& args, std::string& name, std::string& mem, std::string& instrs);
