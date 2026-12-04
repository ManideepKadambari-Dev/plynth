#include "plynth/core/QualityTargets.h"

namespace plynth {

namespace {

// Phones and tablets: small textures, no Nanite, so every mesh gets distance versions.
QualityTarget mobileTarget()
{
    QualityTarget t;
    t.id = "mobile";
    t.name = "Mobile";
    t.description = "For phones and tablets. Makes textures larger than 1K smaller (512 for small items), packs "
                    "occlusion, roughness and metallic into one image and gives every mesh distance versions "
                    "instead of Nanite.";
    t.sortKey = 30;
    t.materials = 8;
    t.textureSize = 1024;
    t.smallItemTextureSize = 512;
    t.buildingTriangles = 500000;
    t.itemTriangles = 30000;
    t.nanite = false;
    t.lodCount = 3;
    t.collision = "simple";
    t.packOrm = true;
    return t;
}

const QualityTargetRegistrar registrar(mobileTarget());

}

}
