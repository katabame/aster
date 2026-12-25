#pragma once

#include <string>

namespace aster {

// What became of running the model on the GPU, kept in a small file: the
// settings window shows it, and a driver that takes the program down with it
// is not tried again at every start.
struct GpuState {
    enum class Kind {
        None,   // not tried yet
        Trying, // being tried, or it went down while trying
        Gpu,    // runs on the GPU; detail: its name
        Cpu,    // runs on the CPU; detail: why
    };
    Kind kind = Kind::None;
    std::string detail;

    bool operator==(const GpuState &) const = default;

    // The last time it ended badly: do not try again.
    bool unsafe() const;
};

// Why the model runs on the CPU although the GPU is wanted.
inline constexpr const char *kGpuCrashed = "crashed";      // it went down on the GPU
inline constexpr const char *kGpuNotFound = "no-device";   // none llama.cpp can use
inline constexpr const char *kGpuFailed = "failed";        // did not load, or converts wrongly
inline constexpr const char *kGpuUnknown = "unknown";      // the state could not be kept

GpuState readGpuState(const std::string &path);
// Written through to the disk: the machine may go down next.
bool writeGpuState(const std::string &path, const GpuState &state);
// What the settings windows say about it.
std::string gpuStateText(const GpuState &state);

} // namespace aster
