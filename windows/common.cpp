#include "common.h"

#include "chord.h"
#include "filecheck.h"
#include "kanachords.h"
#include "ownnotation.h"
#include "romajiedit.h"
#include "languagemodel.h"
#include "translation.h"
#include "utf8.h"

#include <sddl.h>
#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cwctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace aster::win {

std::wstring guidString(const GUID &guid) {
    wchar_t buf[64] = {};
    StringFromGUID2(guid, buf, 64);
    return buf;
}

std::wstring tipSpec() {
    wchar_t lang[8];
    swprintf(lang, 8, L"%04x:", kLangId);
    return lang + guidString(kClsid) + guidString(kProfile);
}

std::wstring widen(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
                                      nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

std::string narrow(std::wstring_view utf16) {
    if (utf16.empty()) {
        return {};
    }
    const int n = WideCharToMultiByte(CP_UTF8, 0, utf16.data(), static_cast<int>(utf16.size()),
                                      nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, utf16.data(), static_cast<int>(utf16.size()), out.data(), n,
                        nullptr, nullptr);
    return out;
}

std::wstring withLineFeeds(std::wstring_view text) {
    std::wstring out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n') {
            continue; // (the \n follows)
        }
        out += text[i] == L'\r' ? L'\n' : text[i];
    }
    return out;
}

std::wstring lineBreakOf(std::wstring_view text) {
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\n' && i > 0) {
            return L"\n";
        }
        if (text[i] == L'\r' && i + 1 < text.size()) {
            return text[i + 1] == L'\n' ? L"\r\n" : L"\r";
        }
    }
    return {};
}

std::wstring moduleDirectory(const void *address) {
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       static_cast<LPCWSTR>(address), &module);
    std::wstring path(MAX_PATH, L'\0');
    while (true) {
        const DWORD n = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
        if (n < path.size()) {
            path.resize(n);
            break;
        }
        path.resize(path.size() * 2);
    }
    return path.substr(0, path.find_last_of(L"\\/"));
}

std::wstring installDirectory(const void *moduleAddress) {
    std::wstring dir = moduleDirectory(moduleAddress);
    const size_t slash = dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos && _wcsicmp(dir.c_str() + slash + 1, L"x86") == 0) {
        dir.resize(slash);
    }
    return dir;
}

std::wstring clipboardText() {
    // (Another program may have it open for a moment.)
    bool open = false;
    for (int i = 0; i < 5 && !(open = OpenClipboard(nullptr) != FALSE); ++i) {
        Sleep(10);
    }
    if (!open) {
        return {};
    }
    std::wstring text;
    if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto *chars = static_cast<const wchar_t *>(GlobalLock(data))) {
            const size_t most = GlobalSize(data) / sizeof(wchar_t); // (there may be no zero)
            text.assign(chars, wcsnlen(chars, most));
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    return text;
}

bool openSettings(const std::wstring &arguments) {
    const std::wstring path =
        installDirectory(reinterpret_cast<const void *>(&openSettings)) + L"\\aster-settings.exe";
    std::wstring commandLine = L"\"" + path + L"\" " + arguments;
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(path.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        nullptr, &si, &pi)) {
        return false;
    }
    AllowSetForegroundWindow(pi.dwProcessId);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

static std::wstring knownFolder(REFKNOWNFOLDERID id) {
    PWSTR path = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &path))) {
        out = path;
    }
    CoTaskMemFree(path);
    return out;
}

std::wstring roamingDirectory() { return knownFolder(FOLDERID_RoamingAppData) + L"\\Aster"; }

std::wstring localDirectory() { return knownFolder(FOLDERID_LocalAppData) + L"\\Aster"; }

std::wstring userSidString() {
    static const std::wstring sid = [] {
        std::wstring out;
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
            return out;
        }
        DWORD size = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &size);
        std::vector<BYTE> buffer(size);
        if (GetTokenInformation(token, TokenUser, buffer.data(), size, &size)) {
            LPWSTR str = nullptr;
            if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER *>(buffer.data())->User.Sid,
                                       &str)) {
                out = str;
                LocalFree(str);
            }
        }
        CloseHandle(token);
        return out;
    }();
    return sid;
}

