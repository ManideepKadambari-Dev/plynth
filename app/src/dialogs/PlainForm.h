#pragma once

#include "theme/Theme.h"

#include <QGridLayout>
#include <QLabel>
#include <QString>
#include <QWidget>

namespace plynth::app {

// Labelled rows on the same label grid as an inspector section, with no heading and no fold. Short dialogs use it
// instead of a collapsible section (issue 325): fields go in column 1 beside their label.
class PlainForm : public QWidget {
public:
    explicit PlainForm(QWidget* parent = nullptr) : QWidget(parent)
    {
        const Theme& t = Theme::instance();
        grid_ = new QGridLayout(this);
        grid_->setContentsMargins(0, 0, 0, 0);
        grid_->setHorizontalSpacing(t.gapTight());
        grid_->setVerticalSpacing(t.gapTight());
        grid_->setColumnStretch(1, 1);
    }

    // Adds a row with a label and the field beside it.
    void addRow(const QString& label, QWidget* field)
    {
        const Theme& t = Theme::instance();
        auto* name = new QLabel(label, this);
        t.setText(name, TextRole::Label);
        Theme::setRole(name, Role::Hint);
        name->setFixedWidth(t.labelColumn());
        name->setMinimumHeight(t.controlHeight());
        name->setBuddy(field);
        grid_->addWidget(name, rows_, 0, Qt::AlignLeft | Qt::AlignVCenter);
        grid_->addWidget(field, rows_, 1);
        ++rows_;
    }

    // Adds a row with no label that spans the whole width.
    void addWide(QWidget* widget)
    {
        grid_->addWidget(widget, rows_, 0, 1, 2);
        ++rows_;
    }

private:
    QGridLayout* grid_ = nullptr;
    int rows_ = 0;
};

}
