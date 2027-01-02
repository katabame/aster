#include "datapage.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLocale>
#include <QMessageBox>
#include <QRegularExpression>
#include <QScrollArea>
#include <QStandardPaths>
#include <QVBoxLayout>

#include <algorithm>
#include <csignal>
#include <unistd.h>

namespace aster {

namespace {

constexpr int kStopMs = 3000;

struct About {
    const char *name;
    QString title, text;
    bool optional = false; // (used only with a setting)
    bool terms = false;    // those of PLaMo are to be agreed to
};

std::vector<About> abouts() {
    return {{"model", QStringLiteral("変換モデル"),
             QStringLiteral("かなを漢字に変換します。ないときは、単語辞書だけで変換します。")},
            {"dictionary", QStringLiteral("単語辞書"),
             QStringLiteral("変換の候補を増やします。文節の区切りと再変換にも使います。")},
            {"english", QStringLiteral("英単語"), QStringLiteral("英単語の補完に使います。")},
            {"meanings", QStringLiteral("意味"), QStringLiteral("選んだ候補の意味の表示に使います。")},
            {"names", QStringLiteral("固有名詞"),
             QStringLiteral("人名、作品名、地名などの候補を増やします。")},
            {"language-model", QStringLiteral("言語モデル（候補の並べ直し）"),
             QStringLiteral("約 100 MB、Apache License 2.0。「モデル」のページで「言語モデルで候補を並べ直す」を有効にすると、"
                            "同音語の取り違えが減ります。使っている間はメモリを約 150 MB 使います。"),
             true},
            {"translate", QStringLiteral("翻訳のモデル（CAT-Translate）"),
             QStringLiteral("約 530 MB、MIT ライセンス。取得すると、Alt+; の一覧の「英語にする」で、変換中の文や選択した"
                            "文章を英語にできます。このパソコンの中だけで動き、使っている間はメモリを約 800 MB 使います。"),
             true},
            {"plamo", QStringLiteral("翻訳のモデル（PLaMo 0.8B）"),
             QStringLiteral("約 570 MB、利用条件あり（仕事で使うには登録が必要）。CAT-Translate より訳が良く、中国語や"
                            "韓国語などにもできます。メモリは約 950 MB。Built with PLaMo。"),
             true, true},
            {"plamo-2b", QStringLiteral("翻訳のモデル（PLaMo 2B）"),
             QStringLiteral("約 1.8 GB、利用条件あり（同上）。訳がいちばん良く、ヨーロッパの言語にも向きます。1 文に"
                            "かかる時間は 0.8B の 3 倍、メモリは約 3 GB。Built with PLaMo。"),
             true, true}};
}

// The versions noted by aster-download-model, by the names of the parts.
QString notedVersion(const QString &directory, const QString &name) {
    QFile file(directory + QStringLiteral("/data-version.txt"));
    if (file.open(QIODevice::ReadOnly)) {
        for (const auto &line : QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'))) {
            if (line.section(QLatin1Char('\t'), 0, 0) == name) {
                return line.section(QLatin1Char('\t'), 1, 1);
            }
        }
    }
    return {};
}

} // namespace

DataPage::DataPage(const QString &directory, std::function<void()> changed, QWidget *parent)
    : QWidget(parent), directory_(directory), changed_(std::move(changed)),
      program_(QStandardPaths::findExecutable(QStringLiteral("aster-download-model"))),
      fetchAll_(new QPushButton(QStringLiteral("足りないものを取得(&A)"))),
      stop_(new QPushButton(QStringLiteral("中止(&S)"))), progress_(new QProgressBar),
      message_(new QLabel) {
    auto *layout = new QVBoxLayout(this);
    auto *intro = new QLabel(QStringLiteral(
        "変換に使うデータです。パッケージには入っていないので、ここで取得します（言語モデルと翻訳のモデルのほかは、すべてで約 210 MB）。"));
    intro->setWordWrap(true);
    layout->addWidget(intro);
    auto *grid = new QGridLayout;
    grid->setColumnStretch(1, 1);
    grid->setHorizontalSpacing(16);
    int row = 0;
    for (const auto &about : abouts()) {
        Part part;
        part.name = QString::fromLatin1(about.name);
        part.title = about.title;
        part.optional = about.optional;
        part.terms = about.terms;
        auto *title = new QLabel(QStringLiteral("<b>%1</b>").arg(about.title));
        auto *text = new QLabel(about.text);
        text->setWordWrap(true);
        part.status = new QLabel;
        part.status->setObjectName(part.name + QStringLiteral("Status"));
        part.fetch = new QPushButton;
        part.fetch->setObjectName(part.name + QStringLiteral("Fetch"));
        connect(part.fetch, &QPushButton::clicked, this, [this, name = part.name] { fetch({name}); });
        grid->addWidget(title, row, 0);
        grid->addWidget(part.status, row, 1);
        grid->addWidget(part.fetch, row, 2);
        grid->addWidget(text, row + 1, 1, 1, 2);
        grid->setRowMinimumHeight(row + 2, 8);
        row += 3;
        parts_.push_back(std::move(part));
    }
    // (What is told of fetching stays in sight below them.)
    auto *inner = new QWidget;
    auto *rows = new QVBoxLayout(inner);
    rows->setContentsMargins(0, 0, 6, 0);
    rows->addLayout(grid);
    rows->addStretch(1);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(inner);
    layout->addWidget(scroll, 1);
    auto *buttons = new QHBoxLayout;
    fetchAll_->setObjectName(QStringLiteral("fetchAll"));
    stop_->setObjectName(QStringLiteral("fetchStop"));
    progress_->setObjectName(QStringLiteral("fetchProgress"));
    message_->setObjectName(QStringLiteral("fetchMessage"));
    message_->setWordWrap(true);
    message_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    message_->setTextFormat(Qt::PlainText);
    buttons->addWidget(fetchAll_);
    buttons->addWidget(stop_);
    buttons->addWidget(progress_, 1000);
    buttons->addStretch(1);
    layout->addLayout(buttons);
    layout->addWidget(message_);
    connect(fetchAll_, &QPushButton::clicked, this, [this] {
        QStringList names;
        for (const auto &part : parts_) {
            if (part.wanted) {
                names << part.name;
            }
        }
        fetch(names);
    });
    connect(stop_, &QPushButton::clicked, this, [this] { stop(); });

    process_.setProcessChannelMode(QProcess::MergedChannels);
    // A group of its own: stopping it stops curl, too.
    process_.setChildProcessModifier([] { ::setpgid(0, 0); });
    connect(&process_, &QProcess::readyRead, this, [this] { read(); });
    connect(&process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        finished(status == QProcess::NormalExit && code == 0);
    });
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            finished(false);
        }
    });
    askVersions();
    load();
}

