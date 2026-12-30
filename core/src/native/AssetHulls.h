#pragma once

#include "plynth/core/native/NativeScene.h"

namespace plynth::convert {

// Takes the collision shapes a model file carries for a game engine (UCX_ meshes and the like, helper_names.py) out of the
// parts of the asset and keeps them as its own collision, on its first part. When one of them cannot be used none is kept,
// as at import. A file that holds nothing but such shapes is left as it is. Part names are as partName makes them.
void takeCollisionShapes(NativeScene& scene);

// Drops the collision an asset brought, for a version of it with parts left out: the author's shapes stand for the whole.
void dropOwnShapes(NativeScene& scene);

}
