#include "cpushare.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <thread>

#ifdef __linux__
#include <sched.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace aster {

int cpuCount() {
#ifdef __linux__
    cpu_set_t set; // (it may be kept to some of them)
    if (sched_getaffinity(0, sizeof(set), &set) == 0) {
        return std::max(CPU_COUNT(&set), 1);
    }
#endif
    return std::max(static_cast<int>(std::thread::hardware_concurrency()), 1);
}

int threadsBeside(int others, int cpus, int most) {
    if (others < 0) {
        return most;
    }
    const int least = std::min(most, std::max(most / 2, 2));
    return std::clamp(cpus - others, least, most);
}

int othersIn(const std::string &loadavg) {
    // "0.42 0.36 0.30 2/2722 1295308": 2 run or wait for a CPU, this one too.
    std::istringstream in(loadavg);
    std::string word;
    for (int i = 0; i < 4; ++i) {
        if (!(in >> word)) {
            return -1;
        }
    }
    return std::max(std::atoi(word.c_str()) - 1, 0);
}

#ifdef __linux__

int othersRunning() {
    std::ifstream in("/proc/loadavg");
    std::string line;
    std::getline(in, line);
    return othersIn(line);
}

bool askForShortSlices() {
    struct { // sched_attr of the kernel (only new C libraries have it)
        uint32_t size;
        uint32_t policy;
        uint64_t flags;
        int32_t nice;
        uint32_t priority;
        uint64_t runtime; // in ns; for a usual thread, its slice (Linux 6.12)
        uint64_t deadline;
        uint64_t period;
    } attr{};
    if (syscall(SYS_sched_getattr, 0, &attr, sizeof(attr), 0) != 0 || attr.policy != 0) {
        return false; // (not a usual thread: SCHED_FIFO, say)
    }
    attr.size = sizeof(attr);
    attr.runtime = 100'000; // the shortest there is
    return syscall(SYS_sched_setattr, 0, &attr, 0) == 0;
}

#else

// (On Windows the server has a priority above the usual one instead.)
int othersRunning() { return -1; }

bool askForShortSlices() { return false; }

#endif

} // namespace aster
