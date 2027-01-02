// aster-cli: converts readings given on the command line or stdin with zenz.
#include "assistant.h"
#include "assistanttext.h"
#include "backup.h"
#include "blocklist.h"
#include "chord.h"
#include "composer.h"
#include "cpushare.h"
#include "history.h"
#include "dictionary.h"
#include "documents.h"
#include "evaluation.h"
#include "http.h"
#include "importwords.h"
#include "languagemodel.h"
#include "learntext.h"
#include "lsp.h"
#include "worker.h"
#include "kanjireadings.h"
#include "numberstyle.h"
#include "protocol.h"
#include "localbackend.h"
#include "keyshift.h"
#include "lattice.h"
#include "update.h"
#include "reading.h"
#include "respell.h"
#include "restyle.h"
#include "secret.h"
#include "textlooker.h"
#include "segments.h"
#include "translation.h"
#include "translator.h"
#include "typedkeys.h"
#include "typo.h"
#include "userdictionary.h"
#include "utf8.h"
#include "zenz.h"

#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <iostream>
#include <iterator>
#include <cstdio>
#include <mutex>
#include <set>
#include <sstream>

#ifndef _WIN32
#include <termios.h>
#include <unistd.h>
#endif

namespace {

// $XDG_DATA_HOME/aster, where aster-download-model puts the data ("": unknown).
std::string userDataDirectory() {
    if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        return std::string(xdg) + "/aster/";
    }
    const char *home = std::getenv("HOME");
    return home ? std::string(home) + "/.local/share/aster/" : std::string();
}

// A data file where the input method looks for it (empty: there is none).
std::string findDataFile(const char *variable, const std::string &name) {
    if (const char *value = std::getenv(variable); value && *value) {
        return value;
    }
    for (const std::string &dir : {userDataDirectory(), std::string("/usr/local/share/aster/"),
                                   std::string("/usr/share/aster/")}) {
        std::error_code ec;
        if (!dir.empty() && std::filesystem::exists(dir + name, ec)) {
            return dir + name;
        }
    }
    return {};
}

std::string defaultModelPath() {
    for (const std::string name : aster::kModelFileNames) {
        if (std::string path = findDataFile("ASTER_MODEL", name); !path.empty()) {
            return path;
        }
    }
    return {};
}

std::string defaultDictionaryPath() { return findDataFile("ASTER_DICTIONARY", "dictionary.tsv"); }

// One of those in the repository, when it is not installed.
std::string findSourceData(const char *variable, const std::string &name) {
    if (std::string path = findDataFile(variable, name); !path.empty()) {
        return path;
    }
    const std::string source = ASTER_SOURCE_DIR "/data/" + name;
    return std::filesystem::exists(source) ? source : std::string();
}

std::string defaultExtrasPath() { return findSourceData("ASTER_EXTRAS", "mozc-extras.tsv"); }

std::string defaultUserDictionaryPath() {
    const std::string dir = userDataDirectory();
    return dir.empty() ? dir : dir + "user-dictionary.tsv";
}

// What was learned, in figures (the files of the input method).
int printStats(const std::string &userPath) {
    const std::string dir = userDataDirectory();
    if (dir.empty()) {
        std::cerr << "no data directory (HOME is not set)\n";
        return 1;
    }
    aster::UserHistory history;
    history.load(dir + "history.tsv"); // (none: nothing learned)
    aster::HistoryChanges::find(dir + "history.tsv").apply(history);
    aster::UserDictionary words;
    const size_t wordCount = !userPath.empty() && words.load(userPath) ? words.words().size() : 0;
    aster::BlockList blocked;
    blocked.setPath(dir + "blocked.tsv");
    blocked.refresh();
    const int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
                            std::chrono::system_clock::now().time_since_epoch()).count();
    const auto stats = history.stats(20, now);
    std::cout << "learned: " << stats.entries << " (chosen " << stats.choices << " times; "
              << stats.lastWeek << " in the last 7 days)\n"
              << "user dictionary: " << wordCount << " words\n"
              << "blocked: " << blocked.entries().size() << "\n";
    if (!stats.top.empty()) {
        std::cout << "chosen most often:\n";
        for (const auto &entry : stats.top) {
            std::cout << "  " << entry.count << "\t" << entry.text << "\t" << entry.reading << "\n";
        }
    }
    return 0;
}

int64_t nowSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch()).count();
}

// What was learned, with the changes the input method has yet to take.
aster::UserHistory learnedHistory(const std::string &path) {
    aster::UserHistory history;
    history.load(path);
    aster::HistoryChanges::find(path).apply(history);
    return history;
}

// The learned texts, chosen most often first; those with `search` in them or
// in their reading.
int printHistory(const std::string &search) {
    const std::string dir = userDataDirectory();
    if (dir.empty()) {
        std::cerr << "no data directory (HOME is not set)\n";
        return 1;
    }
    const auto history = learnedHistory(dir + "history.tsv");
    for (const auto &entry : history.stats(history.size(), nowSeconds()).top) {
        if (entry.text.find(search) != std::string::npos ||
            entry.reading.find(search) != std::string::npos) {
            std::cout << entry.count << "\t" << entry.reading << "\t" << entry.text << "\n";
        }
    }
    return 0;
}

// Forgets one text. The input method takes the change when it is used next.
int forgetText(const std::string &reading, const std::string &text) {
    const std::string dir = userDataDirectory();
    if (dir.empty()) {
        std::cerr << "no data directory (HOME is not set)\n";
        return 1;
    }
    const std::string path = dir + "history.tsv";
    if (!learnedHistory(path).erase(reading, text)) {
        std::cerr << "not learned: " << reading << " " << text << "\n";
        return 1;
    }
    aster::HistoryChanges changes;
    changes.forgotten.push_back({reading, text, nowSeconds()});
    if (!changes.leave(path)) {
        std::cerr << "cannot write to " << dir << "\n";
        return 1;
    }
    std::cout << "forgotten: " << reading << " " << text << "\n";
    return 0;
}

