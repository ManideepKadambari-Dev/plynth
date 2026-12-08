#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

namespace plynth::app {

// Every long job of the window that runs now (build, export, link send and sync, background tasks), so closing
// the window or starting an update can name them and stop them. One per MainWindow; used on the window's thread.
class RunningWork : public QObject {
    Q_OBJECT
public:
    explicit RunningWork(QObject* parent = nullptr);

    // Adds a job by the name the user sees and the call that asks it to stop. Returns its ticket.
    int add(const QString& name, std::function<void()> stop);
    // Takes a job off the list when it ends. An unknown ticket is ignored.
    void remove(int ticket);
    // The names of the running jobs, oldest first.
    QStringList names() const;
    // True while any job runs.
    bool any() const;
    // Asks every running job to stop. Each one takes itself off the list when it has ended.
    void stopAll();

signals:
    // A job was added or taken off.
    void changed();

private:
    struct Entry {
        int ticket = 0;
        QString name;
        std::function<void()> stop;
    };
    std::vector<Entry> entries_;
    int nextTicket_ = 1;
};

}
