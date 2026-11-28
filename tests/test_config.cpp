#include <fstream>

#include "check.h"
#include "core/SystemConfig.h"

namespace {

const char* VALID = R"(num-cpu 4
scheduler "rr"
quantum-cycles 5
batch-process-freq 1
min-ins 1000
max-ins 2000
delays-per-exec 0
x-counter 0
max-overall-mem 16384
mem-per-frame 256
min-mem-per-proc 1024
max-mem-per-proc 4096
)";

std::string loadText(const std::string& text) {
    const std::string path = "build/test-config.txt";
    std::ofstream(path) << text;
    SystemConfig config;
    return loadConfig(path, config);
}

std::string replaced(const std::string& from, const std::string& to) {
    std::string text = VALID;
    text.replace(text.find(from), from.size(), to);
    return text;
}

}

TEST(config_accepts_valid) {
    CHECK(loadText(VALID) == "");
}

TEST(config_rejects_non_power_of_two) {
    CHECK(loadText(replaced("mem-per-frame 256", "mem-per-frame 300")) == "mem-per-frame must be a power of 2.");
}

TEST(config_rejects_bad_x_counter) {
    CHECK(loadText(replaced("x-counter 0", "x-counter 2")) == "x-counter must be 0 or 1.");
}
