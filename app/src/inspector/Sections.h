#pragma once

#include "theme/Theme.h"
#include "widgets/InspectorSection.h"

#include <QGridLayout>
#include <QObject>
#include <QString>
#include <QToolButton>
#include <QVariant>
#include <QWidget>

#include <algorithm>

namespace plynth::app {

// The grid of the page that holds the sections, found from the page grid itself or from the grid of a section on it.
inline QGridLayout* sectionPage(QGridLayout* grid)
{
    for (QWidget* widget = grid->parentWidget(); widget != nullptr; widget = widget->parentWidget())
        if (auto* section = qobject_cast<InspectorSection*>(widget))
            if (section->parentWidget() != nullptr)
                if (auto* page = qobject_cast<QGridLayout*>(section->parentWidget()->layout()))
                    return page;
    return grid;
}

// The label grid inside a section, where its rows go.
inline QGridLayout* sectionRows(InspectorSection* section)
{
    return section->findChild<QGridLayout*>();
}

// Starts a folding section below everything on the page and gives back the grid its rows go on. An advanced section
// starts folded and keeps its open state for the session. The section itself is given back through out when asked.
inline QGridLayout* openSection(QGridLayout* grid, const QString& title, bool advanced = false,
                                InspectorSection** out = nullptr)
{
    const Theme& t = Theme::instance();
    QGridLayout* page = sectionPage(grid);
    auto* section = new InspectorSection(title, page->parentWidget());
    const int above = page->count() == 0 ? 0 : std::max(0, t.sectionGap() - page->verticalSpacing());
    section->setContentsMargins(0, above, 0, 0);
    page->addWidget(section, page->rowCount(), 0, 1, -1);
    QGridLayout* rows = sectionRows(section);
    if (rows == nullptr)
        rows = page;
    page->parentWidget()->setProperty("plynthSectionRows", QVariant::fromValue(static_cast<QObject*>(rows)));
    if (advanced)
        section->setAdvanced(true);
    if (out != nullptr)
        *out = section;
    return rows;
}

// The grid of the last section opened on the page, for rows that follow a group which opened its own sections.
inline QGridLayout* lastSection(QGridLayout* grid)
{
    QGridLayout* page = sectionPage(grid);
    QObject* rows = page->parentWidget()->property("plynthSectionRows").value<QObject*>();
    auto* layout = qobject_cast<QGridLayout*>(rows);
    return layout != nullptr ? layout : page;
}

// Changes the title shown in a section's header, for sections named after what is selected.
inline void setSectionTitle(InspectorSection* section, const QString& title)
{
    if (auto* header = section->findChild<QToolButton*>(QString(), Qt::FindDirectChildrenOnly))
        header->setText(title);
}

// The section a widget sits in, or null.
inline InspectorSection* sectionOf(QWidget* widget)
{
    for (QWidget* parent = widget; parent != nullptr; parent = parent->parentWidget())
        if (auto* section = qobject_cast<InspectorSection*>(parent))
            return section;
    return nullptr;
}

}
