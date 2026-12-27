#include "updatespage.h"

#include "common.h"
#include "usage.h"
#include "utf8.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QFontDatabase>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QTextDocument>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <filesystem>
#include <utility>

namespace aster {

UpdateWay updateWay(const std::string &system, const std::string &root) {
    std::error_code ec;
    auto exists = [&](const char *path) { return std::filesystem::exists(root + path, ec); };
    bool registered = false;
    QString command;
    if (system == "fedora") {
        registered = exists("/etc/yum.repos.d/aster.repo");
        command = QStringLiteral("sudo dnf upgrade --refresh fcitx5-aster");
    } else if (system == "ubuntu") {
        registered = exists("/etc/apt/sources.list.d/aster.sources");
        command = QStringLiteral("sudo apt update\nsudo apt install --only-upgrade fcitx5-aster");
    } else if (system == "arch") {
        // (Of one package alone it is not supported.)
        registered = ("\n" + fileContents(root + "/etc/pacman.conf").value_or("")).find("\n[aster]") != std::string::npos;
        command = QStringLiteral("sudo pacman -Syu");
    } else {
        return {QStringLiteral("この環境での更新のしかたは、<a href=\"https://github.com/katabame/aster#linuxfcitx5\">"
                               "README</a> を見てください。"),
                {}};
    }
    if (!registered) {
        return {QStringLiteral("パッケージのリポジトリを登録すると、いつものシステムの更新で新しい版になります"
                               "（<a href=\"https://aster.kataba.me/#linux\">登録のしかた</a>）。"),
                {}};
    }
    return {QStringLiteral("いつものシステムの更新で、新しい版になります。すぐに更新するには、端末で次のコマンドを"
                           "実行してください。"),
            command + QStringLiteral("\nfcitx5 -rd")};
}

UpdatesPage::UpdatesPage(update::Source source, const UpdateWay &way, QWidget *parent)
    : QWidget(parent), source_(std::move(source)), status_(note({})),
      look_(button("updateLook", QStringLiteral("GitHub で確かめる(&U)"))), way_(new QWidget),
      list_(new QComboBox), page_(button("updatePage", QStringLiteral("ブラウザーで開く(&B)"))),
      notes_(new QTextBrowser) {
    auto *layout = new QVBoxLayout(this);
    status_->setObjectName(QStringLiteral("updateStatus"));
    layout->addWidget(status_);
    layout->addWidget(look_, 0, Qt::AlignLeft);

    auto *how = new QVBoxLayout(way_);
    how->setContentsMargins(0, 0, 0, 0);
    auto *text = note(way.text);
    text->setObjectName(QStringLiteral("updateWay"));
    text->setTextFormat(Qt::RichText);
    text->setOpenExternalLinks(true);
    how->addWidget(text);
    if (!way.command.isEmpty()) {
        auto *command = new QLabel(way.command);
        command->setObjectName(QStringLiteral("updateCommand"));
        command->setTextFormat(Qt::PlainText);
        command->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        command->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        command->setFrameStyle(QFrame::StyledPanel);
        command->setMargin(8);
        auto *copy = button("updateCopy", QStringLiteral("コピー(&C)"));
        connect(copy, &QPushButton::clicked, this, [copy, command = way.command] {
            QGuiApplication::clipboard()->setText(command + QLatin1Char('\n'));
            const QString before = QStringLiteral("コピー(&C)");
            copy->setText(QStringLiteral("コピーしました"));
            QTimer::singleShot(2000, copy, [copy, before] { copy->setText(before); });
        });
        auto *row = new QHBoxLayout;
        row->addWidget(command, 1);
        row->addWidget(copy, 0, Qt::AlignTop);
        how->addLayout(row);
    }
    layout->addWidget(way_);

    layout->addSpacing(8);
    auto *row = new QHBoxLayout;
    auto *label = new QLabel(QStringLiteral("リリースノート(&N)"));
    label->setBuddy(list_);
    list_->setObjectName(QStringLiteral("releases"));
    list_->setSizeAdjustPolicy(QComboBox::AdjustToContents); // (it is empty when it is shown)
    row->addWidget(label);
    row->addWidget(list_);
    row->addStretch(1);
    row->addWidget(page_);
    layout->addLayout(row);
    notes_->setObjectName(QStringLiteral("releaseNotes"));
    notes_->setAccessibleName(QStringLiteral("リリースノート"));
    notes_->setOpenLinks(false);
    notes_->setTabChangesFocus(true);
    layout->addWidget(notes_, 1);

    connect(look_, &QPushButton::clicked, this, [this] { look(); });
    connect(list_, &QComboBox::currentIndexChanged, this, [this] { showNotes(); });
    connect(notes_, &QTextBrowser::anchorClicked, this, [](const QUrl &url) {
        if (url.scheme() == QStringLiteral("https")) {
            QDesktopServices::openUrl(url);
        }
    });
    connect(page_, &QPushButton::clicked, this, [this] {
        const auto row = static_cast<size_t>(list_->currentIndex());
        QDesktopServices::openUrl(QUrl(row < releases_.size()
                                           ? qs(releases_[row].url)
                                           : QStringLiteral("https://github.com/katabame/aster/releases")));
    });
    tell();
}

UpdatesPage::~UpdatesPage() {
    if (fetcher_) {
        fetcher_->cancel();
    }
    if (thread_.joinable()) {
        thread_.join();
    }
}

void UpdatesPage::open(bool look) {
    if (look && releases_.empty()) {
        this->look();
    }
}

void UpdatesPage::look() {
    if (looking_) {
        return;
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    looking_ = true;
    fetcher_ = std::make_unique<update::Fetcher>(source_);
    thread_ = std::thread([this] {
        QMetaObject::invokeMethod(
            this, [this, releases = fetcher_->fetchReleases()] { found(releases); }, Qt::QueuedConnection);
    });
    tell();
}

void UpdatesPage::found(std::optional<std::vector<update::Release>> releases) {
    looking_ = false;
    notReached_ = !releases || releases->empty();
    if (!notReached_) {
        releases_ = std::move(*releases);
        const QSignalBlocker quiet(list_);
        list_->clear();
        for (const auto &release : releases_) {
            const int age = update::compareVersions(release.version, update::currentVersion());
            QString text = qs(release.version);
            if (release.day != std::chrono::sys_days()) {
                text += QStringLiteral("　") + qs(longDate(release.day));
            }
            text += age > 0 ? QStringLiteral("　新しい版") : age == 0 ? QStringLiteral("　今の版") : QString();
            list_->addItem(text);
        }
        list_->setCurrentIndex(0);
        showNotes();
    }
    tell();
}

void UpdatesPage::showNotes() {
    const auto row = static_cast<size_t>(list_->currentIndex());
    if (row < releases_.size()) {
        notes_->document()->setMarkdown(qs(releases_[row].notes),
                                        QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) |
                                            QTextDocument::MarkdownNoHTML);
        notes_->moveCursor(QTextCursor::Start);
    }
}

void UpdatesPage::tell() {
    const QString current = QString::fromUtf8(update::currentVersion());
    const bool newer = !releases_.empty() &&
                       update::compareVersions(releases_.front().version, update::currentVersion()) > 0;
    status_->setText(
        looking_ ? QStringLiteral("新しい版があるか、GitHub で確かめています…")
        : newer  ? QStringLiteral("新しい版 %1 があります（今の版は %2）。").arg(qs(releases_.front().version), current)
        : !releases_.empty() ? QStringLiteral("Aster %1 は最新です。").arg(current)
        : notReached_
            ? QStringLiteral("今の版は %1 です。\nGitHub に問い合わせられませんでした。ネットワークの接続を"
                             "確かめて、もう一度試してください。").arg(current)
            : QStringLiteral("今の版は %1 です。").arg(current));
    look_->setVisible(!newer);
    look_->setEnabled(!looking_);
    way_->setVisible(newer);
    list_->setEnabled(!releases_.empty());
}

} // namespace aster
