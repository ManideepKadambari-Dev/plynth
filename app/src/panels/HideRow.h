#pragma once

#include <QGridLayout>
#include <QLayoutItem>
#include <QWidget>

namespace plynth::app {

// Hides a label row and its name whose value only repeats an id. The inspector header already names the part,
// and the id stays in the header tooltip.
inline void hideValueRow(QGridLayout* grid, QWidget* value)
{
    const int index = grid->indexOf(value);
    if (index < 0)
        return;
    int row = 0, column = 0, rowSpan = 0, columnSpan = 0;
    grid->getItemPosition(index, &row, &column, &rowSpan, &columnSpan);
    if (QLayoutItem* name = grid->itemAtPosition(row, 0); name != nullptr && name->widget() != nullptr)
        name->widget()->hide();
    value->hide();
}

}
