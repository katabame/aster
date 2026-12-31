#pragma once

#include "guide.h"

#include <QDialog>

#include <functional>
#include <map>
#include <string>

class QLabel;
class QPushButton;
class QVBoxLayout;

namespace aster {

class TrialWidget;

// The first settings (Guide), a page a subject, with a field to try them in. They are saved
// together in the end, by `save`.
class GuideDialog : public QDialog {
public:
    // `trial` makes a field with the settings that `value` has.
    using MakeTrial = std::function<TrialWidget *(SettingValue value, QWidget *parent)>;
    GuideDialog(SettingValue now, MakeTrial makeTrial, QWidget *parent);
    std::function<bool(const std::map<std::string, std::string> &)> save;

private:
    void showTopic();
    void go(bool forward);

    Guide guide_;
    QLabel *title_, *text_, *sample_;
    QWidget *options_ = nullptr;
    QVBoxLayout *middle_;
    TrialWidget *trial_;
    QPushButton *back_, *next_;
};

} // namespace aster