DataPage::~DataPage() {
    process_.disconnect(this);
    stop();
    if (busy() && !process_.waitForFinished(kStopMs)) {
        ::kill(static_cast<pid_t>(-process_.processId()), SIGKILL);
        process_.waitForFinished(kStopMs);
    }
}

void DataPage::askVersions() {
    if (program_.isEmpty()) {
        return;
    }
    QProcess ask;
    ask.start(program_, {QStringLiteral("--versions")});
    if (!ask.waitForFinished(kStopMs) || ask.exitCode() != 0) {
        return;
    }
    for (const auto &line : QString::fromUtf8(ask.readAllStandardOutput()).split(QLatin1Char('\n'))) {
        const auto fields = line.split(QLatin1Char('\t'));
        for (auto &part : parts_) {
            if (fields.size() >= 3 && part.name == fields[0]) {
                part.version = fields[1];
                part.file = fields[2];
            }
        }
    }
}

void DataPage::load() {
    const bool idle = !busy() && queue_.isEmpty();
    bool any = false;
    // (There is such a file only while UseGpu is on.)
    for (auto &part : parts_) {
        QString status = QStringLiteral("なし"), action = QStringLiteral("取得");
        part.wanted = !part.optional;
        QFileInfo file(directory_ + QLatin1Char('/') + part.file);
        bool own = !part.file.isEmpty() && file.exists();
        for (const char *shared : {"/usr/local/share/aster/", "/usr/share/aster/"}) {
            if (!part.file.isEmpty() && !file.exists()) {
                file.setFile(QString::fromLatin1(shared) + part.file);
            }
        }
        if (part.file.isEmpty()) {
            status = QStringLiteral("分かりません");
        } else if (file.exists()) {
            status = QStringLiteral("あり（%1）").arg(QLocale().formattedDataSize(
                file.size(), 1, QLocale::DataSizeSIFormat));
            part.wanted = false;
            const QString version = notedVersion(directory_, part.name);
            if (!own) {
                status += QStringLiteral("。システムに入っているもの");
            } else if (version.isEmpty()) {
                status += QStringLiteral("。版は不明");
                action = QStringLiteral("取得し直す");
            } else if (version != part.version) {
                status += QStringLiteral("。新しいものがあります");
                action = QStringLiteral("更新");
                part.wanted = true;
            } else {
                status += QStringLiteral("。最新です");
                action = QStringLiteral("取得し直す");
            }
        } else if (part.name == QLatin1String("model") &&
                   !QDir(directory_).entryList({QStringLiteral("zenz-*.gguf")}).isEmpty()) {
            status = QStringLiteral("以前のモデルがあります");
            action = QStringLiteral("更新");
        }
        part.status->setText(status);
        part.fetch->setText(action);
        part.fetch->setEnabled(idle && !program_.isEmpty() && !part.file.isEmpty());
        any = any || (part.wanted && part.fetch->isEnabled());
    }
    fetchAll_->setEnabled(any);
    stop_->setVisible(!idle);
    progress_->setVisible(!idle);
    if (program_.isEmpty()) {
        message_->setText(QStringLiteral(
            "aster-download-model が見つかりません。fcitx5-aster のパッケージを確かめてください。"));
    }
}

