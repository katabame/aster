#include "trialwidget.h"

#include "common.h"
#include "keyspage.h"
#include "utf8.h"

#include <QKeyEvent>
#include <QLabel>
#include <QStandardPaths>
#include <QVBoxLayout>

#include <cctype>

namespace aster {

CliBackend::CliBackend(QStringList arguments, std::function<void(ConversionResult)> onResult,
                       std::function<void()> onError)
    : arguments_(std::move(arguments)) {
    QObject::connect(&process_, &QProcess::readyReadStandardOutput, &process_, [this, onResult] {
        const QByteArray bytes = process_.readAllStandardOutput();
        reader_.append(bytes.data(), static_cast<size_t>(bytes.size()));
        std::string payload;
        for (bool error = false; reader_.next(payload, error);) {
            if (protocol::Message message;
                protocol::decode(payload, message) && message.type == protocol::Type::Result) {
                onResult(std::move(message.result));
            }
        }
    });
    QObject::connect(&process_, &QProcess::errorOccurred, &process_, [onError] { onError(); });
    process_.setStandardErrorFile(QProcess::nullDevice());
    process_.start(QStringLiteral("aster-cli"), QStringList{QStringLiteral("--backend")} + arguments_);
}

CliBackend::~CliBackend() {
    process_.disconnect();
    process_.closeWriteChannel(); // (it ends)
    if (!process_.waitForFinished(500)) {
        process_.kill();
        process_.waitForFinished(500);
    }
}

void CliBackend::send(const protocol::Message &message) {
    const std::string frame = protocol::encode(message);
    process_.write(frame.data(), static_cast<qint64>(frame.size()));
}

void CliBackend::submit(ConversionRequest request) {
    protocol::Message message;
    message.type = protocol::Type::Submit;
    message.request = std::move(request);
    send(message);
}

void CliBackend::cancel() {
    protocol::Message message;
    message.type = protocol::Type::Cancel;
    send(message);
}

void CliBackend::preload() {
    protocol::Message message;
    message.type = protocol::Type::Preload;
    send(message);
}

TrialWidget::MakeBackend TrialWidget::makeBackend;

TrialWidget::TrialWidget(Settings settings, QWidget *parent)
    : QFrame(parent), settings_(std::move(settings)), text_(new QLabel), below_(new QLabel) {
    setObjectName(QStringLiteral("trial"));
    setAccessibleName(QStringLiteral("試し打ちの欄"));
    setFrameShape(QFrame::StyledPanel);
    setAutoFillBackground(true);
    setBackgroundRole(QPalette::Base);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled, false); // (the keys come as they are)
    setCursor(Qt::IBeamCursor);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 6, 10, 6);
    text_->setObjectName(QStringLiteral("trialText"));
    below_->setObjectName(QStringLiteral("trialBelow"));
    for (QLabel *label : {text_, below_}) {
        label->setTextFormat(Qt::RichText);
        label->setWordWrap(true);
        layout->addWidget(label);
    }
    QFont large = text_->font();
    large.setPointSizeF(large.pointSizeF() * 1.25);
    text_->setFont(large);
    // (The list has room from the beginning: nothing below it moves.)
    below_->setAlignment(Qt::AlignTop);
    below_->setMinimumHeight(below_->fontMetrics().lineSpacing() * 3);
    show_();
}

void TrialWidget::start() {
    const QStringList arguments = settings_.arguments ? settings_.arguments() : QStringList();
    if (trial_ && arguments == arguments_) {
        return;
    }
    failed_ = false;
    trial_.reset();
    backend_.reset();
    arguments_ = arguments;
    auto onResult = [this](ConversionResult result) {
        if (trial_) {
            trial_->onResult(std::move(result));
        }
    };
    if (makeBackend) {
        backend_ = makeBackend(onResult);
    } else {
        backend_ = std::make_unique<CliBackend>(arguments, onResult, [this] {
            failed_ = true;
            show_();
        });
    }
    auto dataFile = [](const char *name) {
        return QStandardPaths::locate(QStandardPaths::GenericDataLocation,
                                      QStringLiteral("aster/") + QString::fromLatin1(name))
            .toStdString();
    };
    trial_ = std::make_unique<Trial>(
        *backend_,
        Trial::Data{dataFile("mozc-extras.tsv"), dataFile("emoji-shortcodes.tsv"), dataFile("english.txt")},
        [this] { show_(); });
    SessionConfig config;
    settings_.config(config);
    trial_->setConfig(config);
    backend_->preload();
}

void TrialWidget::reload() {
    if (!trial_) {
        return; // (nobody tried anything yet)
    }
    start();
    SessionConfig config;
    settings_.config(config);
    trial_->setConfig(config);
}

