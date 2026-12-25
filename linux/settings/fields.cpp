#include "fields.h"

#include "common.h"
#include "conf.h"

#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace aster {

namespace {

using K = SettingKind;

bool isSwitch(const SettingField &field) { return field.kind == K::Check || field.kind == K::KanaInput; }

// As Fcitx5 writes it.
std::string written(const SettingField &field, const std::string &value) {
    return !isSwitch(field) ? value : value == "true" ? "True" : "False";
}

// The words next to a check box, in as many lines as they take. (A QCheckBox has one line.)
class CheckLabel : public QLabel {
public:
    CheckLabel(const QString &text, QCheckBox *box) : QLabel(text), box_(box) {
        setWordWrap(true);
        setBuddy(box);
    }

protected:
    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint())) {
            box_->setFocus(Qt::MouseFocusReason);
            box_->click();
        }
    }

private:
    QCheckBox *box_;
};

// The wheel goes through the page, not through what is under the pointer.
class Unwheeled : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() == QEvent::Wheel) {
            event->ignore();
            return true;
        }
        return QObject::eventFilter(object, event);
    }
};

} // namespace

std::string settingIn(std::string_view conf, const SettingField &field) {
    const auto set = confSetting(conf, field.key);
    return !set              ? field.fallback
           : isSwitch(field) ? (*set == "True" ? "true" : "false")
                             : *set;
}

FieldsWidget::FieldsWidget(SettingsPage page, std::string file, std::map<std::string, QWidget *> own)
    : file_(std::move(file)) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);
    rows_.reserve(settingFields().size()); // (they are referred to)
    for (const SettingField &field : settingFields()) {
        if (field.page == page) {
            const auto it = own.find(field.key);
            addRow(field, it == own.end() ? nullptr : it->second);
        }
    }
    load();
}

void FieldsWidget::addRow(const SettingField &field, QWidget *own) {
    auto *layout = static_cast<QVBoxLayout *>(this->layout());
    Row &row = rows_.emplace_back();
    row.field = &field;
    const QString label = QString::fromUtf8(field.label);
    if (own) {
        row.own = row.control = own;
        layout->addWidget(own);
        return;
    }
    row.reset = new QToolButton;
    row.reset->setObjectName(QString::fromLatin1(field.key) + QStringLiteral("Reset"));
    row.reset->setText(QStringLiteral("↺"));
    row.reset->setToolTip(QStringLiteral("既定に戻す"));
    row.reset->setAccessibleName(label + QStringLiteral(" を既定に戻す"));
    row.reset->setAutoRaise(true);
    QSizePolicy kept = row.reset->sizePolicy(); // (nothing moves when it comes and goes)
    kept.setRetainSizeWhenHidden(true);
    row.reset->setSizePolicy(kept);
    connect(row.reset, &QToolButton::clicked, this, [this, &row] {
        show(row, row.field->fallback);
        save(row);
    });

    auto *line = new QHBoxLayout;
    auto save = [this, &row] { this->save(row); };
    auto named = [&](QWidget *control) {
        row.control = control;
        control->setObjectName(QString::fromLatin1(field.key));
        control->setAccessibleName(label);
        control->setFocusPolicy(Qt::StrongFocus);
        return control;
    };
    switch (field.kind) {
    case K::Check: {
        auto *box = new QCheckBox;
        named(box);
        connect(box, &QCheckBox::clicked, this, save);
        line->addWidget(box, 0, Qt::AlignTop);
        line->addWidget(new CheckLabel(label, box), 1, Qt::AlignTop);
        break;
    }
    case K::Number: {
        auto *number = new QSpinBox;
        named(number)->installEventFilter(new Unwheeled(number));
        number->setRange(field.min, field.max);
        // (Not each of the numbers that are passed on the way: a model may be read again.)
        auto *settled = new QTimer(number);
        settled->setSingleShot(true);
        settled->setInterval(500);
        connect(number, &QSpinBox::valueChanged, settled, qOverload<>(&QTimer::start));
        connect(settled, &QTimer::timeout, this, save);
        connect(number, &QSpinBox::editingFinished, this, save);
        auto *text = note(label);
        text->setBuddy(number);
        line->addWidget(text, 1);
        line->addWidget(number);
        break;
    }
    case K::Choice:
    case K::KanaInput: {
        auto *combo = new QComboBox;
        named(combo)->installEventFilter(new Unwheeled(combo));
        for (const auto &choice : choicesOf(field)) {
            combo->addItem(QString::fromUtf8(choice.name), QString::fromUtf8(choice.value));
        }
        connect(combo, &QComboBox::activated, this, save);
        auto *text = note(label);
        text->setBuddy(combo);
        line->addWidget(text, 1);
        line->addWidget(combo);
        break;
    }
    default: {
        auto *edit = new QLineEdit;
        named(edit);
        connect(edit, &QLineEdit::editingFinished, this, save);
        auto *text = note(label);
        text->setBuddy(edit);
        if (field.kind == K::Key) {
            edit->setMaximumWidth(180);
            line->addWidget(text, 1);
            line->addWidget(edit);
            break;
        }
        layout->addWidget(text);
        layout->addSpacing(-6);
        line->addWidget(edit, 1);
        const std::string_view key = field.key;
        const bool folder = key == "SyncFolder";
        if (folder || key == "ModelPath" || key == "DictionaryPath") {
            auto *browse = button((std::string(key) + "Browse").c_str(), QStringLiteral("選ぶ..."));
            connect(browse, &QPushButton::clicked, this, [this, edit, folder, &row] {
                const QString path =
                    folder ? QFileDialog::getExistingDirectory(this, kTitle, QDir::homePath())
                           : QFileDialog::getOpenFileName(this, kTitle, QDir::homePath());
                if (!path.isEmpty()) {
                    edit->setText(path);
                    this->save(row);
                }
            });
            line->addWidget(browse);
        }
        break;
    }
    }
    line->addWidget(row.reset, 0, Qt::AlignTop);
    layout->addLayout(line);
    row.problem = note({});
    row.problem->setObjectName(QString::fromLatin1(field.key) + QStringLiteral("Note"));
    row.problem->setTextFormat(Qt::PlainText);
    row.problem->setContentsMargins(24, 0, 24, 0);
    row.problem->hide();
    layout->addWidget(row.problem);
}

