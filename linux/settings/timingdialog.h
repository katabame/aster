#pragma once

#include "chordfit.h"
#include "keymap.h"

#include <QDialog>

#include <optional>

class QLabel;
class QPushButton;

namespace aster {

// Finds the times of keys pressed together (ChordFit) from sentences that are typed here. What
// was typed is not kept.
class TimingDialog : public QDialog {
public:
    // `layout` null: romaji. The thumb keys are those of the settings.
    TimingDialog(std::shared_ptr<const KanaLayout> layout, std::shared_ptr<const ChordTable> table,
                 const ChordTiming &now, std::optional<KeyBinding> left,
                 std::optional<KeyBinding> right, QWidget *parent);
    // What was found, once it is accepted.
    ChordTiming found;

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    unsigned keyOf(const QKeyEvent &event) const;
    void show_();
    void next();

    const bool layout_;
    FitRun run_;
    const std::optional<KeyBinding> left_, right_;
    QLabel *progress_, *sentence_, *typed_, *status_;
    QPushButton *use_;
};

} // namespace aster