// The numbers in "1 3-5", of `count` ("": all). nullopt: something else.
std::optional<std::set<size_t>> chosenNumbers(std::string text, size_t count) {
    std::replace(text.begin(), text.end(), ',', ' ');
    std::set<size_t> chosen;
    std::istringstream parts(text);
    for (std::string part; parts >> part;) {
        size_t first = 0, last = 0;
        const char *end = part.data() + part.size();
        auto read = std::from_chars(part.data(), end, first);
        last = first;
        if (read.ec == std::errc() && read.ptr != end && *read.ptr == '-') {
            read = std::from_chars(read.ptr + 1, end, last);
        }
        if (read.ec != std::errc() || read.ptr != end || first == 0 || last < first || last > count) {
            return std::nullopt;
        }
        for (size_t i = first; i <= last; ++i) {
            chosen.insert(i - 1);
        }
    }
    for (size_t i = 0; chosen.empty() && i < count; ++i) {
        chosen.insert(chosen.end(), i);
    }
    return chosen;
}

// Looks for words to learn in the user's texts. `ask`: shows them and asks which
// to learn; otherwise they are written for a program (TextWordsReport).
int learnFromTexts(const std::vector<std::string> &files, aster::Zenz *zenz,
                   const aster::ConversionData &data, bool ask) {
    const std::string dir = userDataDirectory();
    if (dir.empty()) {
        std::cerr << "no data directory (HOME is not set)\n";
        return 1;
    }
    const std::string path = dir + "history.tsv";
    const auto learned = learnedHistory(path);
    aster::LearnedWords::Choices chosen;
    for (const auto &entry : learned.entries()) { // (the latest first)
        chosen.push_back({entry.reading, entry.text});
    }
    aster::TextWordsReport report;
    aster::SeenDocuments seen;
    const std::string seenPath = aster::seenDocumentsPath(path);
    seen.load(seenPath);
    const bool finished =
        aster::reportTextWords(files, seen, zenz, data, chosen, [&](const std::string &line) {
            if (!ask) {
                std::cout << line << std::flush;
                return std::cout.good();
            }
            const int before = report.progress;
            report.read(line);
            if (report.progress / 10 != before / 10) {
                std::cerr << "\r" << report.progress / 10 << "%" << std::flush;
            }
            return true;
        });
    if (!ask) {
        return finished ? 0 : 1;
    }
    std::cerr << "\r    \r";
    for (const auto &file : report.unreadable) {
        std::cerr << "cannot read " << file << " (text in UTF-8 or UTF-16, .docx, .odt, .epub, .html, or .pdf "
                                               "with pdftotext)\n";
    }
    if (report.left > 0) {
        std::cout << report.left << " more files are left for another time\n";
    }
    if (report.words.empty()) {
        report.remember(seenPath, {});
        std::cout << "no words to learn\n";
        return report.unreadable.empty() ? 0 : 1;
    }
    for (size_t i = 0; i < report.words.size(); ++i) {
        const auto &word = report.words[i];
        std::cout << i + 1 << ".\t" << word.text << "\t" << word.reading << "\t(now "
                  << word.instead << ")\t" << word.count << "x\t" << word.example << "\n";
    }
    std::optional<std::set<size_t>> numbers;
    do {
        std::cout << "Learn which? (Enter: all; 1 3-5: these; n: none) " << std::flush;
        std::string answer;
        if (!std::getline(std::cin, answer) || answer == "n") {
            std::cout << "nothing learned\n";
            return 0;
        }
        numbers = chosenNumbers(answer, report.words.size());
    } while (!numbers);
    aster::HistoryChanges changes;
    for (const size_t i : *numbers) {
        changes.learned.push_back(
            {report.words[i].reading, report.words[i].text, nowSeconds(), 1, {}});
    }
    if (!changes.leave(path)) {
        std::cerr << "cannot write to " << dir << "\n";
        return 1;
    }
    report.remember(seenPath, {});
    std::cout << "learned: " << changes.learned.size() << "\n";
    return 0;
}

// Asks for a line on the terminal without showing it; from elsewhere it is read as it is.
std::string askSecretly(const std::string &question) {
    std::string line;
#ifndef _WIN32
    termios before{};
    const bool terminal = isatty(STDIN_FILENO) != 0 && tcgetattr(STDIN_FILENO, &before) == 0;
    if (terminal) {
        termios hidden = before;
        hidden.c_lflag &= ~static_cast<tcflag_t>(ECHO);
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &hidden);
        std::cerr << question;
    }
    std::getline(std::cin, line);
    if (terminal) {
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &before);
        std::cerr << "\n";
    }
#else
    std::cerr << question;
    std::getline(std::cin, line);
#endif
    return aster::secret::passphraseOf(line);
}

// The passphrase for a new file ("": none that would do).
std::string newPassphrase() {
    std::string passphrase = askSecretly("passphrase (empty: make one up): ");
    if (passphrase.empty()) {
        passphrase = aster::secret::newPassphrase();
        std::cerr << "the passphrase is: " << passphrase << "\n";
        return passphrase;
    }
    if (aster::toU32(passphrase).size() < aster::secret::kShortestPassphrase) {
        std::cerr << "too short: it needs " << aster::secret::kShortestPassphrase
                  << " characters or more\n";
        return {};
    }
#ifndef _WIN32
    if (isatty(STDIN_FILENO) && askSecretly("again: ") != passphrase) {
        std::cerr << "that was another one\n";
        return {};
    }
#endif
    return passphrase;
}

