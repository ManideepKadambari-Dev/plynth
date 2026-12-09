#pragma once

#include <QWidget>

class QStackedWidget;
class QToolButton;

namespace plynth::app {

class PropertiesPanel;
class SegmentedTabs;

// The docked inspector with its edge grip. On the Export page it shows the page's details instead of the tabs.
// Its width changes only when the user drags its edge; what it shows never widens it.
class Inspector : public QWidget {
    Q_OBJECT

public:
    enum class Tab { Selection, Project, Floor };

    Inspector(PropertiesPanel* properties, QWidget* parent);

    void setTab(Tab tab);
    Tab tab() const { return tab_; }
    // Opens the inspector, or folds it to its edge grip.
    void setOpen(bool open);
    bool isOpen() const { return open_; }
    // Shows a page's details instead of the tabs; null goes back to the tabs.
    void showPageDetails(QWidget* details);
    // The width the inspector opens at, kept while it is folded. A saved width goes in here at start.
    int openWidth() const { return openWidth_; }
    void setOpenWidth(int width);
    // The narrowest and widest the inspector may be dragged on its screen.
    int minimumOpenWidth() const;
    int maximumOpenWidth() const;

signals:
    void openChanged(bool open);
    void widthChanged(int width);
    void tabChanged(plynth::app::Inspector::Tab tab);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void applyLimits();

    PropertiesPanel* properties_ = nullptr;
    QWidget* content_ = nullptr;
    QToolButton* grip_ = nullptr;
    QToolButton* hide_ = nullptr;
    SegmentedTabs* tabs_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QWidget* tabsPage_ = nullptr;
    QWidget* details_ = nullptr;
    Tab tab_ = Tab::Selection;
    bool open_ = true;
    bool sliding_ = false;
    int openWidth_ = 0;
};

}
