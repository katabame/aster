// The text of a PDF on Windows: by the filter that its search has for them (Windows comes with one;
// a PDF program may have put its own there).

#include "documents.h"
#include "utf8.h"

#include <windows.h>
#include <filter.h>
#include <filterr.h>
#include <objbase.h>
#include <objidl.h>
#include <propsys.h>

#include <iterator>
#include <string>

namespace aster {

namespace {

constexpr GUID kFilterId = {0x89bcb740, 0x6119, 0x101a, {0xbc, 0xb7, 0x00, 0xdd, 0x01, 0x06, 0x55, 0xaf}};
constexpr GUID kPersistStreamId = {0x00000109, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
constexpr GUID kWithStreamId = {0xb824b49d, 0x22ac, 0x4161, {0xac, 0x8a, 0x99, 0x16, 0xe8, 0xfa, 0x3f, 0x7f}};

template <typename Function> Function systemFunction(const wchar_t *library, const char *name) {
    const HMODULE module = LoadLibraryExW(library, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return module ? reinterpret_cast<Function>(reinterpret_cast<void *>(GetProcAddress(module, name))) : nullptr;
}

// As the system finds and loads it.
IFilter *loadedFilter(const std::filesystem::path &path) {
    using Load = HRESULT(STDAPICALLTYPE *)(PCWSTR, IUnknown *, void **);
    static const auto load = systemFunction<Load>(L"query.dll", "LoadIFilter");
    IFilter *filter = nullptr;
    return load && SUCCEEDED(load(path.c_str(), nullptr, reinterpret_cast<void **>(&filter))) ? filter : nullptr;
}

std::wstring registered(const std::wstring &key) {
    wchar_t value[64] = {};
    DWORD size = sizeof(value);
    return RegGetValueW(HKEY_CLASSES_ROOT, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS
               ? value
               : L"";
}

// The one that is registered, with the file as a stream: that is how the search gives files to
// them, and what every filter has to take (the name of a file is not).
IFilter *registeredFilter(const std::filesystem::path &path) {
    const std::wstring handler = registered(L".pdf\\PersistentHandler");
    const std::wstring name = handler.empty() ? L""
                                              : registered(L"CLSID\\" + handler +
                                                           L"\\PersistentAddinsRegistered\\{89BCB740-6119-101A-BCB7-00DD010655AF}");
    using Open = HRESULT(STDAPICALLTYPE *)(PCWSTR, DWORD, DWORD, BOOL, IStream *, IStream **);
    static const auto open = systemFunction<Open>(L"shlwapi.dll", "SHCreateStreamOnFileEx");
    CLSID id{};
    IFilter *filter = nullptr;
    IStream *stream = nullptr;
    if (name.empty() || !open || FAILED(CLSIDFromString(name.c_str(), &id)) ||
        FAILED(CoCreateInstance(id, nullptr, CLSCTX_INPROC_SERVER, kFilterId, reinterpret_cast<void **>(&filter)))) {
        return nullptr;
    }
    bool given = false;
    if (SUCCEEDED(open(path.c_str(), STGM_READ | STGM_SHARE_DENY_WRITE, 0, FALSE, nullptr, &stream))) {
        IInitializeWithStream *begin = nullptr;
        IPersistStream *persistent = nullptr;
        if (SUCCEEDED(filter->QueryInterface(kWithStreamId, reinterpret_cast<void **>(&begin)))) {
            given = SUCCEEDED(begin->Initialize(stream, STGM_READ));
            begin->Release();
        } else if (SUCCEEDED(filter->QueryInterface(kPersistStreamId, reinterpret_cast<void **>(&persistent)))) {
            given = SUCCEEDED(persistent->Load(stream));
            persistent->Release();
        }
        stream->Release();
    }
    if (!given) {
        filter->Release();
        return nullptr;
    }
    return filter;
}

std::optional<std::string> textOf(IFilter *filter) {
    constexpr size_t kMost = 64u << 20; // characters
    constexpr int kMostChunks = 1'000'000;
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
        while (text.size() < kMost) {
            ULONG size = static_cast<ULONG>(std::size(piece) - 1);
            const HRESULT got = filter->GetText(&size, piece);
            if (FAILED(got) || size == 0 || size > std::size(piece)) {
                break; // (no more of this one)
            }
            text.append(piece, size);
            if (got == FILTER_S_LAST_TEXT) {
                break;
            }
        }
    }
    if (!good || text.empty()) {
        return std::nullopt;
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
                                         nullptr, nullptr);
    std::string out(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}

} // namespace

std::optional<std::string> pdfText(const std::filesystem::path &path) {
    for (const auto find : {loadedFilter, registeredFilter}) {
        if (IFilter *filter = find(path)) {
            auto text = textOf(filter);
            filter->Release();
            if (text) {
                return text;
            }
        }
    }
    return std::nullopt;
}

} // namespace aster