// Saves the user's settings and data to a file, or puts them back.
int backUp(const std::string &file, bool restore, bool encrypt = false) {
#ifdef _WIN32
    const aster::backup::Paths paths; // (the settings window does it there)
#else
    const auto paths = aster::backup::pathsHere();
#endif
    if (paths.settings.empty()) {
        std::cerr << "no data directory (HOME is not set)\n";
        return 1;
    }
    std::string passphrase;
    if (restore ? aster::backup::isEncrypted(file) : encrypt) {
        passphrase = restore ? askSecretly("passphrase: ") : newPassphrase();
        if (passphrase.empty()) {
            return 1;
        }
    }
    aster::backup::Restored done;
    switch (restore ? aster::backup::restore(paths, file, &done, passphrase)
                    : aster::backup::save(paths, file, passphrase)) {
    case aster::backup::Error::None: break;
    case aster::backup::Error::CannotRead:
        std::cerr << (restore ? "cannot read " + file + ", or a file of Aster\n"
                              : "cannot read the files of Aster\n");
        return 1;
    case aster::backup::Error::Damaged:
        std::cerr << file << " is damaged, or not a backup of Aster; nothing was changed\n";
        return 1;
    case aster::backup::Error::Newer:
        std::cerr << file << " is of a newer version of Aster; nothing was changed\n";
        return 1;
    case aster::backup::Error::CannotWrite:
        std::cerr << (restore ? "not everything could be written\n" : "cannot write " + file + "\n");
        return 1;
    case aster::backup::Error::Encrypted:
    case aster::backup::Error::WrongPassphrase:
        std::cerr << "that is not the passphrase of " << file
                  << ", or the file is damaged; nothing was changed\n";
        return 1;
    }
    if (!restore) {
        std::cout << "saved to " << file
                  << (encrypt ? "\nIt is encrypted: keep the passphrase, without which nobody can read it.\n"
                              : "\nIt is not encrypted (see --encrypt), and has what you typed (the "
                                "learned texts).\n");
        return 0;
    }
    std::cout << "added: " << done.words << " words, " << done.dictionaries << " dictionaries, "
              << done.learned << " learned texts, " << done.blocked << " blocked texts\n"
              << (done.settings ? "settings: replaced (restart Fcitx5 to use them: fcitx5 -rd)\n"
                  : done.otherSettings ? "settings: not used (they are those of another system)\n"
                                       : "")
              << (done.romaji ? "romaji table: put in place\n" : "")
              << (done.chords ? "table of chords: put in place\n" : "");
    return 0;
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

int rewriteTexts(const aster::AssistantOptions &options, std::string instruction,
                 const std::vector<std::string> &texts) {
    for (const auto &command : aster::assistantCommands("")) { // (by its name, too)
        if (command.name == instruction) {
            instruction = command.instruction;
        }
    }
    // (The points of an answer come after U+EE01.)
    instruction = instruction == "続き" ? aster::kGoOn : instruction == "返信" ? aster::kReply : instruction;
    aster::Http http;
    bool ok = true;
    for (const auto &text : texts) {
        const auto began = std::chrono::steady_clock::now();
        const auto answer = aster::Assistant::rewrite(options, instruction, text, http);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - began).count();
        if (!answer.error.empty()) {
            std::cerr << answer.error << "\n";
            ok = false;
            continue;
        }
        std::cout << answer.text << "\t"
                  << aster::changesBetween(aster::toU32(text), aster::toU32(answer.text)) << "\t" << ms
                  << " ms\n";
    }
    return ok ? 0 : 1;
}

// In English, with the model that does nothing else.
// Looks over files, and tells what may be wrong as `file:line:column: what: now → then`.
// 1: there is something, 2: a file cannot be read.
int proofreadFiles(const std::vector<std::string> &files, const aster::TextLooker &looker,
                   const std::string &ignoredPath, const std::vector<std::string> &ignore) {
    aster::IgnoredFindings ignored;
    ignored.setPath(ignoredPath);
    ignored.refresh();
    for (const auto &word : ignore) {
        if (!ignored.add(aster::toU32(word))) {
            std::cerr << "cannot write " << ignoredPath << "\n";
            return 2;
        }
    }
    if (files.empty()) {
        if (ignore.empty()) {
            std::cerr << "no files given\n";
        }
        return ignore.empty() ? 2 : 0;
    }
    if (!looker.look) {
        std::cerr << looker.error << "\n";
        return 2;
    }
#ifdef _WIN32
    const bool shown = false;
#else
    const bool shown = isatty(STDERR_FILENO) != 0;
#endif
    aster::FileCheck check;
    bool found = false, unreadable = false;
    for (const auto &file : files) {
        std::optional<std::string> bytes;
        if (file == "-") {
            bytes = std::string(std::istreambuf_iterator<char>(std::cin), {});
        } else {
            bytes = aster::fileContents(aster::pathFromUtf8(file));
        }
        // (Of a Word file and the like, the lines are its paragraphs.)
        const auto decoded = file != "-" && aster::isPackedDocument(file) ? aster::documentText(aster::pathFromUtf8(file))
                             : bytes ? aster::decodeText(*bytes)
                                     : std::nullopt;
        if (!decoded) {
            std::cerr << file << ": cannot be read (it must be UTF-8 or UTF-16, or .docx, .odt, .epub or .pdf)\n";
            unreadable = true;
            continue;
        }
        const std::u32string text = aster::toU32(*decoded);
        const auto passages = aster::passagesOf(text, aster::fileKindOf(file));
        const auto sentences = check.unknown(passages);
        for (size_t i = 0; i < sentences.size(); ++i) {
            if (shown) {
                std::cerr << "\r" << file << ": " << i + 1 << "/" << sentences.size() << std::flush;
            }
            check.remember(sentences[i].text, looker.look(sentences[i].text, sentences[i].left));
        }
        if (shown) {
            std::cerr << "\r\033[K" << std::flush;
        }
        size_t line = 1, begin = 0;
        for (const auto &word : aster::FileCheck::together(
                 check.findings(passages, ignored),
                 aster::FileCheck::mixedIn(passages, looker.mixed, ignored))) {
            for (size_t end = text.find(U'\n', begin); end < word.begin; end = text.find(U'\n', begin)) {
                begin = end + 1;
                ++line;
            }
            std::cout << file << ":" << line << ":" << word.begin - begin + 1 << ": "
                      << aster::lineOf(word) << std::endl;
            found = true;
        }
    }
    return unreadable ? 2 : found ? 1 : 0;
}

