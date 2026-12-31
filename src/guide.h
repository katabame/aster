#pragma once

#include "sessionsettings.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace aster {

// The first settings, one subject after the other, with something to try each in: what the
// windows for it show in both settings programs.
struct GuideOption {
    std::string label;
    // The settings when it is chosen, by their names. (For a check box, those when it is not
    // are the defaults, "".)
    std::vector<std::pair<std::string, std::string>> settings;
};
struct GuideTopic {
    std::string title;
    std::string text;
    std::vector<GuideOption> options;
    bool one = false;   // one of them is chosen; else any of them
    std::string sample; // to type (none: there is nothing to try)
};
const std::vector<GuideTopic> &guideTopics();

// What is chosen in the guide, over the settings there are.
class Guide {
public:
    explicit Guide(SettingValue now) : now_(std::move(now)) {}

    const GuideTopic &topic() const { return guideTopics()[at_]; }
    size_t at() const { return at_; }
    bool isLast() const { return at_ + 1 == guideTopics().size(); }
    void go(bool forward);

    // Whether an option is chosen.
    bool isChosen(size_t option) const;
    void choose(size_t option, bool on);
    // A setting as it is with all that is chosen.
    std::string value(const std::string &key) const;
    // Those that are others than before.
    std::map<std::string, std::string> changes() const;

private:
    bool has(const std::string &key, const std::string &wanted) const;

    SettingValue now_;
    std::map<std::string, std::string> chosen_;
    size_t at_ = 0;
};

} // namespace aster
