#include "romajidialog.h"

#include "common.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QVBoxLayout>

#include <utility>

namespace aster {

namespace {

// A field for what is typed with the keys: without an input method, which
// would make kana of it.
QLineEdit *keysField(const char *name, const std::string &text = {}) {
    auto *field = new QLineEdit(qs(text));
    field->setObjectName(QString::fromLatin1(name));
    field->setAttribute(Qt::WA_InputMethodEnabled, false);
    return field;
}

// Asks for one rule.
class RuleDialog : public QDialog {
public:
    RuleDialog(RomajiEditor &editor, const RomajiRule &rule, bool add, QWidget *parent)
        : QDialog(parent), editor_(editor), old_(add ? std::string() : rule.keys),
          keys_(keysField("ruleKeys", rule.keys)), kana_(new QLineEdit(qs(rule.kana))),
          next_(keysField("ruleNext", rule.next)) {
        setWindowTitle(add ? QStringLiteral("規則の追加") : QStringLiteral("規則の編集"));
        kana_->setObjectName(QStringLiteral("ruleKana"));
        next_->setPlaceholderText(QStringLiteral("ふつうは空"));
        auto *form = new QFormLayout(this);
        form->addRow(QStringLiteral("入力(&K)"), keys_);
        form->addRow(QStringLiteral("出力(&O)"), kana_);
        form->addRow(QStringLiteral("次の入力(&N)"), next_);
        form->addRow(note(QStringLiteral(
            "「次の入力」は、出力した後に、打ったことにして残すキーです（例: tt → っ、次の入力 t）。")));
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("キャンセル"));
        connect(buttons, &QDialogButtonBox::accepted, this, &RuleDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        form->addRow(buttons);
        resize(420, sizeHint().height());
    }

    void accept() override {
        const RomajiRule rule{trimmed(keys_->text().toLower()), trimmed(kana_->text()),
                              trimmed(next_->text().toLower())};
        const auto result = editor_.set(old_, rule);
        if (result != RomajiEditor::Result::Ok) {
            QMessageBox::information(this, kTitle, qs(romajiMessage(result, rule)));
            return;
        }
        keys = rule.keys;
        QDialog::accept();
    }

