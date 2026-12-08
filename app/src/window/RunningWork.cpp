#include "window/RunningWork.h"

#include <algorithm>

namespace plynth::app {

RunningWork::RunningWork(QObject* parent) : QObject(parent)
{
}

// Puts a job on the list and gives back its ticket.
int RunningWork::add(const QString& name, std::function<void()> stop)
{
    const int ticket = nextTicket_++;
    entries_.push_back({ticket, name, std::move(stop)});
    emit changed();
    return ticket;
}

// Takes the job with this ticket off the list.
void RunningWork::remove(int ticket)
{
    const auto it = std::find_if(entries_.begin(), entries_.end(), [ticket](const Entry& e) { return e.ticket == ticket; });
    if (it == entries_.end())
        return;
    entries_.erase(it);
    emit changed();
}

// Lists the names of the running jobs.
QStringList RunningWork::names() const
{
    QStringList out;
    for (const Entry& e : entries_)
        out.push_back(e.name);
    return out;
}

// Says whether anything runs.
bool RunningWork::any() const
{
    return !entries_.empty();
}

// Asks each job to stop. The calls are copied first, because a job may take itself off the list while it stops.
void RunningWork::stopAll()
{
    std::vector<std::function<void()>> stops;
    for (const Entry& e : entries_)
        stops.push_back(e.stop);
    for (const auto& stop : stops) {
        if (stop)
            stop();
    }
}

}
