#pragma once

#include "backup.h"

// Shared by the text service DLL, the conversion server and their tests.

#include <windows.h>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster::win {

// Aster's text service.
inline constexpr GUID kClsid = {0x6d5b09fa, 0x2cfd, 0x44e6, {0x85, 0x61, 0x8d, 0x5d, 0x69, 0x96, 0x34, 0xc1}};
inline constexpr GUID kProfile = {0x10e2a7f2, 0x2564, 0x4e81, {0x9e, 0xb0, 0x30, 0xcc, 0x38, 0x3d, 0x7a, 0xbc}};
inline constexpr GUID kAttrInput = {0x3f080ea2, 0x4d49, 0x4a40, {0x98, 0xd1, 0x73, 0x41, 0x5f, 0xac, 0x98, 0xad}};
inline constexpr GUID kAttrConverted = {0x5cc65173, 0xf059, 0x4a0d, {0x8c, 0x02, 0x56, 0xd8, 0x90, 0x64, 0xb5, 0xad}};
// Keys registered with TSF: the last two bytes tell them apart.
inline constexpr GUID kPreservedKey = {0xfd9bfeee, 0x76ff, 0x4af3, {0xb6, 0x21, 0x91, 0xcf, 0x0b, 0x15, 0x00, 0x00}};
inline constexpr LANGID kLangId = MAKELANGID(LANG_JAPANESE, SUBLANG_JAPANESE_JAPAN); // 0x0411
inline constexpr wchar_t kDisplayName[] = L"Aster";

