#pragma once

#include "textwords.h"

#include <QCheckBox>
#include <QDialog>
#include <QLabel>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QStringList>
#include <QTableWidget>

#include <vector>

namespace aster {

// Has `program` (aster-cli --text-words) look for words to learn in the user's
// texts, and asks which of them to learn.
class TextWordsDialog : public QDialog {
public:
    TextWordsDialog(const QString &program, const QStringList &arguments, QWidget *parent);
    ~TextWordsDialog() override;
    // Those to learn, once it was accepted.
    std::vector<TextWord> chosen() const;
    const TextWordsReport &report() const { return report_; }

private:
    void finished(bool ok);
    void fill();
    void count();

    QProcess process_;
    TextWordsReport report_;
    QLabel *message_;
    QProgressBar *progress_;
    QCheckBox *all_;
    QTableWidget *table_;
    QPushButton *learn_, *close_;
};

} // namespace aster
