#pragma once

#include "romajiedit.h"
#include "window.h"

#include <QDialog>

#include <functional>
#include <vector>

namespace aster {

// Changes a romaji table. Nothing is kept until `save`.
class RomajiDialog : public QDialog {
public:
    RomajiDialog(RomajiEditor &editor, QWidget *parent);
    std::function<bool()> save; // false: it stays open
    void accept() override;
    void reject() override;

private:
    void load(const std::string &select = {});
    void showTyped();
    void edit(bool add);
    void remove();
    void restore();
    void importFile();
    void exportFile();

    RomajiEditor &editor_;
    const std::string before_;
    Table *table_;
    std::vector<RomajiEditor::Row> rows_;
    QPushButton *edit_, *remove_, *restore_;
    QLineEdit *keys_;
    QLabel *typed_, *status_;
};

} // namespace aster
