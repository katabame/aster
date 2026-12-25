#pragma once

#include <QDialog>
#include <QDialogButtonBox>
#include <QLineEdit>

#include <string>

namespace aster {

// Asks for the passphrase to encrypt with, which it can make up, or for that of a file.
class PassphraseDialog : public QDialog {
public:
    enum class Kind {
        New,       // long enough
        NewOrNone, // or nothing: not encrypted
        Known,     // whatever it was made with
    };
    PassphraseDialog(Kind kind, const QString &title, const QString &about, QWidget *parent);
    std::string passphrase() const; // empty: none
    void accept() override;

private:
    const Kind kind_;
    QLineEdit *field_;
};

} // namespace aster
