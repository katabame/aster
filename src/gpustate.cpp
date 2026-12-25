#include "gpustate.h"

#include "utf8.h"

#include <cstdio>
#include <fstream>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace aster {

bool GpuState::unsafe() const {
    return kind == Kind::Trying || (kind == Kind::Cpu && detail == kGpuCrashed);
}

GpuState readGpuState(const std::string &path) {
    std::ifstream in(pathFromUtf8(path), std::ios::binary);
    std::string line;
    std::getline(in, line);
    while (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    const size_t tab = line.find('\t');
    const std::string kind = line.substr(0, tab);
    const std::string detail = tab == std::string::npos ? std::string() : line.substr(tab + 1);
    if (kind == "trying") {
        return {GpuState::Kind::Trying, {}};
    }
    if (kind == "gpu") {
        return {GpuState::Kind::Gpu, detail};
    }
    if (kind == "cpu") {
        return {GpuState::Kind::Cpu, detail};
    }
    return {};
}

bool writeGpuState(const std::string &path, const GpuState &state) {
    std::string line;
    switch (state.kind) {
    case GpuState::Kind::None: break;
    case GpuState::Kind::Trying: line = "trying\n"; break;
    case GpuState::Kind::Gpu: line = "gpu\t" + state.detail + "\n"; break;
    case GpuState::Kind::Cpu: line = "cpu\t" + state.detail + "\n"; break;
    }
#ifdef _WIN32
    std::FILE *file = _wfopen(pathFromUtf8(path).c_str(), L"wb");
#else
    std::FILE *file = std::fopen(path.c_str(), "wb");
#endif
    if (!file) {
        return false;
    }
    bool ok = std::fwrite(line.data(), 1, line.size(), file) == line.size();
    ok = std::fflush(file) == 0 && ok;
#ifdef _WIN32
    ok = _commit(_fileno(file)) == 0 && ok;
#else
    ok = fsync(fileno(file)) == 0 && ok;
#endif
    return std::fclose(file) == 0 && ok;
}

std::string gpuStateText(const GpuState &state) {
    switch (state.kind) {
    case GpuState::Kind::None: break;
    case GpuState::Kind::Trying: return "GPU を試しています...";
    case GpuState::Kind::Gpu: return "GPU で動いています: " + state.detail;
    case GpuState::Kind::Cpu:
        return "CPU で動いています。" +
               std::string(state.detail == kGpuCrashed
                               ? "GPU を使っている間に止まったためです。もう一度試すには、"
                                 "いったん無効にして適用し、有効に戻します。"
                           : state.detail == kGpuNotFound ? "Vulkan で使える GPU が見つかりません。"
                                                          : "GPU で正しく動きませんでした。");
    }
    return "次に入力を始めたときに GPU を試します。";
}

} // namespace aster
