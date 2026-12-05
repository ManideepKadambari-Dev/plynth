#pragma once

#include <QObject>

namespace plynth::app {

// The wall finish rows of Properties: half-timber framing and log wall settings.
class WallFinishGroup : public QObject {
    Q_OBJECT
public:
    explicit WallFinishGroup(QObject* parent = nullptr);
};

}
