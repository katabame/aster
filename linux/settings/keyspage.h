#pragma once

#include "keymap.h"

#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QWidget>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// The key that was pressed. nullopt: one that Aster does not know, or Shift and the like alone.
std::optional<KeyBinding> bindingOf(const QKeyEvent &event);

// Takes the next key that is pressed while it is down (it is clicked first).
class KeyCatcher : public QPushButton {
public:
    explicit KeyCatcher(const QString &text);
    std::function<void(const KeyBinding &)> caught;

protected:
    bool event(QEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    const QString text_;
};

// The keys of an action in one line, as the settings on Windows have them ("none": none are).
std::string joinedKeys(const std::vector<std::string> &keys);
// The settings with these ("": the default ones) for an action.
std::string withKeys(std::string_view conf, std::string_view action, const std::string &keys);

// Which key does what (the group Keys of conf/aster.conf).
class KeysPage : public QWidget {
public:
    explicit KeysPage(std::string file);
    void load();
    void select(const std::string &action); // by its name

private:
    using Keys = std::optional<std::vector<std::string>>; // nullopt: the default ones
    void showRow(int row);
    void save(const Keys &keys);
    void assign();
    void choosePreset();
    QString others(int row, const std::vector<KeyBinding> &keys) const;

    const std::string file_;
    std::vector<Keys> keys_; // of keyActions()
    QTableWidget *table_;
    QLineEdit *edit_;
    KeyCatcher *catcher_;
    QPushButton *set_, *reset_;
    QLabel *status_;
};

} // namespace aster
