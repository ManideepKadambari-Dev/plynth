#pragma once

#include <plynth/core/catalog/AssetMount.h>

#include <QWidget>

#include <optional>

namespace plynth::app {

// A box drawn from a three quarter view with its six sides named as the model is stored. The side chosen as the
// front and the side chosen as the top are filled and marked, so a person sees which side of the model they mean.
class SideCube : public QWidget {
    Q_OBJECT
public:
    explicit SideCube(QWidget* parent = nullptr);

    // The proportions of the model: width (left to right), depth (front to back) and height, in any unit.
    void setSize(double width, double depth, double height);
    // The sides marked as the front and as the top. An empty top marks only the front.
    void setSides(plynth::MountFace front, std::optional<plynth::MountFace> top);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    double width_ = 1.0;
    double depth_ = 1.0;
    double height_ = 1.0;
    plynth::MountFace front_ = plynth::MountFace::Front;
    std::optional<plynth::MountFace> top_ = plynth::MountFace::Top;
};

}
