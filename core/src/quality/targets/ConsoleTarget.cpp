#include "plynth/core/QualityTargets.h"

namespace plynth {

namespace {

// Current consoles: textures up to 4K, packed maps, simple collision.
QualityTarget consoleTarget()
{
    QualityTarget t;
    t.id = "console";
    t.name = "Console";
    t.description = "For current consoles. Makes textures larger than 4K smaller (2K for small items) and packs "
                    "occlusion, roughness and metallic into one image.";
    t.sortKey = 20;
    t.materials = 24;
    t.textureSize = 4096;
    t.smallItemTextureSize = 2048;
    t.buildingTriangles = 5000000;
    t.itemTriangles = 250000;
    t.nanite = true;
    t.lodCount = 3;
    t.collision = "simple";
    t.packOrm = true;
    return t;
}

const QualityTargetRegistrar registrar(consoleTarget());

}

}
