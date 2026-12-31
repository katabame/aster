#pragma once

#include <windows.h>

#include <memory>
#include <string>
#include <vector>

namespace aster::win {

// Has programs that read the screen out (Narrator, NVDA) know what is in the candidate window,
// through UI Automation: a list, whose selected candidate they are told of.
class CandidateAccess {
public:
    struct Item {
        std::wstring name; // what is read: the candidate, and what is said of it
        RECT place{};      // in the window
        bool selected = false;
    };
    CandidateAccess();
    ~CandidateAccess();
    CandidateAccess(const CandidateAccess &) = delete;
    CandidateAccess &operator=(const CandidateAccess &) = delete;

    // The window shows these now.
    void show(HWND window, std::wstring name, std::vector<Item> items);
    void hide();
    // WM_GETOBJECT. False: it is for somebody else.
    bool answer(HWND window, WPARAM wParam, LPARAM lParam, LRESULT &result);
    // The window goes away.
    void destroy();

    struct State;

private:
    std::shared_ptr<State> state_;
};

} // namespace aster::win
