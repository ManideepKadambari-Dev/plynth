#pragma once

#include <QScrollArea>

class QGridLayout;
class QVBoxLayout;

namespace plynth::app {

// A page for checking the look, opened only by --screenshot-window gallery: every style role in every state
// (normal, hover, pressed, focus, checked, disabled) held still, every text role, every tone, every elevation and
// the shared widgets, once on the Panel surface and once on Raised. It changes nothing in a project.
class GalleryPage : public QScrollArea {
    Q_OBJECT

public:
    explicit GalleryPage(QWidget* parent = nullptr);

private:
    QWidget* surface(bool raised);
    void addRoles(QVBoxLayout* column, QWidget* host);
    void addFields(QVBoxLayout* column, QWidget* host);
    void addTextRoles(QVBoxLayout* column, QWidget* host);
    void addTones(QVBoxLayout* column, QWidget* host);
    void addElevations(QVBoxLayout* column, QWidget* host);
    void addSharedWidgets(QVBoxLayout* column, QWidget* host);
};

}
