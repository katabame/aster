#include "keyspage.h"

#include "common.h"
#include "conf.h"
#include "keypresets.h"

#include <QButtonGroup>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QProcess>
#include <QRadioButton>
#include <QStandardPaths>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>

namespace aster {

namespace {

constexpr const char *kSection = "Keys";

// The keys as they are written ("": none).
std::string joined(const std::vector<std::string> &keys) {
    std::string out;
    for (const auto &key : keys) {
        out += (out.empty() ? "" : " ") + key;
    }
    return out;
}

std::string keysOf(const std::optional<std::vector<std::string>> &set, const KeyActionInfo &action) {
    if (set) {
        return joined(*set);
    }
    std::vector<std::string> names;
    for (const auto &key : parseKeyBindings(action.defaults)) {
        names.push_back(settingOf(key));
    }
    return joined(names);
}

// Shows what the keys of another input method would change, for one that is chosen.
class PresetDialog : public QDialog {
public:
    PresetDialog(SettingValue now, QWidget *parent)
        : QDialog(parent), now_(std::move(now)), about_(note({})), table_(new QTableWidget(0, 3)),
          buttons_(new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel)) {
        setWindowTitle(QStringLiteral("キーをほかの日本語入力に合わせる"));
        auto *layout = new QVBoxLayout(this);
        for (size_t i = 0; i < keyPresets().size(); ++i) {
            auto *one = new QRadioButton(QString::fromUtf8(keyPresets()[i].name));
            one->setObjectName(QStringLiteral("keyPreset%1").arg(i));
            group_.addButton(one, static_cast<int>(i));
            layout->addWidget(one);
        }
        about_->setObjectName(QStringLiteral("keyPresetAbout"));
        layout->addWidget(about_);
        table_->setObjectName(QStringLiteral("keyPresetChanges"));
        table_->setHorizontalHeaderLabels({QStringLiteral("操作"), QStringLiteral("今のキー"), QStringLiteral("変わった後")});
        table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table_->setSelectionMode(QAbstractItemView::NoSelection);
        table_->verticalHeader()->hide();
        table_->horizontalHeader()->setStretchLastSection(true);
        layout->addWidget(table_, 1);
        buttons_->button(QDialogButtonBox::Ok)->setText(QStringLiteral("このキーにする"));
        buttons_->button(QDialogButtonBox::Ok)->setObjectName(QStringLiteral("keyPresetUse"));
        buttons_->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("やめる"));
        layout->addWidget(buttons_);
        resize(640, 560);
        connect(&group_, &QButtonGroup::idToggled, this, [this](int, bool on) {
            if (on) {
                showChanges();
            }
        });
        connect(buttons_, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
        // (The one in use, if it is one of them.)
        int used = 0;
        for (size_t i = 0; i < keyPresets().size(); ++i) {
            used = keyChanges(now_, keyPresets()[i]).empty() ? static_cast<int>(i) : used;
        }
        group_.button(used)->setChecked(true);
        showChanges();
    }
    const KeyPreset &chosen() const { return keyPresets()[static_cast<size_t>(std::max(group_.checkedId(), 0))]; }

private:
    void showChanges() {
        const auto changes = keyChanges(now_, chosen());
        about_->setText(QString::fromUtf8(chosen().about) +
                        (changes.empty() ? QStringLiteral("\n今のキーは、これと同じです。") : QString()));
        table_->setRowCount(static_cast<int>(changes.size()));
        for (int row = 0; row < table_->rowCount(); ++row) {
            const KeyChange &change = changes[static_cast<size_t>(row)];
            table_->setItem(row, 0, new QTableWidgetItem(qs(change.action)));
            table_->setItem(row, 1, new QTableWidgetItem(qs(change.before)));
            table_->setItem(row, 2, new QTableWidgetItem(qs(change.after)));
        }
        table_->resizeColumnsToContents();
        buttons_->button(QDialogButtonBox::Ok)->setEnabled(!changes.empty());
    }

    const SettingValue now_;
    QButtonGroup group_;
    QLabel *about_;
    QTableWidget *table_;
    QDialogButtonBox *buttons_;
};

} // namespace

