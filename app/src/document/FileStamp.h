#pragma once

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/Project.h>
#include <plynth/core/ProjectFiles.h>

#include <QString>

#include <filesystem>
#include <system_error>

namespace plynth::app {

// A text that changes whenever the file changes: its size and write time, or "none" when it is not there.
inline QString fileStamp(const std::filesystem::path& file)
{
    std::error_code error;
    const auto size = std::filesystem::file_size(file, error);
    if (error)
        return QStringLiteral("none");
    const auto written = std::filesystem::last_write_time(file, error);
    return QString::number(size) + QLatin1Char('@') +
           QString::number(static_cast<qint64>(written.time_since_epoch().count()));
}

// The stamps of the two files a project is read from, so a change made while they were read is noticed.
inline QString projectFilesStamp(const std::filesystem::path& folder)
{
    return fileStamp(folder / std::string(plynth::kProjectFileName)) + QLatin1Char('|') +
           fileStamp(folder / std::string(plynth::kPlanFileName));
}

// The stamp of the report of the last build.
inline QString buildReportStamp(const std::filesystem::path& folder)
{
    return fileStamp(plynth::buildFolder(folder) / std::string(plynth::kBuildReportFileName));
}

// The stamp of the report of the last export.
inline QString exportReportStamp(const std::filesystem::path& folder)
{
    return fileStamp(plynth::exportFolder(folder) / std::string(plynth::kExportReportFileName));
}

}