// (Who has the model already has agreed.)
bool DataPage::agrees(const QStringList &names) {
    const bool asks = std::any_of(parts_.begin(), parts_.end(), [&](const Part &part) {
        return part.terms && names.contains(part.name) &&
               !QFileInfo::exists(directory_ + QLatin1Char('/') + part.file);
    });
    if (!asks) {
        return true;
    }
    QMessageBox box(QMessageBox::Information, QStringLiteral("PLaMo 3 Translate の利用条件"),
                    QStringLiteral(
                        "<p>PLaMo 3 Translate は、株式会社 Preferred Networks が「PLaMo コミュニティライセンス」で公開しています。</p>"
                        "<ul><li>個人の私的な利用と、学術などの非商用の利用は無料で、登録も要りません。</li>"
                        "<li>仕事で使うとき（社内だけでも）は、先に<a href=\"https://forms.gle/mTL8tBLrMYXKNZD56\">登録</a>が"
                        "必要です（無料）。前の事業年度の売上が、関係会社も含めて 10 億円を超えるなら、別の契約が要ります。</li>"
                        "<li>18 歳未満の人は、保護者の同意が必要です。</li>"
                        "<li>訳した文を、本や論文のような長い文章の大部分として公表するときは、PLaMo で訳したことを"
                        "書きます。</li></ul>"
                        "<p><a href=\"https://plamo.preferredai.jp/info/plamo-community-license-ja\">ライセンスの全文</a></p>"
                        "<p>この条件に同意して、取得しますか？</p>"),
                    QMessageBox::Ok | QMessageBox::Cancel, this);
    box.setObjectName(QStringLiteral("plamoTerms"));
    box.button(QMessageBox::Ok)->setText(QStringLiteral("同意して取得"));
    box.button(QMessageBox::Cancel)->setText(QStringLiteral("やめる"));
    box.setDefaultButton(QMessageBox::Cancel);
    return box.exec() == QMessageBox::Ok;
}

void DataPage::fetch(QStringList names) {
    if (busy() || !queue_.isEmpty() || names.isEmpty() || !agrees(names)) {
        return;
    }
    queue_ = std::move(names);
    total_ = static_cast<int>(queue_.size());
    stopped_ = false;
    fetchNext();
}

void DataPage::fetchNext() {
    output_.clear();
    progress_->setRange(0, 0); // (how far it is is told for the model only)
    tellFetching(false);
    QStringList arguments = {QStringLiteral("--only"), queue_.front()};
    if (std::any_of(parts_.begin(), parts_.end(),
                    [this](const Part &part) { return part.terms && part.name == queue_.front(); })) {
        arguments << QStringLiteral("--accept-plamo-license"); // (agrees)
    }
    process_.start(program_, arguments, QIODevice::ReadOnly);
    load();
}

void DataPage::tellFetching(bool again) {
    for (const auto &part : parts_) {
        if (part.name == queue_.front()) {
            message_->setText(QStringLiteral("%1を取得しています… (%2/%3)")
                                  .arg(part.title)
                                  .arg(total_ - queue_.size() + 1)
                                  .arg(total_) +
                              (again ? QStringLiteral(
                                           "\nうまくつながらないので、少し待ってやり直しています。")
                                     : QString()));
        }
    }
}

void DataPage::read() {
    output_ += process_.readAll();
    if (!queue_.isEmpty() && output_.contains("Trying again in ")) {
        tellFetching(true);
    }
    static const QRegularExpression percent(QStringLiteral("([0-9]+)(?:\\.[0-9]+)?%"));
    const QString last = QString::fromUtf8(output_.right(200));
    auto found = percent.globalMatch(last);
    while (found.hasNext()) {
        progress_->setRange(0, 100);
        progress_->setValue(found.next().captured(1).toInt());
    }
}

void DataPage::finished(bool ok) {
    output_ += process_.readAll();
    if (ok) {
        queue_.removeFirst();
        changed_();
        if (!queue_.isEmpty() && !stopped_) {
            fetchNext();
            return;
        }
    }
    if (!ok || !queue_.isEmpty()) {
        queue_.clear();
        QString why;
        // What curl said, say: the last line that is not its progress.
        for (const auto &line : QString::fromUtf8(output_).split(
                 QRegularExpression(QStringLiteral("[\r\n]+")), Qt::SkipEmptyParts)) {
            if (!line.trimmed().isEmpty() && !line.contains(QLatin1Char('%')) &&
                !line.trimmed().startsWith(QLatin1Char('#'))) {
                why = line.trimmed();
            }
        }
        message_->setText(
            stopped_ ? QStringLiteral("中止しました。今あるデータはそのままです。")
                     : QStringLiteral("取得できませんでした。今あるデータはそのままです。\n") + why);
    } else {
        message_->setText(QStringLiteral("取得しました。"));
    }
    load();
}

void DataPage::stop() {
    stopped_ = true;
    if (const auto id = process_.processId(); busy() && id > 0) {
        ::kill(static_cast<pid_t>(-id), SIGTERM);
    }
}

} // namespace aster
