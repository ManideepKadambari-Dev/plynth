#include "plynth/core/QualityTargets.h"

namespace plynth {

namespace {

// The default: every texture and mesh at full detail, nothing packed or reduced.
QualityTarget fullTarget()
{
    QualityTarget t;
    t.id = std::string(kFullQualityTarget);
    t.name = "Full quality";
    t.description = "Keeps every texture at its own size and every mesh at full detail. Nothing is made smaller.";
    t.sortKey = 0;
    return t;
}

const QualityTargetRegistrar registrar(fullTarget());

}

}