int translateTexts(int threads, const std::string &language, const std::vector<std::string> &texts) {
    aster::Translator translator;
    std::string error, model;
    for (const auto &one : aster::kTranslatorModels) {
        model = model.empty() ? findDataFile("ASTER_TRANSLATOR", one.file) : model;
    }
    if (model.empty()) {
        std::cerr << "no model that translates: run aster-download-model --only translate\n";
        return 1;
    }
    if (!translator.load(model, threads, &error)) {
        std::cerr << error << "\n";
        return 1;
    }
    bool ok = true;
    for (const auto &text : texts) {
        const auto began = std::chrono::steady_clock::now();
        const auto english = translator.translate(text, {}, language);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - began).count();
        ok = ok && english;
        std::cout << text << "\t" << english.value_or("(no translation)") << "\t" << ms << " ms\n";
    }
    return ok ? 0 : 1;
}

#ifndef _WIN32
// Converts for the settings window, which tries settings out with it: messages as those of
// aster-server on Windows (protocol.h), through standard input and output, until there are no more.
int runBackend(const aster::ZenzOptions &options, const std::string &preferred,
               const std::string &numbers, const std::string &latin,
               std::shared_ptr<const aster::RomajiTable> table) {
    std::mutex mutex;
    aster::LocalBackend backend(
        [&mutex](aster::ConversionResult result) {
            aster::protocol::Message message;
            message.type = aster::protocol::Type::Result;
            message.result = std::move(result);
            const std::string frame = aster::protocol::encode(message);
            std::lock_guard lock(mutex);
            std::fwrite(frame.data(), 1, frame.size(), stdout);
            std::fflush(stdout);
        },
        [](const std::string &) {});
    backend.setOptions(options);
    backend.setUserDictionaryPath(defaultUserDictionaryPath());
    backend.setNotation(findSourceData("ASTER_NOTATION", "notation.tsv"), preferred,
                        userDataDirectory().empty() ? "" : userDataDirectory() + aster::kOwnNotation,
                        aster::parseNumberStyle(numbers),
                        findSourceData("ASTER_LATIN_NAMES", "latin-names.tsv"),
                        aster::parseLatinStyle(latin));
    backend.setRomajiTable(std::move(table));
    aster::protocol::FrameReader reader;
    char bytes[4096];
    for (ssize_t got = 0; (got = ::read(STDIN_FILENO, bytes, sizeof(bytes))) > 0;) {
        reader.append(bytes, static_cast<size_t>(got));
        std::string payload;
        bool error = false;
        while (reader.next(payload, error)) {
            aster::protocol::Message message;
            if (!aster::protocol::decode(payload, message)) {
                return 1;
            }
            switch (message.type) {
            case aster::protocol::Type::Submit: backend.submit(std::move(message.request)); break;
            case aster::protocol::Type::Cancel: backend.cancel(); break;
            case aster::protocol::Type::Preload: backend.preload(); break;
            default: break; // (nothing is learned)
            }
        }
        if (error) {
            return 1;
        }
    }
    return 0;
}
#endif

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
                 "  -R  show how the given texts are read (as reconversion does; -M: without\n"
                 "      the model)\n"
                 "  -S  show the given texts with their sentences in the other style\n"
                 "      (です・ます or だ・である; as Restyle does): text, style, changed, left\n"
                 "  --respell  show the given texts with their words as --notation has them (as\n"
                 "      Respell does): text, changed\n"
                 "  --assist URL INSTRUCTION  have a language model on this computer rewrite the\n"
                 "      given texts (AssistantUrl; --assist-model NAME: as AssistantModel does):\n"
                 "      text, what differs, how long it took\n"
                 "  --translate  show the given texts in English, by the model that\n"
                 "      aster-download-model --only translate fetches (--to CODE: in another\n"
                 "      language, ko or zh-hans, with --only plamo)\n"
                 "  -W  show the words the given texts are read as, with their parts of speech\n"
                 "  -T  show the correction of keys typed with a slip (arigatuo), with the costs\n"
                 "      (-M: without the model)\n"
                 "  -E  find what is no kana in keys typed as romaji (githubnipushsuru): English\n"
                 "      words and tokens (main.cpp, v1.2); the reading, the words as they are\n"
                 "      usually written, its cost and that of a slip\n"
                 "  --chords  -T and -E of chords: the keys pressed together, in the order they went\n"
                 "      down, with a space after each chord (\"g i t h u b on ihsa ta\")\n"
                 "  --chord-table FILE  the same with a table of chords (see data/chords-standard.tsv)\n"
                 "  --table FILE  -T, -E and -r with another romaji table (see data/romaji-azik.tsv)\n"
                 "  --names  use names.tsv, too (as EnableNames does)\n"
                 "  --language-model  have that model put the best candidates in order (as\n"
                 "      UseLanguageModel does; aster-download-model --only language-model fetches it)\n"
                 "  --gpu  run the model on the GPU (if llama.cpp was built for one)\n"
                 "  --stats  what was learned (from ~/.local/share/aster), and the texts chosen most\n"
                 "  --history [TEXT]  what was learned: count, reading, text (those with TEXT)\n"
                 "  --forget READING TEXT  forget a learned text (also while Fcitx5 runs)\n"
                 "  --proofread FILE...  tell what may be wrong in texts or Markdown files (- for the\n"
                 "      standard input), as file:line:column: what: now → then\n"
                 "  --ignore TEXT  never tell of TEXT in files and editors again\n"
                 "  --lsp  serve an editor that speaks the Language Server Protocol\n"
                 "  --learn-from FILE...  find words to learn in what you wrote (text in UTF-8,\n"
                 "      .docx, .odt, .epub, .html, .pdf, or folders with these): those\n"
                 "      that are converted to something else now; asks which to learn\n"
                 "  --text-words FILE...  the same for the settings window: only finds them\n"
                 "  -C  right context: the text right of the caret (zenz-v3.2)\n"
                 "  --no-right-context  --eval without the right contexts of the file\n"
                 "  --eval FILE  measure the accuracy on FILE (see scripts/build-eval.py); prints\n"
                 "               the misses as reading, first candidate and answer\n"
                 "  --learn      --eval with the segments of the sentences before learned\n"
                 "  --chose READING TEXT  convert as if TEXT had been chosen before (for its words;\n"
                 "               again for more of them, the latest last)\n"
                 "  --rank NAME=VALUE  a weight of the ranking (the fields of Ranking, worker.h)\n"
                 "  --segments FILE  the answers of FILE (as for --eval) cut into segments\n"
                 "  --backup FILE    save the settings, dictionaries and learned texts to a file\n"
                 "  --encrypt        --backup encrypted with a passphrase, which is asked for\n"
                 "  --restore FILE   put them back: added to what is there, settings replaced\n"
                 "  --notation LIST  spellings to prefer (such as ください,できる; see data/notation.tsv)\n"
                 "  --numbers arabic|kanji  write 3人 or 三人\n"
                 "  --latin abbreviations|all  write API for えーぴーあい (and Discord; see\n"
                 "      data/latin-names.tsv)\n"
                 "  --add-word           add a word to the user dictionary\n"
                 "  --import-dictionary  add the words of Mozc (user_dictionary.db), or exported from it, ATOK\n"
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
    else if (name == "latticeFall") ranking.latticeFall = value;
    else if (name == "latticeLeast") ranking.latticeLeast = value;
    else if (name == "latticeCap") ranking.latticeCap = value;
    else if (name == "latticePaths") ranking.latticePaths = static_cast<int>(value);
    else if (name == "misfitPenalty") ranking.misfitPenalty = value;
    else if (name == "scoredPaths") ranking.scoredPaths = static_cast<int>(value);
    else if (name == "nameCost") ranking.nameCost = value;
    else if (name == "nameAtMost") ranking.nameAtMost = value;
    else if (name == "nameWeight") ranking.nameWeight = value;
    else if (name == "modelTexts") ranking.modelTexts = static_cast<int>(value);
    else if (name == "modelReach") ranking.modelReach = value;
    else if (name == "modelReachTyped") ranking.modelReachTyped = value;
    else if (name == "modelWeight") ranking.modelWeight = value;
    else return false;
    return true;
}

