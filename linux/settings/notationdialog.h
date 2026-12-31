#pragma once

#include "ownnotation.h"
#include "window.h"

#include <QComboBox>
#include <QDialog>

#include <functional>

namespace aster {

// Changes the user's own ways to write words. Nothing is kept until `save`.
class NotationDialog : public QDialog {
public:
    NotationDialog(OwnNotation &own, QWidget *parent);
    std::function<bool()> save; // false: it stays open
    void accept() override;
    void reject() override;

private:
    void load();
    void edit(bool add);

    OwnNotation &own_;
    const std::string before_;
    Table *table_;
    QPushButton *edit_, *remove_;
    QComboBox *longVowel_;
};

} // namespace aster
