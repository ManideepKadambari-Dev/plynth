#pragma once

#include "canvas/PlanCanvas.h"

#include <plynth/core/detection/PlanSymbols.h>

#include <QObject>
#include <QString>

#include <atomic>
#include <memory>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

class QTimer;

namespace plynth::app {

class ToolController;

// The furniture, railings and stairs the Detect tool proposes from the plan image: the settings, the running
// detection, the proposals the user may edit, and the status text. It works beside DetectionSession and is
// owned by it. Views read it and redraw when changed() is sent.
class SymbolSession : public QObject {
    Q_OBJECT
public:
    enum class State { Idle, Running, Done, Failed };
    enum class Kind { Furniture, Railing, Stair };

    explicit SymbolSession(ToolController& host, QObject* parent = nullptr);
    ~SymbolSession() override;

    // The Detect tool is on or off. Switching it off throws the proposals away.
    void setActive(bool active);
    // Whether symbols are looked for at all. Kept while the app runs.
    bool enabled() const { return enabled_; }
    void setEnabled(bool enabled);

    const plynth::SymbolParams& params() const { return params_; }
    void setParams(const plynth::SymbolParams& params);

    State state() const { return state_; }
    // True when no detection is running or waiting to start.
    bool settled() const { return state_ != State::Running; }
    QString statusText() const { return statusText_; }
    bool statusIsRefusal() const { return state_ == State::Failed; }

    // The proposals in plan coordinates, marked against what the floor has now. Empty until a run finishes.
    const plynth::SymbolProposals& proposals() const { return marked_; }
    plynth::SymbolCounts counts() const { return plynth::countSymbols(marked_); }

    // Edits of one proposal. They keep the detected result and mark it again.
    void setAccepted(Kind kind, int index, bool accepted);
    // Changes the kind. The asset is cleared and, when the library has one of the new kind, picked again.
    void setFurnitureKind(int index, const std::string& kind);
    void setFurnitureSize(int index, double width, double depth);
    void setRotation(Kind kind, int index, double degrees);
    // An empty id clears the asset. Otherwise the asset's own size replaces the proposed size.
    void setFurnitureAsset(int index, const std::string& assetId);
    void setRailingHeight(int index, double metres);
    void setStairWidth(int index, double metres);

    // The proposal the panel has selected, drawn thicker on the plan. index -1 for none.
    void select(Kind kind, int index);
    Kind selectedKind() const { return selectedKind_; }
    int selectedIndex() const { return selectedIndex_; }

    // New, ticked furniture that has no asset yet. It cannot be added until one is picked.
    int needAssetCount() const;
    // Whether there is something to add.
    bool canAccept() const;
    // Adds the new, ticked proposals to the plan as one undo step.
    bool accept();

    // Adds the new proposals to what the canvas draws.
    void addToOverlay(ProposalOverlay& overlay) const;

    // Another floor is shown: detection runs again on its image.
    void floorChanged();
    // The plan changed. A new image or scale runs detection again, other edits only re-check what exists.
    void documentChanged(unsigned changes);

signals:
    void changed();

private:
    void restart(int delayMs);
    void launch();
    void onFinished(quint64 generation, std::shared_ptr<const plynth::SymbolProposals> result);
    void remark();
    void clear();

    ToolController& host_;
    QTimer* timer_ = nullptr;
    plynth::SymbolParams params_;
    bool enabled_ = true;
    bool active_ = false;
    State state_ = State::Idle;
    QString statusText_;
    quint64 generation_ = 0;
    std::stop_source stop_;
    // Detection threads that may still run. Finished ones are dropped at the next start; the rest are stopped and
    // waited for when the session goes, so no thread outlives the window.
    struct Worker {
        std::stop_source stop;
        std::shared_ptr<std::atomic<bool>> done;
        std::jthread thread;
    };
    std::vector<Worker> workers_;
    // The detected result, measured from the image corner. Edits go here.
    plynth::SymbolProposals raw_;
    bool haveResult_ = false;
    // The same in plan coordinates, marked against the floor.
    plynth::SymbolProposals marked_;
    Kind selectedKind_ = Kind::Furniture;
    int selectedIndex_ = -1;
};

}
