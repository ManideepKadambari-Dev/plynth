#include "MainWindow.h"

#include "document/FloorFocus.h"

#include <plynth/core/Document.h>
#include <plynth/core/commands/FacadeCommands.h>

#include <QStringList>

#include <memory>
#include <optional>
#include <string>

namespace plynth::app {

// For checks only: adds a cladding zone from "wall,side,start,end,bottom,top,material".
bool MainWindow::addCladdingForCheck(const QString& spec)
{
    const QStringList parts = spec.split(QLatin1Char(','));
    if (parts.size() != 7)
        return false;
    const std::string wall = parts[0] == QStringLiteral("first-wall") ? plynth::firstWallId(doc_.plan())
                                                                     : parts[0].trimmed().toStdString();
    const std::optional<plynth::WallSide> side = plynth::wallSideFromName(parts[1].trimmed().toLower().toStdString());
    if (!side.has_value())
        return false;
    plynth::CladdingZone zone;
    zone.side = *side;
    double* values[4] = {&zone.start, &zone.end, &zone.bottom, &zone.top};
    for (int i = 0; i < 4; ++i) {
        bool ok = false;
        *values[i] = parts[i + 2].toDouble(&ok);
        if (!ok)
            return false;
    }
    zone.material = parts[6].trimmed().toStdString();
    return doc_.execute(std::make_unique<plynth::AddCladdingCommand>(wall, zone)).ok();
}

// For checks only: sets the fill of an opening from "opening=fill".
bool MainWindow::setOpeningFillForCheck(const QString& spec)
{
    const qsizetype equals = spec.indexOf(QLatin1Char('='));
    if (equals <= 0)
        return false;
    const QString name = spec.left(equals).trimmed();
    const QString value = spec.mid(equals + 1).trimmed();
    std::string opening = name.toStdString();
    if (name == QStringLiteral("first-window") || name == QStringLiteral("first-door")) {
        const plynth::OpeningType type =
            name == QStringLiteral("first-window") ? plynth::OpeningType::Window : plynth::OpeningType::Door;
        opening.clear();
        if (const plynth::Floor* floor = focus_->floor())
            for (const plynth::Opening& candidate : floor->openings)
                if (candidate.type == type) {
                    opening = candidate.id;
                    break;
                }
        if (opening.empty())
            return false;
    }
    std::optional<std::string> fill;
    if (value != QStringLiteral("none"))
        fill = value.toStdString();
    return doc_.execute(std::make_unique<plynth::SetOpeningFillCommand>(opening, fill)).ok();
}

}
