#pragma once

namespace plynth {

// While one is alive, the plans made on this thread either note something about the whole building or take what was noted
// before. A plan of a few floors alone would work it out otherwise than the whole does.
template <typename T>
class NotedScope {
public:
    explicit NotedScope(const T& known) : known_(&known), previous_(open()) { open() = this; }
    explicit NotedScope(T* note) : note_(note), previous_(open()) { open() = this; }
    ~NotedScope() { open() = previous_; }
    NotedScope(const NotedScope&) = delete;
    NotedScope& operator=(const NotedScope&) = delete;

    // What to take on this thread, or null.
    static const T* known() { return open() ? open()->known_ : nullptr; }

    // Where to note what this thread works out, or null.
    static T* note() { return open() ? open()->note_ : nullptr; }

private:
    // The innermost scope of this thread.
    static NotedScope*& open()
    {
        thread_local NotedScope* scope = nullptr;
        return scope;
    }

    const T* known_ = nullptr;
    T* note_ = nullptr;
    NotedScope* previous_ = nullptr;
};

}
