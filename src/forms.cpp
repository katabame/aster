#include "forms.h"

#include <algorithm>
#include <utility>

namespace aster {

namespace {

// (There are no more forms of anything. The file is the user's: it may have any size.)
constexpr size_t kMaxForms = 16;

} // namespace

void Forms::setPath(std::string path) {
    if (file_.setPath(std::move(path))) {
        chosen_.clear();
    }
}

bool Forms::refresh() {
    if (path().empty()) {
        return true;
    }
    std::string text;
    const auto read = file_.read(text);
    if (read == SharedFile::Read::Changed) {
        assign(text);
    }
    return read != SharedFile::Read::Failed;
}

void Forms::assign(std::string_view text) {
    chosen_.clear();
    while (!text.empty()) {
        std::string_view line = text.substr(0, text.find('\n'));
        text.remove_prefix(std::min(text.size(), line.size() + 1));
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        const size_t tab = line.find('\t');
        if (line.empty() || line.front() == '#' || tab == 0 || tab == std::string_view::npos) {
            continue;
        }
        auto &forms = chosen_[std::string(line.substr(0, tab))];
        for (line.remove_prefix(tab + 1); !line.empty() && forms.size() < kMaxForms;) {
            const std::string_view form = line.substr(0, line.find('\t'));
            line.remove_prefix(std::min(line.size(), form.size() + 1));
            if (!form.empty()) {
                forms.emplace_back(form);
            }
        }
    }
}

void Forms::sort(std::vector<Computed> &list) const {
    for (auto first = list.begin(); first != list.end();) {
        const auto last = std::find_if(first, list.end(), [first](const Computed &item) {
            return item.kind != first->kind;
        });
        if (const auto known = chosen_.find(first->kind); known != chosen_.end()) {
            const auto &forms = known->second;
            auto rank = [&forms](const Computed &item) {
                return std::find(forms.begin(), forms.end(), item.form) - forms.begin();
            };
            std::stable_sort(first, last, [&rank](const Computed &a, const Computed &b) {
                return rank(a) < rank(b);
            });
        }
        first = last;
    }
}

bool Forms::wasChosen(std::string_view kind, std::string_view form) const {
    const auto known = chosen_.find(kind);
    return known != chosen_.end() &&
           std::find(known->second.begin(), known->second.end(), form) != known->second.end();
}

void Forms::note(std::string_view kind, std::string_view form) {
    if (kind.empty() || form.empty()) {
        return;
    }
    const bool known = refresh(); // (what was chosen in other applications)
    auto &forms = chosen_[std::string(kind)];
    if (!forms.empty() && forms.front() == form) {
        return;
    }
    forms.erase(std::remove(forms.begin(), forms.end(), form), forms.end());
    forms.emplace(forms.begin(), form);
    if (path().empty() || !known) {
        return; // (writing would lose what is in the file)
    }
    std::string text = "# Aster: how dates and numbers were written (kind<TAB>the forms that "
                       "were chosen, the last one first)\n";
    for (const auto &[name, list] : chosen_) {
        text += name;
        for (const auto &item : list) {
            text += "\t" + item;
        }
        text += "\n";
    }
    file_.write(text);
}

} // namespace aster
