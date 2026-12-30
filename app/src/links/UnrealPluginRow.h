#pragma once

#include <plynth/core/UnrealPlugin.h>

#include <QPointer>
#include <QString>
#include <QWidget>

#include <filesystem>
#include <functional>
#include <optional>
#include <thread>

class QLabel;
class QPushButton;
class QTimer;

namespace plynth::app {

// One engine's row of Settings > Engines for Unreal Engine (owner 2026-12-19, issue 337), and the same state as one
// line in the Unreal section of the Export page. It finds the Unreal project that is open (the linked one when several
// are, a chosen .uproject only when none is), shows the Plynth Link state there (installed with its version and whether
// it is prebuilt, older, missing, or installed but not loaded yet) and installs or updates it with one click through
// core's installUnrealPlugin. The look of a row (engine name, project, state, button) is shared with other engines.
class UnrealPluginRow : public QWidget {
    Q_OBJECT
public:
    enum class Mode { Row, Line };

    explicit UnrealPluginRow(Mode mode, QWidget* parent = nullptr);
    ~UnrealPluginRow() override;

    // Where the building was sent last, so it wins when several editors are open.
    void setLinkedSource(std::function<std::filesystem::path()> source);
    // Looks at the open editors and the project again, off the window's thread.
    void refresh();
    // Installs or updates Plynth Link in the project shown. False when there is none or it failed.
    bool install();
    // True when a send can go: the editor with the project is open and has the current plugin loaded.
    bool ready() const;
    // Why a send cannot go, in one line; empty when it can or nothing is known yet.
    QString reason() const;
    // True once the first look has ended.
    bool looked() const { return check_.has_value() || !problem_.isEmpty(); }

signals:
    // The state changed: ready() and reason() may say something else now.
    void stateChanged();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void took(std::optional<plynth::UnrealPluginCheck> check, QString problem, std::filesystem::path folder);
    void redraw();
    void browse();

    Mode mode_;
    std::function<std::filesystem::path()> linked_;
    std::filesystem::path browsed_;
    std::optional<plynth::UnrealPluginCheck> check_;
    std::filesystem::path folder_;
    QString problem_;
    QString done_;
    bool looking_ = false;
    int ticket_ = 0;
    std::jthread worker_;
    QTimer* poll_ = nullptr;
    QLabel* name_ = nullptr;
    QLabel* project_ = nullptr;
    QLabel* state_ = nullptr;
    QLabel* detail_ = nullptr;
    QPushButton* action_ = nullptr;
    QPushButton* browse_ = nullptr;
};

}
