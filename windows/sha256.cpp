#include "sha256.h"

#include "common.h"

#include <bcrypt.h>

#include <vector>

namespace aster::win {

std::string sha256Of(HANDLE file) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        return {};
    }
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) == 0 &&
              SetFilePointer(file, 0, nullptr, FILE_BEGIN) != INVALID_SET_FILE_POINTER;
    std::vector<UCHAR> buffer(1 << 20);
    for (DWORD read = 1; ok && read > 0;) {
        ok = ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr) != FALSE &&
             (read == 0 || BCryptHashData(hash, buffer.data(), read, 0) == 0);
    }
    UCHAR digest[32] = {};
    ok = ok && BCryptFinishHash(hash, digest, sizeof(digest), 0) == 0;
    if (hash) {
        BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return ok ? toHex({reinterpret_cast<const char *>(digest), sizeof(digest)}) : std::string();
}

} // namespace aster::win