// The answers of an evaluation file, taken apart into segments.
int printSegments(const std::string &path, const aster::SegmentData &data,
                  const aster::Notation &notation) {
    std::ifstream in(path, std::ios::binary);
    std::vector<aster::EvalItem> items;
    if (!in || !aster::readEvalItems(in, items) || items.empty()) {
        std::cerr << "cannot read " << path << "\n";
        return 1;
    }
    size_t failed = 0, different = 0, segments = 0, characters = 0;
    double total = 0, longest = 0;
    for (const auto &item : items) {
        const auto reading = aster::toU32(item.reading), text = aster::toU32(item.answers.front());
        const auto t0 = std::chrono::steady_clock::now();
        const auto found = aster::findSegments(text, reading, data);
        const double ms = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - t0).count();
        total += ms;
        longest = std::max(longest, ms);
        std::u32string allText, allReading;
        std::string texts, readings;
        for (const auto &segment : found) {
            allText += segment.text;
            allReading += segment.reading;
            texts += (texts.empty() ? "" : "|") + aster::toU8(segment.text);
            readings += (readings.empty() ? "" : "|") + aster::toU8(segment.reading);
        }
        if (found.empty()) {
            ++failed;
            std::cout << "FAILED\t" << item.answers.front() << "\t" << item.reading << "\n";
            continue;
        }
        if (allText != text || allReading != reading) {
            ++different;
            std::cout << "DIFFERS\t";
        }
        segments += found.size();
        characters += reading.size();
        std::cout << texts << "\t" << readings;
        if (const std::string written = notation.apply(item.answers.front(), reading, data);
            written != item.answers.front()) {
            std::cout << "\twritten: " << written;
        }
        std::cout << "\n";
    }
    std::cerr << items.size() << " sentences, " << failed << " not taken apart, " << different
              << " do not come together again; " << static_cast<double>(characters) / static_cast<double>(std::max<size_t>(segments, 1))
              << " kana a segment; " << total / static_cast<double>(items.size()) << " ms each, at most "
              << longest << " ms\n";
    return failed + different > 0 ? 1 : 0;
}

