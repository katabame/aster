#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace aster::backup {

// The user's settings and data in one file, to take to another computer:
//
//   Aster backup 1
//   file<TAB>kind<TAB>name<TAB>size in bytes
//   <the bytes of the file>
//   ... (a line and the bytes for each)
//   end<TAB>a checksum of everything above
//
// Kinds: settings (its name is the system: they differ), words (the user
// dictionary), dictionary (one for a purpose, by its file name), history,
// blocked, romaji and chords (the user's own tables), notation, layout, and ignored (what is not
// to be told of when texts are looked over). Kinds that are not known
// are passed over. With a passphrase all of it is encrypted (secret.h).
struct Paths {
    std::string system;         // "linux" or "windows"
    std::string settings;       // the file of the settings
    std::string userDictionary; // ("dictionaries" is next to it)
    std::string history;
    std::string blocked;
    std::string romaji; // the user's own tables (kOwnRomajiTable, kOwnChordTable)
    std::string chords;
    std::string notation; // (kOwnNotation)
    std::string layout;   // (kOwnKanaLayout)
    std::string ignored;  // (kIgnoredFindings)
};

#ifndef _WIN32
// Those of the Fcitx5 addon. Empty when there is no home directory.
Paths pathsHere();
#endif

enum class Error {
    None,
    CannotRead,  // the backup, or a file that is to be added to
    Damaged,     // or not a backup at all
    Newer,       // of a format this version does not know
    CannotWrite,
    Encrypted,   // and no passphrase was given
    WrongPassphrase, // or it was changed since it was written
};

// Writes the backup to `file`, encrypted if there is a passphrase. What is only
// for this computer (the folder to share with, the paths of the model and so on)
// is left out.
Error save(const Paths &paths, const std::string &file, const std::string &passphrase = {});

// Whether a passphrase is needed to put it back.
bool isEncrypted(const std::string &file);

struct Restored {
    int words = 0;        // added to the user dictionary
    int dictionaries = 0; // for a purpose: new ones, and those that got words
    int learned = 0;      // texts in the backup
    int blocked = 0;      // added
    bool settings = false;
    bool romaji = false; // the tables were put in place
    bool chords = false;
    bool notation = false;
    bool layout = false;
    bool ignored = false;
    bool otherSettings = false; // those of another system: not used
};

// Puts it back: words, learned and blocked texts are added to what is there,
// and the settings replaced (the former ones are kept as <settings>.bak).
// The user's own tables go with the settings (the former ones are kept as
// .bak); those of another system only where there are none.
// The history is left for the input method to take (see HistoryChanges).
// Nothing is written unless the whole backup can be read.
Error restore(const Paths &paths, const std::string &file, Restored *restored = nullptr,
              const std::string &passphrase = {});

// Puts another text in the place of what was learned in a backup that is not encrypted, if it is
// another. False: it cannot be read or written.
bool changeHistory(const std::string &file, const std::function<std::string(const std::string &history)> &change);

// The settings of a backup for this computer: with what is only for it as in
// `current`. (Exposed for tests.)
std::string settingsFor(std::string_view backup, std::string_view current);

} // namespace aster::backup
