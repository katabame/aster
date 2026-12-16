// aster-cli: converts readings given on the command line or stdin with zenz.
#include "composer.h"
#include "dictionary.h"
#include "evaluation.h"
#include "worker.h"
#include "kanjireadings.h"
#include "keyshift.h"
#include "lattice.h"
#include "update.h"
#include "reading.h"
#include "typo.h"
#include "userdictionary.h"
#include "utf8.h"
#include "zenz.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <iostream>
#include <thread>

namespace {

std::string defaultModelPath() {
    if (const char *env = std::getenv("ASTER_MODEL")) {
        return env;
    }
    std::string home = std::getenv("HOME") ? std::getenv("HOME") : "";
    for (const std::string name : aster::kModelFileNames) {
        for (const std::string &p : {home + "/.local/share/aster/" + name,
                                     "/usr/share/aster/" + name}) {
            if (std::filesystem::exists(p)) {
                return p;
            }
        }
    }
    return {};
}

std::string defaultDictionaryPath() {
    if (const char *env = std::getenv("ASTER_DICTIONARY")) {
        return env;
    }
    std::string home = std::getenv("HOME") ? std::getenv("HOME") : "";
    for (const std::string &p : {home + "/.local/share/aster/dictionary.tsv",
                                 std::string("/usr/share/aster/dictionary.tsv")}) {
        if (std::filesystem::exists(p)) {
            return p;
        }
    }
    return {};
}

std::string defaultExtrasPath() {
    if (const char *env = std::getenv("ASTER_EXTRAS")) {
        return env;
    }
    std::string home = std::getenv("HOME") ? std::getenv("HOME") : "";
    for (const std::string &p : {home + "/.local/share/aster/mozc-extras.tsv",
                                 std::string("/usr/local/share/aster/mozc-extras.tsv"),
                                 std::string("/usr/share/aster/mozc-extras.tsv"),
                                 std::string(ASTER_SOURCE_DIR "/data/mozc-extras.tsv")}) {
        if (std::filesystem::exists(p)) {
            return p;
        }
    }
    return {};
}

std::string defaultUserDictionaryPath() {
    if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        return std::string(xdg) + "/aster/user-dictionary.tsv";
    }
    const char *home = std::getenv("HOME");
    return home ? std::string(home) + "/.local/share/aster/user-dictionary.tsv" : std::string();
}

int addWords(const std::string &path, const std::vector<aster::UserWord> &words) {
    const int added = aster::addUserWords(path, words);
    if (added < 0) {
        std::cerr << "cannot write " << path << "\n";
        return 1;
    }
    std::cout << added << " word(s) added to " << path << "\n";
    return 0;
}

void usage() {
    std::cerr << "usage: aster-cli [-m model.gguf] [-d dictionary.tsv|-D] [-n N] [-c left-context] [-p profile] "
                 "[-r] [-P] [-l N] [reading...]\n"
                 "       aster-cli --check-update\n"
                 "       aster-cli [-u user-dictionary.tsv] --add-word READING WORD\n"
                 "       aster-cli [-u user-dictionary.tsv] --import-dictionary FILE\n"
                 "  -d  word dictionary (default: ~/.local/share/aster/dictionary.tsv)\n"
                 "  -D  do not use a dictionary\n"
                 "  -x  kanji readings (default: mozc-extras.tsv of the data directories)\n"
                 "  -X  do not check results against kanji readings\n"
                 "  -u  user dictionary (default: ~/.local/share/aster/user-dictionary.tsv)\n"
                 "  -U  do not use the user dictionary\n"
                 "  -r  treat input as romaji\n"
                 "  -P  predict the continuation of the reading first\n"
                 "  -l  convert only the first N kana (a segment of the reading)\n"
                 "  -M  show only the Mozc-style lattice conversion (no model)\n"
                 "  -L  do not use the lattice\n"
                 "  -R  show how the given texts are read (as reconversion does)\n"
                 "  -T  show the correction of keys typed with a slip (arigatuo), with the costs\n"
                 "  --eval FILE  measure the accuracy on FILE (see scripts/build-eval.py); prints\n"
                 "               the misses as reading, first candidate and answer\n"
                 "  --rank NAME=VALUE  a weight of the ranking (the fields of Ranking, worker.h)\n"
                 "  --add-word           add a word to the user dictionary\n"
                 "  --import-dictionary  add the words exported from Mozc, Google Japanese Input\n"
                 "                       or MS-IME to the user dictionary\n"
                 "  --check-update  show the latest release on GitHub\n"
                 "  readings are read from stdin when none are given\n";
}

