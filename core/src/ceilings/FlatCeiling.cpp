#include "plynth/core/FalseCeilings.h"

#include <memory>

namespace plynth {

namespace {

// A flat board hung below the ceiling from wall to wall.
class FlatCeiling final : public FalseCeilingStyle {
public:
    std::string_view id() const override { return "flat"; }
    std::string_view name() const override { return "Flat drop"; }
    int sortKey() const override { return 10; }
};

const FalseCeilingStyleRegistrar registrar(std::make_unique<FlatCeiling>());

}

}
