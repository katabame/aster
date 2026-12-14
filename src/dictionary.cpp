#include "dictionary.h"

#include <charconv>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace aster {

Dictionary::~Dictionary() { unload(); }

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

std::vector<Dictionary::Entry> Dictionary::lookup(std::string_view reading, size_t limit) const {
    std::vector<Entry> out;
    if (!data_ || reading.empty()) {
        return out;
    }
    // Binary search over byte offsets for the first line whose reading is
    // not less than `reading`.
    size_t lo = 0, hi = size_;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const size_t begin = lineStart(mid);
        if (readingAt(begin) < reading) {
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
    for (size_t pos = lo; pos < size_ && out.size() < limit;) {
        size_t end = pos;
        while (end < size_ && data_[end] != '\n') {
            ++end;
        }
        const std::string_view line(data_ + pos, end - pos);
        pos = end + 1;
        const size_t t1 = line.find('\t');
        if (t1 == std::string_view::npos || line.substr(0, t1) != reading) {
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
        }
        if (!e.word.empty()) {
            out.push_back(std::move(e));
        }
    }
    return out;
}

} // namespace aster
