#include "chorddialog.h"

#include "common.h"

#include <QComboBox>
#include <QCompleter>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QListWidget>
#include <QMessageBox>
#include <QVBoxLayout>

namespace aster {

namespace {

// (Without an input method, which would make kana of the keys.)
QLineEdit *keysField(const char *name, const std::string &text = {}) {
    auto *field = new QLineEdit(qs(text));
    field->setObjectName(QString::fromLatin1(name));
    field->setAttribute(Qt::WA_InputMethodEnabled, false);
    return field;
}

// Asks for one chord.
class OneChordDialog : public QDialog {
public:
    OneChordDialog(ChordEditor &editor, const std::optional<ChordEditor::Row> &row, QWidget *parent)
        : QDialog(parent), editor_(editor), line_(row ? std::optional(row->line) : std::nullopt),
          keys_(keysField("chordKeys", row ? row->keys : "")),
          kana_(new QComboBox) {
        setWindowTitle(row ? QStringLiteral("語の編集") : QStringLiteral("語の追加"));
        // (Kana are typed, a key is chosen.)
        kana_->setEditable(true);
        kana_->setInsertPolicy(QComboBox::NoInsert);
        kana_->setCompleter(nullptr);
        for (const char *name : chordKeyNames()) {
            kana_->addItem(QString::fromLatin1(name));
        }
        kana_->setEditText(row ? qs(row->kana) : QString());
        kana_->lineEdit()->setObjectName(QStringLiteral("chordKana"));
        keys_->setPlaceholderText(QStringLiteral("例: ds"));
        kana_->lineEdit()->setPlaceholderText(QStringLiteral("例: です"));
        auto *form = new QFormLayout(this);
        form->addRow(QStringLiteral("同時に押すキー(&K)"), keys_);
        form->addRow(QStringLiteral("入るかな(&O)"), kana_);
        form->addRow(note(QStringLiteral(
            "押す順番は問いません。ローマ字の音か、その途中になる組（ka、kan、ky、sh など）は使えません。\n"
            "かなの代わりに、一覧からキーも選べます。{Space} は変換、{Enter} は確定です。")));
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("キャンセル"));
        connect(buttons, &QDialogButtonBox::accepted, this, &OneChordDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        form->addRow(buttons);
        resize(420, sizeHint().height());
    }

    void accept() override {
        keys = trimmed(keys_->text().toLower());
        const auto problem = editor_.set(line_, keys, trimmed(kana_->currentText()));
        if (problem != ChordProblem::None) {
            QMessageBox::information(this, kTitle, qs(chordMessage(problem, keys)));
            return;
        }
        QDialog::accept();
    }

