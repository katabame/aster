#include "passphrasedialog.h"

#include "common.h"
#include "secret.h"

#include <QHBoxLayout>
#include <QMessageBox>
#include <QVBoxLayout>

namespace aster {

PassphraseDialog::PassphraseDialog(Kind kind, const QString &title, const QString &about, QWidget *parent)
    : QDialog(parent), kind_(kind), field_(new QLineEdit) {
    setWindowTitle(title);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(note(about));
    auto *line = new QHBoxLayout;
    auto *label = new QLabel(QStringLiteral("合言葉(&P)"));
    label->setBuddy(field_);
    field_->setObjectName(QStringLiteral("passphrase"));
    // (Without an input method, which would learn it.)
    field_->setAttribute(Qt::WA_InputMethodEnabled, false);
    line->addWidget(label);
    line->addWidget(field_, 1);
    if (kind != Kind::Known) {
        auto *make = button("passphraseMake", QStringLiteral("作る(&M)"));
        make->setToolTip(QStringLiteral("人には当てられない合言葉を作ります。"));
        connect(make, &QPushButton::clicked, this, [this] {
            field_->setText(qs(secret::newPassphrase()));
            field_->setFocus();
            field_->selectAll(); // (to be copied)
        });
        line->addWidget(make);
    }
    layout->addLayout(line);
    if (kind != Kind::Known) {
        layout->addWidget(note(QStringLiteral(
            "合言葉はどこにも保存しません。パスワード管理アプリなどに控えてください。")));
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("キャンセル"));
    connect(buttons, &QDialogButtonBox::accepted, this, &PassphraseDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    resize(500, sizeHint().height());
}

std::string PassphraseDialog::passphrase() const {
    return secret::passphraseOf(field_->text().toStdString());
}

void PassphraseDialog::accept() {
    const QString text = qs(passphrase());
    if (text.isEmpty() && kind_ != Kind::NewOrNone) {
        field_->setFocus();
        return;
    }
    if (!text.isEmpty() && kind_ != Kind::Known &&
        text.size() < static_cast<qsizetype>(secret::kShortestPassphrase)) {
        QMessageBox::information(this, windowTitle(),
                                 QStringLiteral("%1 文字以上の合言葉にしてください。短いと、当てられます。")
                                     .arg(secret::kShortestPassphrase));
        return;
    }
    QDialog::accept();
}

} // namespace aster
