#pragma once

#include "update.h"

#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QString>
#include <QTextBrowser>
#include <QWidget>

#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace aster {

// How a system gets a new version.
struct UpdateWay {
    QString text;    // what to do, with a link where there is one
    QString command; // to be run in a terminal (empty: none)
};
// `system`: as discord::currentSystem() calls it. `root`: before the paths (for tests).
UpdateWay updateWay(const std::string &system, const std::string &root = {});

// Whether there is a new version, how to get it, and the release notes.
class UpdatesPage : public QWidget {
public:
    // `source`: where to ask. `way`: of this system.
    UpdatesPage(update::Source source, const UpdateWay &way, QWidget *parent = nullptr);
    ~UpdatesPage() override;

    // It is shown. `look`: for new versions, unless they are known.
    void open(bool look);

private:
    void look();
    void found(std::optional<std::vector<update::Release>> releases);
    void tell(); // what is known, and what can be done
    void showNotes();

    const update::Source source_;
    QLabel *status_;
    QPushButton *look_;
    QWidget *way_; // shown when there is a new version
    QComboBox *list_;
    QPushButton *page_;
    QTextBrowser *notes_;
    std::vector<update::Release> releases_; // as listed, the newest first
    bool looking_ = false;
    bool notReached_ = false;
    std::unique_ptr<update::Fetcher> fetcher_;
    std::thread thread_;
};

} // namespace aster
