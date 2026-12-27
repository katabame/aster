#pragma once

#include "releasenotesview.h"
#include "updater.h"

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace aster::win {

// What the page of new versions does: its controls are those of ids.h, in the window.
class UpdatesPage {
public:
    // `installed`: another version is in place now. False: this window stays all the same.
    UpdatesPage(HWND window, update::Source source, std::function<bool()> installed);

    // Its controls are there.
    void attach(HFONT font, int dpi);
    // It is shown. `look`: for new versions, unless they are known.
    void open(bool look);
    // Looks for them again: there is one that this window may not know of.
    void lookAgain();
    void command(int id, int code);
    void notify(const ENLINK &link) const { notes_.notify(link); }
    void tick(); // of kUpdatesTimer, which runs as long as there is something to wait for

private:
    // What the button is for.
    enum class Action { None, Look, Install, Stop };

    HWND item(int id) const { return GetDlgItem(window_, id); }
    void wait();
    void show();
    void listReleases();
    void showNotes();
    const update::Release *chosen() const;
    // The newest version, if it is newer than this one.
    const update::Release *newer() const;
    std::wstring ended(const Updater::Status &status) const;

    const HWND window_;
    const std::function<bool()> installed_;
    Updater updater_;
    ReleaseNotesView notes_;
    std::vector<update::Release> releases_; // as listed
    Action action_ = Action::None;
    std::wstring told_; // in the window
    Updater::Stage seen_ = Updater::Stage::Idle; // at the last tick
};

} // namespace aster::win
