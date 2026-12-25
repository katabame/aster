#pragma once

// The settings that Fcitx5 reads from conf/aster.conf, on the pages of the window.

#include "settingfields.h"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QToolButton>
#include <QWidget>

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace aster {

// A setting as it is in the file, in the words of SettingField (true, and not True). Its
// default, if it is not there.
std::string settingIn(std::string_view conf, const SettingField &field);

// The settings of a page, each saved as soon as it is changed.
class FieldsWidget : public QWidget {
public:
    // `own`: widgets for settings that take more than a field, by the name of the setting.
    FieldsWidget(SettingsPage page, std::string file, std::map<std::string, QWidget *> own = {});

    void load(); // what is in the file by now
    // What is told below a setting (""), asked again with each load().
    void tell(const char *key, std::function<QString()> note);
    // Puts something that belongs to a setting below it.
    void addBelow(std::string_view key, QWidget *widget);
    // Called after a setting was saved.
    std::function<void(const std::string &key)> saved;
    // What the keyboard goes to for a setting. nullptr: it is not here.
    QWidget *widgetOf(std::string_view key) const;

private:
    struct Row {
        const SettingField *field = nullptr;
        QWidget *control = nullptr;
        QWidget *own = nullptr; // it does all by itself
        QToolButton *reset = nullptr;
        QLabel *problem = nullptr; // or what is told
        std::function<QString()> note;
        std::string value; // as it was loaded or saved last
    };

    void addRow(const SettingField &field, QWidget *own);
    std::string shown(const Row &row) const;
    void show(Row &row, const std::string &value);
    void save(Row &row);
    void tellAbout(Row &row, const QString &problem = {});

    const std::string file_;
    std::vector<Row> rows_;
};

} // namespace aster
