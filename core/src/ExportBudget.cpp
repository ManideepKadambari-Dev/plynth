#include "plynth/core/ExportBudget.h"

namespace plynth {

namespace {

// True for a whole number that is a power of two.
bool isPowerOfTwo(int value)
{
    return value > 0 && (value & (value - 1)) == 0;
}

// Checks one texture size, giving a refusal sentence or an empty status.
Status checkTextureSize(int size, const char* what)
{
    if (!isPowerOfTwo(size) || size < kMinBudgetTextureSize || size > kMaxBudgetTextureSize) {
        return fail(ErrorCode::InvalidValue,
                    std::string("The ") + what + " must be a power of two from " + std::to_string(kMinBudgetTextureSize) +
                        " to " + std::to_string(kMaxBudgetTextureSize) + ".");
    }
    if (Status s = checkPartTextureBudget(budget.partTextures); !s.ok()) return s;
    if (Status s = checkLightBudget(budget.lightBudget); !s.ok()) return s;
    if (Status s = checkCullBudget(budget.cull); !s.ok()) return s;
    return checkFarProxyBudget(budget.farProxy);
}

}

// Checks the numbers of a budget; an empty texture cap is full size and always fine.
Status checkExportBudget(const ExportBudget& budget)
{
    if (budget.materials < 1 || budget.materials > 1000) {
        return fail(ErrorCode::InvalidValue, "The material budget must be a whole number from 1 to 1000.");
    }
    if (budget.textureSize) {
        if (Status s = checkTextureSize(*budget.textureSize, "texture size"); !s.ok()) return s;
    }
    if (budget.smallItemTextureSize) {
        if (Status s = checkTextureSize(*budget.smallItemTextureSize, "small item texture size"); !s.ok()) return s;
    }
    if (budget.textureSize && budget.smallItemTextureSize && *budget.smallItemTextureSize > *budget.textureSize) {
        return fail(ErrorCode::InvalidValue, "The small item texture size must not be larger than the texture size.");
    }
    if (budget.buildingTriangles < 1000 || budget.buildingTriangles > 1000000000LL) {
        return fail(ErrorCode::InvalidValue, "The building triangle budget must be a whole number from 1000 to 1000000000.");
    }
    if (budget.itemTriangles < 100 || budget.itemTriangles > budget.buildingTriangles) {
        return fail(ErrorCode::InvalidValue,
                    "The item triangle budget must be at least 100 and not above the building triangle budget.");
    }
    if (budget.drawCalls && (*budget.drawCalls < 1 || *budget.drawCalls > 1000000)) {
        return fail(ErrorCode::InvalidValue, "The draw call budget must be a whole number from 1 to 1000000.");
    }
    if (budget.textureMemory && (*budget.textureMemory < kMinTextureMemoryBudget || *budget.textureMemory > kMaxTextureMemoryBudget)) {
        return fail(ErrorCode::InvalidValue, "The texture memory budget must be from 1 MiB to 1 TiB.");
    }
    if (budget.lights && (*budget.lights < 0 || *budget.lights > 100000)) {
        return fail(ErrorCode::InvalidValue, "The light budget must be a whole number from 0 to 100000.");
    }
    if (budget.shadowLights && (*budget.shadowLights < 0 || *budget.shadowLights > 100000)) {
        return fail(ErrorCode::InvalidValue, "The shadow light budget must be a whole number from 0 to 100000.");
    }
    if (budget.lights && budget.shadowLights && *budget.shadowLights > *budget.lights) {
        return fail(ErrorCode::InvalidValue, "The shadow light budget must not be above the light budget.");
    }
    if (Status s = checkPartTextureBudget(budget.partTextures); !s.ok()) return s;
    if (Status s = checkLightBudget(budget.lightBudget); !s.ok()) return s;
    if (Status s = checkCullBudget(budget.cull); !s.ok()) return s;
    return checkFarProxyBudget(budget.farProxy);
}

}
