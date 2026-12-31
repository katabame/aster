#pragma once

#include "protocol.h"
#include "trial.h"

#include <QFrame>
#include <QProcess>

#include <functional>
#include <memory>

class QLabel;

namespace aster {

// aster-cli --backend: converts for this window as the input method does, with the model and the
// dictionaries, in a process of its own that ends with it.
class CliBackend : public Backend {
public:
    CliBackend(QStringList arguments, std::function<void(ConversionResult)> onResult,
               std::function<void()> onError);
    ~CliBackend() override;

    void submit(ConversionRequest request) override;
    void cancel() override;
    void preload() override;
    void record(const std::string &, const std::string &) override {}
    const QStringList &arguments() const { return arguments_; }

private:
    void send(const protocol::Message &message);

    const QStringList arguments_;
    QProcess process_;
    protocol::FrameReader reader_;
};

// The field to try the settings in (Trial).
class TrialWidget : public QFrame {
public:
    // `config` makes the settings of a session, and `arguments` those of aster-cli that go with
    // them; asked again by reload(). `backend`: another one than aster-cli (in tests).
    struct Settings {
        std::function<void(SessionConfig &)> config;
        std::function<QStringList()> arguments;
    };
    using MakeBackend = std::function<std::unique_ptr<Backend>(std::function<void(ConversionResult)>)>;
    TrialWidget(Settings settings, QWidget *parent = nullptr);
    void reload(); // the settings are others
    static MakeBackend makeBackend; // (null: aster-cli)

protected:
    bool event(QEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    void start();
    void show_();
    static std::optional<Key> keyOf(const QKeyEvent &event);

    Settings settings_;
    QLabel *text_, *below_;
    std::unique_ptr<Backend> backend_;
    std::unique_ptr<Trial> trial_;
    QStringList arguments_;
    bool failed_ = false;
};

} // namespace aster
