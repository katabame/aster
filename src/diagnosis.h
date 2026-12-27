#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// Whether Aster has what it needs, for the settings windows: to be read by the user, and
// copied into a report. Nothing that was typed or learned is in it, nor the name of the user.

struct Finding {
    enum class Kind { Good, Notice, Bad };
    Kind kind = Kind::Good;
    std::string name;   // 変換モデル
    std::string state;  // zenz-v3.2-small.gguf（74 MB）
    std::string remedy; // what to do about it (empty: nothing)
};

// What is looked at.
struct Installed {
    std::string system; // Fedora Linux 45, x86_64
    // Of a file with data that comes with Aster or was fetched, by its name ("": none).
    std::function<std::string(const std::string &name)> data;
    std::string fetch; // how data is fetched
    // A setting as the file has it ("": the default).
    std::function<std::string(const std::string &key)> setting;
    // The file of a table that is named in the settings (RomajiTable, ChordTable).
    std::function<std::string(const std::string &key, const std::string &name)> table;
    std::string gpuState; // the file with it
    std::string history;  // the same
    std::string userDictionary;
    std::string home; // written as ~
};

std::vector<Finding> diagnose(const Installed &what);

// How many of them ask for something: 直したほうがよいこと: 2 件.
std::string summaryOf(const std::vector<Finding> &findings);
// All of it as text, with the settings that differ from the defaults. Of those that anything can
// be written into (applications, folders, tables) only the names.
std::string reportOf(const std::vector<Finding> &findings, const Installed &what);

} // namespace aster
