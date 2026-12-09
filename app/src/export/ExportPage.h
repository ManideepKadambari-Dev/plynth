#pragma once

#include <QWidget>

class QStackedWidget;
class QVBoxLayout;

namespace plynth::app {

class ExportPanel;
class EmptyState;

// The Export step as a page: its title, the line of four checks and one card per target, all from the export
// panel it holds. The details of the last export go to the inspector through details(). With View > Export in own
// window the panel moves into windowContent(), the content of the "export" tool window, and the page says so.
class ExportPage : public QWidget {
    Q_OBJECT

public:
    ExportPage(ExportPanel* panel, QWidget* parent);

    // Budget, files and numbers, shown in the inspector while the page is up. Null while the export is in its own
    // window, where the details sit at the bottom of the panel.
    QWidget* details();
    // Moves the export into its own window or back onto this page, and says so when it changed.
    void setInOwnWindow(bool own);
    bool inOwnWindow() const { return ownWindow_; }
    // The widget the "export" tool window shows. It holds the panel while the export is in its own window.
    QWidget* windowContent() const { return windowContent_; }

signals:
    void ownWindowChanged(bool own);

private:
    ExportPanel* panel_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QWidget* pageHost_ = nullptr;
    QVBoxLayout* pageLayout_ = nullptr;
    EmptyState* empty_ = nullptr;
    QWidget* windowContent_ = nullptr;
    QVBoxLayout* windowLayout_ = nullptr;
    bool ownWindow_ = false;
};

}
