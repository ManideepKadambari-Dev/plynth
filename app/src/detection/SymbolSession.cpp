#include "SymbolSession.h"

#include "catalog/LibraryHost.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/Items.h>
#include <plynth/core/catalog/SymbolAssets.h>
#include <plynth/core/commands/SymbolCommands.h>
#include <plynth/core/detection/Detection.h>
#include <plynth/core/detection/GrayImage.h>

#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>
#include <QTimer>

#include <cmath>
#include <filesystem>
#include <thread>

namespace plynth::app {

namespace {

constexpr int kLiveDelayMs = 150;

// Turns a core sentence into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// "1 railing" or "5 railings".
QString counted(std::size_t count, const QString& one, const QString& many)
{
    return QStringLiteral("%1 %2").arg(count).arg(count == 1 ? one : many);
}

// The unit direction a stair climbs on the plan, from its rotation. It turns the same way as an item's front.
plynth::Vec2 climbDirection(double rotation)
{
    plynth::Item turned;
    turned.rotation = rotation;
    return plynth::itemFront(turned);
}

// Turns plan metres into scene units.
QPointF atScene(const plynth::Vec2& p, double ppm)
{
    return QPointF(p.x * ppm, p.y * ppm);
}

}

// Makes the timer that waits for the settings to rest.
SymbolSession::SymbolSession(ToolController& host, QObject* parent)
    : QObject(parent), host_(host), timer_(new QTimer(this))
{
    timer_->setSingleShot(true);
    connect(timer_, &QTimer::timeout, this, &SymbolSession::launch);
}

// Stops a detection that is still running, so its result is dropped.
SymbolSession::~SymbolSession()
{
    stop_.request_stop();
    ++generation_;
    for (Worker& worker : workers_)
        worker.stop.request_stop();
    workers_.clear();
}

// Starts when the Detect tool is switched on and throws everything away when it is switched off.
void SymbolSession::setActive(bool active)
{
    if (active_ == active)
        return;
    active_ = active;
    if (active_) {
        restart(0);
        return;
    }
    timer_->stop();
    stop_.request_stop();
    ++generation_;
    clear();
    state_ = State::Idle;
    statusText_.clear();
    emit changed();
}

// Turns symbol detection on or off.
void SymbolSession::setEnabled(bool enabled)
{
    if (enabled_ == enabled)
        return;
    enabled_ = enabled;
    if (active_)
        restart(0);
    emit changed();
}

// Keeps new settings and runs detection again shortly after the last change.
void SymbolSession::setParams(const plynth::SymbolParams& params)
{
    if (params == params_)
        return;
    params_ = params;
    if (active_)
        restart(kLiveDelayMs);
    emit changed();
}

// Stops what runs now and starts again after the delay.
void SymbolSession::restart(int delayMs)
{
    stop_.request_stop();
    ++generation_;
    if (!enabled_) {
        timer_->stop();
        clear();
        state_ = State::Idle;
        statusText_.clear();
        emit changed();
        return;
    }
    state_ = State::Running;
    statusText_ = tr("Looking for furniture, railings and stairs...");
    timer_->start(delayMs);
    emit changed();
}

// Hands the image and the settings to a worker thread. The result comes back on this thread.
void SymbolSession::launch()
{
    const plynth::Floor* floor = host_.floor();
    if (!active_ || !enabled_ || floor == nullptr) {
        clear();
        state_ = State::Idle;
        statusText_.clear();
        emit changed();
        return;
    }
    plynth::Document& document = host_.document();
    const plynth::DetectionSource source = plynth::detectionSource(
        document.plan(), document.hasFolder() ? document.folder() : std::filesystem::path(), floor->id);
    if (!source.status.ok()) {
        clear();
        state_ = State::Failed;
        statusText_ = fromCore(source.status.message);
        emit changed();
        return;
    }
    stop_ = std::stop_source();
    const quint64 generation = ++generation_;
    QPointer<SymbolSession> self(this);
    std::erase_if(workers_, [](const Worker& worker) { return worker.done->load(); });
    auto done = std::make_shared<std::atomic<bool>>(false);
    std::jthread thread([self, generation, file = source.imageFile, ppm = source.pixelsPerMetre, params = params_,
                         stop = stop_, done]() {
        struct MarkDone {
            std::shared_ptr<std::atomic<bool>> flag;
            ~MarkDone() { flag->store(true); }
        } markDone{done};
        auto result = std::make_shared<plynth::SymbolProposals>();
        const plynth::GrayImageLoad loaded = plynth::loadGrayImage(file);
        if (loaded.image == nullptr)
            result->status = loaded.status;
        else
            *result = plynth::detectSymbols(*loaded.image, ppm, params, stop.get_token());
        if (stop.stop_requested() || result->cancelled)
            return;
        QCoreApplication* app = QCoreApplication::instance();
        if (app == nullptr)
            return;
        QMetaObject::invokeMethod(
            app,
            [self, generation, result]() {
                if (self)
                    self->onFinished(generation, result);
            },
            Qt::QueuedConnection);
    });
    workers_.push_back(Worker{stop_, std::move(done), std::move(thread)});
}

// Keeps the result of the latest detection, picks assets for the furniture, or shows why it failed.
void SymbolSession::onFinished(quint64 generation, std::shared_ptr<const plynth::SymbolProposals> result)
{
    if (!active_ || generation != generation_)
        return;
    if (!result->status.ok()) {
        clear();
        state_ = State::Failed;
        statusText_ = fromCore(result->status.message);
        emit changed();
        return;
    }
    raw_ = *result;
    haveResult_ = true;
    selectedIndex_ = -1;
    if (LibraryHost* library = host_.library(); library != nullptr && library->catalog() != nullptr)
        plynth::assignSymbolAssets(*library->catalog(), raw_);
    state_ = State::Done;
    remark();
}

// Works out the plan coordinates and the states again and writes the status line.
void SymbolSession::remark()
{
    if (!haveResult_)
        return;
    if (const plynth::Floor* floor = host_.floor()) {
        marked_ = plynth::symbolsOnPlan(*floor, raw_);
        plynth::markExistingSymbols(*floor, marked_);
    } else {
        marked_ = raw_;
    }
    const plynth::SymbolCounts c = plynth::countSymbols(marked_);
    QString text = tr("%1, %2 and %3 in %4 ms")
                       .arg(counted(c.furniture, tr("piece of furniture"), tr("pieces of furniture")),
                            counted(c.railings, tr("railing"), tr("railings")),
                            counted(c.stairs, tr("stair"), tr("stairs")))
                       .arg(std::lround(marked_.elapsedMs));
    const int need = needAssetCount();
    if (need > 0)
        text += QLatin1Char('\n') + tr("%1 need an asset before they can be added").arg(need);
    statusText_ = text;
    emit changed();
}

// Forgets the proposals.
void SymbolSession::clear()
{
    raw_ = plynth::SymbolProposals{};
    marked_ = plynth::SymbolProposals{};
    haveResult_ = false;
    selectedIndex_ = -1;
}

// Ticks or unticks one proposal.
void SymbolSession::setAccepted(Kind kind, int index, bool accepted)
{
    if (index < 0)
        return;
    const auto at = static_cast<std::size_t>(index);
    if (kind == Kind::Furniture && at < raw_.furniture.size())
        raw_.furniture[at].accepted = accepted;
    else if (kind == Kind::Railing && at < raw_.railings.size())
        raw_.railings[at].accepted = accepted;
    else if (kind == Kind::Stair && at < raw_.stairs.size())
        raw_.stairs[at].accepted = accepted;
    else
        return;
    remark();
}

// Changes the kind of a piece of furniture and looks for an asset of the new kind.
void SymbolSession::setFurnitureKind(int index, const std::string& kind)
{
    if (index < 0 || static_cast<std::size_t>(index) >= raw_.furniture.size() || kind.empty())
        return;
    plynth::ProposedFurniture& f = raw_.furniture[static_cast<std::size_t>(index)];
    if (f.kind == kind)
        return;
    f.kind = kind;
    f.symbol.clear();
    f.asset.clear();
    if (LibraryHost* library = host_.library(); library != nullptr && library->catalog() != nullptr) {
        plynth::SymbolProposals one;
        one.furniture.push_back(f);
        plynth::assignSymbolAssets(*library->catalog(), one);
        f = one.furniture.front();
    }
    remark();
}

// Sets the size across and front to back.
void SymbolSession::setFurnitureSize(int index, double width, double depth)
{
    if (index < 0 || static_cast<std::size_t>(index) >= raw_.furniture.size() || !(width > 0.0) || !(depth > 0.0))
        return;
    plynth::ProposedFurniture& f = raw_.furniture[static_cast<std::size_t>(index)];
    f.width = width;
    f.depth = depth;
    remark();
}

// Sets the direction of a piece of furniture or a stair in degrees.
void SymbolSession::setRotation(Kind kind, int index, double degrees)
{
    if (index < 0 || !std::isfinite(degrees))
        return;
    const auto at = static_cast<std::size_t>(index);
    const double turned = plynth::normalizeRotation(degrees);
    if (kind == Kind::Furniture && at < raw_.furniture.size())
        raw_.furniture[at].rotation = turned;
    else if (kind == Kind::Stair && at < raw_.stairs.size())
        raw_.stairs[at].rotation = turned;
    else
        return;
    remark();
}

// Picks the library asset of a piece of furniture. The asset's own size replaces the proposed one.
void SymbolSession::setFurnitureAsset(int index, const std::string& assetId)
{
    if (index < 0 || static_cast<std::size_t>(index) >= raw_.furniture.size())
        return;
    plynth::ProposedFurniture& f = raw_.furniture[static_cast<std::size_t>(index)];
    if (assetId.empty()) {
        f.asset.clear();
        remark();
        return;
    }
    LibraryHost* library = host_.library();
    if (library == nullptr || library->catalog() == nullptr)
        return;
    const std::optional<plynth::AssetRecord> record = library->catalog()->asset(assetId);
    if (!record || record->state == plynth::AssetState::Broken || !plynth::isMeasured(record->size))
        return;
    f.asset = assetId;
    f.width = record->size.width;
    f.depth = record->size.depth;
    f.height = record->size.height;
    remark();
}

// Sets the height of a proposed railing.
void SymbolSession::setRailingHeight(int index, double metres)
{
    if (index < 0 || static_cast<std::size_t>(index) >= raw_.railings.size() || !(metres > 0.0))
        return;
    raw_.railings[static_cast<std::size_t>(index)].height = metres;
    remark();
}

// Sets the width of a proposed stair.
void SymbolSession::setStairWidth(int index, double metres)
{
    if (index < 0 || static_cast<std::size_t>(index) >= raw_.stairs.size() || !(metres > 0.0))
        return;
    raw_.stairs[static_cast<std::size_t>(index)].width = metres;
    remark();
}

// Remembers which proposal is selected, so the plan draws it thicker.
void SymbolSession::select(Kind kind, int index)
{
    if (kind == selectedKind_ && index == selectedIndex_)
        return;
    selectedKind_ = kind;
    selectedIndex_ = index;
    emit changed();
}

// Counts the furniture that would be added but has no asset.
int SymbolSession::needAssetCount() const
{
    int count = 0;
    for (const plynth::ProposedFurniture& f : marked_.furniture)
        if (f.state == plynth::ProposalState::New && f.accepted && f.asset.empty())
            ++count;
    return count;
}

// There is something to add when a new, ticked proposal can become a plan object.
bool SymbolSession::canAccept() const
{
    if (!active_ || !enabled_ || state_ != State::Done || !haveResult_)
        return false;
    for (const plynth::ProposedFurniture& f : marked_.furniture)
        if (f.state == plynth::ProposalState::New && f.accepted && !f.asset.empty())
            return true;
    for (const plynth::ProposedRailing& r : marked_.railings)
        if (r.state == plynth::ProposalState::New && r.accepted)
            return true;
    for (const plynth::ProposedStair& s : marked_.stairs)
        if (s.state == plynth::ProposalState::New && s.accepted)
            return true;
    return false;
}

// Runs the accept command and says what it added.
bool SymbolSession::accept()
{
    const plynth::Floor* floor = host_.floor();
    if (!canAccept() || floor == nullptr)
        return false;
    // The command moves the proposals onto the plan itself, so it gets the detected result, not marked_.
    auto command = std::make_unique<plynth::ApplySymbolsCommand>(floor->id, raw_);
    const plynth::ApplySymbolsCommand* raw = command.get();
    if (!host_.run(std::move(command)).ok())
        return false;
    QString notice = tr("Added %1, %2 and %3")
                         .arg(counted(raw->itemIds().size(), tr("item"), tr("items")),
                              counted(raw->railingIds().size(), tr("railing"), tr("railings")),
                              counted(raw->stairIds().size(), tr("stair"), tr("stairs")));
    const std::size_t refused = raw->skippedRailings() + raw->skippedStairs();
    if (refused > 0)
        notice += QLatin1Char('\n') + tr("%1 could not be added").arg(refused);
    host_.showNotice(notice);
    return true;
}

// Adds the new proposals, in scene units, to what the canvas draws.
void SymbolSession::addToOverlay(ProposalOverlay& out) const
{
    if (!active_ || !enabled_ || state_ != State::Done || !haveResult_)
        return;
    const double ppm = marked_.pixelsPerMetre;

    for (std::size_t i = 0; i < marked_.furniture.size(); ++i) {
        const plynth::ProposedFurniture& f = marked_.furniture[i];
        if (f.state != plynth::ProposalState::New)
            continue;
        plynth::Item item;
        item.x = f.centre.x;
        item.y = f.centre.y;
        item.rotation = f.rotation;
        item.size = {f.width, f.depth, f.height};
        const plynth::ItemFootprint footprint = plynth::itemFootprint(item);
        ProposalFurniture mark;
        for (const plynth::Vec2& corner : footprint.corners)
            mark.footprint << atScene(corner, ppm);
        mark.ticked = f.accepted;
        mark.needsAsset = f.asset.empty();
        mark.selected = selectedKind_ == Kind::Furniture && selectedIndex_ == static_cast<int>(i);
        out.furniture.append(mark);
    }
    for (std::size_t i = 0; i < marked_.railings.size(); ++i) {
        const plynth::ProposedRailing& r = marked_.railings[i];
        if (r.state != plynth::ProposalState::New)
            continue;
        ProposalRailing mark;
        for (const plynth::Vec2& p : r.points)
            mark.line << atScene(p, ppm);
        mark.closed = r.closed;
        mark.ticked = r.accepted;
        mark.selected = selectedKind_ == Kind::Railing && selectedIndex_ == static_cast<int>(i);
        out.railings.append(mark);
    }
    for (std::size_t i = 0; i < marked_.stairs.size(); ++i) {
        const plynth::ProposedStair& s = marked_.stairs[i];
        if (s.state != plynth::ProposalState::New)
            continue;
        const plynth::Vec2 along = climbDirection(s.rotation);
        const plynth::Vec2 across{-along.y, along.x};
        const double length = s.length > 0.0 ? s.length : s.treads * s.going;
        const double half = s.width / 2.0;
        const plynth::Vec2 a{s.start.x + across.x * half, s.start.y + across.y * half};
        const plynth::Vec2 b{s.start.x - across.x * half, s.start.y - across.y * half};
        const plynth::Vec2 c{b.x + along.x * length, b.y + along.y * length};
        const plynth::Vec2 d{a.x + along.x * length, a.y + along.y * length};
        ProposalStair mark;
        mark.footprint << atScene(a, ppm) << atScene(b, ppm) << atScene(c, ppm) << atScene(d, ppm);
        mark.ticked = s.accepted;
        mark.selected = selectedKind_ == Kind::Stair && selectedIndex_ == static_cast<int>(i);
        out.stairs.append(mark);
    }
}

// Starts again on the image of the floor that is shown now.
void SymbolSession::floorChanged()
{
    if (!active_)
        return;
    clear();
    restart(0);
}

// A new image or scale runs detection again. Any other edit only re-checks what the floor already has.
void SymbolSession::documentChanged(unsigned changes)
{
    if (!active_)
        return;
    if (changes & (plynth::Change::FloorImage | plynth::Change::Scale | plynth::Change::Floors |
                   plynth::Change::Folder)) {
        clear();
        restart(0);
        return;
    }
    if (changes & (plynth::Change::Items | plynth::Change::Stairs | plynth::Change::Outdoor))
        remark();
}

}
