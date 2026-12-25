#pragma once

#include "usage.h"

#include <windows.h>

#include <vector>

namespace aster::win {

// A control of the settings window: the characters written on each of the days, or how fast,
// as columns. The numbers of a day are told while the mouse is over it. (kUsageGraphClass, in
// ids.h)
void registerUsageGraph();
void showUsage(HWND graph, std::vector<UsageDay> days, UsageMeasure measure);

} // namespace aster::win
