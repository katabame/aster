#pragma once

#include "diagnosis.h"

#include <QLabel>
#include <QPlainTextEdit>
#include <QWidget>

#include <functional>
#include <string>
#include <vector>

namespace aster {

// What Fcitx needs to use Aster. `config`: the folder with its settings, `addons`: those where
// its addons may be, `running`: whether it is.
std::vector<Finding> diagnoseFcitx(const std::string &config, const std::vector<std::string> &addons,
                                   bool running);
// Those folders of this system.
std::vector<std::string> fcitxAddonFolders();
bool fcitxRuns();

// Whether Aster has what it needs, as a text to be copied into a report.
class DiagnosisPage : public QWidget {
public:
    // `more`: what else there is to tell, before the rest.
    DiagnosisPage(Installed what, std::function<std::vector<Finding>()> more,
                  QWidget *parent = nullptr);
    void load(); // looks at all of it

private:
    const Installed what_;
    const std::function<std::vector<Finding>()> more_;
    QLabel *summary_;
    QPlainTextEdit *report_;
};

} // namespace aster