std::optional<Key> TrialWidget::keyOf(const QKeyEvent &event) {
    Key key;
    const auto binding = bindingOf(event);
    const auto held = event.modifiers();
    key.shift = held.testFlag(Qt::ShiftModifier);
    key.ctrl = held.testFlag(Qt::ControlModifier);
    key.alt = held.testFlag(Qt::AltModifier);
    key.super = held.testFlag(Qt::MetaModifier);
    key.time = static_cast<uint32_t>(event.timestamp());
    key.code = event.nativeScanCode() > 8 ? event.nativeScanCode() - 8 : 0;
    const int code = event.key();
    if (code == Qt::Key_Shift || code == Qt::Key_Control || code == Qt::Key_Alt || code == Qt::Key_Meta ||
        code == Qt::Key_AltGr) {
        key.modifier = true;
        return key;
    }
    if (!binding) {
        return key; // (one without a character: it may be a kana all the same)
    }
    key.sym = binding->sym;
    if (key.sym == Key::Sym::Char) {
        const QString text = event.text();
        const char16_t typed = text.size() == 1 ? text[0].unicode() : u'\0';
        key.ch = typed > 0x20 && typed < 0x7f ? static_cast<char>(typed)
                 : key.shift ? static_cast<char>(std::toupper(static_cast<unsigned char>(binding->ch)))
                             : binding->ch;
    }
    return key;
}

bool TrialWidget::event(QEvent *event) {
    const auto type = event->type();
    if (type != QEvent::KeyPress && type != QEvent::KeyRelease && type != QEvent::ShortcutOverride) {
        return QFrame::event(event);
    }
    const auto &pressed = *static_cast<QKeyEvent *>(event);
    const auto key = keyOf(pressed);
    // Tab leaves the field, unless there is something to be done with it; so does Escape.
    const bool idle = !trial_ || trial_->view().preedit.empty();
    if (!key || (idle && (key->sym == Key::Sym::Tab || key->sym == Key::Sym::Escape) &&
                 (!trial_ || trial_->view().candidates.empty()))) {
        return QFrame::event(event);
    }
    if (type == QEvent::ShortcutOverride) {
        event->accept();
        return true;
    }
    start();
    if (type == QEvent::KeyPress) {
        trial_->press(*key);
    } else if (!pressed.isAutoRepeat()) {
        trial_->release(*key);
    }
    event->accept();
    return true;
}

void TrialWidget::focusInEvent(QFocusEvent *event) {
    QFrame::focusInEvent(event);
    // (The model is there once something is converted. The settings may be others by now.)
    const bool there = trial_ != nullptr;
    start();
    if (there) {
        reload();
    }
    show_();
}

void TrialWidget::focusOutEvent(QFocusEvent *event) {
    QFrame::focusOutEvent(event);
    show_();
}

void TrialWidget::show_() {
    const auto escaped = [](const std::string &text) { return qs(text).toHtmlEscaped(); };
    if (!trial_ || (trial_->left().empty() && trial_->right().empty() && trial_->view().preedit.empty() &&
                    !hasFocus())) {
        text_->setText(QStringLiteral("<span style=\"color:gray\">試し打ち: ここをクリックして、今の設定で打ってみてください</span>"));
        below_->setText(failed_ ? QStringLiteral("変換できません（aster-cli を起動できません）") : QString());
        return;
    }
    const QString caret = hasFocus() ? QStringLiteral("<b>|</b>") : QString();
    const SessionView &view = trial_->view();
    QString text = escaped(toU8(trial_->left()));
    if (view.preedit.empty()) {
        text += caret;
    }
    size_t at = 0;
    for (const auto &part : view.preedit) {
        std::string before = part.text, after;
        const bool here = view.cursor >= at && view.cursor <= at + part.text.size() &&
                          (view.cursor > at || at == 0);
        if (here) {
            before = part.text.substr(0, view.cursor - at);
            after = part.text.substr(view.cursor - at);
        }
        at += part.text.size();
        text += (part.highlighted ? QStringLiteral("<span style=\"background-color:palette(highlight);"
                                                   "color:palette(highlighted-text)\">")
                                  : QStringLiteral("<u>")) +
                escaped(before) + (here ? caret : QString()) + escaped(after) +
                (part.highlighted ? QStringLiteral("</span>") : QStringLiteral("</u>"));
    }
    text_->setText(text + escaped(toU8(trial_->right())));
    QString below = failed_ ? QStringLiteral("変換できません（aster-cli を起動できません）")
                            : escaped(trial_->told().empty() ? view.aux : trial_->told());
    const int page = std::max(view.pageSize, 1);
    const int first = view.selected >= 0 ? view.selected / page * page : 0;
    QString candidates;
    for (int i = first; i < std::min<int>(first + page, static_cast<int>(view.candidates.size())); ++i) {
        const auto &one = view.candidates[static_cast<size_t>(i)];
        QString item = (view.conversion ? QString::number(i - first + 1) + QStringLiteral(". ") : QString()) +
                       escaped(one.text);
        if (!one.comment.empty()) {
            item += QStringLiteral(" <span style=\"color:gray\">") + escaped(one.comment) + QStringLiteral("</span>");
        }
        candidates += (i == view.selected ? QStringLiteral("<b>") + item + QStringLiteral("</b>") : item) +
                      QStringLiteral("　 ");
    }
    below_->setText(below + (below.isEmpty() || candidates.isEmpty() ? QString() : QStringLiteral("<br>")) +
                    candidates);
}

} // namespace aster
