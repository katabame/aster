// aster-cli: converts readings given on the command line or stdin with zenz.
#include "composer.h"
#include "utf8.h"
#include "zenz.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <algorithm>
#include <iostream>
#include <thread>

namespace {

std::string defaultModelPath() {
    if (const char *env = std::getenv("ASTER_MODEL")) {
        return env;
    }
    std::string home = std::getenv("HOME") ? std::getenv("HOME") : "";
    for (const std::string &p : {home + "/.local/share/aster/zenz-v3.1-small.gguf",
                                 std::string("/usr/share/aster/zenz-v3.1-small.gguf")}) {
        if (std::filesystem::exists(p)) {
            return p;
        }
    }
    return {};
}

void usage() {
    std::cerr << "usage: aster-cli [-m model.gguf] [-n N] [-c left-context] [-p profile] "
                 "[-r] [-P] [reading...]\n"
                 "  -r  treat input as romaji\n"
                 "  -P  predict the continuation of the reading first\n"
                 "  readings are read from stdin when none are given\n";
}

} // namespace

int main(int argc, char **argv) {
    aster::ZenzOptions options;
    options.threads = static_cast<int>(std::clamp(std::thread::hardware_concurrency() / 2, 1u, 16u));
    options.modelPath = defaultModelPath();
    aster::ZenzCondition cond;
    int n = 5;
    bool romaji = false;
    bool predict = false;
    std::vector<std::string> inputs;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) {
                usage();
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "-m") options.modelPath = next();
        else if (a == "-n") n = std::atoi(next().c_str());
        else if (a == "-c") cond.leftContext = next();
        else if (a == "-p") cond.profile = next();
        else if (a == "-b") options.beamWidth = std::atoi(next().c_str());
        else if (a == "-t") options.threads = std::atoi(next().c_str());
        else if (a == "-r") romaji = true;
        else if (a == "-P") predict = true;
        else if (a == "-h" || a == "--help") { usage(); return 0; }
        else inputs.push_back(a);
    }
    if (options.modelPath.empty()) {
        std::cerr << "model not found; pass -m or set ASTER_MODEL\n";
        return 1;
    }
    aster::Zenz zenz;
    std::string error;
    if (!zenz.load(options, &error)) {
        std::cerr << error << "\n";
        return 1;
    }
    auto run = [&](const std::string &input) {
        std::string reading = input;
        if (romaji) {
            aster::Composer c;
            for (char ch : input) c.insert(ch);
            reading = aster::toU8(c.kana());
        }
        auto t0 = std::chrono::steady_clock::now();
        if (predict) {
            const std::string extension = zenz.predictReading(reading, cond, 12);
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now() - t0).count();
            std::cout << reading << " → " << reading << "[" << extension << "]  (" << ms << " ms)\n";
            reading += extension;
            t0 = std::chrono::steady_clock::now();
        }
        auto cands = zenz.convert(reading, cond, n);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - t0).count();
        std::cout << reading << "  (" << ms << " ms)\n";
        for (size_t i = 0; i < cands.size(); ++i) {
            std::cout << "  " << i + 1 << ". " << cands[i].text << "  [" << cands[i].logProb << "]\n";
        }
    };
    if (inputs.empty()) {
        std::string line;
        while (std::getline(std::cin, line)) {
            if (!line.empty()) run(line);
        }
    } else {
        for (auto &in : inputs) run(in);
    }
    return 0;
}
