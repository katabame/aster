#include "contactsdialog.h"

#include "common.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace aster {

ContactsDialog::ContactsDialog(const Contacts &contacts, size_t there, QWidget *parent)
    : QDialog(parent), words_(contacts.words), table_(new QTableWidget(0, 3)),
      put_(button("contactsPut", QStringLiteral("選んだ語を入れる(&P)"))) {
    setWindowTitle(QStringLiteral("連絡先から取り込む"));
    QString text = QStringLiteral("%1 人の連絡先に、読みの付いた名前が %2 個ありました。入れない語を外してください。")
                       .arg(contacts.people)
                       .arg(words_.size());
    if (contacts.unread > 0) {
        text += QStringLiteral("読みの付いていない %1 人は入れません。").arg(contacts.unread);
    }
    text += QStringLiteral("\n用途別の辞書（contacts.tsv）に入れます。メールアドレスや電話番号は読みません。");
    if (there > 0) {
        text += QStringLiteral("前に入れた %1 語と入れ替えます。").arg(there);
    }
    auto *told = note(text);
    told->setObjectName(QStringLiteral("contactsTold"));
    table_->setObjectName(QStringLiteral("contactsWords"));
    table_->setHorizontalHeaderLabels({QStringLiteral("語"), QStringLiteral("読み"), QStringLiteral("種類")});
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->setRowCount(static_cast<int>(words_.size()));
    for (int row = 0; row < table_->rowCount(); ++row) {
        const UserWord &word = words_[static_cast<size_t>(row)];
        auto *item = new QTableWidgetItem(qs(word.text));
        item->setCheckState(Qt::Checked);
        table_->setItem(row, 0, item);
        table_->setItem(row, 1, new QTableWidgetItem(qs(word.reading)));
        table_->setItem(row, 2, new QTableWidgetItem(qs(word.pos)));
    }
    table_->resizeColumnsToContents();

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(told);
    layout->addWidget(table_, 1);
    auto *buttons = new QHBoxLayout;
    auto *close = button("contactsClose", QStringLiteral("やめる(&C)"));
    buttons->addStretch(1);
    buttons->addWidget(put_);
    buttons->addWidget(close);
    layout->addLayout(buttons);
    resize(560, 480);
    connect(put_, &QPushButton::clicked, this, &QDialog::accept);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    connect(table_, &QTableWidget::itemChanged, this, [this] { count(); });
    count();
}

void ContactsDialog::count() { put_->setEnabled(!chosen().empty()); }

std::vector<UserWord> ContactsDialog::chosen() const {
    std::vector<UserWord> out;
    for (int row = 0; row < table_->rowCount(); ++row) {
        if (table_->item(row, 0)->checkState() == Qt::Checked) {
            out.push_back(words_[static_cast<size_t>(row)]);
        }
    }
    return out;
}

} // namespace aster
