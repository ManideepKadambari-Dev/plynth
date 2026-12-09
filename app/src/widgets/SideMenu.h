#pragma once

#include <QKeySequence>
#include <QMenu>

#include <string_view>

namespace plynth::app {

// A menu that opens beside a widget, with an icon, a name and its key on each row (rail groups, Build menu).
class SideMenu : public QMenu {
    Q_OBJECT

public:
    explicit SideMenu(QWidget* parent = nullptr);

    // Adds a row; the key is shown at the right end and works while the menu is open.
    QAction* addEntry(std::string_view icon, const QString& name, const QKeySequence& key = {});
    // Opens the menu beside the anchor on the given edge, kept on the anchor's screen.
    void openBeside(QWidget* anchor, Qt::Edge side);
};

}
