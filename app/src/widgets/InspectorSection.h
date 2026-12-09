#pragma once

#include <QString>
#include <QWidget>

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
    // Marks the section as advanced: folded by default, its open state kept for the session.
    void setAdvanced(bool advanced);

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
};

}
