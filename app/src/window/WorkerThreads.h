#pragma once

#include <atomic>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

namespace plynth::app {

// Worker threads of one owner that are never waited for when a newer one starts, so a check started again does
// not hold up the window while the old one winds down. Threads that ended are dropped at the next start; the
// owner calls joinAll in its destructor, before the threads could call back into it.
class WorkerThreads {
public:
    WorkerThreads() = default;
    WorkerThreads(const WorkerThreads&) = delete;
    WorkerThreads& operator=(const WorkerThreads&) = delete;
    ~WorkerThreads() { joinAll(); }

    // Runs the function on a new thread.
    template <class Function>
    void start(Function&& function)
    {
        dropEnded();
        auto done = std::make_shared<std::atomic<bool>>(false);
        std::jthread thread([function = std::forward<Function>(function), done]() mutable {
            struct MarkDone {
                std::shared_ptr<std::atomic<bool>> flag;
                ~MarkDone() { flag->store(true); }
            } markDone{done};
            function();
        });
        threads_.push_back(Entry{std::move(done), std::move(thread)});
    }

    // Waits for every thread. The owner asks them to stop first.
    void joinAll() { threads_.clear(); }

private:
    struct Entry {
        std::shared_ptr<std::atomic<bool>> done;
        std::jthread thread;
    };

    // Joins and forgets the threads that already ended, which takes no time.
    void dropEnded()
    {
        std::erase_if(threads_, [](const Entry& entry) { return entry.done->load(); });
    }

    std::vector<Entry> threads_;
};

}
