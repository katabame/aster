#include "updatespage.h"

#include "common.h"
#include "ids.h"
#include "modal.h"
#include "usage.h"

#include <commctrl.h>
#include <shellapi.h>

#include <utility>

namespace aster::win {

namespace {

constexpr UINT kTickMs = 100;
constexpr int kSteps = 1000; // of the progress bar

std::wstring megabytes(uint64_t bytes) { return std::to_wstring((bytes + 500'000) / 1'000'000); }

std::wstring current() { return widen(update::currentVersion()); }

} // namespace

UpdatesPage::UpdatesPage(HWND window, update::Source source, std::function<bool()> installed)
    : window_(window), installed_(std::move(installed)),
      updater_(std::move(source), localDirectory() + L"\\update") {}

void UpdatesPage::attach(HFONT font, int dpi) {
    if (HWND notes = item(kIdReleaseNotes)) {
        notes_.attach(notes, font, dpi);
    }
    SendMessageW(item(kIdUpdateProgress), PBM_SETRANGE32, 0, kSteps);
    show();
}

void UpdatesPage::open(bool look) {
    if (look && releases_.empty() && !updater_.busy()) {
        updater_.look();
        wait();
    }
    show();
}

void UpdatesPage::lookAgain() {
    const auto stage = updater_.status().stage;
    if (!updater_.busy() && stage != Updater::Stage::Done && stage != Updater::Stage::DoneOnRestart) {
        updater_.look();
        wait();
        show();
    }
}

void UpdatesPage::wait() {
    seen_ = Updater::Stage::Idle; // (it may end as before, and before the first tick)
    SetTimer(window_, kUpdatesTimer, kTickMs, nullptr);
}

void UpdatesPage::command(int id, int code) {
    if (id == kIdReleases && code == CBN_SELCHANGE) {
        showNotes();
    } else if (id == kIdReleasePage) {
        const auto *release = chosen();
        ShellExecuteW(window_, L"open",
                      release ? widen(release->url).c_str() : L"https://github.com/katabame/aster/releases",
                      nullptr, nullptr, SW_SHOWNORMAL);
    } else if (id == kIdUpdate) {
        const auto *release = newer();
        if (action_ == Action::Stop) {
            updater_.stop();
        } else if (action_ == Action::Install && release && release->installer) {
            updater_.install(*release->installer);
            wait();
        } else if (action_ == Action::Look) {
            updater_.look();
            wait();
        }
        show();
    }
}

void UpdatesPage::tick() {
    if (!updater_.busy()) {
        KillTimer(window_, kUpdatesTimer);
    }
    if (const auto stage = updater_.status().stage; stage != seen_) {
        seen_ = stage;
        if (stage == Updater::Stage::Looked) {
            listReleases();
        } else if (stage == Updater::Stage::Done && installed_()) {
            return; // (the window closes)
        }
    }
    show();
}

const update::Release *UpdatesPage::newer() const {
    return !releases_.empty() &&
                   update::compareVersions(releases_.front().version, update::currentVersion()) > 0
               ? &releases_.front()
               : nullptr;
}

const update::Release *UpdatesPage::chosen() const {
    const LRESULT row = SendMessageW(item(kIdReleases), CB_GETCURSEL, 0, 0);
    return row >= 0 && static_cast<size_t>(row) < releases_.size() ? &releases_[static_cast<size_t>(row)]
                                                                   : nullptr;
}

void UpdatesPage::listReleases() {
    releases_ = updater_.releases();
    HWND list = item(kIdReleases);
    SendMessageW(list, CB_RESETCONTENT, 0, 0);
    for (const auto &release : releases_) {
        const int age = update::compareVersions(release.version, update::currentVersion());
        std::wstring text = widen(release.version);
        if (release.day != std::chrono::sys_days()) {
            text += L"　" + widen(longDate(release.day));
        }
        text += age > 0 ? L"　新しい版" : age == 0 ? L"　今の版" : L"";
        SendMessageW(list, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
    }
    SendMessageW(list, CB_SETCURSEL, 0, 0);
    showNotes();
}

void UpdatesPage::showNotes() {
    if (const auto *release = chosen(); release && item(kIdReleaseNotes)) {
        notes_.show(readNotes(release->notes));
    }
}

// What became of an update.
std::wstring UpdatesPage::ended(const Updater::Status &status) const {
    using Stage = Updater::Stage;
    const std::wstring code = std::to_wstring(status.code);
    const std::wstring otherwise = L"「ブラウザーで開く」から、これまでの方法で更新できます。";
    switch (status.stage) {
    case Stage::Done:
        return L"更新しました。変えた設定を保存できるように、この画面はそのまま残しています。閉じて開き直すと、"
               L"新しい版の画面になります。";
    case Stage::DoneOnRestart: return L"更新しました。Windows を再起動すると、新しい版になります。";
    case Stage::Stopped: return L"ダウンロードを中止しました。";
    case Stage::Refused: return L"許可されなかったので、更新していません。";
    case Stage::NotFetched:
        return L"ダウンロードできませんでした。ネットワークの接続を確かめて、もう一度試してください。";
    case Stage::NotSaved:
        return L"ダウンロードしたファイルを保存できません（エラー " + code + L"）。ディスクの空きを確かめてください。";
    case Stage::Wrong:
        return L"ダウンロードしたファイルが GitHub にあるものと違うので、使わずに消しました。もう一度試してください。";
    case Stage::NotStarted:
        return L"インストーラを起動できません（エラー " + code +
               L"）。セキュリティの設定が止めていることがあります。" + otherwise;
    case Stage::Failed: return L"インストールできませんでした（コード " + code + L"）。" + otherwise;
    default: return {};
    }
}

void UpdatesPage::show() {
    using Stage = Updater::Stage;
    const auto status = updater_.status();
    const auto *release = newer();
    std::wstring text, button = L"GitHub で確かめる(&U)";
    action_ = Action::Look;
    if (status.stage == Stage::Looking) {
        text = L"新しい版があるか、GitHub で確かめています…";
        action_ = Action::None;
    } else if (status.stage == Stage::Fetching && release && release->installer) {
        text = L"Aster " + widen(release->version) + L" をダウンロードしています… " + megabytes(status.fetched) +
               L" / " + megabytes(release->installer->size) + L" MB";
        button = L"中止(&U)";
        action_ = Action::Stop;
    } else if (status.stage == Stage::Installing) {
        text = L"インストールしています…\nWindows が変更の許可を求めたら、「はい」を選んでください。";
        button = L"更新中";
        action_ = Action::None;
    } else if (status.stage == Stage::Done || status.stage == Stage::DoneOnRestart) {
        text = ended(status);
        button = L"更新済み";
        action_ = Action::None;
    } else if (release) {
        text = ended(status);
        if (text.empty()) {
            text = L"新しい版 " + widen(release->version) + L" があります（今の版は " + current() + L"）。";
            text += release->installer
                        ? L"\nダウンロードは " + megabytes(release->installer->size) + L" MB。再起動は要りません。"
                        : L"\nインストーラは準備中です。数分後に、もう一度確かめてください。";
        }
        if (release->installer) {
            button = widen(release->version) + L" に更新する(&U)";
            action_ = Action::Install;
        }
    } else if (!releases_.empty()) {
        text = L"Aster " + current() + L" は最新です。";
    } else if (status.stage == Stage::NotReached) {
        text = L"今の版は " + current() + L" です。\nGitHub に問い合わせられませんでした。ネットワークの接続を"
               L"確かめて、もう一度試してください。";
    } else {
        text = L"今の版は " + current() + L" です。";
    }
    if (std::exchange(told_, text) != text) {
        SetWindowTextW(item(kIdUpdateStatus), text.c_str());
        InvalidateRect(item(kIdUpdateStatus), nullptr, TRUE);
    }
    HWND act = item(kIdUpdate);
    if (textOf(act) != button) {
        SetWindowTextW(act, button.c_str());
        // (The shield of what asks for the rights of an administrator.)
        SendMessageW(act, BCM_SETSHIELD, 0, action_ == Action::Install);
    }
    if ((action_ != Action::None) != (IsWindowEnabled(act) != FALSE)) {
        const bool focused = GetFocus() == act;
        EnableWindow(act, action_ != Action::None);
        if (focused && action_ == Action::None) { // (or the keys would go nowhere)
            SetFocus(item(kIdReleasePage));
        }
    }
    const bool fetching = status.stage == Stage::Fetching && release && release->installer;
    HWND bar = item(kIdUpdateProgress);
    if (fetching) {
        SendMessageW(bar, PBM_SETPOS,
                     static_cast<WPARAM>(status.fetched * kSteps / release->installer->size), 0);
    }
    // (Only while the page is shown: its label tells.)
    ShowWindow(bar, fetching && IsWindowVisible(item(kIdUpdateStatus)) ? SW_SHOW : SW_HIDE);
    EnableWindow(item(kIdReleases), !releases_.empty());
}

} // namespace aster::win
