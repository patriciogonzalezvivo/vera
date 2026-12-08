#pragma once

#include <deque>
#include <mutex>
#include <memory>
#include <condition_variable>

#include "command.h"

namespace vera {

// Thread safe queue of command lines. Any thread can push() lines, and the thread that owns the
// state (usually the main/render thread) executes them with process(). Use it when commands can't
// run on the calling thread (ex: they touch the GL context, or the app's state is not guarded by a mutex).
class CommandQueue {
public:
    typedef std::function<void(const CommandResult&)> Callback;

    CommandQueue() {}

    // Queue a line, the optional callback is called from process() with the result
    void            push(const std::string& _line, Callback _callback = nullptr);

    // Queue a line and block until process() executes it (or the timeout in milliseconds expires).
    // Never call it from the thread that calls process().
    bool            pushAndWait(const std::string& _line, CommandResult& _result, int _timeoutMs = 10000);

    // Same as pushAndWait(), returning the result (an error result if the timeout expires)
    CommandResult   run(const std::string& _line, int _timeoutMs = 10000);

    // Execute pending lines (up to _max, 0 = all). Output is captured into each result.
    size_t          process(CommandList& _commands, std::mutex* _mutex = nullptr, CommandFallback _fallback = nullptr, size_t _max = 0);

    size_t          size();
    bool            empty() { return size() == 0; }
    void            clear();

private:
    struct Item {
        std::string line;
        Callback    callback;
    };

    std::deque<Item>    m_items;
    std::mutex          m_mutex;
};

}
