#pragma once

#include "userdictionary.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// Which dictionaries are used in a program, by a list such as
// "Code.exe = programming; WINWORD.EXE = 医療, 法律" (names in lower case).
std::set<std::string> dictionariesFor(std::string_view list, std::string_view program);
// All that such a list names.
std::set<std::string> listedDictionaries(std::string_view list);

// The files of the dictionaries for a purpose, next to the user's, by name.
std::vector<std::filesystem::path> dictionaryFiles(const std::string &userDictionary);

// The user's dictionary and those for a purpose: the files of the folder
// "dictionaries" next to it, each called by its name without the extension.
// One that the list above names is used only in its programs, others always.
// Not thread-safe.
class Dictionaries {
public:
    void setPath(const std::string &userDictionary);
    void setPrograms(const std::string &list);

    // Reads the files that changed; the messages about those that cannot be
    // read are added to `errors`.
    void refresh(std::vector<std::string> &errors);

    // The words for a program (null: none), the user's dictionary first. The
    // same object as long as nothing changes.
    std::shared_ptr<const UserDictionary> forProgram(const std::string &program);

private:
    struct File {
        std::filesystem::file_time_type time{};
        uintmax_t size = 0;
        std::shared_ptr<const UserDictionary> words; // null: none
        bool unreadable = false; // as it is now: the words are those of before
    };
    // Whether `file` changed, and was read again.
    static bool refreshFile(const std::filesystem::path &path, File &file,
                            std::vector<std::string> &errors);

    std::string path_;
    std::string list_;
    std::set<std::string> listed_;
    File user_;
    std::map<std::filesystem::path, File> files_;
    std::map<std::set<std::string>, std::shared_ptr<const UserDictionary>> merged_;
};

} // namespace aster
