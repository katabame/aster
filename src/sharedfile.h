#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace aster {

// A small file of the user's that every application reads, and reads again once
// another one has written it (blocked.tsv, forms.tsv).
class SharedFile {
public:
    // Another path: nothing is known of it yet.
    bool setPath(std::string path);
    const std::string &path() const { return path_; }

    enum class Read { Same, Changed, Failed };
    // What is in it (nothing, if there is no such file) unless it is as it was when it
    // was read last. Failed: it is there, but cannot be read (try again next time).
    Read read(std::string &text);
    // Reads it again next time, whether it changed or not.
    void forget() { read_ = false; }
    // In one go: no application reads half of it.
    bool write(const std::string &text);

private:
    std::string path_;
    bool read_ = false;
    std::filesystem::file_time_type time_{};
    uintmax_t size_ = 0;
};

} // namespace aster
