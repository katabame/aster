#include "usagepage.h"

#include "common.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QHelpEvent>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>

namespace aster {

namespace {

constexpr int kDays = 30;
constexpr int kLines = 4; // of the graph, at most

QString characters(uint64_t n) { return qs(groupDigits(n)) + QStringLiteral(" 文字"); }
QString conversions(uint64_t n) {
    return QStringLiteral("変換 ") + qs(groupDigits(n)) + QStringLiteral(" 回");
}

QColor between(const QColor &a, const QColor &b, double share) {
    auto mix = [share](int x, int y) { return static_cast<int>(std::lround(x + (y - x) * share)); };
    return {mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue())};
}

} // namespace

// UsageGraph --------------------------------------------------------------------

UsageGraph::UsageGraph(QWidget *parent) : QWidget(parent) {
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void UsageGraph::show(std::vector<UsageDay> days, UsageMeasure measure) {
    days_ = std::move(days);
    measure_ = measure;
    most_ = 0;
    for (const auto &day : days_) {
        most_ = std::max(most_, valueOf(day, measure_));
    }
    under_ = -1;
    update();
}

UsageGraph::Plot UsageGraph::plot() const {
    Plot p;
    p.step = gridStep(most_, kLines);
    p.top = std::max<uint64_t>(p.step, (most_ + p.step - 1) / p.step * p.step);
    const QFontMetricsF font(this->font());
    const double left = font.horizontalAdvance(qs(groupDigits(p.top))) + 20;
    p.area = QRectF(rect()).adjusted(left, font.height() + 10, -12, -(font.height() + 12));
    p.slot = p.area.width() / static_cast<double>(std::max<size_t>(days_.size(), 1));
    return p;
}

int UsageGraph::dayAt(const QPointF &pos) const {
    const Plot p = plot();
    // (The whole height counts: a column may be low, or none.)
    if (most_ == 0 || pos.x() < p.area.left() || pos.x() >= p.area.right()) {
        return -1;
    }
    return std::min(static_cast<int>((pos.x() - p.area.left()) / p.slot),
                    static_cast<int>(days_.size()) - 1);
}

QString UsageGraph::tipAt(const QPoint &pos) const {
    const int at = dayAt(pos);
    if (at < 0) {
        return {};
    }
    QStringList lines;
    for (const auto &line : usageLines(days_[static_cast<size_t>(at)], measure_)) {
        lines += lines.isEmpty() ? QStringLiteral("<b>%1</b>").arg(qs(line)) : qs(line);
    }
    return lines.join(QStringLiteral("<br>"));
}

void UsageGraph::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor surface = palette().color(QPalette::Base), ink = palette().color(QPalette::Text);
    const QColor faint = between(ink, surface, 0.4), line = between(ink, surface, 0.88);
    const bool dark = surface.lightness() < 128;
    const QColor series = dark ? QColor(0x33, 0x8c, 0xed) : QColor(0x25, 0x7d, 0xe0);
    painter.fillRect(rect(), surface);
    if (most_ == 0) {
        painter.setPen(faint);
        painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("まだ記録がありません"));
        return;
    }
    const Plot p = plot();
    const double lineHeight = QFontMetricsF(font()).height();
    auto height = [&](uint64_t n) {
        return p.area.height() * static_cast<double>(n) / static_cast<double>(p.top);
    };
    for (uint64_t n = 0; n <= p.top; n += p.step) {
        const double y = std::round(p.area.bottom() - height(n));
        painter.fillRect(QRectF(p.area.left(), y, p.area.width(), 1), line);
        painter.setPen(faint);
        painter.drawText(QRectF(0, y - lineHeight / 2, p.area.left() - 8, lineHeight),
                         Qt::AlignRight | Qt::AlignVCenter, qs(groupDigits(n)));
    }
    const double width = std::min(24.0, p.slot - std::max(2.0, p.slot * 0.3));
    const int count = static_cast<int>(days_.size());
    int highest = 0;
    for (int i = 0; i < count; ++i) {
        const uint64_t n = valueOf(days_[static_cast<size_t>(i)], measure_);
        const double middle = p.area.left() + p.slot * (i + 0.5);
        if (n == most_) {
            highest = i;
        }
        if (n > 0) {
            // Round at the top, square where it stands.
            const double tall = std::max(height(n), 2.0), round = std::min({4.0, width / 2, tall});
            const QRectF column(middle - width / 2, p.area.bottom() - tall, width, tall);
            QPainterPath path(column.bottomLeft());
            path.lineTo(column.left(), column.top() + round);
            path.quadTo(column.topLeft(), QPointF(column.left() + round, column.top()));
            path.lineTo(column.right() - round, column.top());
            path.quadTo(column.topRight(), QPointF(column.right(), column.top() + round));
            path.lineTo(column.bottomRight());
            path.closeSubpath();
            painter.fillPath(path, i == under_ ? between(series, ink, 0.3) : series);
        }
        if ((count - 1 - i) % 7 == 0) { // (today, and the same day of the weeks before)
            painter.setPen(faint);
            painter.drawText(QRectF(middle - 40, p.area.bottom() + 6, 80, lineHeight),
                             Qt::AlignHCenter | Qt::AlignTop,
                             qs(shortDate(days_[static_cast<size_t>(i)].day)));
        }
    }
    // The highest has its number, within the graph.
    const QString number = qs(groupDigits(most_));
    const double wide = QFontMetricsF(font()).horizontalAdvance(number) + 2;
    const double at = std::clamp(p.area.left() + p.slot * (highest + 0.5) - wide / 2, p.area.left(),
                                 std::max(p.area.left(), QRectF(rect()).right() - 4 - wide));
    painter.setPen(ink);
    painter.drawText(QRectF(at, p.area.bottom() - height(most_) - lineHeight - 3, wide, lineHeight),
                     Qt::AlignCenter, number);
}