std::string joinedKeys(const std::vector<std::string> &keys) { return keys.empty() ? "none" : joined(keys); }

std::string withKeys(std::string_view conf, std::string_view action, const std::string &keys) {
    std::vector<std::string> names;
    for (const auto &key : parseKeyBindings(keys)) {
        names.push_back(settingOf(key));
    }
    return withConfList(conf, kSection, action, keys.empty() ? std::nullopt : std::optional(names));
}

std::optional<KeyBinding> bindingOf(const QKeyEvent &event) {
    using S = Key::Sym;
    static constexpr std::pair<int, S> kKeys[] = {
        {Qt::Key_Space, S::Space},       {Qt::Key_Return, S::Return},
        {Qt::Key_Enter, S::Return},      {Qt::Key_Backspace, S::BackSpace},
        {Qt::Key_Delete, S::Delete},     {Qt::Key_Left, S::Left},
        {Qt::Key_Right, S::Right},       {Qt::Key_Up, S::Up},
        {Qt::Key_Down, S::Down},         {Qt::Key_Home, S::Home},
        {Qt::Key_End, S::End},           {Qt::Key_PageUp, S::PageUp},
        {Qt::Key_PageDown, S::PageDown}, {Qt::Key_Tab, S::Tab},
        {Qt::Key_Backtab, S::Tab},       {Qt::Key_Escape, S::Escape},
        {Qt::Key_Henkan, S::Henkan},     {Qt::Key_Muhenkan, S::Muhenkan},
        {Qt::Key_F6, S::F6},             {Qt::Key_F7, S::F7},
        {Qt::Key_F8, S::F8},             {Qt::Key_F9, S::F9},
        {Qt::Key_F10, S::F10}};
    KeyBinding binding;
    const Qt::KeyboardModifiers held = event.modifiers();
    binding.ctrl = held.testFlag(Qt::ControlModifier);
    binding.alt = held.testFlag(Qt::AltModifier);
    binding.super = held.testFlag(Qt::MetaModifier);
    binding.shift = held.testFlag(Qt::ShiftModifier);
    const auto it = std::find_if(std::begin(kKeys), std::end(kKeys),
                                 [&](const auto &named) { return named.first == event.key(); });
    if (it != std::end(kKeys)) {
        binding.sym = it->second;
        return binding;
    }
    if (event.key() <= 0x20 || event.key() > 0x7e) {
        return std::nullopt;
    }
    binding.sym = S::Char;
    binding.ch = static_cast<char>(event.key());
    if (binding.ch >= 'A' && binding.ch <= 'Z') {
        binding.ch = static_cast<char>(binding.ch - 'A' + 'a');
    } else {
        binding.shift = false; // (the character tells)
    }
    return binding;
}

KeyCatcher::KeyCatcher(const QString &text) : QPushButton(text), text_(text) {
    setCheckable(true);
    setAttribute(Qt::WA_InputMethodEnabled, false);
    connect(this, &QPushButton::toggled, this, [this](bool down) {
        setText(down ? QStringLiteral("キーを押してください…") : text_);
    });
}

bool KeyCatcher::event(QEvent *event) {
    if (isChecked()) {
        if (event->type() == QEvent::ShortcutOverride) {
            event->accept(); // (Alt+S is the key here, and not a button)
            return true;
        }
        if (event->type() == QEvent::KeyPress) {
            if (const auto key = bindingOf(*static_cast<QKeyEvent *>(event))) {
                setChecked(false);
                if (caught) {
                    caught(*key);
                }
            }
            return true;
        }
    }
    return QPushButton::event(event);
}

void KeyCatcher::focusOutEvent(QFocusEvent *event) {
    setChecked(false);
    QPushButton::focusOutEvent(event);
}

