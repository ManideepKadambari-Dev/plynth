#pragma once

#include <QWidget>

namespace plynth::app {

// A page for checks only that shows every style role in each state, every text role, every tone and every
// surface step, on panel and on raised, so the look can be reviewed from one picture.
class GalleryPage : public QWidget {
    Q_OBJECT

public:
    explicit GalleryPage(QWidget* parent = nullptr);
};

}
