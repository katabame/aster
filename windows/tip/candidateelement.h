#pragma once

#include "comptr.h"
#include "session.h"
#include "tsfcompat.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace aster::win {

// Tells the application of the candidates (ITfUIElementMgr), which may draw them itself: a game
// that fills the screen, or a program that reads them out. Then the window stays away.
class CandidateElement {
public:
    // What an application does with them: chooses one (and commits it), or gives up.
    struct Actions {
        std::function<void(int index)> select;
        std::function<void()> cancel;
    };
    CandidateElement(ITfThreadMgr *manager, Actions actions);
    ~CandidateElement();
    CandidateElement(const CandidateElement &) = delete;
    CandidateElement &operator=(const CandidateElement &) = delete;

    // The candidates that are to be seen now. False: the application draws them.
    bool show(const SessionView &view);
    void hide();
    // The application drew the last ones, and will the next: there is no room for a window.
    bool drawnElsewhere() const { return !shown_; }

private:
    class Element;
    ComPtr<ITfUIElementMgr> elements_;
    ComPtr<ITfThreadMgr> manager_;
    ComPtr<Element> element_;
    Actions actions_;
    DWORD id_ = 0;
    bool begun_ = false;
    bool shown_ = true;
};

} // namespace aster::win