KeysPage::KeysPage(std::string file)
    : file_(std::move(file)), table_(new QTableWidget(static_cast<int>(keyActions().size()), 2)),
      edit_(new QLineEdit), catcher_(new KeyCatcher(QStringLiteral("キーを押して足す(&P)"))),
      set_(button("keySet", QStringLiteral("割り当てる(&S)"))),
      reset_(button("keyDefault", QStringLiteral("既定に戻す(&D)"))), status_(note({})) {
    auto *layout = new QVBoxLayout(this);
    table_->setObjectName(QStringLiteral("keys"));
    table_->setHorizontalHeaderLabels({QStringLiteral("操作"), QStringLiteral("キー")});
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setAlternatingRowColors(true);
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->setColumnWidth(0, 330);
    for (int row = 0; row < table_->rowCount(); ++row) {
        const QString what = QString::fromUtf8(keyActions()[static_cast<size_t>(row)].description);
        table_->setItem(row, 0, new QTableWidgetItem(what));
        table_->setItem(row, 1, new QTableWidgetItem);
        table_->item(row, 0)->setToolTip(what);
    }
    layout->addWidget(table_, 1);

    edit_->setObjectName(QStringLiteral("keyEdit"));
    edit_->setAccessibleName(QStringLiteral("選んだ操作のキー"));
    catcher_->setObjectName(QStringLiteral("keyPress"));
    status_->setObjectName(QStringLiteral("keyStatus"));
    auto *line = new QHBoxLayout;
    line->addWidget(edit_, 1);
    line->addWidget(catcher_);
    line->addWidget(set_);
    line->addWidget(reset_);
    layout->addLayout(line);
    layout->addWidget(status_);
    layout->addWidget(note(QStringLiteral(
        "操作を選び、「キーを押して足す」を押してからキーを押すか、キーを空白で区切って書きます"
        "（例: space Control+j F7）。none でキーなしにします。")));
    auto *preset = button("keyPreset", QStringLiteral("ほかの日本語入力に合わせる(&M)..."));
    preset->setToolTip(QStringLiteral("MS-IME 風か ATOK 風のキーにします。変わるキーを見てから決められます。"));
    connect(preset, &QPushButton::clicked, this, [this] { choosePreset(); });
    auto *styles = new QHBoxLayout;
    styles->addWidget(preset);
    styles->addStretch(1);
    layout->addLayout(styles);
    auto *tool = button("openConfigtool", QStringLiteral("Fcitx5 の設定を開く(&F)..."));
    connect(tool, &QPushButton::clicked, this, [this] {
        const QString program = QStandardPaths::findExecutable(QStringLiteral("fcitx5-configtool"));
        if (program.isEmpty() || !QProcess::startDetached(program, {})) {
            status_->setText(QStringLiteral("fcitx5-configtool を起動できません。"));
        }
    });
    auto *below = new QHBoxLayout;
    below->addWidget(note(QStringLiteral(
                         "Aster のオンとオフのキーは、Fcitx5 の「グローバルオプション」にあります。")), 1);
    below->addWidget(tool);
    layout->addLayout(below);

    connect(table_, &QTableWidget::currentCellChanged, this, [this](int row) { showRow(row); });
    connect(set_, &QPushButton::clicked, this, [this] { assign(); });
    connect(edit_, &QLineEdit::returnPressed, this, [this] { assign(); });
    connect(reset_, &QPushButton::clicked, this, [this] { save(std::nullopt); });
    catcher_->caught = [this](const KeyBinding &key) {
        const QString text = edit_->text().trimmed();
        const QString name = qs(settingOf(key));
        edit_->setText(text.isEmpty() || text == QStringLiteral("none") ? name : text + ' ' + name);
        assign();
    };
    load();
    table_->setCurrentCell(0, 0);
}

void KeysPage::load() {
    const std::string conf = readFile(file_).value_or("");
    std::vector<Keys> keys;
    for (const auto &action : keyActions()) {
        keys.push_back(confList(conf, kSection, action.name));
    }
    if (keys == keys_) {
        return;
    }
    keys_ = std::move(keys);
    for (int row = 0; row < table_->rowCount(); ++row) {
        const auto at = static_cast<size_t>(row);
        const std::string now = keysOf(keys_[at], keyActions()[at]);
        QFont font = table_->font();
        font.setBold(keys_[at].has_value()); // (changed)
        table_->item(row, 1)->setFont(font);
        table_->item(row, 1)->setText(now.empty() ? QStringLiteral("（なし）") : qs(now));
    }
    showRow(table_->currentRow());
}

