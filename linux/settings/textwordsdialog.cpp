#include "textwordsdialog.h"

#include "common.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <unistd.h>

namespace aster {

namespace {

constexpr int kStopMs = 3000;
constexpr int kNice = 10; // (what is typed meanwhile is converted first)

} // namespace

TextWordsDialog::TextWordsDialog(const QString &program, const QStringList &arguments,
                                 QWidget *parent)
    : QDialog(parent),
      message_(note(QStringLiteral("文章から、覚える語を探しています…"
                                   "（文章は、このパソコンの外には送りません）"))),
      progress_(new QProgressBar), all_(new QCheckBox(QStringLiteral("すべて選ぶ(&A)"))),
      table_(new QTableWidget(0, 5)),
      learn_(button("textLearn", QStringLiteral("選んだ語を覚える(&L)"))),
      close_(button("textClose", QStringLiteral("中止(&S)"))) {
    setWindowTitle(QStringLiteral("文章から学ぶ"));
    message_->setObjectName(QStringLiteral("textMessage"));
    message_->setTextFormat(Qt::PlainText);
    message_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    progress_->setObjectName(QStringLiteral("textProgress"));
    progress_->setRange(0, 1000);
    all_->setObjectName(QStringLiteral("textAll"));
    table_->setObjectName(QStringLiteral("textWords"));
    table_->setHorizontalHeaderLabels({QStringLiteral("語"), QStringLiteral("読み"),
                                       QStringLiteral("今の変換"), QStringLiteral("回数"),
                                       QStringLiteral("書いてあったところ")});
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setStretchLastSection(true);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(message_);
    layout->addWidget(progress_);
    layout->addWidget(all_);
    layout->addWidget(table_, 1);
    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    buttons->addWidget(learn_);
    buttons->addWidget(close_);
    layout->addLayout(buttons);
    all_->setEnabled(false);
    learn_->setEnabled(false);
    resize(760, 520);

    connect(learn_, &QPushButton::clicked, this, &QDialog::accept);
    connect(close_, &QPushButton::clicked, this, &QDialog::reject);
    connect(all_, &QCheckBox::clicked, this, [this](bool on) {
        const QSignalBlocker quiet(table_);
        for (int row = 0; row < table_->rowCount(); ++row) {
            table_->item(row, 0)->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        }
        count();
    });
    connect(table_, &QTableWidget::itemChanged, this, [this] { count(); });

    process_.setChildProcessModifier([] { [[maybe_unused]] const int now = ::nice(kNice); });
    connect(&process_, &QProcess::readyReadStandardOutput, this, [this] {
        const QByteArray bytes = process_.readAllStandardOutput();
        report_.read({bytes.data(), static_cast<size_t>(bytes.size())});
        progress_->setValue(report_.progress);
    });
    connect(&process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        finished(status == QProcess::NormalExit && code == 0 && report_.clauses);
    });
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            finished(false);
        }
    });
    process_.start(program, arguments, QIODevice::ReadOnly);
}

TextWordsDialog::~TextWordsDialog() {
    process_.disconnect(this);
    process_.kill();
    process_.waitForFinished(kStopMs);
}

void TextWordsDialog::finished(bool ok) {
    progress_->hide();
    close_->setText(QStringLiteral("閉じる(&C)"));
    QString message;
    if (!ok) {
        const auto lines =
            QString::fromUtf8(process_.readAllStandardError()).trimmed().split(QLatin1Char('\n'));
        message = QStringLiteral("調べられませんでした。\n") + lines.last();
    } else if (report_.words.empty()) {
        message = report_.nothingNew() ? QString()
                  : *report_.clauses == 0
                      ? QStringLiteral("日本語の文章がありません。")
                      : QStringLiteral("覚える語はありませんでした。どの語も、今の変換で"
                                       "書いてあるとおりに出ます。");
    } else {
        fill();
        message = QStringLiteral("書いてあるとおりに出ない語が %1 個ありました。"
                                 "読みが違うものと、覚えないものを外してください。")
                      .arg(report_.words.size());
    }
    if (const std::string told = ok ? report_.told() : std::string(); !told.empty()) {
        message += (message.isEmpty() ? QString() : QStringLiteral("\n")) + qs(told);
    }
    if (!report_.unreadable.empty()) {
        constexpr size_t kShown = 8;
        message += QStringLiteral("\n読めなかったファイル（テキストは UTF-8 か UTF-16、PDF は文字を含むもので、"
                                  "pdftotext が必要です）:");
        for (size_t i = 0; i < std::min(kShown, report_.unreadable.size()); ++i) {
            message += QStringLiteral("\n　") + qs(report_.unreadable[i]);
        }
        if (report_.unreadable.size() > kShown) {
            message += QStringLiteral("\n　ほか %1 個").arg(report_.unreadable.size() - kShown);
        }
    }
    message_->setText(message);
}

void TextWordsDialog::fill() {
    const QSignalBlocker quiet(table_);
    table_->setRowCount(static_cast<int>(report_.words.size()));
    for (int row = 0; row < table_->rowCount(); ++row) {
        const TextWord &word = report_.words[static_cast<size_t>(row)];
        auto *text = new QTableWidgetItem(qs(word.text));
        text->setCheckState(Qt::Checked);
        text->setData(Qt::UserRole, row); // (they can be sorted)
        auto *count = new QTableWidgetItem;
        count->setData(Qt::DisplayRole, static_cast<qulonglong>(word.count));
        table_->setItem(row, 0, text);
        table_->setItem(row, 1, new QTableWidgetItem(qs(word.reading)));
        table_->setItem(row, 2, new QTableWidgetItem(qs(word.instead)));
        table_->setItem(row, 3, count);
        table_->setItem(row, 4, new QTableWidgetItem(qs(word.example)));
    }
    for (int column = 0; column < 4; ++column) {
        table_->resizeColumnToContents(column);
    }
    table_->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    table_->setSortingEnabled(true);
    all_->setEnabled(true);
    count();
}

void TextWordsDialog::count() {
    const size_t some = chosen().size();
    all_->setChecked(some == report_.words.size());
    learn_->setEnabled(some > 0);
}

std::vector<TextWord> TextWordsDialog::chosen() const {
    std::vector<TextWord> words;
    for (int row = 0; row < table_->rowCount(); ++row) {
        const auto *item = table_->item(row, 0);
        if (item->checkState() == Qt::Checked) {
            words.push_back(report_.words[static_cast<size_t>(item->data(Qt::UserRole).toInt())]);
        }
    }
    return words;
}

} // namespace aster
