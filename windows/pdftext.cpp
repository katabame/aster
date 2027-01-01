// The text of a PDF on Windows: by the filter that its search has for them (Windows comes with one;
// a PDF program may have put its own there).

#include "documents.h"
#include "utf8.h"

#include <windows.h>
#include <filter.h>
#include <filterr.h>

#include <iterator>
#include <string>

namespace aster {

std::optional<std::string> pdfText(const std::filesystem::path &path) {
    constexpr size_t kMost = 64u << 20;      // characters
    constexpr int kMostChunks = 1'000'000;
    const HMODULE query = LoadLibraryExW(L"query.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    using Load = HRESULT(STDAPICALLTYPE *)(PCWSTR, IUnknown *, void **);
    const auto load = query ? reinterpret_cast<Load>(reinterpret_cast<void *>(GetProcAddress(query, "LoadIFilter")))
                            : nullptr;
    IFilter *filter = nullptr;
    if (!load || FAILED(load(path.c_str(), nullptr, reinterpret_cast<void **>(&filter))) || !filter) {
        return std::nullopt;
    }
    std::wstring text;
    ULONG found = 0;
    bool good = SUCCEEDED(filter->Init(IFILTER_INIT_CANON_PARAGRAPHS | IFILTER_INIT_CANON_SPACES |
                                           IFILTER_INIT_APPLY_INDEX_ATTRIBUTES,
                                       0, nullptr, &found));
    for (int i = 0; good && i < kMostChunks && text.size() < kMost; ++i) {
        STAT_CHUNK chunk{};
        const HRESULT next = filter->GetChunk(&chunk);
        if (next == FILTER_E_EMBEDDING_UNAVAILABLE || next == FILTER_E_LINK_UNAVAILABLE) {
            continue;
        }
        if (FAILED(next)) {
            good = next == FILTER_E_END_OF_CHUNKS;
            break;
        }
        if ((chunk.flags & CHUNK_TEXT) == 0) {
            continue;
        }
        if (chunk.breakType != CHUNK_NO_BREAK && !text.empty()) {
            text += chunk.breakType == CHUNK_EOW ? L' ' : L'\n';
        }
        wchar_t piece[4096];
        for (;;) {
            ULONG size = static_cast<ULONG>(std::size(piece) - 1);
            const HRESULT got = filter->GetText(&size, piece);
            if (FAILED(got) || size > std::size(piece)) {
                break; // (no more of this one)
            }
            text.append(piece, size);
            if (got == FILTER_S_LAST_TEXT) {
                break;
            }
        }
    }
    filter->Release();
    if (!good || text.empty()) {
        return std::nullopt;
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
                                         nullptr, nullptr);
    std::string out(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}

} // namespace aster
