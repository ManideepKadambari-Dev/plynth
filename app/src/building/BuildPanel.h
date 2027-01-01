#pragma once

#include <plynth/core/Build.h>
#include <plynth/core/BuildCheck.h>

#include "theme/Theme.h"

#include <QWidget>

#include <optional>
#include <vector>

class QBoxLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;

namespace plynth::app {

class ElideLabel;

// The Problems tab of the bottom panel: the state of the last build in one line with the Check build button,
// one row per problem of the last check and the last build, and a card with what the build made, where its
// files are and how long each step took.
class BuildPanel : public QWidget {
    Q_OBJECT
public:
    explicit BuildPanel(QWidget* parent = nullptr);

    // Shows a report and a check. A null report shows the empty text, a null check shows none. stale says the plan
    // changed since that build, checkStale since that check.
    void setResults(const plynth::BuildReport* report, bool stale, const plynth::BuildCheck* check, bool checkStale);
    // How many errors and warnings the rows show, from the last check and the last build together.
    int errorCount() const;
    int warningCount() const;

signals:
    // A problem was clicked: the plan id of its object, empty when it has none.
    void problemActivated(const QString& objectId);
    void openFolderRequested();
    void checkRequested();
    // The Build button of the empty page was pressed.
    void buildRequested();
    // The report or the check shown here changed.
    void resultsChanged();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void rebuild();
    void updateStatus();
    void addCheck(const plynth::BuildCheck& check);
    void addReport(const plynth::BuildReport& report);
    void addDetails(const plynth::BuildReport& report);
    void addProblems(const std::vector<plynth::BuildProblem>& problems);
    void addHeading(const QString& title);
    QLabel* addNote(const QString& text, Tone tone);
    void arrange();
    void orderFocus();

    QWidget* body_ = nullptr;
    QBoxLayout* split_ = nullptr;
    QVBoxLayout* column_ = nullptr;
    QWidget* side_ = nullptr;
    QVBoxLayout* sideColumn_ = nullptr;
    QLabel* statusIcon_ = nullptr;
    ElideLabel* status_ = nullptr;
    QPushButton* checkButton_ = nullptr;
    std::optional<plynth::BuildReport> report_;
    bool stale_ = false;
    bool drawOnShow_ = false; // the rows are from before the last setResults
    std::optional<plynth::BuildCheck> check_;
    bool checkStale_ = false;
};

}
