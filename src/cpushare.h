#pragma once

#include <string>

namespace aster {

// The threads that run the model wait for each other after every step. Where one
// of them has to share its CPU with another program, all of them wait until it
// is on again: while the computer compiled something, a conversion with as many
// threads as usual took more than ten seconds.

// The CPUs that this program may use.
int cpuCount();

// How many threads to use where `others` threads of other programs want a CPU,
// of `cpus`: not more than are free, but at least half of `most`, the number for
// a computer that does nothing else.
int threadsBeside(int others, int cpus, int most);

// How many threads other than this one want a CPU now (-1: not known).
int othersRunning();
int othersIn(const std::string &loadavg); // as Linux tells it (/proc/loadavg)

// Asks the system to give this thread, and those it starts, a CPU in short
// slices: so they get on soon where they have to share one. False: it cannot.
bool askForShortSlices();

} // namespace aster
