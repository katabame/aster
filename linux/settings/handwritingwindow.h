#pragma once

#include "handwriting.h"
#include "kanjiparts.h"

#include <QWidget>

#include <functional>
#include <string>
#include <vector>

class QLabel;
class QListWidget;

namespace aster {

// Where a kanji is written, with the mouse, a pen or a finger.
class WritingArea : public QWidget {
public:
    explicit WritingArea(QWidget *parent = nullptr);
    const std::vector<Handwriting::Stroke> &strokes() const { return strokes_; }
    void undo();
    void clear();
    std::function<void()> changed; // a stroke was drawn, or taken away
    QSize sizeHint() const override { return {300, 300}; }

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    std::vector<Handwriting::Stroke> strokes_;
    bool drawing_ = false;
};

// aster-settings --handwriting: finds a kanji that is written there. The one that is chosen
// goes to the clipboard.
class HandwritingWindow : public QWidget {
public:
    HandwritingWindow(const std::string &strokes, const std::string &parts);

private:
    void find();
    void choose(int row);

    Handwriting handwriting_;
    KanjiParts parts_;
    WritingArea *area_;
    QListWidget *found_;
    QLabel *status_;
};

} // namespace aster
