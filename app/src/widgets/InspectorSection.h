#pragma once

#include <QHash>
#include <QString>
#include <QWidget>

#include <functional>

class QGridLayout;
class QToolButton;

namespace plynth::app {

// A folding section of the inspector or a dialog: a Caption header with a chevron, then rows on one label grid.
class InspectorSection : public QWidget {
    Q_OBJECT

public:
    explicit InspectorSection(const QString& title, QWidget* parent = nullptr);

    // Adds a row with a label in the label column and the field beside it. A unit is shown at the field's right end.
    void addRow(const QString& label, QWidget* field, const QString& unit = {});
    // Adds a row with no label that spans the whole width.
    void addWide(QWidget* widget);
    void setFolded(bool folded);
    bool folded() const;
    // Marks the section as advanced: folded by default, its open state kept like keepFold().
    void setAdvanced(bool advanced);
    // Gives the section the fold the user last left a section of this title in, and remembers the user's changes.
    void keepFold();
    // The label grid the rows go on.
    QGridLayout* grid() const { return grid_; }
    // Changes the title in the header, for sections named after what is selected. The kept fold stays with the
    // title the section was made with.
    void setTitle(const QString& title);
    // The title the section was made with.
    QString title() const { return title_; }

    // The folds kept from earlier runs, by title, and what to call when the user changes one, so the app can
    // save them. Set once at start, before any section is made.
    static void setKeptFolds(const QHash<QString, bool>& folds,
                             std::function<void(const QHash<QString, bool>&)> changed);

signals:
    void foldedChanged(bool folded);

private:
    void updateHeader();

    QString title_;
    QToolButton* header_ = nullptr;
    QWidget* body_ = nullptr;
    QGridLayout* grid_ = nullptr;
    int rows_ = 0;
    bool advanced_ = false;
    bool kept_ = false;
};

}