int evaluateFile(const std::string &path, aster::Zenz &zenz, aster::ConversionData data,
                 aster::ZenzCondition condition, int numCandidates, bool noRightContext,
                 bool learn) {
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
    aster::LearnedWords learned;
    aster::LearnedWords::Choices chosen; // in the sentences before
    const aster::SegmentData segmentData{data.dictionary, data.connection, data.lattice, data.user};
    if (learn) {
        data.learned = &learned;
    }
    for (const auto &item : items) {
        learned.assign(std::make_shared<const aster::LearnedWords::Choices>(chosen), segmentData,
                       data.readings);
        aster::ConversionRequest request;
        request.kana = aster::toU32(item.reading);
        request.length = request.kana.size();
        request.condition = condition;
        request.condition.leftContext = item.leftContext;
        if (!noRightContext) {
            request.condition.rightContext = item.rightContext;
        }
        request.numCandidates = numCandidates;
        const auto t0 = std::chrono::steady_clock::now();
        auto candidates = aster::ConversionWorker::convert(&zenz, data, request);
        aster::dropOtherNumbers(candidates, request.kana);
        aster::ConversionWorker::applyNotation(candidates, request.kana, data);
        times.push_back(std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - t0).count());
        if (learn && item.kind == aster::EvalItem::Kind::Expect) {
            for (const auto &segment : aster::findSegments(aster::toU32(item.answers.front()),
                                                           request.kana, segmentData)) {
                chosen.insert(chosen.begin(), {aster::toU8(segment.reading), aster::toU8(segment.text)});
            }
            chosen.resize(std::min(chosen.size(), aster::UserHistory::kCapacity));
        }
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
    // (What the input method starts: see translation.h.)
    if (argc == 4 && std::string_view(argv[1]) == aster::kTranslatorOption) {
        aster::askForShortSlices();
        return aster::runTranslator(argv[2], std::atoi(argv[3]));
    }
    aster::ZenzOptions options;
    aster::askForShortSlices(); // (as the worker does)
    options.modelPath = defaultModelPath();
    aster::ZenzCondition cond;
    int n = 0;
    std::string evalPath;
    aster::Ranking ranking;
    aster::Dictionary names;
    std::string dictionaryPath = defaultDictionaryPath();
    std::string extrasPath = defaultExtrasPath();
    std::string userPath = defaultUserDictionaryPath();
    bool romaji = false;
    bool predict = false;
    size_t segment = 0;
    bool latticeOnly = false;
    bool noLattice = false;
    bool showReading = false, showTypos = false, showRestyled = false, showWords = false;
    bool showRespelled = false;
    aster::AssistantOptions assistant;
    std::string instruction;
    bool translates = false;
    std::string language; // to put texts into
    bool showEnglish = false;
    bool chorded = false;
    std::shared_ptr<const aster::ChordTable> chordTable;
    std::shared_ptr<const aster::RomajiTable> romajiTable;
    bool keepRepeats = false;
    bool noRightContext = false;
    bool learn = false;
    bool learnFrom = false, showTextWords = false;
    bool proofreads = false;
    std::vector<std::string> ignoredWords;
    aster::LearnedWords::Choices chosen;
    std::string segmentsPath, preferred, numbers, latin;
    bool servesEditor = false;
#ifndef _WIN32
    bool asBackend = false;
#endif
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
        auto nextNumber = [&] {
            const std::string text = next();
            int value = 0;
            const char *end = text.data() + text.size();
            if (const auto read = std::from_chars(text.data(), end, value);
                read.ec != std::errc() || read.ptr != end || value < 0) {
                std::cerr << a << " takes a number, not " << text << "\n";
                std::exit(2);
            }
            return value;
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
            const auto imported = aster::wordsFrom(aster::pathFromUtf8(file));
            if (!imported) {
                std::cerr << "no words in " << file << " (a list in UTF-8 or UTF-16, or Mozc's user_dictionary.db)\n";
                return 1;
            }
            return addWords(userPath, *imported);
        }
        else if (a == "--rank") {
            if (!setRanking(next(), ranking)) {
                usage();
                return 2;
            }
        }
        else if (a == "--eval") evalPath = next();
        else if (a == "--learn") learn = true;
        else if (a == "--chose") {
            const std::string reading = next();
            chosen.insert(chosen.begin(), {reading, next()});
        }
        else if (a == "-n") n = nextNumber();
        else if (a == "-c") cond.leftContext = next();
        else if (a == "-C") cond.rightContext = next();
        else if (a == "--no-right-context") noRightContext = true;
        else if (a == "-p") cond.profile = next();
        else if (a == "-b") options.beamWidth = nextNumber();
        else if (a == "-t") options.threads = nextNumber();
        else if (a == "-r") romaji = true;
        else if (a == "-P") predict = true;
        else if (a == "-l") segment = static_cast<size_t>(nextNumber());
        else if (a == "-M") latticeOnly = true;
        else if (a == "-L") noLattice = true;
        else if (a == "-R") showReading = true;
        else if (a == "-S") showRestyled = true;
        else if (a == "--respell") showRespelled = true;
        else if (a == "--assist") {
            assistant.url = next();
            instruction = next();
        }
        else if (a == "--assist-model") assistant.model = next();
        else if (a == "--translate") translates = true;
        else if (a == "--to") language = next();
        else if (a == "-W") showWords = true;
        else if (a == "-T") showTypos = true;
        else if (a == "-E") showEnglish = true;
        else if (a == "--chords") chorded = true;
        else if (a == "--chord-table") {
            chorded = true;
            const std::string file = next();
            chordTable = aster::ChordTable::load(file);
            if (!chordTable) {
                std::cerr << "no chords in " << file << "\n";
                return 1;
            }
        }
        else if (a == "--keep-repeats") keepRepeats = true; // (before --table)
        else if (a == "--table") {
            const std::string file = next();
            romajiTable = aster::RomajiTable::load(file, keepRepeats);
            if (!romajiTable) {
                std::cerr << "no rules in " << file << "\n";
                return 1;
            }
        }
        else if (a == "--segments") segmentsPath = next();
        else if (a == "--names") {
            if (!names.load(findDataFile("ASTER_NAMES", "names.tsv"))) {
                std::cerr << "no names.tsv: run aster-download-model --only names\n";
            }
        }
        else if (a == "--language-model") {
            options.languageModelPath = findDataFile("ASTER_LANGUAGE_MODEL", aster::kLanguageModelFile);
            if (options.languageModelPath.empty()) {
                std::cerr << "no " << aster::kLanguageModelFile
                          << ": run aster-download-model --only language-model\n";
            }
        }
        else if (a == "--notation") preferred = next();
        else if (a == "--numbers") numbers = next();
        else if (a == "--latin") latin = next();
#ifndef _WIN32
        else if (a == "--backend") asBackend = true;
#endif
        else if (a == "--gpu") options.gpu = true;
        else if (a == "--gpu-state") options.gpuState = next(); // (for tests)
        else if (a == "--stats") return printStats(userPath);
        else if (a == "--history") {
            return printHistory(i + 1 < argc ? argv[i + 1] : "");
        }
        else if (a == "--forget") {
            const std::string reading = next();
            return forgetText(reading, next());
        }
        else if (a == "--proofread") proofreads = true;
        else if (a == "--ignore") ignoredWords.push_back(next());
#ifndef _WIN32
        else if (a == "--lsp") servesEditor = true; // (on Windows: aster-server.exe --lsp)
#endif
        else if (a == "--learn-from") learnFrom = true;
        else if (a == "--text-words") showTextWords = true;
        else if (a == "--backup") {
            // (Also if that comes after it.)
            const bool encrypt = std::any_of(argv + 1, argv + argc, [](const char *option) {
                return std::strcmp(option, "--encrypt") == 0;
            });
            return backUp(next(), false, encrypt);
        }
        else if (a == "--encrypt") {} // (see --backup)
        else if (a == "--restore") return backUp(next(), true);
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
        else if (a.size() > 1 && a[0] == '-' &&
                 (a[1] == '-' || std::isalpha(static_cast<unsigned char>(a[1])))) {
            std::cerr << "unknown option: " << a << "\n"; // (not a reading)
            return 2;
        }
        else inputs.push_back(a);
    }
    if (!assistant.url.empty()) {
        return rewriteTexts(assistant, instruction, inputs);
    }
    if (translates) {
        return translateTexts(options.threads, language, inputs);
    }
    if (n <= 0) {
        n = evalPath.empty() ? 5 : aster::ConversionRequest().numCandidates; // as in the IME
    }
    if (proofreads || servesEditor) {
        options.dictionaryPath = dictionaryPath;
        options.extrasPath = extrasPath;
        const auto data = std::make_unique<aster::TextLookerData>();
        data->load(options, userPath, findSourceData("ASTER_NOTATION", "notation.tsv"), preferred);
        // (Next to the user's words. Without those nothing is remembered.)
        const std::string ignored =
            userPath.empty() ? std::string()
                             : aster::toU8Path(aster::pathFromUtf8(userPath).parent_path() /
                                               aster::kIgnoredFindings);
#ifndef _WIN32
        if (servesEditor) {
            if (nice(5) == -1) {
                // (As well as it may be: typing goes first.)
            }
            return aster::serveEditor(
                data->looker(), ignored,
                [](char *bytes, size_t size) {
                    const ssize_t got = ::read(STDIN_FILENO, bytes, size);
                    return static_cast<size_t>(std::max<ssize_t>(got, 0));
                },
                [](std::string_view bytes) {
                    std::fwrite(bytes.data(), 1, bytes.size(), stdout);
                    std::fflush(stdout);
                });
        }
#endif
        return proofreadFiles(inputs, data->looker(), ignored, ignoredWords);
    }
