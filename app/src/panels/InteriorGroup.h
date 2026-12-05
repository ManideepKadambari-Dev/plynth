#pragma once

#include <QObject>

namespace plynth::app {

// The interior rows of a room in Properties: the false ceiling and the ceiling fixture sets.
class InteriorGroup : public QObject {
    Q_OBJECT
public:
    explicit InteriorGroup(QObject* parent = nullptr);
};

}
