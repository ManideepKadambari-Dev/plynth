#pragma once

#include <QWidget>

namespace plynth::app {

class ExportPanel;
class EmptyState;

// The Export step as a page: the line of four checks and one card per target. Can also live in its own window.
class ExportPage : public QWidget {
    Q_OBJECT

public:
    ExportPage(ExportPanel* panel, QWidget* parent);

    // Budget, files and numbers, shown in the inspector while the page is up.
    QWidget* details();
    // Marks the export as shown in its own window instead of on this page.
    void setInOwnWindow(bool own);
    bool inOwnWindow() const { return ownWindow_; }

signals:
    void ownWindowChanged(bool own);

private:
    ExportPanel* panel_ = nullptr;
    QWidget* details_ = nullptr;
    EmptyState* empty_ = nullptr;
    bool ownWindow_ = true;
};

}
