#pragma once

#include <QObject>

namespace plynth::app {

// The roof shape rows of Properties: the covering, eave lift and exposed rafters of a roof.
class RoofShapeGroup : public QObject {
    Q_OBJECT
public:
    explicit RoofShapeGroup(QObject* parent = nullptr);
};

}
