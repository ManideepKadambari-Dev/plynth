#pragma once

#include <plynth/core/Project.h>

#include <QString>
#include <QWidget>

#include <filesystem>

class QComboBox;
class QLabel;
class QVBoxLayout;

namespace plynth::app {

// The "Quality check" part of the Export window: the last export scored from 0 to 100 against the project's
// quality target or another one picked here, with each finding and what to fix (core's scoreLastExport, the same
// as "plynth check"). Picking a target here only changes what is scored, not the project. It stays across redraws
// of the Export window so the picked target is kept.
class QualityCheckGroup : public QWidget {
    Q_OBJECT
public:
    explicit QualityCheckGroup(QWidget* parent = nullptr);

    // Scores the last export of the project in this folder. The picked target is kept for the same folder.
    void showCheck(const std::filesystem::path& projectFolder, const plynth::ProjectSettings& settings);

private:
    void fillTargets();
    void rebuild();

    std::filesystem::path folder_;
    plynth::ProjectSettings settings_;
    QString picked_; // the target id picked here; empty for the project's target
    QComboBox* target_ = nullptr;
    QLabel* score_ = nullptr;
    QLabel* summary_ = nullptr;
    QWidget* list_ = nullptr;
    QVBoxLayout* listLayout_ = nullptr;
};

}
