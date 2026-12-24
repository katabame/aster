#pragma once

#include "usage.h"

#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QWidget>

#include <string>
#include <vector>

namespace aster {

// The characters written on each of the days, as columns. Those of a day are told while
// the mouse is over it.
class UsageGraph : public QWidget {
public:
    explicit UsageGraph(QWidget *parent = nullptr);
    void show(std::vector<UsageDay> days);
    QSize sizeHint() const override { return {640, 200}; }
    QSize minimumSizeHint() const override { return {300, 130}; }
    QString tipAt(const QPoint &pos) const; // ("": no day is there)

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    bool event(QEvent *event) override;

private:
    struct Plot {
        QRectF area;       // of the columns
        double slot = 0;   // the width of a day
        uint64_t step = 1; // between two lines
        uint64_t top = 1;  // the value of the highest one
    };
    Plot plot() const;
    int dayAt(const QPointF &pos) const; // -1: none

    std::vector<UsageDay> days_;
    uint64_t most_ = 0;
    int under_ = -1; // the day under the mouse
};

// How much was written on each day (the setting KeepUsage).
class UsagePage : public QWidget {
public:
    // `file`: usage.tsv. `settings`: the file that tells whether it is kept.
    UsagePage(std::string file, std::string settings, QWidget *parent = nullptr);
    void load(); // what is there by now

private:
    void clear();

    const std::string file_, settings_;
    QLabel *status_, *today_, *todayConversions_, *total_, *totalConversions_;
    UsageGraph *graph_;
    QTableWidget *table_;
    QPushButton *clear_;
    std::vector<UsageDay> days_;
    std::chrono::sys_days last_{}; // of the graph
};

} // namespace aster