// System GUIDs (some are missing from MinGW's headers; values from the Windows SDK).
inline constexpr GUID kClsidThreadMgr = {0x529a9e6b, 0x6587, 0x4f23, {0xab, 0x9e, 0x9c, 0x7d, 0x68, 0x3e, 0x3c, 0x50}};
inline constexpr GUID kClsidInputProcessorProfiles = {0x33c53a50, 0xf456, 0x4884, {0xb0, 0x49, 0x85, 0xfd, 0x64, 0x3e, 0xcf, 0xed}};
inline constexpr GUID kClsidCategoryMgr = {0xa4b544a1, 0x438d, 0x4b41, {0x93, 0x25, 0x86, 0x95, 0x23, 0xe2, 0xd6, 0xc7}};
// It tells of its candidates, for programs that draw them themselves (UI-less mode).
inline constexpr GUID kCatUiElementEnabled = {0x49d2f9cf, 0x1f5e, 0x11d7, {0xa6, 0xd3, 0x00, 0x06, 0x5b, 0x84, 0x43, 0x5c}};
inline constexpr GUID kCatTipKeyboard = {0x34745c63, 0xb2f0, 0x4784, {0x8b, 0x67, 0x5e, 0x12, 0xc8, 0x70, 0x1a, 0x31}};
inline constexpr GUID kCatDisplayAttributeProvider = {0x046b8c80, 0x1647, 0x40f7, {0x9b, 0x21, 0xb9, 0x3b, 0x81, 0xaa, 0xbc, 0x1b}};
inline constexpr GUID kCatImmersiveSupport = {0x13a016df, 0x560b, 0x46cd, {0x94, 0x7a, 0x4c, 0x3a, 0xf1, 0xe0, 0xe3, 0x5d}};
inline constexpr GUID kCatSystraySupport = {0x25504fb4, 0x7bab, 0x4bc1, {0x9c, 0x69, 0xcf, 0x81, 0x89, 0x0f, 0x0e, 0xf5}};
inline constexpr GUID kCatInputModeCompartment = {0xccf05dd7, 0x4a87, 0x11d7, {0xa6, 0xe2, 0x00, 0x06, 0x5b, 0x84, 0x43, 0x5c}};
inline constexpr GUID kLbiInputMode = {0x2c77a81e, 0x41cc, 0x4178, {0xa3, 0xa7, 0x5f, 0x8a, 0x98, 0x75, 0x68, 0xe6}};
inline constexpr GUID kCompartmentOpenClose = {0x58273aad, 0x01bb, 0x4164, {0x95, 0xc6, 0x75, 0x5b, 0xa0, 0xb5, 0x16, 0x2d}};
inline constexpr GUID kCompartmentConversion = {0xccf05dd8, 0x4a87, 0x11d7, {0xa6, 0xe2, 0x00, 0x06, 0x5b, 0x84, 0x43, 0x5c}};
// Of a context where no input method is to be used: a field for a password, or none.
inline constexpr GUID kCompartmentKeyboardDisabled = {0x71a5b253, 0x1951, 0x466b, {0x9f, 0xbc, 0x9c, 0x88, 0x08, 0xfa, 0x84, 0xf2}};
inline constexpr GUID kCompartmentEmptyContext = {0xd7487dbf, 0x804e, 0x41c5, {0x89, 0x4d, 0xad, 0x96, 0xfd, 0x4e, 0xea, 0x13}};
// Of a document that Windows makes up for an application that knows nothing of TSF:
// the one with the text of the field (ITfDocumentMgr), and whether there is no more
// than what is composed (bit 0; it is not documented, but Mozc goes by it as well).
inline constexpr GUID kCompartmentTransitoryParent = {0x8be347f8, 0xc7a0, 0x11d7, {0xb4, 0x08, 0x00, 0x06, 0x5b, 0x84, 0x43, 0x5c}};
inline constexpr GUID kCompartmentMadeUp = {0xa94c5fd2, 0xc471, 0x4031, {0x95, 0x46, 0x70, 0x9c, 0x17, 0x30, 0x0c, 0xb9}};
// Aster's own, shared by all applications: 1 while learning is stopped.
inline constexpr GUID kCompartmentLearningPaused = {0x442179ac, 0xf7c8, 0x4496, {0x81, 0x63, 0x74, 0x70, 0x2b, 0x17, 0x88, 0x4b}};
// What was switched with a key (Switched::code), and which settings that was over.
inline constexpr GUID kCompartmentSwitched = {0x07856420, 0x90c6, 0x45a5, {0x8f, 0x96, 0xec, 0xb8, 0x08, 0x95, 0x9e, 0xae}};
inline constexpr GUID kPropAttribute = {0x34b45670, 0x7526, 0x11d2, {0xa1, 0x47, 0x00, 0x10, 0x5a, 0x27, 0x99, 0xb5}};
inline constexpr GUID kPropInputScope = {0x1713dd5a, 0x68e7, 0x4a5b, {0x9a, 0xf6, 0x59, 0x2a, 0x59, 0x5c, 0x77, 0x8d}};

std::wstring guidString(const GUID &guid); // {XXXXXXXX-...}
// The TIP as InstallLayoutOrTip names it: 0411:{CLSID}{PROFILE}
std::wstring tipSpec();

std::wstring widen(std::string_view utf8);
std::string narrow(std::wstring_view utf16);
// Text of an application with its line breaks (\r\n or \r) as \n.
std::wstring withLineFeeds(std::wstring_view text);
// How a text has its line breaks: "\r\n", "\r" or "\n". Empty: there is none,
// or only what may be half of one, where the text was cut.
std::wstring lineBreakOf(std::wstring_view text);

// Directory of the module (DLL or EXE) containing `address`.
std::wstring moduleDirectory(const void *address);
// Where Aster is installed: the directory of the server. The 32-bit DLL lives
// in its x86 subdirectory.
std::wstring installDirectory(const void *moduleAddress);
// Opens the settings window that is installed next to this program or DLL.
bool openSettings(const std::wstring &arguments = {});

// The text on the clipboard (empty: there is none).
std::wstring clipboardText();

// %APPDATA%\Aster (settings, learned history) and %LOCALAPPDATA%\Aster (log).
std::wstring roamingDirectory();
std::wstring localDirectory();

