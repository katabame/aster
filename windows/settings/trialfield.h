#pragma once

#include "pipebackend.h"
#include "sessionsettings.h"
#include "trial.h"

#include <windows.h>

#include <functional>
#include <memory>
#include <string>

namespace aster::win {

// The field to try the settings in (Trial): a control that the keys of the window go to as they
// are. aster-server converts, with the settings that were saved.
class TrialField {
public:
    // Makes the settings of a session of those in the window.
    using Config = std::function<void(SessionConfig &)>;
    TrialField(HWND owner, int id, HFONT font, int dpi, RECT place, Config config);
    ~TrialField();
    TrialField(const TrialField &) = delete;
    TrialField &operator=(const TrialField &) = delete;
    void reload(); // the settings are others
    HWND hwnd() const { return hwnd_; }

private:
    static LRESULT CALLBACK proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR,
                                 DWORD_PTR data);
    void start();
    bool wants(WPARAM vk) const;
    void paint(HDC dc) const;
    std::wstring shown() const; // for tests, and for those who have it read out

    HWND hwnd_ = nullptr;
    HFONT font_, large_ = nullptr;
    int dpi_;
    Config config_;
    std::unique_ptr<PipeBackend> backend_;
    std::unique_ptr<Trial> trial_;
};

// Where the data is that comes with Aster: an environment variable, or the file next to the
// program.
std::string dataFileHere(const wchar_t *variable, const wchar_t *name);

} // namespace aster::win
