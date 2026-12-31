#pragma once

#include "chordedit.h"
#include "window.h"

#include <QDialog>

#include <functional>
#include <optional>
#include <vector>

namespace aster {

// Changes a table of chords. Nothing is kept until `save`.
class ChordDialog : public QDialog {
public:
    ChordDialog(ChordEditor &editor, QWidget *parent);
    std::function<bool()> save; // false: it stays open
    std::function<std::vector<ChordSuggestion>()> suggest; // from what was learned
    std::function<void()> openText; // the file, once it is saved
    void accept() override;
    void reject() override;

private:
    void load(const std::string &select = {});
    void showTyped();
    void edit(bool add);
    void remove();
    void addSuggested();

    ChordEditor &editor_;
    const std::string before_;
    Table *table_;
    std::vector<ChordEditor::Row> rows_;
    QPushButton *edit_, *remove_;
    QLineEdit *keys_;
    QLabel *typed_, *status_;
};

} // namespace aster
