#pragma once

#include <QWidget>

class QStackedWidget;
class QToolButton;

namespace plynth::app {

class PropertiesPanel;
class SegmentedTabs;

// The docked inspector with its edge grip. On the Export page it shows the page's details instead of the tabs.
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

signals:
    void openChanged(bool open);
    void widthChanged(int width);
    void tabChanged(plynth::app::Inspector::Tab tab);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    PropertiesPanel* properties_ = nullptr;
    QWidget* content_ = nullptr;
    QToolButton* grip_ = nullptr;
    SegmentedTabs* tabs_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QWidget* tabsPage_ = nullptr;
    QWidget* details_ = nullptr;
    Tab tab_ = Tab::Selection;
    bool open_ = true;
};

}
