#include "guidewindow.h"

#include "common.h"
#include "ids.h"
#include "modal.h"
#include "trialfield.h"

#include <memory>
#include <utility>
#include <vector>

namespace aster::win {

namespace {

class GuideWindow : public Modal {
public:
    GuideWindow(HFONT font, int dpi, SettingValue now,
                const std::function<void(const SettingValue &, SessionConfig &)> &config)
        : Modal(font, dpi), guide_(std::move(now)), config_(config) {}

    std::map<std::string, std::string> ask(HWND owner) {
        run(owner, kGuideClass, L"はじめに", 620, 440);
        return std::move(changes_);
    }

private:
    HWND create() override {
        control(L"STATIC", L"", 0, 16, 14, 588, 22, kIdGuideTitle);
        control(L"STATIC", L"", 0, 16, 42, 588, 54, kIdGuideText);
        control(L"STATIC", L"", SS_NOPREFIX, 16, 300, 588, 20, kIdGuideSample);
        trial_ = std::make_unique<TrialField>(
            hwnd_, kIdGuideTrial, font_, dpi_, RECT{px(16), px(324), px(604), px(386)},
            [this](SessionConfig &made) {
                config_([this](const std::string &key) { return guide_.value(key); }, made);
            });
        control(L"BUTTON", L"戻る(&B)", WS_TABSTOP, 250, 400, 92, 28, kIdGuideBack);
        control(L"BUTTON", L"", WS_TABSTOP, 350, 400, 150, 28, kIdGuideNext);
        control(L"BUTTON", L"キャンセル", WS_TABSTOP, 508, 400, 96, 28, IDCANCEL);
        display();
        return item(kIdGuideNext);
    }

    void display() {
        const GuideTopic &topic = guide_.topic();
        for (HWND old : std::exchange(options_, {})) {
            DestroyWindow(old);
        }
        SetWindowTextW(item(kIdGuideTitle),
                       widen(std::to_string(guide_.at() + 1) + ". " + topic.title).c_str());
        SetWindowTextW(item(kIdGuideText), widen(topic.text).c_str());
        for (size_t i = 0; i < topic.options.size(); ++i) {
            const int at = static_cast<int>(i);
            HWND one = control(L"BUTTON", widen(topic.options[i].label),
                               topic.one ? WS_TABSTOP | BS_AUTORADIOBUTTON | (i == 0 ? WS_GROUP : 0)
                                         : WS_TABSTOP | BS_AUTOCHECKBOX,
                               24, 102 + at * 28, 572, 24, kIdGuideOption + at);
            SendMessageW(one, BM_SETCHECK, guide_.isChosen(i) ? BST_CHECKED : BST_UNCHECKED, 0);
            options_.push_back(one);
        }
        SetWindowTextW(item(kIdGuideSample), widen("試しに打つ文: " + topic.sample).c_str());
        for (HWND one : {item(kIdGuideSample), trial_->hwnd()}) {
            ShowWindow(one, topic.sample.empty() ? SW_HIDE : SW_SHOW);
        }
        EnableWindow(item(kIdGuideBack), guide_.at() > 0);
        SetWindowTextW(item(kIdGuideNext), guide_.isLast() ? L"この設定にする(&S)" : L"次へ(&N)");
    }

    void command(int id, int code) override {
        if (id >= kIdGuideOption && id < kIdGuideOption + static_cast<int>(options_.size())) {
            if (code == BN_CLICKED) {
                const auto option = static_cast<size_t>(id - kIdGuideOption);
                guide_.choose(option, SendMessageW(options_[option], BM_GETCHECK, 0, 0) == BST_CHECKED);
                trial_->reload();
            }
            return;
        }
        switch (id) {
        case IDCANCEL: done_ = true; break;
        case kIdGuideBack:
            guide_.go(false);
            display();
            break;
        case kIdGuideNext:
            if (guide_.isLast()) {
                changes_ = guide_.changes();
                done_ = true;
            } else {
                guide_.go(true);
                display();
            }
            break;
        default: break;
        }
    }

    Guide guide_;
    const std::function<void(const SettingValue &, SessionConfig &)> &config_;
    std::unique_ptr<TrialField> trial_;
    std::vector<HWND> options_;
    std::map<std::string, std::string> changes_;
};

} // namespace

std::map<std::string, std::string>
openGuide(HWND owner, HFONT font, int dpi, SettingValue now,
          const std::function<void(const SettingValue &, SessionConfig &)> &config) {
    return GuideWindow(font, dpi, std::move(now), config).ask(owner);
}

} // namespace aster::win
