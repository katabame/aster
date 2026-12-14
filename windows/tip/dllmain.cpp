#include "common.h"
#include "dll.h"
#include "textservice.h"

#include <atomic>
#include <new>

namespace aster::win {

HINSTANCE g_module = nullptr;

namespace {

std::atomic<long> g_refs{0};

class ClassFactory final : public IClassFactory {
public:
    STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) {
            return E_INVALIDARG;
        }
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IClassFactory)) {
            *ppv = static_cast<IClassFactory *>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    // A static object: lifetime is tied to the DLL.
    STDMETHODIMP_(ULONG) AddRef() override {
        dllAddRef();
        return 2;
    }
    STDMETHODIMP_(ULONG) Release() override {
        dllRelease();
        return 1;
    }
    STDMETHODIMP CreateInstance(IUnknown *outer, REFIID riid, void **ppv) override {
        if (!ppv) {
            return E_INVALIDARG;
        }
        *ppv = nullptr;
        if (outer) {
            return CLASS_E_NOAGGREGATION;
        }
        auto *service = new (std::nothrow) TextService();
        if (!service) {
            return E_OUTOFMEMORY;
        }
        const HRESULT hr = service->QueryInterface(riid, ppv);
        service->Release();
        return hr;
    }
    STDMETHODIMP LockServer(BOOL lock) override {
        lock ? dllAddRef() : dllRelease();
        return S_OK;
    }
};

ClassFactory g_factory;

} // namespace

void dllAddRef() { ++g_refs; }
void dllRelease() { --g_refs; }

} // namespace aster::win

using namespace aster::win;

extern "C" BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void **ppv) {
    if (!ppv) {
        return E_INVALIDARG;
    }
    *ppv = nullptr;
    if (!IsEqualCLSID(clsid, kClsid)) {
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    return g_factory.QueryInterface(riid, ppv);
}

STDAPI DllCanUnloadNow() { return g_refs == 0 ? S_OK : S_FALSE; }

STDAPI DllRegisterServer() {
    const HRESULT hr = registerServer();
    if (FAILED(hr)) {
        unregisterServer();
    }
    return hr;
}

STDAPI DllUnregisterServer() { return unregisterServer(); }
