#pragma once

#include <QResizeEvent>
#include <QWidget>

#include <algorithm>

namespace plynth::guide {

// Holds one widget that is never wider than a set width and keeps it in the middle, so a column of text keeps
// its reading width on a wide window and shrinks with the window on a narrow one.
class CenterColumn : public QWidget {
public:
    CenterColumn(QWidget* content, int maxWidth, QWidget* parent = nullptr)
        : QWidget(parent), content_(content), maxWidth_(maxWidth)
    {
        content_->setParent(this);
        content_->show();
    }

    QSize minimumSizeHint() const override { return content_->minimumSizeHint(); }
    QSize sizeHint() const override { return content_->sizeHint(); }

protected:
    // Puts the content in the middle at its widest allowed size.
    void resizeEvent(QResizeEvent*) override
    {
        const int w = maxWidth_ > 0 ? std::min(width(), maxWidth_) : width();
        content_->setGeometry((width() - w) / 2, 0, w, height());
    }

private:
    QWidget* content_ = nullptr;
    int maxWidth_ = 0;
};

}
