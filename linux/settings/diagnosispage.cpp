#include "diagnosispage.h"

#include "common.h"
#include "utf8.h"

#include <QClipboard>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <utility>

namespace aster {

std::vector<std::string> fcitxAddonFolders() {
    std::vector<std::string> folders;
    if (const char *set = std::getenv("FCITX_ADDON_DIRS")) {
        std::istringstream in(set);
        for (std::string folder; std::getline(in, folder, ':');) {
            folders.push_back(folder);
        }
    }
    for (const char *folder :
         {"/usr/lib64/fcitx5", "/usr/lib/fcitx5", "/usr/local/lib64/fcitx5", "/usr/local/lib/fcitx5",
          "/usr/lib/x86_64-linux-gnu/fcitx5", "/usr/lib/aarch64-linux-gnu/fcitx5"}) {
        folders.emplace_back(folder);
    }
    return folders;
}

bool fcitxRuns() {
    const auto *bus = QDBusConnection::sessionBus().interface();
    return bus && bus->isServiceRegistered(QStringLiteral("org.fcitx.Fcitx5")).value();
}

std::vector<Finding> diagnoseFcitx(const std::string &config, const std::vector<std::string> &addons,
                                   bool running) {
    using Kind = Finding::Kind;
    std::vector<Finding> out;
    out.push_back(running ? Finding{Kind::Good, "Fcitx5", "動いています", {}}
                          : Finding{Kind::Bad, "Fcitx5", "動いていません",
                                    "fcitx5 -d で始めるか、サインインし直してください。"});
    const bool there = std::any_of(addons.begin(), addons.end(), [](const std::string &folder) {
        std::error_code ec;
        return std::filesystem::exists(pathFromUtf8(folder + "/aster.so"), ec);
    });
    out.push_back(there ? Finding{Kind::Good, "Aster のアドオン", "あります", {}}
                        : Finding{Kind::Bad, "Aster のアドオン", "見つかりません",
                                  "fcitx5-aster のパッケージを入れ直してください。"});
    // (Name=aster of [Groups/0/Items/1]; not of a group that is called so.)
    const std::string profile = readFile(config + "/profile").value_or("");
    std::istringstream in(profile);
    bool item = false, listed = false;
    for (std::string line; std::getline(in, line);) {
        item = line.starts_with("[") ? line.find("/Items/") != std::string::npos : item;
        listed = listed || (item && line == "Name=aster");
    }
    out.push_back(listed ? Finding{Kind::Good, "入力メソッドの一覧", "Aster が入っています", {}}
                         : Finding{Kind::Bad, "入力メソッドの一覧", "Aster が入っていません",
                                   "Fcitx5 の設定（fcitx5-configtool）で Aster を加えてください。"});
    return out;
}

std::vector<Finding> diagnoseGnome(const std::string &desktop, const std::string &session,
                                   bool panel, const std::string &modules) {
    using Kind = Finding::Kind;
    // (ubuntu:GNOME)
    if (session != "wayland" || (":" + desktop + ":").find(":GNOME:") == std::string::npos) {
        return {};
    }
    std::vector<Finding> out;
    out.push_back(panel ? Finding{Kind::Good, "GNOME の候補の窓", "拡張機能が動いています", {}}
                        : Finding{Kind::Bad, "GNOME の候補の窓", "拡張機能が動いていません",
                                  "Chrome などで候補が出ません。GNOME の拡張機能 Input Method Panel"
                                  "（kimpanel）を入れて、有効にしてください。"});
    out.push_back(modules == "fcitx"
                      ? Finding{Kind::Good, "GNOME のアプリとのつながり", "GTK_IM_MODULE=fcitx", {}}
                      : Finding{Kind::Notice, "GNOME のアプリとのつながり", "GNOME を通しています",
                                "アプリごとの設定は働かず、選択した文字を変えられないアプリがあります。"
                                "説明書の「GNOME で使う」を見てください。"});
    return out;
}

std::vector<Finding> diagnoseGnome() {
    const auto value = [](const char *name) {
        const char *set = std::getenv(name);
        return std::string(set ? set : "");
    };
    const auto *bus = QDBusConnection::sessionBus().interface();
    return diagnoseGnome(value("XDG_CURRENT_DESKTOP"), value("XDG_SESSION_TYPE"),
                         bus && bus->isServiceRegistered(QStringLiteral("org.kde.impanel")).value(),
                         value("GTK_IM_MODULE"));
}

DiagnosisPage::DiagnosisPage(Installed what, std::function<std::vector<Finding>()> more,
                             QWidget *parent)
    : QWidget(parent), what_(std::move(what)), more_(std::move(more)), summary_(new QLabel),
      report_(new QPlainTextEdit) {
    auto *layout = new QVBoxLayout(this);
    summary_->setObjectName(QStringLiteral("diagnosisSummary"));
    layout->addWidget(summary_);
    report_->setObjectName(QStringLiteral("diagnosisReport"));
    report_->setReadOnly(true);
    report_->setAccessibleName(QStringLiteral("調べた結果"));
    layout->addWidget(report_, 1);
    auto *row = new QHBoxLayout;
    auto *again = button("diagnosisAgain", QStringLiteral("もう一度調べる(&R)"));
    auto *copy = button("diagnosisCopy", QStringLiteral("コピー(&C)"));
    connect(again, &QPushButton::clicked, this, [this] { load(); });
    connect(copy, &QPushButton::clicked, this,
            [this] { QGuiApplication::clipboard()->setText(report_->toPlainText()); });
    row->addWidget(again);
    row->addWidget(copy);
    row->addStretch(1);
    layout->addLayout(row);
    layout->addWidget(note(QStringLiteral(
        "不具合を報告するときに、貼り付けてください。入力した文章、辞書の語、学習した候補、"
        "ユーザー名は入りません。どこにも送りません。")));
}

void DiagnosisPage::load() {
    auto findings = more_ ? more_() : std::vector<Finding>();
    for (auto &finding : diagnose(what_)) {
        findings.push_back(std::move(finding));
    }
    summary_->setText(qs(summaryOf(findings)));
    report_->setPlainText(qs(reportOf(findings, what_)));
}

} // namespace aster