// The learned history and the user's own words, in roamingDirectory()
// ($ASTER_HISTORY and $ASTER_USER_DICTIONARY name others, for tests).
std::wstring historyPath();
std::wstring userDictionaryPath();
std::wstring blockedPath(); // candidates not to show
std::wstring formsPath();   // how dates and numbers were written
std::wstring emojiUsePath(); // which emoji were put in
std::wstring usagePath();   // how much was written on each day (KeepUsage)
// The spellings to choose from (data\\notation.tsv next to the programs).
std::wstring notationPath();
std::wstring ownNotationPath(); // the user's own (kOwnNotation)
std::wstring kanaLayoutPath(const std::string &name); // by the setting KanaLayout
// The file of a romaji table, by its name in the settings: "azik", that of the
// user (kOwnRomajiTable), or a path (a name alone: next to config.ini).
std::wstring romajiTablePath(const std::string &name);
// The same for the table of chords (ChordTable): kStandardChordTable,
// kOwnChordTable, or a path.
std::wstring chordTablePath(const std::string &name);
// What became of the GPU (gpustate.h), in localDirectory() ($ASTER_GPU_STATE).
std::wstring gpuStatePath();
std::wstring connectionCachePath(); // (Connection::load)
// What a backup is made of.
backup::Paths backupPaths();
// The best of the models that translate (translation.h; empty: there is none), and where that of
// this name is, or would be.
std::wstring translatorPath();
std::wstring translatorPath(const char *file);
// Where the model is, or is to be, that ranks the candidates again (languagemodel.h).
std::wstring languageModelPath();

// The current user's SID as a string (S-1-5-21-...).
std::wstring userSidString();
// $ASTER_INSTANCE, appended to the names below: tests run a server of their
// own next to the user's.
std::wstring instanceSuffix();
// The pipe of this user's conversion server in this logon session.
std::wstring pipeName();
// Named objects of the server (single-instance mutex, shutdown event).
std::wstring serverMutexName();
std::wstring serverShutdownEventName();

// Text as an argument of a command line, without anything to quote.
std::string toHex(std::string_view text);
std::string fromHex(std::string_view hex); // empty: it is not that

// Whether this process runs in an AppContainer (UWP apps, sandboxed browsers):
// it cannot start the server.
bool inAppContainer();

// Settings: %APPDATA%\Aster\config.ini, section [Aster], UTF-8 key=value.
class Settings {
public:
    // Waits a moment if another program has the file.
    static Settings load();
    // It is there, but could not be read all the same: nothing is set here.
    bool unreadable() const { return unreadable_; }
    std::string get(const std::string &key, const std::string &fallback = {}) const;
    int getInt(const std::string &key, int fallback, int min, int max) const;
    bool getBool(const std::string &key, bool fallback) const;
    static Settings parse(std::string_view text); // exposed for tests

    // The file (%ASTER_CONFIG% names another one, for tests).
    static std::wstring path();
    // Writes values into the file ("": takes the setting out, so that its
    // default is used). Comments and the other settings stay. False if the
    // file cannot be written.
    static bool save(const std::map<std::string, std::string> &changes);
    // `text` with the changes made (exposed for tests).
    static std::string change(std::string_view text,
                              const std::map<std::string, std::string> &changes);

private:
    std::map<std::string, std::string> values_;
    bool unreadable_ = false;
};

// A key that turns the input method on or off (config.ini: KeyToggle,
// KeyOn, KeyOff): virtual keys (半角/全角 is three of them) and modifiers.
struct Hotkey {
    std::vector<unsigned> vks;
    bool ctrl = false;
    bool shift = false;
    bool alt = false;
    bool anyModifiers = false; // written without modifiers: works with any
};

// Parses keys separated by spaces or commas, such as "Zenkaku_Hankaku
// Alt+grave Control+space" (Fcitx key names; case does not matter). "none"
// is no key. Unknown keys are left out and returned in `unknown`.
std::vector<Hotkey> parseHotkeys(std::string_view text, std::vector<std::string> *unknown = nullptr);
bool matchHotkey(const std::vector<Hotkey> &keys, unsigned vk, bool ctrl, bool shift, bool alt);

// Appends a line to %LOCALAPPDATA%\Aster\<name>.log (kept small).
void log(const wchar_t *name, const std::string &message);

} // namespace aster::win