// name=value, to try other weights than the default.
bool setRanking(const std::string &setting, aster::Ranking &ranking) {
    const size_t equals = setting.find('=');
    if (equals == std::string::npos) {
        return false;
    }
    const std::string name = setting.substr(0, equals);
    const float value = std::strtof(setting.c_str() + equals + 1, nullptr);
    if (name == "latticeWeight") ranking.latticeWeight = value;
    else if (name == "latticeCap") ranking.latticeCap = value;
    else if (name == "latticePaths") ranking.latticePaths = static_cast<int>(value);
    else if (name == "misfitPenalty") ranking.misfitPenalty = value;
    else if (name == "scoredPaths") ranking.scoredPaths = static_cast<int>(value);
    else return false;
    return true;
}

int evaluateFile(const std::string &path, aster::Zenz &zenz, const aster::ConversionData &data,
                 aster::ZenzCondition condition, int numCandidates) {
    std::ifstream in(path, std::ios::binary);
    std::vector<aster::EvalItem> items;
    size_t badLine = 0;
    if (!in || !aster::readEvalItems(in, items, &badLine) || items.empty()) {
        std::cerr << "cannot read " << path;
        if (badLine > 0) {
            std::cerr << " (line " << badLine << ")";
        }
        std::cerr << "\n";
        return 1;
    }
    size_t correct = 0, folded = 0, expected = 0, found = 0, errors = 0, length = 0;
    std::vector<double> times;
    for (const auto &item : items) {
        aster::ConversionRequest request;
        request.kana = aster::toU32(item.reading);
        request.length = request.kana.size();
        request.condition = condition;
        request.condition.leftContext = item.leftContext;
        request.numCandidates = numCandidates;
        const auto t0 = std::chrono::steady_clock::now();
        const auto candidates = aster::ConversionWorker::convert(&zenz, data, request);
        times.push_back(std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - t0).count());
        const auto outcome = aster::evaluate(item, candidates);
        correct += outcome.correct;
        folded += outcome.correctFolded;
        if (item.kind == aster::EvalItem::Kind::Expect) {
            ++expected;
            found += outcome.found;
            errors += outcome.errors;
            length += outcome.length;
        }
        if (!outcome.correctFolded) {
            std::cout << (outcome.found ? "low" : "miss") << "\t" << item.reading << "\t"
                      << (candidates.empty() ? std::string() : candidates.front()) << "\t"
                      << item.answers.front() << "\n";
        }
    }
    std::sort(times.begin(), times.end());
    auto percent = [](size_t part, size_t whole) {
        return whole == 0 ? 0.0 : 100.0 * static_cast<double>(part) / static_cast<double>(whole);
    };
    std::cerr << items.size() << " items\ncorrect: " << correct << " (" << percent(correct, items.size())
              << "%), ignoring the width of digits and letters: " << folded << " ("
              << percent(folded, items.size()) << "%)\nanswer among the candidates: " << found
              << " of " << expected << " (" << percent(found, expected)
              << "%)\ncharacter error rate: " << percent(errors, length)
              << "%\ntime: median " << times[times.size() / 2] << " ms, 95th percentile "
              << times[times.size() * 95 / 100] << " ms\n";
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    aster::ZenzOptions options;
    options.threads = static_cast<int>(std::clamp(std::thread::hardware_concurrency() / 2, 1u, 16u));
    options.modelPath = defaultModelPath();
    aster::ZenzCondition cond;
    int n = 0;
    std::string evalPath;
    aster::Ranking ranking;
    std::string dictionaryPath = defaultDictionaryPath();
    std::string extrasPath = defaultExtrasPath();
    std::string userPath = defaultUserDictionaryPath();
    bool romaji = false;
    bool predict = false;
    size_t segment = 0;
    bool latticeOnly = false;
    bool noLattice = false;
    bool showReading = false, showTypos = false;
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
        else if (a == "-d") dictionaryPath = next();
        else if (a == "-D") dictionaryPath.clear();
        else if (a == "-x") extrasPath = next();
        else if (a == "-X") extrasPath.clear();
        else if (a == "-u") userPath = next();
        else if (a == "-U") userPath.clear();
        else if (a == "--add-word") {
            const std::string reading = next(), text = next();
            return addWords(userPath, {{reading, text, "名詞", ""}});
        }
        else if (a == "--import-dictionary") {
            const std::string file = next();
            aster::UserDictionary imported;
            if (!imported.load(file)) {
                std::cerr << "cannot read " << file << " (it must be UTF-8 or UTF-16)\n";
                return 1;
            }
            return addWords(userPath, imported.words());
        }
        else if (a == "--rank") {
            if (!setRanking(next(), ranking)) {
                usage();
                return 2;
            }
        }
        else if (a == "--eval") evalPath = next();
        else if (a == "-n") n = std::atoi(next().c_str());
        else if (a == "-c") cond.leftContext = next();
        else if (a == "-p") cond.profile = next();
        else if (a == "-b") options.beamWidth = std::atoi(next().c_str());
        else if (a == "-t") options.threads = std::atoi(next().c_str());
        else if (a == "-r") romaji = true;
        else if (a == "-P") predict = true;
        else if (a == "-l") segment = std::stoul(next());
        else if (a == "-M") latticeOnly = true;
        else if (a == "-L") noLattice = true;
        else if (a == "-R") showReading = true;
        else if (a == "-T") showTypos = true;
        else if (a == "-h" || a == "--help") { usage(); return 0; }
        else if (a == "--check-update") {
            aster::update::Fetcher fetcher;
            const auto latest = fetcher.fetchLatest();
            if (!latest) {
                std::cerr << "could not get the latest release\n";
                return 1;
            }
            const bool newer =
                aster::update::compareVersions(latest->version, aster::update::currentVersion()) > 0;
            std::cout << "this version: " << aster::update::currentVersion()
                      << "\nlatest release: " << latest->version << " " << latest->url << "\n"
                      << (newer ? "an update is available\n" : "up to date\n");
            return 0;
        }
        else inputs.push_back(a);
    }
    if (n <= 0) {
        n = evalPath.empty() ? 5 : aster::ConversionRequest().numCandidates; // as in the IME
    }
    aster::Dictionary dictionary;
    if (!dictionaryPath.empty() && !dictionary.load(dictionaryPath)) {
        std::cerr << "failed to open dictionary: " << dictionaryPath << "\n";
        return 1;
    }
    // Mozc's connection costs and parts of speech, next to the dictionary.
    aster::Connection connection;
    if (!dictionaryPath.empty()) {
        const auto dir = std::filesystem::path(dictionaryPath).parent_path();
        connection.load((dir / "mozc-connection.txt").string(), (dir / "mozc-pos.txt").string());
    }
    const aster::LatticeConverter lattice(dictionary, connection);
    aster::UserDictionary user;
    if (!userPath.empty() && std::filesystem::exists(userPath) && !user.load(userPath)) {
        std::cerr << "cannot read " << userPath << " (it must be UTF-8 or UTF-16)\n";
        return 1;
    }
    if (showReading) {
        aster::KanjiReadings kanji;
        if (!extrasPath.empty()) {
            kanji.load(extrasPath);
        }
        auto show = [&](const std::string &input) {
            const auto t0 = std::chrono::steady_clock::now();
            const auto reading = aster::findReading(
                aster::toU32(input), {&dictionary, &connection, &kanji, user.empty() ? nullptr : &user});
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - t0).count();
            std::cout << input << "\t" << (reading ? aster::toU8(*reading) : "?") << "\t" << ms
                      << " ms\n";
        };
        if (inputs.empty()) {
            for (std::string line; std::getline(std::cin, line);) show(line);
        }
        for (const auto &input : inputs) show(input);
        return 0;
    }
    if (showTypos) {
        if (!lattice.available()) {
            std::cerr << "no lattice: run aster-download-model\n";
            return 1;
        }
        const aster::UserDictionary *words = user.empty() ? nullptr : &user;
        auto show = [&](const std::string &typed) {
            const auto t0 = std::chrono::steady_clock::now();
            const auto best = aster::bestTypoFix(typed, lattice, words);
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - t0).count();
            const auto chosen = aster::correctTypo(typed, dictionary, lattice, words);
            std::cout << typed << "\t" << aster::toU8(aster::readingOf(typed)) << "\t"
                      << (chosen ? aster::toU8(*chosen) : "-");
            if (best) {
                std::cout << "\t" << aster::toU8(best->reading) << "\t" << best->typedCost << "\t"
                          << best->cost << "\t" << static_cast<int>(best->kind);
            }
            std::cout << "\t" << ms << " ms\n";
        };
        if (inputs.empty()) {
            for (std::string line; std::getline(std::cin, line);) show(line);
        }
        for (const auto &input : inputs) show(input);
        return 0;
    }
    if (latticeOnly) {
        if (!lattice.available()) {
            std::cerr << "no lattice: the dictionary needs parts of speech and "
                         "mozc-connection.txt, mozc-pos.txt (run aster-download-model)\n";
            return 1;
        }
        auto show = [&](const std::string &input) {
            std::string reading = input;
            if (romaji) {
                aster::Composer c;
                for (char ch : input) c.insert(ch);
                reading = aster::toU8(c.kana());
            }
            const auto t0 = std::chrono::steady_clock::now();
            const auto paths = lattice.convert(aster::toU32(reading), n, segment,
                                               user.empty() ? nullptr : &user);
            const auto us = std::chrono::duration_cast<std::chrono::microseconds>(
                                std::chrono::steady_clock::now() - t0).count();
            std::cout << reading << "  (" << us / 1000.0 << " ms)\n";
            for (size_t i = 0; i < paths.size(); ++i) {
                std::cout << "  " << i + 1 << ". ";
                for (size_t w = 0; w < paths[i].words.size(); ++w) {
                    std::cout << (w ? "|" : "") << paths[i].words[w].text;
                }
                std::cout << "  (" << paths[i].cost << ")\n";
            }
        };
        if (inputs.empty()) {
            for (std::string line; std::getline(std::cin, line);) show(line);
        }
        for (const auto &input : inputs) show(input);
        return 0;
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
    aster::KanjiReadings readings;
    if (!extrasPath.empty() && !readings.load(extrasPath)) {
        std::cerr << "failed to open " << extrasPath << "\n";
        return 1;
    }
    const aster::ConversionData data{dictionary.loaded() ? &dictionary : nullptr,
                                     readings.empty() ? nullptr : &readings,
                                     lattice.available() && !noLattice ? &lattice : nullptr,
                                     user.empty() ? nullptr : &user, &connection, ranking};
    if (!evalPath.empty()) {
        return evaluateFile(evalPath, zenz, data, cond, n);
    }
    // (Words of exactly the reading are put first by LocalBackend.)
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
        // As the IME converts (the whole reading, or its first `segment`).
        aster::ConversionRequest request;
        request.kana = aster::toU32(reading);
        request.length = segment > 0 ? static_cast<size_t>(segment) : request.kana.size();
        request.condition = cond;
        request.numCandidates = n;
        const std::vector<std::string> cands = aster::ConversionWorker::convert(&zenz, data, request);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - t0).count();
        std::cout << reading << "  (" << ms << " ms)\n";
        for (size_t i = 0; i < cands.size() && static_cast<int>(i) < n * 3; ++i) {
            std::cout << "  " << i + 1 << ". " << cands[i] << "\n";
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
