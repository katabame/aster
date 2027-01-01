#include "handwritingwindow.h"

#include "common.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

namespace aster {

WritingArea::WritingArea(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("writing"));
    setMinimumSize(240, 240);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setCursor(Qt::CrossCursor);
    setAccessibleName(QStringLiteral("漢字を書く所"));
}

void WritingArea::undo() {
    drawing_ = false; // (by a key, while the mouse is still held)
    if (!strokes_.empty()) {
        strokes_.pop_back();
        update();
        changed();
    }
}

void WritingArea::clear() {
    drawing_ = false;
    strokes_.clear();
    update();
    changed();
}

void WritingArea::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), palette().base());
    QColor faint = palette().color(QPalette::Text);
    faint.setAlpha(50);
    painter.setPen(QPen(faint, 1, Qt::DashLine));
    painter.drawLine(width() / 2, 0, width() / 2, height());
    painter.drawLine(0, height() / 2, width(), height() / 2);
    painter.setPen(QPen(faint, 1));
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
    painter.setPen(QPen(palette().color(QPalette::Text), 5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    for (const auto &stroke : strokes_) {
        QPainterPath path(QPointF(stroke[0].x, stroke[0].y));
        for (const auto &point : stroke) {
            path.lineTo(point.x, point.y);
        }
        painter.drawPath(path);
    }
}

void WritingArea::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton) {
        return;
    }
    drawing_ = true;
    const QPointF at = event->position();
    strokes_.push_back({{static_cast<float>(at.x()), static_cast<float>(at.y())}});
    update();
}

void WritingArea::mouseMoveEvent(QMouseEvent *event) {
    if (drawing_) {
        const QPointF at = event->position();
        strokes_.back().push_back({static_cast<float>(at.x()), static_cast<float>(at.y())});
        update();
    }
}

void WritingArea::mouseReleaseEvent(QMouseEvent *event) {
    if (drawing_ && event->button() == Qt::LeftButton) {
        drawing_ = false;
        changed();
    }
}

HandwritingWindow::HandwritingWindow(const std::string &strokes, const std::string &parts)
    : area_(new WritingArea), found_(new QListWidget), status_(note(QString())) {
    setWindowTitle(QStringLiteral("手書きで漢字を探す"));
    parts_.load(parts);
    found_->setObjectName(QStringLiteral("writingFound"));
    found_->setAccessibleName(QStringLiteral("似ている漢字"));
    QFont large = found_->font();
    large.setPointSizeF(large.pointSizeF() * 1.6);
    found_->setFont(large);
    status_->setObjectName(QStringLiteral("writingStatus"));
    auto *undo = button("writingUndo", QStringLiteral("1 画戻す(&Z)"));
    auto *clear = button("writingClear", QStringLiteral("消す(&C)"));
    connect(undo, &QPushButton::clicked, this, [this] { area_->undo(); });
    connect(clear, &QPushButton::clicked, this, [this] { area_->clear(); });
    connect(found_, &QListWidget::itemClicked, this, [this] { choose(found_->currentRow()); });
    connect(found_, &QListWidget::itemActivated, this, [this] { choose(found_->currentRow()); });
    area_->changed = [this] { find(); };

    auto *left = new QVBoxLayout;
    left->addWidget(area_, 1);
    auto *row = new QHBoxLayout;
    row->addWidget(undo);
    row->addWidget(clear);
    row->addStretch(1);
    left->addLayout(row);
    auto *both = new QHBoxLayout;
    both->addLayout(left, 3);
    both->addWidget(found_, 2);
    auto *all = new QVBoxLayout(this);
    all->addLayout(both, 1);
    all->addWidget(status_);
    resize(620, 420);
    if (handwriting_.load(strokes)) {
        find();
    } else {
        area_->setEnabled(false);
        status_->setText(QStringLiteral("漢字の形のデータ（strokes.tsv）がありません。"));
    }
}

void HandwritingWindow::find() {
    found_->clear();
    for (const auto &kanji : handwriting_.find(area_->strokes())) {
        const std::string readings = parts_.readingsOf(kanji);
        auto *item = new QListWidgetItem(qs(kanji + (readings.empty() ? "" : "  " + readings)), found_);
        item->setData(Qt::UserRole, qs(kanji));
    }
    status_->setText(area_->strokes().empty()
                         ? QStringLiteral("左の枠に、マウスかペンで漢字を 1 字書いてください。")
                         : QStringLiteral("クリックすると、コピーします。"));
}

void HandwritingWindow::choose(int row) {
    if (row < 0) {
        return;
    }
    const QString kanji = found_->item(row)->data(Qt::UserRole).toString();
    QGuiApplication::clipboard()->setText(kanji);
    status_->setText(QStringLiteral("「%1」をコピーしました。入れたい所で貼り付けてください。").arg(kanji));
}

} // namespace aster
