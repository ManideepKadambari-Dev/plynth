#pragma once

#include "tools/Tool.h"

#include <QPointer>
#include <QString>
#include <QWidget>

#include <array>
#include <string_view>
#include <vector>

class QScrollArea;
class QTimer;

namespace plynth::app {

class LibraryHost;
class RailButton;
class RailSurface;
class SideMenu;
class ToolController;

// Every tool in the order of the Edit menu. The menu's keys follow this order.
inline constexpr std::array<ToolId, kToolCount> kToolMenuOrder{ToolId::Select,     ToolId::Scale,  ToolId::Wall,
                                                               ToolId::Opening,    ToolId::Room,   ToolId::Stair,
                                                               ToolId::Light,      ToolId::LightStrip,
                                                               ToolId::Canopy,     ToolId::Deck,   ToolId::Railing,
                                                               ToolId::SlatScreen, ToolId::Dormer, ToolId::Site,
                                                               ToolId::Furniture,  ToolId::Detect, ToolId::Column,
                                                               ToolId::Awning,     ToolId::Tower,  ToolId::BayWindow,
                                                               ToolId::CornerWindow, ToolId::FloorVoid,
                                                               ToolId::Shell};

// The tool rail: six tool groups, then Assets, Materials, Sources, and at the bottom Terminal, Help, Settings, the pin.
// The rail keeps its narrow width in the window. Hovering it or moving the keyboard into it slides it open with
// labels over the plan; pinned, it stays open and takes that room from the plan instead.
class ToolRail : public QWidget {
    Q_OBJECT

public:
    ToolRail(ToolController* tools, QWidget* parent);
    ~ToolRail() override;

    // Keeps the rail open with its labels; it then takes room from the plan.
    void setPinned(bool pinned);
    bool pinned() const { return pinned_; }
    // Follows the library: with no library folder set the Furniture group stays clickable, shows why in its
    // tooltip and asks the window to choose a folder (issue 312).
    void watchLibrary(LibraryHost* library);
    // Starts the open rail below this widget, so it never covers the page tabs (issue 309). Floor tabs lie lower
    // and stay under the open rail until it is pinned, which moves the page aside.
    void setFlyoutBelow(QWidget* widget);
    // For checks: opens a group's menu ("select", "walls", "stairs", "outside", "lights", "furniture").
    void openGroupForCheck(const QString& group);
    // For checks: slides the rail open with its labels.
    void openForCheck();

    // The plain name of a tool, the single key that picks it and the name of its icon.
    static QString toolName(ToolId id);
    static QString toolKey(ToolId id);
    static std::string_view toolIcon(ToolId id);

signals:
    void pinnedChanged(bool pinned);
    void windowRequested(const QString& name); // assets, materials, sources
    void terminalRequested();
    void helpRequested();
    void settingsRequested();

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    friend class RailButton;
    friend class RailSurface;

    struct Group {
        QString id;
        QString name;
        std::string_view icon;
        std::vector<ToolId> tools;
        RailButton* button = nullptr;
        ToolId last = ToolId::Select;
        bool used = false;
    };

    void build();
    RailButton* addButton(QWidget* host, std::string_view icon, const QString& label, const QString& tip);
    void refresh();
    void groupClicked(size_t index);
    void openMenu(size_t index);
    QString toolTip(ToolId id) const;
    void setOpen(bool open);
    void attach();
    void place();
    void updateMask();
    bool pointerInside() const;
    bool focusInside() const;
    void maybeClose();
    void pointerEntered();
    void pointerLeft();
    void buttonFocused(RailButton* button, Qt::FocusReason reason);
    void escapePressed();

    ToolController* tools_ = nullptr;
    bool pinned_ = false;
    bool open_ = false;
    QPointer<RailSurface> surface_;
    QScrollArea* scroll_ = nullptr;
    QTimer* hoverTimer_ = nullptr;
    QPointer<SideMenu> menu_;
    std::vector<Group> groups_;
    QPointer<LibraryHost> library_;
    QPointer<QWidget> flyoutBelow_;
    RailButton* pin_ = nullptr;
    std::vector<QPointer<QWidget>> watched_;
};

}