    std::string keys; // of the rule that was set

private:
    RomajiEditor &editor_;
    const std::string old_;
    QLineEdit *keys_, *kana_, *next_;
};

QString stateName(RomajiEditor::State state) {
    switch (state) {
    case RomajiEditor::State::Changed: return QStringLiteral("変更");
    case RomajiEditor::State::Added: return QStringLiteral("追加");
    case RomajiEditor::State::Removed: return QStringLiteral("削除");
    default: return {};
    }
}

} // namespace

RomajiDialog::RomajiDialog(RomajiEditor &editor, QWidget *parent)
    : QDialog(parent), editor_(editor), before_(editor.text()) {
    setWindowTitle(QStringLiteral("ローマ字表の編集"));
    table_ = new Table({QStringLiteral("入力"), QStringLiteral("出力"), QStringLiteral("次の入力"),
                        QStringLiteral("元の表との違い")},
                       "rules", this);
    table_->search->setPlaceholderText(QStringLiteral("検索（キー、かな、「変更」など）"));
    table_->view->setColumnWidth(0, 120);
    table_->view->setColumnWidth(1, 160);
    table_->view->setColumnWidth(2, 120);
    auto *add = button("ruleAdd", QStringLiteral("追加(&A)..."));
    edit_ = button("ruleEdit", QStringLiteral("編集(&E)..."));
    remove_ = button("ruleRemove", QStringLiteral("削除(&D)"));
    restore_ = button("ruleRestore", QStringLiteral("元に戻す(&U)"));
    auto *import = button("ruleImport", QStringLiteral("取り込む(&I)..."));
    auto *write = button("ruleExport", QStringLiteral("書き出す(&X)..."));
    connect(add, &QPushButton::clicked, this, [this] { edit(true); });
    connect(edit_, &QPushButton::clicked, this, [this] { edit(false); });
    connect(remove_, &QPushButton::clicked, this, [this] { remove(); });
    connect(restore_, &QPushButton::clicked, this, [this] { restore(); });
    connect(import, &QPushButton::clicked, this, [this] { importFile(); });
    connect(write, &QPushButton::clicked, this, [this] { exportFile(); });
    connect(table_->view, &QTableView::doubleClicked, this, [this] { edit(false); });
    keys_ = keysField("tryKeys");
    keys_->setPlaceholderText(QStringLiteral("ここでキーを打つと、右にかなが出ます"));
    typed_ = new QLabel;
    typed_->setObjectName(QStringLiteral("tryKana"));
    typed_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    connect(keys_, &QLineEdit::textChanged, this, [this] { showTyped(); });
    status_ = note(QString());
    status_->setObjectName(QStringLiteral("ruleStatus"));

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(table_->search);
    layout->addWidget(table_->view, 1);
    auto *row = new QHBoxLayout;
    for (auto *one : {add, edit_, remove_, restore_}) {
        row->addWidget(one);
    }
    row->addStretch(1);
    row->addWidget(import);
    row->addWidget(write);
    layout->addLayout(row);
    auto *tryRow = new QHBoxLayout;
    auto *label = new QLabel(QStringLiteral("試し打ち(&T)"));
    label->setBuddy(keys_);
    tryRow->addWidget(label);
    tryRow->addWidget(keys_, 1);
    tryRow->addWidget(new QLabel(QStringLiteral("→")));
    tryRow->addWidget(typed_, 1);
    layout->addLayout(tryRow);
    layout->addWidget(status_);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Save)->setText(QStringLiteral("保存(&S)"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("キャンセル"));
    connect(buttons, &QDialogButtonBox::accepted, this, &RomajiDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &RomajiDialog::reject);
    layout->addWidget(buttons);
    for (auto *one : findChildren<QPushButton *>()) {
        one->setAutoDefault(false); // (Enter in the fields does not save)
    }
    onSelection(table_, [this] {
        const auto rows = table_->selected();
        bool there = false, different = false;
        for (const size_t i : rows) {
            there = there || rows_[i].state != RomajiEditor::State::Removed;
            different = different || rows_[i].state != RomajiEditor::State::Same;
        }
        edit_->setEnabled(rows.size() == 1 && there);
        remove_->setEnabled(there);
        restore_->setEnabled(different);
    });
    resize(680, 560);
    load();
}

void RomajiDialog::load(const std::string &select) {
    rows_ = editor_.rows();
    std::vector<QStringList> shown;
    shown.reserve(rows_.size());
    size_t selected = rows_.size();
    int different = 0;
    for (size_t i = 0; i < rows_.size(); ++i) {
        const auto &[rule, state] = rows_[i];
        shown.push_back({qs(rule.keys), qs(rule.kana), qs(rule.next), stateName(state)});
        different += state != RomajiEditor::State::Same;
        if (rule.keys == select) {
            selected = i;
        }
    }
    table_->fill(std::move(shown));
    if (selected < rows_.size()) {
        table_->select(selected);
    }
    status_->setText(editor_.base() == RomajiEditor::Base::None
                         ? QStringLiteral("%1 個の規則。").arg(rows_.size())
                         : QStringLiteral("%1表と違う規則: %2 個。")
                               .arg(editor_.base() == RomajiEditor::Base::Azik
                                        ? QStringLiteral("AZIK の")
                                        : QStringLiteral("標準の"))
                               .arg(different));
    showTyped();
}

void RomajiDialog::showTyped() {
    typed_->setText(qs(editor_.typed(keys_->text().toStdString())));
}

void RomajiDialog::edit(bool add) {
    RomajiRule rule;
    if (!add) {
        const auto rows = table_->selected();
        if (rows.size() != 1 || rows_[rows[0]].state == RomajiEditor::State::Removed) {
            return;
        }
        rule = rows_[rows[0]].rule;
    }
    RuleDialog dialog(editor_, rule, add, this);
    if (dialog.exec() == QDialog::Accepted) {
        load(dialog.keys);
    }
}

void RomajiDialog::remove() {
    auto worst = RomajiEditor::Result::Ok;
    std::string last;
    for (const size_t i : table_->selected()) {
        last = rows_[i].rule.keys;
        if (const auto result = editor_.remove(last); result != RomajiEditor::Result::Ok) {
            worst = result;
        }
    }
    load(last);
    if (worst != RomajiEditor::Result::Ok) {
        QMessageBox::information(this, kTitle, qs(romajiMessage(worst, {})));
    }
}

void RomajiDialog::restore() {
    std::string last;
    for (const size_t i : table_->selected()) {
        last = rows_[i].rule.keys;
        editor_.restore(last);
    }
    load(last);
}

void RomajiDialog::importFile() {
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("取り込むローマ字表（Mozc や Google 日本語入力の形式）"),
        QDir::homePath());
    if (path.isEmpty()) {
        return;
    }
    int skipped = 0;
    if (!editor_.open(readFile(path.toStdString()).value_or(""), &skipped)) {
        QMessageBox::warning(this, kTitle,
                             QStringLiteral("規則が見つかりません。入力、出力、次の入力をタブで区切った "
                                            "UTF-8 のファイルを選んでください。"));
        return;
    }
    load();
    if (skipped > 0) {
        status_->setText(status_->text() +
                         QStringLiteral("使えない行を %1 行とばしました。").arg(skipped));
    }
}

void RomajiDialog::exportFile() {
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("ローマ字表の保存先"),
        QDir::homePath() + QStringLiteral("/romaji-table.txt"));
    if (!path.isEmpty() && !writeFile(path.toStdString(), editor_.allText())) {
        QMessageBox::critical(this, kTitle, QStringLiteral("保存できません。\n") + path);
    }
}

void RomajiDialog::accept() {
    if (!save || save()) {
        QDialog::accept();
    }
}

void RomajiDialog::reject() {
    if (editor_.text() == before_ ||
        QMessageBox::question(this, kTitle, QStringLiteral("変更を保存せずに閉じますか？"),
                              QMessageBox::Ok | QMessageBox::Cancel) == QMessageBox::Ok) {
        QDialog::reject();
    }
}

} // namespace aster
