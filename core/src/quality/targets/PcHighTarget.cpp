#include "plynth/core/QualityTargets.h"

namespace plynth {

namespace {

// High end PCs: 4K and 8K textures stay, maps are packed and traces hit the meshes themselves.
QualityTarget pcHighTarget()
{
    QualityTarget t;
    t.id = "pc_high";
    t.name = "PC high";
    t.description = "For high end PCs. Keeps 4K and 8K textures, packs occlusion, roughness and metallic into one "
                    "image and gives detailed collision.";
    t.sortKey = 10;
    t.materials = 32;
    t.textureSize = 8192;
    t.smallItemTextureSize = 4096;
    t.buildingTriangles = 10000000;
    t.itemTriangles = 500000;
    t.nanite = true;
    t.lodCount = 3;
    t.collision = "detailed";
    t.packOrm = true;
    return t;
}

const QualityTargetRegistrar registrar(pcHighTarget());

}

}
