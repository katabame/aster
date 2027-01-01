#pragma once

#include "contacts.h"

#include <QDialog>
#include <QPushButton>
#include <QTableWidget>

#include <vector>

namespace aster {

// Shows the names of an address book, of which those with a tick become words.
class ContactsDialog : public QDialog {
public:
    // `there`: how many words the dictionary of names has already, which they take the place of.
    ContactsDialog(const Contacts &contacts, size_t there, QWidget *parent);
    std::vector<UserWord> chosen() const;

private:
    void count();

    const std::vector<UserWord> words_;
    QTableWidget *table_;
    QPushButton *put_;
};

} // namespace aster