void KeysPage::select(const std::string &action) {
    for (size_t i = 0; i < keyActions().size(); ++i) {
        if (keyActions()[i].name == action) {
            table_->setCurrentCell(static_cast<int>(i), 0);
            table_->setFocus();
        }
    }
}

void KeysPage::showRow(int row) {
    if (row < 0) {
        return;
    }
    const auto at = static_cast<size_t>(row);
    const std::string now = keysOf(keys_[at], keyActions()[at]);
    edit_->setText(now.empty() ? QStringLiteral("none") : qs(now));
    reset_->setEnabled(keys_[at].has_value());
    status_->setText(others(row, parseKeyBindings(now)));
}

// What else the keys do at the same time ("": nothing).
QString KeysPage::others(int row, const std::vector<KeyBinding> &keys) const {
    const KeyActionInfo &own = keyActions()[static_cast<size_t>(row)];
    QStringList names;
    for (size_t i = 0; i < keys_.size(); ++i) {
        const KeyActionInfo &other = keyActions()[i];
        const bool together = (own.input && other.input) || (own.conversion && other.conversion) ||
                              (own.idle && other.idle);
        // (Those of the arrows are meant to be so: see Keymap::lookup.)
        const auto moves = [](KeyAction action) {
            return action == KeyAction::Left || action == KeyAction::Right ||
                   action == KeyAction::PrevSegment || action == KeyAction::NextSegment;
        };
        if (static_cast<int>(i) == row || !together || (moves(own.action) && moves(other.action))) {
            continue;
        }
        for (const auto &key : parseKeyBindings(keysOf(keys_[i], other))) {
            if (std::find(keys.begin(), keys.end(), key) != keys.end()) {
                names << qs(nameOf(key)) + QStringLiteral("（") +
                             QString::fromUtf8(other.description) + QStringLiteral("）");
            }
        }
    }
    return names.isEmpty() ? QString()
                           : QStringLiteral("ほかの操作にも割り当てられているキー: ") +
                                 names.join(QStringLiteral("、")) +
                                 QStringLiteral("。両方が働くときは、一覧で上にあるほうが働きます。");
}

void KeysPage::assign() {
    const int row = table_->currentRow();
    std::vector<std::string> unknown;
    const auto keys = parseKeyBindings(edit_->text().toStdString(), &unknown);
    if (row < 0) {
        return;
    }
    if (!unknown.empty()) {
        status_->setText(QStringLiteral("「") + qs(unknown.front()) +
                         QStringLiteral("」というキーはありません。"));
        return;
    }
    if (edit_->text().trimmed().isEmpty() ||
        keys == parseKeyBindings(keyActions()[static_cast<size_t>(row)].defaults)) {
        save(std::nullopt);
        return;
    }
    std::vector<std::string> names;
    for (const auto &key : keys) {
        names.push_back(settingOf(key));
    }
    save(names);
}

void KeysPage::choosePreset() {
    PresetDialog dialog(
        [this](const std::string &key) {
            for (size_t i = 0; i < keyActions().size(); ++i) {
                if (key == std::string("Key") + keyActions()[i].name) {
                    return keys_[i] ? joinedKeys(*keys_[i]) : std::string();
                }
            }
            return std::string();
        },
        this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    auto conf = readFile(file_);
    for (const auto &[setting, keys] : settingsOf(dialog.chosen())) {
        conf = conf ? std::optional(withKeys(*conf, setting.substr(3), keys)) : conf;
    }
    if (!conf || !writeFile(file_, *conf)) {
        status_->setText(QStringLiteral("保存できません: ") + qs(file_));
        return;
    }
    reloadFcitx();
    load();
}

void KeysPage::save(const Keys &keys) {
    const int row = table_->currentRow();
    if (row < 0) {
        return;
    }
    const auto conf = readFile(file_);
    const char *name = keyActions()[static_cast<size_t>(row)].name;
    if (!conf || !writeFile(file_, withConfList(*conf, kSection, name, keys))) {
        status_->setText(QStringLiteral("保存できません: ") + qs(file_));
        return;
    }
    reloadFcitx();
    load();
    showRow(row);
}

} // namespace aster
