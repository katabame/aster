#include "sharedfile.h"

#include "utf8.h"

#include <chrono>
#include <fstream>
#include <random>
#include <system_error>
#include <utility>

namespace aster {

bool SharedFile::setPath(std::string path) {
    if (path == path_) {
        return false;
    }
    path_ = std::move(path);
    read_ = false;
    return true;
}

SharedFile::Read SharedFile::read(std::string &text) {
    const auto path = pathFromUtf8(path_);
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(path, ec);
    if (ec && ec != std::errc::no_such_file_or_directory) {
        return Read::Failed;
    }
    if (ec) {
        // (Nothing is new if there was none before.)
        const bool same = read_ && size_ == 0 && time_ == std::filesystem::file_time_type{};
        text.clear();
        read_ = true;
        size_ = 0;
        time_ = {};
        return same ? Read::Same : Read::Changed;
    }
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) {
        return Read::Failed;
    }
    // (A file written just now may change again within the same time stamp.)
    const bool recent =
        std::filesystem::file_time_type::clock::now() - time < std::chrono::seconds(5);
    if (read_ && time == time_ && size == size_ && !recent) {
        return Read::Same;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return Read::Failed;
    }
    std::string all(static_cast<size_t>(size), '\0');
    in.read(all.data(), static_cast<std::streamsize>(all.size()));
    all.resize(static_cast<size_t>(in.gcount()));
    if (in.bad()) {
        return Read::Failed;
    }
    text = std::move(all);
    read_ = true;
    time_ = time;
    size_ = size;
    return Read::Changed;
}

bool SharedFile::write(const std::string &text) {
    const std::filesystem::path target = linkTarget(pathFromUtf8(path_));
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    // (Applications may write at the same time: each its own temporary file.)
    std::filesystem::path tmp = target;
    tmp += "." + std::to_string(std::random_device{}()) + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc | std::ios::binary);
        if (!out || !out.write(text.data(), static_cast<std::streamsize>(text.size())) ||
            !out.flush()) {
            out.close();
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }
    if (!replaceFile(tmp, target)) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    forget();
    return true;
}

} // namespace aster