void UsageGraph::mouseMoveEvent(QMouseEvent *event) {
    if (const int now = dayAt(event->position()); now != under_) {
        under_ = now;
        update();
    }
}

void UsageGraph::leaveEvent(QEvent *) {
    under_ = -1;
    update();
}

bool UsageGraph::event(QEvent *event) {
    if (event->type() != QEvent::ToolTip) {
        return QWidget::event(event);
    }
    const auto *help = static_cast<QHelpEvent *>(event);
    const int day = dayAt(help->pos());
    if (day < 0) {
        QToolTip::hideText();
        return true;
    }
    const Plot p = plot();
    // (It goes when the mouse goes to another day.)
    QToolTip::showText(help->globalPos(), tipAt(help->pos()), this,
                       QRectF(p.area.left() + p.slot * day, 0, p.slot, this->height()).toRect());
    return true;
}

// UsagePage ---------------------------------------------------------------------

UsagePage::UsagePage(std::string file, QWidget *parent)
    : QWidget(parent), file_(std::move(file)), status_(note({})), today_(new QLabel),
      todayConversions_(new QLabel), todayPace_(new QLabel), total_(new QLabel),
      totalConversions_(new QLabel), totalPace_(new QLabel), measure_(new QComboBox),
      graph_(new UsageGraph), table_(new QTableWidget(0, 5)),
      clear_(button("usageClear", QStringLiteral("記録を消す(&D)..."))) {
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(note(QStringLiteral(
        "Aster で入力した文字数、変換の回数、打つ速さです。日ごとの数だけを、このパソコンに"
        "記録します。打った文章は記録しません。")));
    status_->setObjectName(QStringLiteral("usageStatus"));
    layout->addWidget(status_);

    layout->addSpacing(8);
    auto *numbers = new QHBoxLayout;
    numbers->setSpacing(48);
    for (const auto &[title, number, below, pace, name] :
         {std::tuple(QStringLiteral("今日"), today_, todayConversions_, todayPace_, "usageToday"),
          std::tuple(QStringLiteral("この %1 日").arg(kDays), total_, totalConversions_, totalPace_,
                     "usageTotal")}) {
        auto *column = new QVBoxLayout;
        column->setSpacing(0);
        number->setObjectName(QString::fromLatin1(name));
        below->setObjectName(QString::fromLatin1(name) + QStringLiteral("Conversions"));
        pace->setObjectName(QString::fromLatin1(name) + QStringLiteral("Pace"));
        pace->setToolTip(QStringLiteral(
            "毎分の文字数は、確定した文字数を、打っていた時間（キーの間が 3 秒までのところ）で"
            "割ったものです。打ち直しは、押したキーのうち BackSpace の割合です。"));
        QFont large = number->font();
        large.setPointSizeF(large.pointSizeF() * 1.6);
        large.setWeight(QFont::DemiBold);
        number->setFont(large);
        column->addWidget(new QLabel(title));
        column->addWidget(number);
        column->addWidget(below);
        column->addWidget(pace);
        numbers->addLayout(column);
    }
    numbers->addStretch(1);
    layout->addLayout(numbers);

    layout->addSpacing(8);
    measure_->setObjectName(QStringLiteral("usageMeasure"));
    measure_->setAccessibleName(QStringLiteral("グラフに出すもの"));
    measure_->addItems({QStringLiteral("1 日に入力した文字数"), QStringLiteral("打つ速さ（毎分の文字数）")});
    connect(measure_, &QComboBox::currentIndexChanged, this, [this] { showGraph(); });
    layout->addWidget(measure_, 0, Qt::AlignLeft);
    graph_->setObjectName(QStringLiteral("usageGraph"));
    graph_->setAccessibleName(QStringLiteral("日ごとのグラフ。数は下の表にあります"));
    layout->addWidget(graph_, 3);

    table_->setObjectName(QStringLiteral("usageDays"));
    table_->setHorizontalHeaderLabels(
        {QStringLiteral("日付"), QStringLiteral("文字数"), QStringLiteral("変換の回数"),
         QStringLiteral("毎分の文字数"), QStringLiteral("打ち直し")});
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setAlternatingRowColors(true);
    table_->verticalHeader()->hide();
    table_->setColumnWidth(0, 200);
    for (int column = 1; column < table_->columnCount(); ++column) {
        table_->setColumnWidth(column, 110);
    }
    layout->addWidget(table_, 2);

    connect(clear_, &QPushButton::clicked, this, [this] { clear(); });
    auto *row = new QHBoxLayout;
    row->addWidget(clear_);
    row->addStretch(1);
    layout->addLayout(row);
    load();
}