std::wstring instanceSuffix() {
    wchar_t value[64] = {};
    const DWORD n = GetEnvironmentVariableW(L"ASTER_INSTANCE", value, 64);
    if (n == 0 || n >= 64) {
        return {};
    }
    std::wstring suffix = L".";
    for (const wchar_t *p = value; *p; ++p) {
        if (iswalnum(*p) || *p == L'-' || *p == L'_') {
            suffix += *p;
        }
    }
    return suffix;
}

static std::wstring sessionSuffix() {
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    return userSidString() + L"." + std::to_wstring(session) + instanceSuffix();
}

std::wstring pipeName() { return L"\\\\.\\pipe\\aster-server." + sessionSuffix(); }

std::wstring serverMutexName() {
    return L"Local\\AsterServer." + userSidString() + instanceSuffix();
}

std::wstring serverShutdownEventName() {
    return L"Local\\AsterServerShutdown." + userSidString() + instanceSuffix();
}

std::string toHex(std::string_view text) {
    std::string out;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        out += "0123456789abcdef"[byte >> 4];
        out += "0123456789abcdef"[byte & 15];
    }
    return out;
}

std::string fromHex(std::string_view hex) {
    std::string out;
    if (hex.size() % 2 != 0) {
        return out;
    }
    for (size_t i = 0; i < hex.size(); i += 2) {
        unsigned byte = 0;
        const auto end = std::from_chars(hex.data() + i, hex.data() + i + 2, byte, 16);
        if (end.ec != std::errc() || end.ptr != hex.data() + i + 2) {
            return {};
        }
        out += static_cast<char>(byte);
    }
    return out;
}

bool inAppContainer() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    DWORD isAppContainer = 0;
    DWORD size = sizeof(isAppContainer);
    const BOOL ok = GetTokenInformation(token, TokenIsAppContainer, &isAppContainer,
                                        sizeof(isAppContainer), &size);
    CloseHandle(token);
    return ok && isAppContainer != 0;
}

static std::string trim(std::string_view s) {
    const auto begin = s.find_first_not_of(" \t\r");
    if (begin == std::string_view::npos) {
        return {};
    }
    const auto end = s.find_last_not_of(" \t\r");
    return std::string(s.substr(begin, end - begin + 1));
}

