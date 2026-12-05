#pragma once

#include <QObject>

namespace plynth::app {

// The floor void rows of Properties: the outline's railing, its style, height, materials and assets.
class FloorVoidGroup : public QObject {
    Q_OBJECT
public:
    explicit FloorVoidGroup(QObject* parent = nullptr);
};

}
