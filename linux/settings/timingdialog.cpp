#include "timingdialog.h"

#include "common.h"
#include "keymap.h"
#include "keyspage.h"

#include <QDialogButtonBox>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace aster {

TimingDialog::TimingDialog(std::shared_ptr<const KanaLayout> layout,
                           std::shared_ptr<const ChordTable> table, const ChordTiming &now,
                           std::optional<KeyBinding> left, std::optional<KeyBinding> right,
                           QWidget *parent)
    : QDialog(parent), found(now), layout_(layout != nullptr),
      run_(std::move(layout), std::move(table), now), left_(std::move(left)),
      right_(std::move(right)) {
    setWindowTitle(QStringLiteral("同時押しを指に合わせる"));
    // (The keys come as they are, without an input method.)
    setAttribute(Qt::WA_InputMethodEnabled, false);
    auto *box = new QVBoxLayout(this);
    box->addWidget(note(QStringLiteral(
        "いつもの速さで、下の文を同時押しで打ってください。打ち終えたら Enter で次の文に進みます。\n"
        "打ち直すときは BackSpace を押すと、その文の初めからになります。打った内容は残しません。")));
    progress_ = new QLabel;
    box->addWidget(progress_);
    auto line = [box](const char *name, double size) {
        auto *label = new QLabel;
        label->setObjectName(QString::fromLatin1(name));
        QFont font = label->font();
        font.setPointSizeF(font.pointSizeF() * size);
        label->setFont(font);
        label->setWordWrap(true);
        label->setMinimumHeight(label->fontMetrics().height() * 2);
        box->addWidget(label);
        return label;
    };
    sentence_ = line("timingSentence", 1.5);
    typed_ = line("timingTyped", 1.5);
    status_ = note(QString());
    status_->setObjectName(QStringLiteral("timingStatus"));
    box->addWidget(status_);
    auto *buttons = new QDialogButtonBox;
    use_ = buttons->addButton(QStringLiteral("この判定を使う(&U)"), QDialogButtonBox::AcceptRole);
    use_->setObjectName(QStringLiteral("timingUse"));
    auto *cancel = buttons->addButton(QStringLiteral("キャンセル"), QDialogButtonBox::RejectRole);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    box->addWidget(buttons);
    for (QPushButton *one : {use_, cancel}) { // (Space and Enter are typed)
        one->setAutoDefault(false);
        one->setFocusPolicy(Qt::NoFocus);
    }
    setFocusPolicy(Qt::StrongFocus);
    installEventFilter(this);
    resize(560, sizeHint().height());
    show_();
}

// A letter, or the code of the key as the layout has it (0: it is not for this).
unsigned TimingDialog::keyOf(const QKeyEvent &event) const {
    if (!layout_) {
        const int key = event.key();
        return key >= Qt::Key_A && key <= Qt::Key_Z ? static_cast<unsigned>(key - Qt::Key_A + 'a') : 0;
    }
    if (auto binding = bindingOf(event)) {
        binding->shift = false;
        if (left_ && *binding == *left_) {
            return KanaLayout::kLeftThumb;
        }
        if (right_ && *binding == *right_) {
            return KanaLayout::kRightThumb;
        }
    }
    const quint32 code = event.nativeScanCode(); // (of XKB, 8 above that of the kernel)
    return code > 8 ? code - 8 : 0;
}

bool TimingDialog::eventFilter(QObject *object, QEvent *event) {
    const bool down = event->type() == QEvent::KeyPress;
    if (!down && event->type() != QEvent::KeyRelease) {
        return QDialog::eventFilter(object, event);
    }
    const auto &key = *static_cast<QKeyEvent *>(event);
    if (key.key() == Qt::Key_Escape) {
        return QDialog::eventFilter(object, event);
    }
    if (key.isAutoRepeat() || run_.sentence().empty()) {
        return true;
    }
    const bool thumb = keyOf(key) >= KanaLayout::kLeftThumb;
    if (down && !thumb && (key.key() == Qt::Key_Return || key.key() == Qt::Key_Enter)) {
        next();
    } else if (down && !thumb && key.key() == Qt::Key_Backspace) {
        run_.again();
    } else if (const unsigned code = keyOf(key)) {
        run_.key(code, static_cast<uint32_t>(key.timestamp()), down);
    }
    show_();
    return true;
}

void TimingDialog::next() {
    if (!run_.next() || !run_.sentence().empty()) {
        return;
    }
    const auto result = run_.result();
    found = result.timing;
    status_->setText(qs(describeFit(result)));
}

void TimingDialog::show_() {
    const bool over = run_.sentence().empty();
    progress_->setText(over ? QStringLiteral("終わりました") : qs(run_.progress()));
    sentence_->setText(qs(run_.sentence()));
    typed_->setText(qs(run_.typed()));
    use_->setEnabled(over);
}

} // namespace aster