#ifndef _WIN32
    if (asBackend) {
        options.dictionaryPath = dictionaryPath;
        options.extrasPath = extrasPath;
        options.townsPath = findSourceData("ASTER_TOWNS", "towns.tsv");
        options.namesPath = names.loaded() ? findDataFile("ASTER_NAMES", "names.tsv") : "";
        options.englishPath = findDataFile("ASTER_ENGLISH", "english.txt");
        options.englishNamesPath = findSourceData("ASTER_ENGLISH_NAMES", "english-names.tsv");
        return runBackend(options, preferred, numbers, latin, romajiTable);
    }
#endif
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
    aster::Notation notation;
    if (!preferred.empty()) {
        notation.load(findSourceData("ASTER_NOTATION", "notation.tsv"));
        notation.prefer(preferred);
    }
    notation.setNumbers(aster::parseNumberStyle(numbers));
    aster::LatinNames latinNames;
    latinNames.setStyle(aster::parseLatinStyle(latin));
    latinNames.load(findSourceData("ASTER_LATIN_NAMES", "latin-names.tsv"));
    notation.setLatin(std::move(latinNames));
    if (const char *own = std::getenv("ASTER_OWN_NOTATION")) {
        notation.setOwn(aster::OwnNotation::load(own).value_or(aster::OwnNotation()));
    }
    if (showRestyled || showRespelled || showWords) {
        aster::KanjiReadings kanji;
        if (!extrasPath.empty()) {
            kanji.load(extrasPath);
        }
        const aster::ReadingData data{&dictionary, &connection, &kanji,
                                      user.empty() ? nullptr : &user,
                                      showWords && names.loaded() ? &names : nullptr};
        auto show = [&](const std::string &input) {
            if (showWords) {
                const auto words = aster::findWords(aster::toU32(input), data);
                for (const auto &word : words ? *words : std::vector<aster::ReadWord>{}) {
                    std::cout << aster::toU8(aster::toU32(input).substr(word.begin, word.end - word.begin))
                              << "\t" << aster::toU8(word.reading) << "\t"
                              << (word.lid >= 0 ? connection.posName(word.lid) : "?") << "\n";
                }
                return;
            }
            if (showRespelled) {
                const auto respelled = aster::respellWords(aster::toU32(input), notation, data);
                std::cout << aster::toU8(respelled.text) << "\t" << respelled.changed << "\n";
                return;
            }
            const auto restyled = aster::restyle(aster::toU32(input), data);
            if (!restyled) {
                std::cout << input << "\t-\n";
                return;
            }
            std::cout << aster::toU8(restyled->text) << "\t"
                      << (restyled->style == aster::TextStyle::Polite ? "polite" : "plain") << "\t"
                      << restyled->changed << "\t" << restyled->left << "\n";
        };
        if (inputs.empty()) {
            for (std::string line; std::getline(std::cin, line);) show(line);
        }
        for (const auto &input : inputs) show(input);
        return 0;
    }
    if (showReading) {
        aster::KanjiReadings kanji;
        if (!extrasPath.empty()) {
            kanji.load(extrasPath);
        }
        aster::Zenz zenz; // (it chooses where the dictionary is not sure)
        if (std::string error; !latticeOnly && !options.modelPath.empty() &&
                               !zenz.load(options, &error)) {
            std::cerr << error << "\n";
            return 1;
        }
        aster::ConversionData data{&dictionary, &kanji, nullptr, user.empty() ? nullptr : &user,
                                   &connection};
        data.names = names.loaded() ? &names : nullptr;
        auto show = [&](const std::string &input) {
            const auto t0 = std::chrono::steady_clock::now();
            const auto reading = aster::ConversionWorker::read(
                zenz.loaded() ? &zenz : nullptr, data, aster::toU32(input), cond, true);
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
    if (!segmentsPath.empty()) {
        return printSegments(segmentsPath, {&dictionary, &connection, &lattice,
                                            user.empty() ? nullptr : &user}, notation);
    }
    // What was typed: keys, or chords.
    auto typedBy = [&](const std::string &input) {
        aster::TypedKeys typed;
        typed.chorded = chorded;
        typed.table = romajiTable;
        if (!chorded) {
            typed.keys = input;
            return typed;
        }
        std::istringstream chords(input);
        for (std::string letters; chords >> letters;) {
            for (const auto &chord : aster::readChord(letters, {}, chordTable.get())) {
                if (!aster::joinsN(typed.keys, typed.chords, chord.pressed)) {
                    typed.chords.push_back(
                        {typed.keys.size(), chord.romaji, chord.pressed, chord.gap});
                    typed.keys += chord.romaji;
                }
            }
        }
        return typed;
    };
    if (showEnglish) {
        aster::WordList words;
        aster::EnglishNames names;
        if (!lattice.available() || !words.load(findDataFile("ASTER_ENGLISH", "english.txt"))) {
            std::cerr << "no lattice, or no english.txt: run aster-download-model\n";
            return 1;
        }
        names.load(findSourceData("ASTER_ENGLISH_NAMES", "english-names.tsv"));
        const aster::MixedData data{&dictionary, &connection, &lattice,
                                    user.empty() ? nullptr : &user, &words, &names, true, true};
        auto show = [&](const std::string &input) {
            const auto typed = typedBy(input);
            const auto t0 = std::chrono::steady_clock::now();
            const auto best = aster::bestMixed(typed, data);
            const bool taken = aster::findEnglish(typed, data).has_value();
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - t0).count() / 2;
            std::cout << input << "\t" << (best ? aster::toU8(best->reading) : "-");
            if (const auto word = best ? std::nullopt : aster::misspelledWord(typed, data)) {
                std::cout << "\t" << *word << "\t(all kana, but misspelled)";
            }
            if (best) {
                std::cout << "\t";
                for (size_t i = 0; i < best->words.size(); ++i) {
                    std::cout << (i ? ", " : "") << best->words[i].written;
                }
                std::cout << "\t" << best->cost << "\t"
                          << (best->slip ? std::to_string(*best->slip) : "-")
                          << (taken ? "" : "\t(a slip)");
            }
            std::cout << "\t" << ms << " ms\n";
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
        aster::Zenz zenz; // (it knows better what is likely typed)
        if (std::string error; !latticeOnly && !options.modelPath.empty() &&
                               !zenz.load(options, &error)) {
            std::cerr << error << "\n";
            return 1;
        }
        aster::TypedScores scores;
        if (zenz.loaded()) {
            scores = [&](const std::vector<std::string> &readings, bool whole) {
                return zenz.scoreTyped(cond, readings, whole);
            };
        }
        auto show = [&](const std::string &input) {
            const auto typed = typedBy(input);
            const auto t0 = std::chrono::steady_clock::now();
            const auto chosen = aster::correctTypo(typed, dictionary, lattice, words, {}, scores);
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - t0).count();
            const auto fixes = aster::likelyFixes(typed, lattice, words, 1, -8000);
            const auto best = fixes.empty() ? std::nullopt : std::optional(fixes.front());
            std::cout << input << "\t" << aster::toU8(aster::readingOf(typed.keys, romajiTable)) << "\t"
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
                c.setTable(romajiTable);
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
    const bool learning = learnFrom || showTextWords; // (without the model the lattice converts)
    if (learning && inputs.empty()) {
        std::cerr << "no files given\n";
        return 2;
    }
    if (learning && !lattice.available()) {
        std::cerr << "no lattice: run aster-download-model\n";
        return 1;
    }
    if (options.modelPath.empty() && !learning) {
        std::cerr << "model not found; pass -m or set ASTER_MODEL\n";
        return 1;
    }
    aster::Zenz zenz;
    std::string error;
    if (!options.modelPath.empty() && !zenz.load(options, &error)) {
        std::cerr << error << "\n";
        return 1;
    }
    aster::KanjiReadings readings;
    if (!extrasPath.empty() && !readings.load(extrasPath)) {
        std::cerr << "failed to open " << extrasPath << "\n";
        return 1;
    }
    aster::ConversionData data{dictionary.loaded() ? &dictionary : nullptr,
                               readings.empty() ? nullptr : &readings,
                               lattice.available() && !noLattice ? &lattice : nullptr,
                               user.empty() ? nullptr : &user, &connection, &notation, ranking};
    data.names = names.loaded() ? &names : nullptr;
    aster::LanguageModel languageModel;
    if (!options.languageModelPath.empty()) {
        if (!languageModel.load(options.languageModelPath, options.threads, &error)) {
            std::cerr << error << "\n";
            return 1;
        }
        data.languageModel = [&languageModel](const std::string &left, const std::vector<std::string> &texts,
                                              const std::string &right, const std::function<bool()> &stopped) {
            return languageModel.score(left, texts, right, stopped);
        };
    }
    aster::Towns towns;
    if (const std::string path = findSourceData("ASTER_TOWNS", "towns.tsv");
        !path.empty() && towns.load(path)) {
        data.towns = &towns;
    }
    if (learning) {
        return learnFromTexts(inputs, zenz.loaded() ? &zenz : nullptr, data, learnFrom);
    }
    if (!evalPath.empty()) {
        return evaluateFile(evalPath, zenz, data, cond, n, noRightContext, learn);
    }
    aster::LearnedWords learned;
    learned.assign(std::make_shared<const aster::LearnedWords::Choices>(chosen),
                   {data.dictionary, data.connection, data.lattice, data.user}, data.readings);
    data.learned = &learned;
    // (Words of exactly the reading are put first by LocalBackend.)
    auto run = [&](const std::string &input) {
        std::string reading = input;
        if (romaji) {
            aster::Composer c;
            c.setTable(romajiTable);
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
        std::vector<std::string> cands = aster::ConversionWorker::convert(&zenz, data, request);
        aster::dropOtherNumbers(cands, aster::toU32(reading));
        aster::ConversionWorker::applyNotation(
            cands, std::u32string_view(request.kana).substr(0, request.length), data);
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
