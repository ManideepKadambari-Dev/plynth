#pragma once

#include "plynth/core/Decals.h"

#include <string>

namespace plynth::decals {

// A decal entry that is only data: an id, a name, a category, a default size and the surfaces its picture suits.
class BasicDecalEntry final : public DecalEntry {
public:
    BasicDecalEntry(std::string id, std::string name, std::string category, double width, double height, bool wall,
                    bool floor, bool ceiling)
        : id_(std::move(id)), name_(std::move(name)), category_(std::move(category)), width_(width), height_(height),
          wall_(wall), floor_(floor), ceiling_(ceiling)
    {
    }

    std::string_view id() const override { return id_; }
    std::string_view name() const override { return name_; }
    std::string_view category() const override { return category_; }
    double defaultWidth() const override { return width_; }
    double defaultHeight() const override { return height_; }
    bool fits(DecalSurface surface) const override
    {
        return surface == DecalSurface::Wall ? wall_ : surface == DecalSurface::Floor ? floor_ : ceiling_;
    }

private:
    std::string id_;
    std::string name_;
    std::string category_;
    double width_;
    double height_;
    bool wall_;
    bool floor_;
    bool ceiling_;
};

}
