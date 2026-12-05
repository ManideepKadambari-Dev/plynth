#pragma once

#include <QObject>

namespace plynth::app {

// The interior style rows of Properties: a style picker for a room and for the building.
class InteriorStyleGroup : public QObject {
    Q_OBJECT
public:
    explicit InteriorStyleGroup(QObject* parent = nullptr);
};

}
