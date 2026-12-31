#include "guidedialog.h"

#include "common.h"
#include "trialwidget.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

namespace aster {

GuideDialog::GuideDialog(SettingValue now, MakeTrial makeTrial, QWidget *parent)
    : QDialog(parent), guide_(std::move(now)), title_(new QLabel), text_(new QLabel),
      sample_(new QLabel), middle_(new QVBoxLayout) {
    setWindowTitle(QStringLiteral("はじめに"));
    trial_ = makeTrial([this](const std::string &key) { return guide_.value(key); }, this);
    QFont large = title_->font();
    large.setPointSizeF(large.pointSizeF() * 1.4);
    large.setBold(true);
    title_->setFont(large);
    title_->setObjectName(QStringLiteral("guideTitle"));
    text_->setWordWrap(true);
    sample_->setObjectName(QStringLiteral("guideSample"));
    back_ = button("guideBack", QStringLiteral("戻る(&B)"));
    next_ = button("guideNext", QString());
    auto *cancel = button("guideCancel", QStringLiteral("キャンセル"));
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(title_);
    layout->addWidget(text_);
    layout->addLayout(middle_);
    layout->addStretch(1);
    layout->addWidget(sample_);
    layout->addWidget(trial_);
    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    for (auto *one : {back_, next_, cancel}) {
        buttons->addWidget(one);
        one->setAutoDefault(false); // (Enter is typed in the field)
    }
    layout->addLayout(buttons);
    connect(back_, &QPushButton::clicked, this, [this] { go(false); });
    connect(next_, &QPushButton::clicked, this, [this] {
        if (!guide_.isLast()) {
            go(true);
        } else if (save(guide_.changes())) {
            accept();
        }
    });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    resize(620, 460);
    showTopic();
}

void GuideDialog::go(bool forward) {
    guide_.go(forward);
    showTopic();
}

void GuideDialog::showTopic() {
    const GuideTopic &topic = guide_.topic();
    title_->setText(QStringLiteral("%1. %2").arg(guide_.at() + 1).arg(qs(topic.title)));
    text_->setText(qs(topic.text));
    delete options_;
    options_ = new QWidget;
    auto *layout = new QVBoxLayout(options_);
    auto *group = new QButtonGroup(options_);
    group->setExclusive(topic.one);
    for (size_t i = 0; i < topic.options.size(); ++i) {
        const QString label = qs(topic.options[i].label);
        QAbstractButton *one = topic.one ? static_cast<QAbstractButton *>(new QRadioButton(label))
                                         : new QCheckBox(label);
        one->setObjectName(QStringLiteral("guideOption%1").arg(i));
        one->setChecked(guide_.isChosen(i));
        group->addButton(one);
        layout->addWidget(one);
        connect(one, &QAbstractButton::clicked, this, [this, i](bool on) {
            guide_.choose(i, on);
            trial_->reload();
        });
    }
    middle_->addWidget(options_);
    sample_->setText(topic.sample.empty() ? QString()
                                          : QStringLiteral("試しに打つ文: ") + qs(topic.sample));
    sample_->setVisible(!topic.sample.empty());
    trial_->setVisible(!topic.sample.empty());
    back_->setEnabled(guide_.at() > 0);
    next_->setText(guide_.isLast() ? QStringLiteral("この設定にする(&S)") : QStringLiteral("次へ(&N)"));
}

} // namespace aster
