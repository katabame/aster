// COM and TSF registration (regsvr32 aster.dll; the installer does this).

#include "comptr.h"
#include "common.h"
#include "dll.h"
#include "resource.h"

#include "tsfcompat.h"

#include <cstdio>
#include <string>

namespace aster::win {

namespace {

const GUID *const kCategories[] = {
    &kCatTipKeyboard,          // a keyboard input method
    &kCatDisplayAttributeProvider, // underlines the composition
    &kCatImmersiveSupport,     // usable in Store (UWP) apps
    &kCatSystraySupport,       // shows its mode in the taskbar
    &kCatUiElementEnabled,     // tells games of the candidates, which draw them
    &kCatInputModeCompartment, // reports the input mode (あ / A)
};

std::wstring clsidKey() { return L"CLSID\\" + guidString(kClsid); }

std::wstring modulePath() {
    std::wstring path(MAX_PATH, L'\0');
    while (true) {
        const DWORD n = GetModuleFileNameW(g_module, path.data(), static_cast<DWORD>(path.size()));
        if (n < path.size()) {
            path.resize(n);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

bool setValue(HKEY key, const wchar_t *name, const std::wstring &value) {
    return RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE *>(value.c_str()),
                          static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) ==
           ERROR_SUCCESS;
}

HRESULT registerComServer() {
    HKEY clsid = nullptr;
    if (RegCreateKeyExW(HKEY_CLASSES_ROOT, clsidKey().c_str(), 0, nullptr, 0, KEY_WRITE, nullptr,
                        &clsid, nullptr) != ERROR_SUCCESS) {
        return E_ACCESSDENIED;
    }
    bool ok = setValue(clsid, nullptr, kDisplayName);
    HKEY inproc = nullptr;
    if (RegCreateKeyExW(clsid, L"InprocServer32", 0, nullptr, 0, KEY_WRITE, nullptr, &inproc,
                        nullptr) == ERROR_SUCCESS) {
        ok = setValue(inproc, nullptr, modulePath()) && ok;
        ok = setValue(inproc, L"ThreadingModel", L"Apartment") && ok;
        RegCloseKey(inproc);
    } else {
        ok = false;
    }
    RegCloseKey(clsid);
    return ok ? S_OK : E_FAIL;
}

} // namespace

HRESULT registerProfile() {
    const std::wstring icon = modulePath();
    ComPtr<ITfInputProcessorProfileMgr> manager;
    HRESULT hr = CoCreateInstance(kClsidInputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                  __uuidof(ITfInputProcessorProfileMgr), manager.putVoid());
    if (SUCCEEDED(hr)) {
        hr = manager->RegisterProfile(kClsid, kLangId, kProfile, kDisplayName,
                                      static_cast<ULONG>(wcslen(kDisplayName)), icon.c_str(),
                                      static_cast<ULONG>(icon.size()),
                                      static_cast<UINT>(-IDI_ASTER), nullptr, 0, TRUE, 0);
        if (SUCCEEDED(hr)) {
            return hr;
        }
    }
    // The older interface (Windows XP and later; also what Wine implements).
    ComPtr<ITfInputProcessorProfiles> profiles;
    HRESULT hr2 = CoCreateInstance(kClsidInputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                   __uuidof(ITfInputProcessorProfiles), profiles.putVoid());
    if (SUCCEEDED(hr2)) {
        hr2 = profiles->Register(kClsid);
    }
    if (SUCCEEDED(hr2)) {
        hr2 = profiles->AddLanguageProfile(kClsid, kLangId, kProfile, kDisplayName,
                                           static_cast<ULONG>(wcslen(kDisplayName)), icon.c_str(),
                                           static_cast<ULONG>(icon.size()),
                                           static_cast<ULONG>(-IDI_ASTER));
    }
    if (FAILED(hr2)) {
        char message[128];
        snprintf(message, sizeof(message),
                 "registering the profile failed: 0x%08lx, 0x%08lx",
                 static_cast<unsigned long>(hr), static_cast<unsigned long>(hr2));
        log(L"tip", message);
    }
    return hr2;
}

HRESULT registerServer() {
    HRESULT hr = registerComServer();
    if (FAILED(hr)) {
        log(L"tip", "registering the COM server failed (not administrator?)");
        return hr;
    }
    hr = registerProfile();
    if (FAILED(hr)) {
        return hr;
    }
    ComPtr<ITfCategoryMgr> categories;
    hr = CoCreateInstance(kClsidCategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                          __uuidof(ITfCategoryMgr), categories.putVoid());
    if (FAILED(hr)) {
        log(L"tip", "no TSF category manager");
        return hr;
    }
    for (const GUID *category : kCategories) {
        hr = categories->RegisterCategory(kClsid, *category, kClsid);
        if (FAILED(hr)) {
            log(L"tip", "registering a category failed: " + narrow(guidString(*category)));
            return hr;
        }
    }
    return S_OK;
}

HRESULT unregisterServer() {
    ComPtr<ITfCategoryMgr> categories;
    if (SUCCEEDED(CoCreateInstance(kClsidCategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                                   __uuidof(ITfCategoryMgr), categories.putVoid()))) {
        for (const GUID *category : kCategories) {
            categories->UnregisterCategory(kClsid, *category, kClsid);
        }
    }
    ComPtr<ITfInputProcessorProfileMgr> profiles;
    if (SUCCEEDED(CoCreateInstance(kClsidInputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                   __uuidof(ITfInputProcessorProfileMgr), profiles.putVoid()))) {
        profiles->UnregisterProfile(kClsid, kLangId, kProfile, 0);
    }
    ComPtr<ITfInputProcessorProfiles> legacy;
    if (SUCCEEDED(CoCreateInstance(kClsidInputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                   __uuidof(ITfInputProcessorProfiles), legacy.putVoid()))) {
        legacy->Unregister(kClsid);
    }
    RegDeleteTreeW(HKEY_CLASSES_ROOT, clsidKey().c_str());
    return S_OK;
}

} // namespace aster::win