Settings Settings::parse(std::string_view text) {
    Settings settings;
    if (text.substr(0, 3) == "\xEF\xBB\xBF") {
        text.remove_prefix(3); // UTF-8 BOM (Notepad)
    }
    bool inSection = true; // keys before any section count too
    while (!text.empty()) {
        const auto newline = text.find('\n');
        const std::string line = trim(text.substr(0, newline));
        text.remove_prefix(newline == std::string_view::npos ? text.size() : newline + 1);
        if (line.empty() || line[0] == ';' || line[0] == '#') {
            continue;
        }
        if (line.front() == '[') {
            std::string name = trim(std::string_view(line).substr(1, line.find(']') - 1));
            std::transform(name.begin(), name.end(), name.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            inSection = name == "aster";
            continue;
        }
        const auto eq = line.find('=');
        if (inSection && eq != std::string::npos) {
            settings.values_[trim(std::string_view(line).substr(0, eq))] =
                trim(std::string_view(line).substr(eq + 1));
        }
    }
    return settings;
}

// The file the environment variable names, or else `name` of the user's.
static std::wstring userFile(const wchar_t *variable, const wchar_t *name,
                             std::wstring (*directory)() = roamingDirectory) {
    wchar_t other[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(variable, other, MAX_PATH);
    return n > 0 && n < MAX_PATH ? std::wstring(other) : directory() + L"\\" + name;
}

std::wstring historyPath() { return userFile(L"ASTER_HISTORY", L"history.tsv"); }

std::wstring userDictionaryPath() {
    return userFile(L"ASTER_USER_DICTIONARY", L"user-dictionary.tsv");
}

// The same for one that comes with Aster.
static std::wstring dataFile(const wchar_t *variable, const wchar_t *name) {
    return userFile(variable, name, [] {
        return installDirectory(reinterpret_cast<const void *>(&notationPath)) + L"\\data";
    });
}

std::wstring notationPath() { return dataFile(L"ASTER_NOTATION", L"notation.tsv"); }

// A file named in the settings (a name alone: next to config.ini).
static std::wstring namedPath(const std::string &name) {
    const std::filesystem::path path(widen(name));
    return path.is_relative() ? (std::filesystem::path(roamingDirectory()) / path).wstring()
                              : path.wstring();
}

std::wstring romajiTablePath(const std::string &name) {
    return name == "azik"            ? dataFile(L"ASTER_AZIK", L"romaji-azik.tsv")
           : name == kOwnRomajiTable ? userFile(L"ASTER_ROMAJI", widen(kOwnRomajiTable).c_str())
                                     : namedPath(name);
}

std::wstring chordTablePath(const std::string &name) {
    return name == kStandardChordTable ? dataFile(L"ASTER_CHORDS", L"chords-standard.tsv")
           : name == kOwnChordTable    ? userFile(L"ASTER_OWN_CHORDS", widen(kOwnChordTable).c_str())
                                       : namedPath(name);
}

std::wstring kanaLayoutPath(const std::string &name) {
    return name == kOwnKanaLayout ? userFile(L"ASTER_OWN_LAYOUT", widen(kOwnKanaLayout).c_str())
                                  : namedPath(name);
}

std::wstring blockedPath() { return userFile(L"ASTER_BLOCKED", L"blocked.tsv"); }
std::wstring ownNotationPath() {
    return userFile(L"ASTER_OWN_NOTATION", widen(kOwnNotation).c_str());
}
std::wstring formsPath() { return userFile(L"ASTER_FORMS", L"forms.tsv"); }
std::wstring emojiUsePath() { return userFile(L"ASTER_EMOJI_USED", L"emoji-used.tsv"); }
std::wstring usagePath() { return userFile(L"ASTER_USAGE", L"usage.tsv"); }

std::wstring gpuStatePath() {
    return userFile(L"ASTER_GPU_STATE", L"gpu-state.txt", localDirectory);
}

std::wstring connectionCachePath() {
    return userFile(L"ASTER_CONNECTION_CACHE", L"mozc-connection.bin", localDirectory);
}

backup::Paths backupPaths() {
    const std::string dictionary = narrow(userDictionaryPath());
    return {"windows", narrow(Settings::path()), dictionary, narrow(historyPath()), narrow(blockedPath()),
            narrow(romajiTablePath(kOwnRomajiTable)), narrow(chordTablePath(kOwnChordTable)),
            narrow(ownNotationPath()), narrow(kanaLayoutPath(kOwnKanaLayout)),
            toU8Path(pathFromUtf8(dictionary).parent_path() / kIgnoredFindings)};
}

std::wstring translatorPath(const char *file) {
    return userFile(L"ASTER_TRANSLATOR", widen(file).c_str(), localDirectory);
}

std::wstring translatorPath() {
    for (const TranslatorModel &one : kTranslatorModels) {
        if (std::wstring path = translatorPath(one.file);
            GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return path;
        }
    }
    return {};
}

std::wstring languageModelPath() {
    return userFile(L"ASTER_LANGUAGE_MODEL", widen(kLanguageModelFile).c_str(), localDirectory);
}

std::wstring Settings::path() { return userFile(L"ASTER_CONFIG", L"config.ini"); }

std::string Settings::change(std::string_view text,
                             const std::map<std::string, std::string> &changes) {
    auto todo = changes;
    std::string out;
    size_t end = std::string::npos; // after the last line of the section [Aster]
    bool inSection = true;          // as parse() has it
    bool named = false;
    while (!text.empty()) {
        const auto newline = text.find('\n');
        const size_t length = newline == std::string_view::npos ? text.size() : newline + 1;
        std::string_view raw = text.substr(0, length);
        text.remove_prefix(length);
        std::string_view content = raw;
        if (out.empty() && content.substr(0, 3) == "\xEF\xBB\xBF") {
            content.remove_prefix(3);
        }
        std::string line = trim(content.substr(0, content.find('\n')));
        if (!line.empty() && line.front() == '[') {
            std::string name = trim(std::string_view(line).substr(1, line.find(']') - 1));
            std::transform(name.begin(), name.end(), name.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            inSection = name == "aster";
            named = named || inSection;
        } else if (const auto eq = line.find('=');
                   inSection && !line.empty() && line[0] != ';' && line[0] != '#' &&
                   eq != std::string::npos) {
            const std::string key = trim(std::string_view(line).substr(0, eq));
            if (const auto it = changes.find(key); it != changes.end()) {
                out += raw.substr(0, raw.size() - content.size()); // the byte order mark
                if (const auto first = todo.find(key); first != todo.end()) {
                    if (!it->second.empty()) {
                        out += key + "=" + it->second + "\r\n";
                        end = out.size();
                    }
                    todo.erase(first);
                }
                continue; // (a setting given twice is written once)
            }
        }
        out += raw;
        if (inSection && !line.empty()) {
            if (out.back() != '\n') {
                out += "\r\n";
            }
            end = out.size();
        }
    }
    std::string added;
    for (const auto &[key, value] : todo) {
        if (!value.empty()) {
            added += key + "=" + value + "\r\n";
        }
    }
    if (added.empty()) {
        return out;
    }
    if (named) {
        return out.insert(end, added);
    }
    if (!out.empty() && out.back() != '\n') {
        out += "\r\n";
    }
    return out + "[Aster]\r\n" + added;
}

bool Settings::save(const std::map<std::string, std::string> &changes) {
    const std::filesystem::path target(path());
    std::error_code ec;
    std::string text;
    if (std::filesystem::exists(target, ec)) {
        auto now = fileContents(target);
        if (!now) {
            return false; // do not lose what is there
        }
        text = std::move(*now);
    }
    text = change(text, changes);
    std::filesystem::create_directories(target.parent_path(), ec);
    std::filesystem::path tmp = target;
    tmp += L".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc | std::ios::binary);
        if (!out || !out.write(text.data(), static_cast<std::streamsize>(text.size())) ||
            !out.flush()) {
            return false;
        }
    }
    return replaceFile(tmp, target);
}

Settings Settings::load() {
    const std::filesystem::path file(path());
    std::error_code ec;
    for (int tries = 0;; ++tries) {
        if (const auto text = fileContents(file)) {
            return parse(*text);
        }
        const bool there = std::filesystem::exists(file, ec);
        if (!there || tries == 10) {
            Settings none;
            none.unreadable_ = there;
            return none;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

std::string Settings::get(const std::string &key, const std::string &fallback) const {
    const auto it = values_.find(key);
    return it == values_.end() || it->second.empty() ? fallback : it->second;
}

int Settings::getInt(const std::string &key, int fallback, int min, int max) const {
    const std::string value = get(key);
    if (value.empty()) {
        return fallback;
    }
    char *end = nullptr;
    const long n = std::strtol(value.c_str(), &end, 10);
    if (!end || *end != '\0') {
        return fallback;
    }
    return static_cast<int>(std::clamp<long>(n, min, max));
}

bool Settings::getBool(const std::string &key, bool fallback) const {
    std::string value = get(key);
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (value == "true" || value == "1" || value == "yes" || value == "on") {
        return true;
    }
    if (value == "false" || value == "0" || value == "no" || value == "off") {
        return false;
    }
    return fallback;
}

namespace {

std::string lowerAscii(std::string_view text) {
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

std::optional<std::vector<unsigned>> hotkeyVks(const std::string &name) {
    using V = std::vector<unsigned>;
    static const std::map<std::string, V> names = {
        {"zenkaku_hankaku", {VK_KANJI, 0xF3, 0xF4}},
        {"hankaku", {VK_KANJI, 0xF3, 0xF4}},
        {"zenkaku", {VK_KANJI, 0xF3, 0xF4}},
        {"kanji", {VK_KANJI, 0xF3, 0xF4}},
        {"henkan", {VK_CONVERT}},
        {"henkan_mode", {VK_CONVERT}},
        {"muhenkan", {VK_NONCONVERT}},
        {"hiragana_katakana", {0xF2, VK_KANA}},
        {"eisu_toggle", {0xF0, VK_CAPITAL}},
        {"caps_lock", {VK_CAPITAL}},
        {"ime_on", {0x16}},
        {"ime_off", {0x1A}},
        {"space", {VK_SPACE}},
        {"tab", {VK_TAB}},
        {"return", {VK_RETURN}},
        {"enter", {VK_RETURN}},
        {"escape", {VK_ESCAPE}},
        {"esc", {VK_ESCAPE}},
        {"grave", {VK_OEM_3}},
        {"`", {VK_OEM_3}},
        {"comma", {VK_OEM_COMMA}},
        {",", {VK_OEM_COMMA}},
        {"period", {VK_OEM_PERIOD}},
        {".", {VK_OEM_PERIOD}},
        {"minus", {VK_OEM_MINUS}},
        {"-", {VK_OEM_MINUS}},
        {"semicolon", {VK_OEM_1}},
        {";", {VK_OEM_1}},
        {"slash", {VK_OEM_2}},
        {"/", {VK_OEM_2}},
    };
    if (const auto it = names.find(name); it != names.end()) {
        return it->second;
    }
    if (name.size() == 1 && std::isalnum(static_cast<unsigned char>(name[0]))) {
        return V{static_cast<unsigned>(std::toupper(static_cast<unsigned char>(name[0])))};
    }
    if (name.size() >= 2 && name[0] == 'f') {
        char *end = nullptr;
        const long n = std::strtol(name.c_str() + 1, &end, 10);
        if (end && *end == '\0' && n >= 1 && n <= 24) {
            return V{static_cast<unsigned>(VK_F1 + n - 1)};
        }
    }
    return std::nullopt;
}

std::optional<Hotkey> parseHotkey(std::string_view text) {
    Hotkey key;
    while (true) {
        const size_t plus = text.find('+');
        if (plus == std::string_view::npos || plus + 1 == text.size()) {
            break;
        }
        const std::string modifier = lowerAscii(text.substr(0, plus));
        if (modifier == "control" || modifier == "ctrl") {
            key.ctrl = true;
        } else if (modifier == "shift") {
            key.shift = true;
        } else if (modifier == "alt") {
            key.alt = true;
        } else {
            return std::nullopt;
        }
        text.remove_prefix(plus + 1);
    }
    auto vks = hotkeyVks(lowerAscii(text));
    if (!vks) {
        return std::nullopt;
    }
    key.vks = std::move(*vks);
    key.anyModifiers = !key.ctrl && !key.shift && !key.alt;
    return key;
}

} // namespace

std::vector<Hotkey> parseHotkeys(std::string_view text, std::vector<std::string> *unknown) {
    std::vector<Hotkey> result;
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t start = text.find_first_not_of(" \t,", pos);
        if (start == std::string_view::npos) {
            break;
        }
        size_t end = start;
        while (end < text.size() && text[end] != ' ' && text[end] != '\t' &&
               !(text[end] == ',' && end > start && text[end - 1] != '+')) {
            ++end;
        }
        const std::string_view word = text.substr(start, end - start);
        if (lowerAscii(word) == "none") {
            // no key
        } else if (auto key = parseHotkey(word)) {
            result.push_back(std::move(*key));
        } else if (unknown) {
            unknown->emplace_back(word);
        }
        pos = end;
    }
    return result;
}

bool matchHotkey(const std::vector<Hotkey> &keys, unsigned vk, bool ctrl, bool shift, bool alt) {
    for (const auto &key : keys) {
        if (std::find(key.vks.begin(), key.vks.end(), vk) == key.vks.end()) {
            continue;
        }
        if (key.anyModifiers ||
            (key.ctrl == ctrl && key.shift == shift && key.alt == alt)) {
            return true;
        }
    }
    return false;
}

void log(const wchar_t *name, const std::string &message) {
    const std::wstring dir = localDirectory();
    CreateDirectoryW(dir.c_str(), nullptr);
    const std::wstring path = dir + L"\\" + name + L".log";
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) &&
        info.nFileSizeLow > 1024 * 1024) {
        const std::wstring old = path + L".old";
        MoveFileExW(path.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    std::ofstream out(std::filesystem::path(path), std::ios::app | std::ios::binary);
    SYSTEMTIME t;
    GetLocalTime(&t);
    char stamp[64];
    snprintf(stamp, sizeof(stamp), "%04u-%02u-%02u %02u:%02u:%02u [%lu] ", t.wYear, t.wMonth,
             t.wDay, t.wHour, t.wMinute, t.wSecond, GetCurrentProcessId());
    out << stamp << message << "\r\n";
    OutputDebugStringW(widen("aster: " + message + "\n").c_str());
}

} // namespace aster::win
