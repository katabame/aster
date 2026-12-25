#include "dictionaries.h"

#include "apps.h"
#include "utf8.h"

#include <algorithm>
#include <system_error>
#include <utility>

namespace aster {

namespace {

std::string lower(std::string text) {
    for (char &c : text) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return text;
}

// The names between commas.
void addNames(std::string_view list, std::set<std::string> &names) {
    while (!list.empty()) {
        const size_t end = list.find(',');
        const std::string_view name = list.substr(0, end);
        list.remove_prefix(end == std::string_view::npos ? list.size() : end + 1);
        if (const size_t first = name.find_first_not_of(" \t"); first != std::string_view::npos) {
            names.insert(
                lower(std::string(name.substr(first, name.find_last_not_of(" \t") - first + 1))));
        }
    }
}

// Calls `f` with the programs and the dictionaries of each part of the list.
template <class F> void eachPart(std::string_view list, F &&f) {
    while (!list.empty()) {
        const size_t end = list.find(';');
        const std::string_view part = list.substr(0, end);
        list.remove_prefix(end == std::string_view::npos ? list.size() : end + 1);
        if (const size_t equals = part.find('='); equals != std::string_view::npos) {
            f(part.substr(0, equals), part.substr(equals + 1));
        }
    }
}

// Copies that editors and Aster leave are not dictionaries.
bool isDictionaryFile(const std::filesystem::path &path) {
    const std::string name = toU8Path(path.filename());
    const std::string extension = lower(toU8Path(path.extension()));
    return name[0] != '.' && name.back() != '~' && extension != ".tmp" && extension != ".bak";
}

} // namespace

std::set<std::string> dictionariesFor(std::string_view list, std::string_view program) {
    std::set<std::string> names;
    eachPart(list, [&](std::string_view programs, std::string_view dictionaries) {
        if (listsApp(programs, program)) {
            addNames(dictionaries, names);
        }
    });
    return names;
}

std::set<std::string> listedDictionaries(std::string_view list) {
    std::set<std::string> names;
    eachPart(list, [&](std::string_view, std::string_view dictionaries) {
        addNames(dictionaries, names);
    });
    return names;
}

std::vector<std::filesystem::path> dictionaryFiles(const std::string &userDictionary) {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (std::filesystem::directory_iterator
             it(pathFromUtf8(userDictionary).parent_path() / "dictionaries", ec), end;
         !ec && it != end; it.increment(ec)) {
        std::error_code unknown;
        if (it->is_regular_file(unknown) && isDictionaryFile(it->path())) {
            files.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

void Dictionaries::setPath(const std::string &userDictionary) {
    if (path_ != userDictionary) {
        path_ = userDictionary;
        user_ = {};
        files_.clear();
        merged_.clear();
    }
}

void Dictionaries::setPrograms(const std::string &list) {
    if (list_ != list) {
        list_ = list;
        listed_ = listedDictionaries(list);
        merged_.clear();
    }
}

bool Dictionaries::refreshFile(const std::filesystem::path &path, File &file,
                               std::vector<std::string> &errors) {
    std::error_code ec;
    auto time = std::filesystem::last_write_time(path, ec);
    uintmax_t size = ec ? 0 : std::filesystem::file_size(path, ec);
    if (ec) {
        time = {}; // no file: no words
        size = 0;
    }
    if (time == file.time && size == file.size) {
        return false;
    }
    auto loaded = std::make_shared<UserDictionary>();
    if (!ec) {
        const auto bytes = fileContents(path);
        if (!bytes) { // (another program has it: it is tried again)
            if (!std::exchange(file.unreadable, true)) {
                errors.push_back("cannot read " + toU8Path(path));
            }
            return false;
        }
        if (!loaded->assign(*bytes)) {
            errors.push_back("cannot read " + toU8Path(path) + " (it must be UTF-8 or UTF-16)");
        }
    }
    file.time = time;
    file.size = size;
    file.unreadable = false;
    file.words = loaded->empty() ? nullptr : std::move(loaded);
    return true;
}

void Dictionaries::refresh(std::vector<std::string> &errors) {
    if (path_.empty()) {
        return;
    }
    const auto path = pathFromUtf8(path_);
    bool changed = refreshFile(path, user_, errors);
    const auto found = dictionaryFiles(path_);
    for (const auto &file : found) {
        changed = refreshFile(file, files_[file], errors) || changed;
    }
    changed = std::erase_if(files_, [&](const auto &f) {
                  return !std::binary_search(found.begin(), found.end(), f.first);
              }) > 0 || changed;
    if (changed) {
        merged_.clear();
    }
}

std::shared_ptr<const UserDictionary> Dictionaries::forProgram(const std::string &program) {
    const std::set<std::string> wanted =
        listed_.empty() ? std::set<std::string>() : dictionariesFor(list_, program);
    if (const auto it = merged_.find(wanted); it != merged_.end()) {
        return it->second;
    }
    std::vector<std::shared_ptr<const UserDictionary>> parts;
    if (user_.words) {
        parts.push_back(user_.words);
    }
    for (const auto &[path, file] : files_) {
        const std::string name = lower(toU8Path(path.stem()));
        if (file.words && (wanted.count(name) || !listed_.count(name))) {
            parts.push_back(file.words);
        }
    }
    std::shared_ptr<const UserDictionary> words;
    if (parts.size() == 1) {
        words = parts.front();
    } else if (!parts.empty()) {
        auto all = std::make_shared<UserDictionary>(*parts.front());
        for (size_t i = 1; i < parts.size(); ++i) {
            all->add(*parts[i]);
        }
        words = std::move(all);
    }
    merged_[wanted] = words;
    return words;
}

} // namespace aster
