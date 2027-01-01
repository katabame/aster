#pragma once

#include "ownnotation.h"
#include "window.h"
#include "writingstyles.h"

#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QTreeWidget>

#include <functional>
#include <vector>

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

// Shows changes of how things are written, of which those with a tick are made: for one of some
// styles, or (without those) for what was learned.
class StyleDialog : public QDialog {
public:
    using Find = std::function<std::vector<StyleChange>(size_t style)>;
    StyleDialog(const QString &title, const QString &about, const std::vector<WritingStyle> &styles,
                Find find, QWidget *parent);
    std::vector<StyleChange> chosen() const;

private:
    void show(size_t style);

    const std::vector<WritingStyle> styles_;
    const Find find_;
    std::vector<StyleChange> changes_;
    QLabel *about_ = nullptr;
    QTreeWidget *list_;
    QPushButton *take_;
};

} // namespace aster
