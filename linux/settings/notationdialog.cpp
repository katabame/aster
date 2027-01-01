#include "notationdialog.h"

#include "common.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QVBoxLayout>
#include <algorithm>

#include <optional>

namespace aster {

namespace {

// Asks for one pair.
class OnePairDialog : public QDialog {
public:
    OnePairDialog(OwnNotation &own, std::optional<size_t> index, QWidget *parent)
        : QDialog(parent), own_(own), index_(index) {
        setWindowTitle(index ? QStringLiteral("表記の編集") : QStringLiteral("表記の追加"));
        const auto pair = index ? own.pairs()[*index] : OwnNotation::Pair();
        preferred_ = new QLineEdit(qs(pair.preferred));
        preferred_->setObjectName(QStringLiteral("notationPreferred"));
        preferred_->setPlaceholderText(QStringLiteral("例: お問い合わせ"));
        others_ = new QLineEdit(qs(othersOf(pair)));
        others_->setObjectName(QStringLiteral("notationOthers"));
        others_->setPlaceholderText(QStringLiteral("例: お問合せ、お問い合せ"));
        auto *form = new QFormLayout(this);
        form->addRow(QStringLiteral("先に出す形(&P)"), preferred_);
        form->addRow(QStringLiteral("ほかの形(&O)"), others_);
        form->addRow(note(QStringLiteral(
            "ほかの形は、「、」で区切っていくつでも書けます。「行う」と「行なう」のように、終わりの同じ動詞と"
            "形容詞は、活用した形（行なった → 行った）にも効きます。")));
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("キャンセル"));
        connect(buttons, &QDialogButtonBox::accepted, this, &OnePairDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        form->addRow(buttons);
        resize(440, sizeHint().height());
    }

