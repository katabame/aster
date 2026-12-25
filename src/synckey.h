#pragma once

#include "secret.h"

#include <cstddef>
#include <optional>
#include <string>

namespace aster {

// The encryption of the files that devices share (sync.h). Every device has the same key,
// which is made of a passphrase and of the salt in the files that are there already. It is
// kept in a file next to the history (sync-key), for the user alone to read, and the
// passphrase is kept nowhere. Without that file nothing is encrypted.

// `history`: the path of history.tsv.
std::string syncKeyPath(const std::string &history);
std::optional<secret::Key> readSyncKey(const std::string &history);
// Whether there is a file that no key can be read from (another program may have it for a
// moment): nothing is to be shared then, or it would not be encrypted.
bool isSyncKeyLost(const std::string &history);

enum class SyncJoin {
    Done,
    Wrong,    // the passphrase does not open what the other devices wrote
    NoFolder, // the folder is not there
    Failed,   // the key cannot be made or written
};

// Encrypts from now on, with this passphrase. With the salt of the other devices if it opens
// their files; if it does not, only `anyway` (they need the new one as well then).
SyncJoin joinSync(const std::string &history, const std::string &folder,
                  const std::string &passphrase, bool anyway = false, secret::Cost cost = {});
// Encrypts nothing any more. False: the key cannot be deleted.
bool leaveSync(const std::string &history, const std::string &folder);

// What there is, for the settings windows. The files are those of other devices.
struct SyncLook {
    bool folder = false;    // it is there
    bool encrypted = false; // this device has a key
    size_t readable = 0;    // encrypted files that the key opens
    size_t locked = 0;      // and those that it does not open
    size_t plain = 0;       // files that are not encrypted
};
SyncLook lookAtSync(const std::string &history, const std::string &folder);
// That in words.
std::string syncLookText(const SyncLook &look);

} // namespace aster
