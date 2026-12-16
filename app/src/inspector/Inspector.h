#pragma once

#include <QWidget>

class QStackedWidget;

namespace plynth::app {

class PropertiesPanel;
class SideTabs;

// The docked inspector with its strip of vertical tabs: Selection, Project, Floor and Terminal. The strip stays
// on screen when the inspector is folded and on every page. On the Export page the page's details take the place
// of the Selection page. Its width changes only when the user drags its edge; what it shows never widens it.
class Inspector : public QWidget {
    Q_OBJECT

public:
    enum class Tab { Selection, Project, Floor, Terminal };

    Inspector(PropertiesPanel* properties, QWidget* parent);

    void setTab(Tab tab);
    Tab tab() const { return tab_; }
    // Opens the inspector, or folds it to its strip of tabs.
    void setOpen(bool open);
    bool isOpen() const { return open_; }
    // Shows a tab and opens the inspector on it.
    void openTab(Tab tab);
    // Puts the terminal's page on the Terminal tab. Without one the tab says the terminal is not available.
    void setTerminalPage(QWidget* page);
    // Shows a page's details in place of the Selection page; null goes back to the Selection page.
    void showPageDetails(QWidget* details);
    // The width the inspector opens at, kept while it is folded. Until the user drags the edge it is the theme's
    // default for the window's width. On the Terminal tab it is the terminal's own width.
    int openWidth() const;
    // Tells the inspector that the window is moving its edge to fit the tab, so the new width is not taken as the
    // user's choice.
    void setFitting(bool fitting) { fitting_ = fitting; }
    // The width the user chose, or 0 while none was chosen. This is the width to save.
    int chosenWidth() const { return chosen_ ? openWidth_ : 0; }
    // A saved width goes in here at start; 0 means none was chosen.
    void setOpenWidth(int width);
    // Says the user dragged the edge, so the width is theirs from now on.
    void markWidthChosen();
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
    void showStackPage();
    void onTabClicked(int index);
    int foldedWidth() const;

    PropertiesPanel* properties_ = nullptr;
    QWidget* content_ = nullptr;
    SideTabs* tabs_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QWidget* tabsPage_ = nullptr;
    QWidget* terminalPage_ = nullptr;
    QWidget* details_ = nullptr;
    Tab tab_ = Tab::Selection;
    bool open_ = true;
    bool sliding_ = false;
    bool chosen_ = false;
    bool terminalChosen_ = false;
    bool fitting_ = false;
    int openWidth_ = 0;
    int terminalWidth_ = 0;
};

}
