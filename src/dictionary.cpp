#include "dictionary.h"

#include "utf8.h"

#include <algorithm>
#include <charconv>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace aster {

Dictionary::~Dictionary() { unload(); }

#ifdef _WIN32
void Dictionary::unload() {
    if (data_) {
        UnmapViewOfFile(data_);
        data_ = nullptr;
        size_ = 0;
    }
    if (mapping_) {
        CloseHandle(mapping_);
        mapping_ = nullptr;
    }
}

bool Dictionary::load(const std::string &path) {
    unload();
    HANDLE file = CreateFileW(pathFromUtf8(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0) {
        CloseHandle(file);
        return false;
    }
    mapping_ = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    CloseHandle(file);
    if (!mapping_) {
        return false;
    }
    data_ = static_cast<const char *>(MapViewOfFile(mapping_, FILE_MAP_READ, 0, 0, 0));
    if (!data_) {
        unload();
        return false;
    }
    size_ = static_cast<size_t>(size.QuadPart);
    return true;
}
#else
void Dictionary::unload() {
    if (data_) {
        munmap(const_cast<char *>(data_), size_);
        data_ = nullptr;
        size_ = 0;
    }
}

bool Dictionary::load(const std::string &path) {
    unload();
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    struct stat st {};
    if (fstat(fd, &st) != 0 || st.st_size <= 0) {
        close(fd);
        return false;
    }
    void *p = mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) {
        return false;
    }
    data_ = static_cast<const char *>(p);
    size_ = static_cast<size_t>(st.st_size);
    return true;
}
#endif

size_t Dictionary::lineStart(size_t pos) const {
    while (pos > 0 && data_[pos - 1] != '\n') {
        --pos;
    }
    return pos;
}

std::string_view Dictionary::readingAt(size_t begin) const {
    size_t end = begin;
    while (end < size_ && data_[end] != '\t' && data_[end] != '\n') {
        ++end;
    }
    return {data_ + begin, end - begin};
}

size_t Dictionary::columns() const {
    if (!data_ || size_ == 0) {
        return 0;
    }
    size_t n = 1;
    for (size_t i = 0; i < size_ && data_[i] != '\n'; ++i) {
        n += data_[i] == '\t';
    }
    return n;
}

std::vector<Dictionary::Entry> Dictionary::lookup(std::string_view reading, size_t limit) const {
    std::vector<Entry> out;
    if (!data_ || reading.empty() || limit == 0) {
        return out;
    }
    forEachStartingWith(reading, [&](std::string_view at, Entry &&e) {
        if (at != reading) {
            return false;
        }
        if (!e.word.empty()) {
            out.push_back(std::move(e));
        }
        return out.size() < limit;
    });
    return out;
}

void Dictionary::forEachStartingWith(
    std::string_view prefix, const std::function<bool(std::string_view, Entry &&)> &each) const {
    if (!data_ || prefix.empty()) {
        return;
    }
    // Binary search over byte offsets for the first line whose reading is
    // not less than `prefix`.
    size_t lo = 0, hi = size_;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const size_t begin = lineStart(mid);
        if (readingAt(begin) < prefix) {
            // Continue after this line.
            size_t next = begin;
            while (next < size_ && data_[next] != '\n') {
                ++next;
            }
            lo = next + 1;
        } else {
            hi = begin;
        }
    }
    for (size_t pos = lo; pos < size_;) {
        size_t end = pos;
        while (end < size_ && data_[end] != '\n') {
            ++end;
        }
        std::string_view line(data_ + pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1); // a file with CRLF line ends
        }
        const size_t t1 = line.find('\t');
        if (t1 == std::string_view::npos || line.compare(0, prefix.size(), prefix) != 0 ||
            t1 < prefix.size()) {
            break;
        }
        const size_t t2 = line.find('\t', t1 + 1);
        Entry e;
        e.word = std::string(line.substr(t1 + 1, t2 == std::string_view::npos
                                                     ? std::string_view::npos
                                                     : t2 - t1 - 1));
        if (t2 != std::string_view::npos) {
            const auto cost = line.substr(t2 + 1);
            std::from_chars(cost.data(), cost.data() + cost.size(), e.cost);
            if (const size_t t3 = line.find('\t', t2 + 1); t3 != std::string_view::npos) {
                e.extra = std::string(line.substr(t3 + 1));
            }
        }
        if (!each(line.substr(0, t1), std::move(e))) {
            break;
        }
    }
}

void Dictionary::forEach(const std::function<void(std::string_view, std::string_view,
                                                  std::string_view)> &each) const {
    const std::string_view all(data_ ? data_ : "", data_ ? size_ : 0);
    for (size_t pos = 0; pos < all.size();) {
        const size_t end = std::min(all.find('\n', pos), all.size());
        std::string_view line = all.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        const size_t t1 = line.find('\t');
        if (t1 == std::string_view::npos) {
            continue;
        }
        const size_t t2 = std::min(line.find('\t', t1 + 1), line.size());
        each(line.substr(0, t1), line.substr(t1 + 1, t2 - t1 - 1),
             t2 < line.size() ? line.substr(t2 + 1) : std::string_view());
    }
}

} // namespace aster
