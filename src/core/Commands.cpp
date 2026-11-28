#include "core/Commands.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>

#include "art/AsciiArt.h"
#include "core/Parser.h"
#include "ui/Console.h"

namespace commands {

namespace {

const char* SCREEN_USAGE =
    "Usage: screen -s <name> <mem> | screen -c <name> <mem> \"<instructions>\" | screen -r <name> | screen -ls";

std::string trim(const std::string& s) {
    size_t start = s.find_first_not_of(" \t");
    if (start == std::string::npos) return "";
    return s.substr(start, s.find_last_not_of(" \t") - start + 1);
}

std::string toLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// HH:MM:SS, local time
std::string clockTime(std::time_t time) {
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    char buffer[16];
    std::strftime(buffer, sizeof(buffer), "%H:%M:%S", &local);
    return buffer;
}

// call with the scheduler's mtx held
std::string crashMessage(const Process& p) {
    char hex[16];
    std::snprintf(hex, sizeof(hex), "0x%X", p.badAddr);
    return "Process " + p.name + " shut down due to memory access violation error that occurred at " +
           clockTime(p.crashedAt) + ". " + hex + " invalid.";
}

void cmdInitialize(Shell& shell, const std::string&) {
    if (shell.initialized) {
        console::error("The system is already initialized.");
        return;
    }
    std::string problem = loadConfig("config.txt", shell.config);
    if (!problem.empty()) {
        console::error("Error: " + problem);
        return;
    }
    shell.initialized = true;
    shell.scheduler.start(shell.config);
    std::cout << "Initialized with " << shell.config.numCpu << " CPU(s) using " << shell.config.scheduler << ".\n";
}

void splitCommand(const std::string& line, std::string& name, std::string& args) {
    std::string trimmed = trim(line);
    size_t space = trimmed.find_first_of(" \t");
    name = toLower(trimmed.substr(0, space));
    args = space == std::string::npos ? "" : trim(trimmed.substr(space + 1));
}

struct Screen {
    Shell& shell;
    ProcessPtr process;
    bool detached = false;
};

struct ScreenCommand {
    const char* name;
    void (*run)(Screen& screen);
};

void cmdProcessSmi(Screen& screen) {
    std::string out;
    {
        std::lock_guard<std::mutex> lock(screen.shell.scheduler.mtx);
        const Process& p = *screen.process;

        out += "Process name: " + p.name + "\n";
        out += "ID: " + std::to_string(p.id) + "\n";
        out += "Logs:\n";
        for (const LogEntry& log : p.logs) {
            out += "(" + timestamp(log.time) + ") Core:" + std::to_string(log.core) + " \"" + printMessage(p, log) + "\"\n";
        }
        out += "\n";
        if (p.crashed) {
            out += crashMessage(p) + "\n";
        } else if (p.finished()) {
            out += "Finished!\n";
        } else {
            out += "Current instruction line: " + std::to_string(p.pc) + "\n";
            out += "Lines of code: " + std::to_string(p.totalLines) + "\n";
        }
    }
    console::write(out + "\n");
}

void cmdScreenExit(Screen& screen) {
    screen.detached = true;
}

const std::vector<ScreenCommand>& screenMenu() {
    static const std::vector<ScreenCommand> table = {
        {"process-smi", cmdProcessSmi},
        {"exit",        cmdScreenExit},
    };
    return table;
}

void attach(Shell& shell, ProcessPtr process) {
    console::clear();
    Screen screen{shell, std::move(process)};
    std::string line, name, args;

    while (!screen.detached) {
        std::cout << "root:\\> " << std::flush;
        if (!std::getline(std::cin, line)) {
            shell.quit = true;
            return;
        }
        splitCommand(line, name, args);
        if (name.empty()) continue;

        auto it = std::find_if(screenMenu().begin(), screenMenu().end(),
                               [&](const ScreenCommand& c) { return name == c.name; });
        if (it == screenMenu().end()) {
            console::error("Error: '" + name + "' is not a recognized command.");
            continue;
        }
        it->run(screen);
    }

    console::clear();
    console::write(ascii::header());
}

void spawnAndAttach(Shell& shell, const std::string& name, uint64_t memSize, std::optional<Program> program = {}) {
    ProcessPtr process = shell.scheduler.spawn(name, memSize, std::move(program));
    if (!process) {
        console::error("Process " + name + " already exists.");
        return;
    }
    attach(shell, process);
}

// screen -s <name> <mem>
void screenStart(Shell& shell, const std::string& args) {
    std::istringstream in(args);
    std::string name, mem, extra;
    in >> name >> mem >> extra;
    if (name.empty() || !extra.empty()) {
        console::error(SCREEN_USAGE);
        return;
    }
    auto memSize = parseMemSize(mem);
    if (!memSize) {
        console::error("invalid memory allocation");
        return;
    }
    spawnAndAttach(shell, name, *memSize);
}

// screen -c <name> <mem> "<instructions>"
void screenCustom(Shell& shell, const std::string& args) {
    std::string name, mem, instrs;
    if (!splitScreenC(args, name, mem, instrs)) {
        console::error("invalid command");
        return;
    }
    // no size given (as in the spec's sample): take the biggest a generated process can get
    auto memSize = mem.empty() ? std::optional<uint64_t>(shell.config.maxMemPerProc) : parseMemSize(mem);
    if (!memSize) {
        console::error("invalid memory allocation");
        return;
    }
    auto program = parseProgram(instrs);
    if (!program) {
        console::error("invalid command");
        return;
    }
    spawnAndAttach(shell, name, *memSize, std::move(program));
}

void screenResume(Shell& shell, const std::string& name) {
    if (ProcessPtr dead = shell.scheduler.crashed(name)) {
        std::string message;
        {
            std::lock_guard<std::mutex> lock(shell.scheduler.mtx);
            message = crashMessage(*dead);
        }
        console::error(message);
        return;
    }

    ProcessPtr process = shell.scheduler.find(name);
    if (!process) {
        console::error("Process " + name + " not found.");
        return;
    }
    attach(shell, process);
}

void cmdScreen(Shell& shell, const std::string& args) {
    std::string flag, rest;
    splitCommand(args, flag, rest);

    if (flag == "-ls" && rest.empty()) {
        console::write(shell.scheduler.report() + "\n");
    } else if (flag == "-s") {
        screenStart(shell, rest);
    } else if (flag == "-c") {
        screenCustom(shell, rest);
    } else if (flag == "-r" && !rest.empty()) {
        screenResume(shell, rest);
    } else {
        console::error(SCREEN_USAGE);
    }
}

void cmdScreenLs(Shell& shell, const std::string& args) {
    if (!args.empty()) {
        console::error("Usage: screen-ls");
        return;
    }
    cmdScreen(shell, "-ls");
}

void cmdSchedulerStart(Shell& shell, const std::string&) {
    if (!shell.scheduler.startBatches()) {
        console::error("The scheduler is already generating processes.");
        return;
    }
    std::cout << "Scheduler started. Generating processes every " << shell.config.batchProcessFreq << " tick(s).\n";
}

void cmdSchedulerStop(Shell& shell, const std::string&) {
    if (!shell.scheduler.stopBatches()) {
        console::error("The scheduler isn't generating processes.");
        return;
    }
    std::cout << "Scheduler stopped generating processes.\n";
}

void cmdReportUtil(Shell& shell, const std::string&) {
    std::error_code ec;
    std::filesystem::path path = std::filesystem::absolute("csopesy-log.txt", ec);
    if (ec) path = "csopesy-log.txt";

    std::ofstream file(path);
    file << shell.scheduler.report();
    file.close();
    if (!file) {
        console::error("Error: couldn't write " + path.generic_string());
        return;
    }
    std::cout << "Report generated at " << path.generic_string() << "!\n";
}

void cmdMainProcessSmi(Shell& shell, const std::string&) {
    console::write(shell.scheduler.processSmi() + "\n");
}

void cmdVmstat(Shell& shell, const std::string&) {
    console::write(shell.scheduler.vmstat() + "\n");
}

void cmdExit(Shell& shell, const std::string&) {
    shell.quit = true;
}

const std::vector<Command>& mainMenu() {
    static const std::vector<Command> table = {
        {"initialize",      false, cmdInitialize},
        {"screen",          true,  cmdScreen},
        {"screen-ls",       true,  cmdScreenLs},
        {"scheduler-start", true,  cmdSchedulerStart},
        {"scheduler-test",  true,  cmdSchedulerStart},
        {"scheduler-stop",  true,  cmdSchedulerStop},
        {"report-util",     true,  cmdReportUtil},
        {"process-smi",     true,  cmdMainProcessSmi},
        {"vmstat",          true,  cmdVmstat},
        {"exit",            false, cmdExit},
    };
    return table;
}

}

void execute(Shell& shell, const std::string& line) {
    std::string name, args;
    splitCommand(line, name, args);
    if (name.empty()) return;

    for (const Command& command : mainMenu()) {
        if (name == command.name) {
            if (command.needsInit && !shell.initialized) {
                console::error("Error: run 'initialize' first.");
                return;
            }
            command.run(shell, args);
            return;
        }
    }

    console::error("Error: '" + name + "' is not a recognized command.");
}

}