    void accept() override {
        const auto problem = own_.set(index_, trimmed(preferred_->text()), trimmed(others_->text()));
        if (problem != OwnNotation::Problem::None) {
            QMessageBox::information(this, kTitle, qs(ownNotationMessage(problem)));
            return;
        }
        QDialog::accept();
    }

private:
    OwnNotation &own_;
    const std::optional<size_t> index_;
    QLineEdit *preferred_, *others_;
};

} // namespace

NotationDialog::NotationDialog(OwnNotation &own, QWidget *parent)
    : QDialog(parent), own_(own), before_(own.text()) {
    setWindowTitle(QStringLiteral("自分の表記"));
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(note(QStringLiteral(
        "変換では左の形を先に出し（元の形はその次に残ります）、「表記をそろえる」では左の形に書き換えます。")));
    table_ = new Table({QStringLiteral("先に出す形"), QStringLiteral("ほかの形")}, "ownNotation", this);
    table_->search->setPlaceholderText(QStringLiteral("検索"));
    table_->view->setColumnWidth(0, 200);
    layout->addWidget(table_->search);
    layout->addWidget(table_->view, 1);
    auto *add = button("notationAdd", QStringLiteral("追加(&A)..."));
    edit_ = button("notationChange", QStringLiteral("編集(&E)..."));
    remove_ = button("notationRemove", QStringLiteral("削除(&D)"));
    connect(add, &QPushButton::clicked, this, [this] { edit(true); });
    connect(edit_, &QPushButton::clicked, this, [this] { edit(false); });
    connect(remove_, &QPushButton::clicked, this, [this] {
        auto rows = table_->selected();
        std::sort(rows.rbegin(), rows.rend()); // (the last first: the others keep their places)
        for (const size_t row : rows) {
            own_.remove(row);
        }
        load();
    });
    connect(table_->view, &QTableView::doubleClicked, this, [this] { edit(false); });
    auto *row = new QHBoxLayout;
    for (auto *one : {add, edit_, remove_}) {
        row->addWidget(one);
    }
    row->addStretch(1);
    layout->addLayout(row);
    longVowel_ = new QComboBox;
    longVowel_->setObjectName(QStringLiteral("longVowel"));
    longVowel_->addItems({QStringLiteral("（決めない）"), QStringLiteral("付ける（サーバー、ユーザー、メモリー）"),
                          QStringLiteral("付けない（サーバ、ユーザ、メモリ）")});
    longVowel_->setCurrentIndex(static_cast<int>(own.longVowel()));
    connect(longVowel_, &QComboBox::currentIndexChanged, this, [this](int index) {
        own_.setLongVowel(static_cast<OwnNotation::LongVowel>(index));
    });
    auto *form = new QFormLayout;
    form->addRow(QStringLiteral("カタカナ語の終わりの「ー」(&L)"), longVowel_);
    layout->addLayout(form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Save)->setText(QStringLiteral("保存(&S)"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("キャンセル"));
    connect(buttons, &QDialogButtonBox::accepted, this, &NotationDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &NotationDialog::reject);
    layout->addWidget(buttons);
    for (auto *one : findChildren<QPushButton *>()) {
        one->setAutoDefault(false); // (Enter in the fields does not save)
    }
    onSelection(table_, [this] {
        const auto rows = table_->selected();
        edit_->setEnabled(rows.size() == 1);
        remove_->setEnabled(!rows.empty());
    });
    resize(560, 480);
    load();
}

void NotationDialog::load() {
    std::vector<QStringList> shown;
    for (const auto &pair : own_.pairs()) {
        shown.push_back({qs(pair.preferred), qs(othersOf(pair))});
    }
    table_->fill(std::move(shown));
}

void NotationDialog::edit(bool add) {
    std::optional<size_t> index;
    if (!add) {
        const auto rows = table_->selected();
        if (rows.size() != 1) {
            return;
        }
        index = rows[0];
    }
    if (OnePairDialog(own_, index, this).exec() == QDialog::Accepted) {
        load();
    }
}

void NotationDialog::accept() {
    if (!save || save()) {
        QDialog::accept();
    }
}

void NotationDialog::reject() {
    if (own_.text() == before_ ||
        QMessageBox::question(this, kTitle, QStringLiteral("変更を保存せずに閉じますか？"),
                              QMessageBox::Ok | QMessageBox::Cancel) == QMessageBox::Ok) {
        QDialog::reject();
    }
}

StyleDialog::StyleDialog(const QString &title, const QString &about,
                         const std::vector<WritingStyle> &styles, Find find, QWidget *parent)
    : QDialog(parent), styles_(styles), find_(std::move(find)) {
    setWindowTitle(title);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(note(about));
    if (!styles_.empty()) {
        auto *choice = new QComboBox;
        choice->setObjectName(QStringLiteral("writingStyle"));
        for (const auto &style : styles_) {
            choice->addItem(QString::fromUtf8(style.name));
        }
        connect(choice, &QComboBox::currentIndexChanged, this,
                [this](int index) { show(static_cast<size_t>(std::max(index, 0))); });
        auto *form = new QFormLayout;
        form->addRow(QStringLiteral("ひな形(&T)"), choice);
        layout->addLayout(form);
        about_ = note({});
        layout->addWidget(about_);
    }
    list_ = new QTreeWidget;
    list_->setObjectName(QStringLiteral("styleChanges"));
    list_->setRootIsDecorated(false);
    list_->setHeaderLabels({QStringLiteral("変えるもの"), QStringLiteral("今"), QStringLiteral("変えた後"),
                            styles_.empty() ? QStringLiteral("使った回数") : QString()});
    list_->setColumnCount(styles_.empty() ? 4 : 3);
    layout->addWidget(list_, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    take_ = buttons->button(QDialogButtonBox::Ok);
    take_->setObjectName(QStringLiteral("styleTake"));
    take_->setText(QStringLiteral("印の付いたものを変える(&O)"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("キャンセル"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    connect(list_, &QTreeWidget::itemChanged, this, [this] { take_->setEnabled(!chosen().empty()); });
    resize(620, 460);
    show(0);
}

void StyleDialog::show(size_t style) {
    changes_ = find_(style);
    if (about_) {
        about_->setText(QString::fromUtf8(styles_[style].about) +
                        (changes_.empty() ? QStringLiteral(" 今の設定で、もうこのとおりです。") : QString()));
    }
    list_->clear();
    for (const auto &change : changes_) {
        auto *item = new QTreeWidgetItem(list_, {qs(change.name), qs(change.now), qs(change.then), qs(change.why)});
        item->setCheckState(0, Qt::Checked);
        item->setToolTip(0, qs(change.name));
    }
    for (int column = 0; column < list_->columnCount(); ++column) {
        list_->resizeColumnToContents(column);
    }
    list_->setColumnWidth(0, std::min(list_->columnWidth(0), 260));
    take_->setEnabled(!changes_.empty());
}

std::vector<StyleChange> StyleDialog::chosen() const {
    std::vector<StyleChange> out;
    for (int row = 0; row < list_->topLevelItemCount(); ++row) {
        if (list_->topLevelItem(row)->checkState(0) == Qt::Checked) {
            out.push_back(changes_[static_cast<size_t>(row)]);
        }
    }
    return out;
}

} // namespace aster