void FieldsWidget::addBelow(std::string_view key, QWidget *widget) {
    auto *layout = static_cast<QVBoxLayout *>(this->layout());
    for (const Row &row : rows_) {
        if (key == row.field->key) {
            layout->insertWidget(layout->indexOf(row.problem) + 1, widget);
        }
    }
}

// What is in the window, as `value` of a row.
std::string FieldsWidget::shown(const Row &row) const {
    if (const auto *box = qobject_cast<QCheckBox *>(row.control)) {
        return box->isChecked() ? "true" : "false";
    }
    if (const auto *number = qobject_cast<QSpinBox *>(row.control)) {
        return std::to_string(number->value());
    }
    if (const auto *combo = qobject_cast<QComboBox *>(row.control)) {
        return combo->currentData().toString().toStdString();
    }
    return trimmed(static_cast<QLineEdit *>(row.control)->text());
}

void FieldsWidget::show(Row &row, const std::string &value) {
    const QSignalBlocker quiet(row.control);
    if (auto *box = qobject_cast<QCheckBox *>(row.control)) {
        box->setChecked(value == "true");
    } else if (auto *number = qobject_cast<QSpinBox *>(row.control)) {
        bool ok = false;
        const int n = qs(value).toInt(&ok);
        number->setValue(ok ? n : qs(row.field->fallback).toInt());
    } else if (auto *combo = qobject_cast<QComboBox *>(row.control)) {
        combo->setCurrentIndex(std::max(combo->findData(qs(value)), 0));
    } else {
        static_cast<QLineEdit *>(row.control)->setText(qs(value));
    }
    row.reset->setVisible(value != row.field->fallback);
}

void FieldsWidget::load() {
    const std::string conf = readFile(file_).value_or("");
    for (Row &row : rows_) {
        if (row.own) {
            continue;
        }
        const std::string value = settingIn(conf, *row.field);
        // (What is being written there stays.)
        if (value != row.value || shown(row) == value || !row.control->hasFocus()) {
            row.value = value;
            show(row, value);
            tellAbout(row);
        }
    }
}

void FieldsWidget::save(Row &row) {
    const std::string value = shown(row);
    if (value == row.value) {
        tellAbout(row);
        return;
    }
    if (const std::string problem = settingProblem(*row.field, value); !problem.empty()) {
        tellAbout(row, qs(problem) + QStringLiteral("\n（まだ保存していません）"));
        return;
    }
    const auto conf = readFile(file_);
    if (!conf || !writeFile(file_, withConfValue(*conf, row.field->key, written(*row.field, value)))) {
        tellAbout(row, QStringLiteral("保存できません: ") + qs(file_));
        return;
    }
    row.value = value;
    row.reset->setVisible(value != row.field->fallback);
    reloadFcitx();
    if (saved) {
        saved(row.field->key);
    }
    tellAbout(row);
}

// Below the setting: what is wrong with it, or else what there is to tell.
void FieldsWidget::tellAbout(Row &row, const QString &problem) {
    const QString text = !problem.isEmpty() ? problem : row.note ? row.note() : QString();
    QPalette colors;
    if (!problem.isEmpty()) {
        const bool dark = colors.color(QPalette::Window).lightness() < 128;
        colors.setColor(QPalette::WindowText, dark ? QColor(0xff, 0x8a, 0x80) : QColor(0xb3, 0x26, 0x1e));
    }
    row.problem->setPalette(colors);
    row.problem->setText(text);
    row.problem->setVisible(!text.isEmpty());
}

void FieldsWidget::tell(const char *key, std::function<QString()> note) {
    for (Row &row : rows_) {
        if (std::string_view(row.field->key) == key && !row.own) {
            row.note = std::move(note);
            tellAbout(row);
        }
    }
}

QWidget *FieldsWidget::widgetOf(std::string_view key) const {
    const auto it = std::find_if(rows_.begin(), rows_.end(),
                                 [key](const Row &row) { return key == row.field->key; });
    return it == rows_.end() ? nullptr : it->control;
}

} // namespace aster