void UsagePage::load() {
    const auto text = readFile(file_);
    status_->setText(text ? QString()
                          : QStringLiteral("記録のファイルを読み込めません: ") + qs(file_));
    status_->setVisible(!text);
    auto days = parseUsage(text.value_or(""));
    const auto last = localToday();
    if (days == days_ && last == last_) {
        return; // (the table stays where it is)
    }
    days_ = std::move(days);
    last_ = last;
    const auto shown = lastDays(days_, last, kDays);
    UsageDay sum;
    for (const auto &day : shown) {
        sum.characters += day.characters;
        sum.conversions += day.conversions;
        sum.pace += day.pace;
    }
    today_->setText(characters(shown.back().characters));
    todayConversions_->setText(conversions(shown.back().conversions));
    todayPace_->setText(qs(paceLine(shown.back().pace)));
    total_->setText(characters(sum.characters));
    totalConversions_->setText(conversions(sum.conversions));
    totalPace_->setText(qs(paceLine(sum.pace)));
    showGraph();
    table_->setRowCount(static_cast<int>(days_.size()));
    int row = 0;
    for (auto day = days_.rbegin(); day != days_.rend(); ++day, ++row) { // (the last one first)
        int column = 0;
        const auto speed = speedOf(day->pace), erased = erasedOf(day->pace);
        for (const auto &cell :
             {longDate(day->day), groupDigits(day->characters), groupDigits(day->conversions),
              speed ? groupDigits(*speed) : "", erased ? std::to_string(*erased) + "%" : ""}) {
            auto *item = new QTableWidgetItem(qs(cell));
            item->setTextAlignment((column > 0 ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
            table_->setItem(row, column++, item);
        }
    }
    clear_->setEnabled(!days_.empty());
}

void UsagePage::showGraph() {
    graph_->show(lastDays(days_, last_, kDays),
                 measure_->currentIndex() == 1 ? UsageMeasure::Speed : UsageMeasure::Characters);
}

void UsagePage::clear() {
    if (QMessageBox::question(this, kTitle,
                              QStringLiteral("すべての日の記録を消します。元には戻せません。"),
                              QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok) {
        return;
    }
    if (!writeFile(file_, "")) { // (what writes it reads it again before)
        QMessageBox::critical(this, kTitle, QStringLiteral("保存できません。\n") + qs(file_));
    }
    load();
}

} // namespace aster
