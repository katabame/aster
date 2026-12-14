#pragma once

#include <windows.h>

namespace aster::win {

extern HINSTANCE g_module;

// Number of live COM objects and server locks (DllCanUnloadNow).
void dllAddRef();
void dllRelease();

HRESULT registerServer();
HRESULT unregisterServer();

} // namespace aster::win