    std::string keys; // that were set

private:
    ChordEditor &editor_;
    const std::optional<size_t> line_;
    QLineEdit *keys_;
    QComboBox *kana_;
};

QString stateName(const ChordEditor::Row &row) {
    return row.problem != ChordProblem::None              ? QStringLiteral("使えません")
           : row.state == ChordEditor::State::Changed ? QStringLiteral("変更")
           : row.state == ChordEditor::State::Added   ? QStringLiteral("追加")
                                                      : QString();
}

} // namespace

ChordDialog::ChordDialog(ChordEditor &editor, QWidget *parent)
    : QDialog(parent), editor_(editor), before_(editor.text()) {
    setWindowTitle(QStringLiteral("同時押しの表の編集"));
    table_ = new Table({QStringLiteral("同時に押すキー"), QStringLiteral("入るかな"),
                        QStringLiteral("付属の表との違い")},
                       "chords", this);
    table_->search->setPlaceholderText(QStringLiteral("検索（キー、かな、「追加」など）"));
    table_->view->setColumnWidth(0, 150);
    table_->view->setColumnWidth(1, 200);
    auto *add = button("chordAdd", QStringLiteral("追加(&A)..."));
    edit_ = button("chordChange", QStringLiteral("編集(&E)..."));
    remove_ = button("chordRemove", QStringLiteral("削除(&D)"));
    auto *open = button("chordText", QStringLiteral("テキストで開く(&X)..."));
    auto *learned = button("chordSuggest", QStringLiteral("学習した語から(&L)..."));
    connect(learned, &QPushButton::clicked, this, [this] { addSuggested(); });
    connect(add, &QPushButton::clicked, this, [this] { edit(true); });
    connect(edit_, &QPushButton::clicked, this, [this] { edit(false); });
    connect(remove_, &QPushButton::clicked, this, [this] { remove(); });
    connect(open, &QPushButton::clicked, this, [this] {
        // (What was changed goes into the file first.)
        if (editor_.text() != before_ &&
            QMessageBox::question(this, kTitle, QStringLiteral("変更を保存してから開きますか？"),
                                  QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok) {
            return;
        }
        if (save()) {
            openText();
            QDialog::accept();
        }
    });
    connect(table_->view, &QTableView::doubleClicked, this, [this] { edit(false); });
    keys_ = keysField("chordTry");
    keys_->setPlaceholderText(QStringLiteral("ここで、一緒に押すキーを打つと、右に入るものが出ます"));
    typed_ = new QLabel;
    typed_->setObjectName(QStringLiteral("chordTyped"));
    connect(keys_, &QLineEdit::textChanged, this, [this] { showTyped(); });
    status_ = note(QString());
    status_->setObjectName(QStringLiteral("chordCount"));

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(table_->search);
    layout->addWidget(table_->view, 1);
    auto *row = new QHBoxLayout;
    for (auto *one : {add, edit_, remove_, learned}) {
        row->addWidget(one);
    }
    row->addStretch(1);
    row->addWidget(open);
    layout->addLayout(row);
    auto *tryRow = new QHBoxLayout;
    auto *label = new QLabel(QStringLiteral("試し打ち(&T)"));
    label->setBuddy(keys_);
    tryRow->addWidget(label);
    tryRow->addWidget(keys_, 2);
    tryRow->addWidget(new QLabel(QStringLiteral("→")));
    tryRow->addWidget(typed_, 1);
    layout->addLayout(tryRow);
    layout->addWidget(status_);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Save)->setText(QStringLiteral("保存(&S)"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("キャンセル"));
    connect(buttons, &QDialogButtonBox::accepted, this, &ChordDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &ChordDialog::reject);
    layout->addWidget(buttons);
    for (auto *one : findChildren<QPushButton *>()) {
        one->setAutoDefault(false); // (Enter in the fields does not save)
    }
    onSelection(table_, [this] {
        const auto rows = table_->selected();
        edit_->setEnabled(rows.size() == 1);
        remove_->setEnabled(!rows.empty());
    });
    resize(600, 520);
    load();
}

void ChordDialog::load(const std::string &select) {
    rows_ = editor_.rows();
    std::vector<QStringList> shown;
    shown.reserve(rows_.size());
    size_t selected = rows_.size();
    for (size_t i = 0; i < rows_.size(); ++i) {
        shown.push_back({qs(rows_[i].keys), qs(rows_[i].kana), stateName(rows_[i])});
        if (rows_[i].keys == select) {
            selected = i;
        }
    }
    table_->fill(std::move(shown));
    if (selected < rows_.size()) {
        table_->select(selected);
    }
    const auto table = ChordTable::parse(editor_.text());
    status_->setText(table ? qs(describeChords(*table)) : QStringLiteral("使える組がありません。"));
    showTyped();
}

void ChordDialog::showTyped() {
    typed_->setText(qs(editor_.typed(keys_->text().toLower().toStdString())));
}

void ChordDialog::edit(bool add) {
    std::optional<ChordEditor::Row> row;
    if (!add) {
        const auto rows = table_->selected();
        if (rows.size() != 1) {
            return;
        }
        row = rows_[rows[0]];
    }
    OneChordDialog dialog(editor_, row, this);
    if (dialog.exec() == QDialog::Accepted) {
        load(dialog.keys);
    }
}

// Chooses from the chords for what the user types often.
void ChordDialog::addSuggested() {
    const auto found = suggest ? suggest() : std::vector<ChordSuggestion>();
    if (found.empty()) {
        QMessageBox::information(this, kTitle,
                                 QStringLiteral("足せる語がありません。何度も選んだ語があると、出せるようになります。"));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("学習した語から足す"));
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(note(QStringLiteral(
        "よく選ぶ語に、空いているキーの組を割り当てました。足すものを選んでください。キーは、足した後に変えられます。\n"
        "数は、これまでに選んだ回数から求めた、減る打鍵（同時押し）の回数です。")));
    auto *list = new QListWidget;
    list->setObjectName(QStringLiteral("chordSuggested"));
    for (const auto &one : found) {
        auto *item = new QListWidgetItem(
            QStringLiteral("%1 → %2（%3 回）").arg(qs(one.keys), qs(one.kana)).arg(one.saves), list);
        item->setCheckState(Qt::Unchecked);
    }
    layout->addWidget(list, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("足す(&A)"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("キャンセル"));
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(460, 460);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    for (int row = 0; row < list->count(); ++row) {
        if (list->item(row)->checkState() == Qt::Checked) {
            const auto &one = found[static_cast<size_t>(row)];
            editor_.set(std::nullopt, one.keys, one.kana);
        }
    }
    load();
}

void ChordDialog::remove() {
    for (const size_t i : table_->selected()) {
        editor_.remove(rows_[i].line);
    }
    load();
}

void ChordDialog::accept() {
    if (!save || save()) {
        QDialog::accept();
    }
}

void ChordDialog::reject() {
    if (editor_.text() == before_ ||
        QMessageBox::question(this, kTitle, QStringLiteral("変更を保存せずに閉じますか？"),
                              QMessageBox::Ok | QMessageBox::Cancel) == QMessageBox::Ok) {
        QDialog::reject();
    }
}

} // namespace aster
