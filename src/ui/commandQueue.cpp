#include "vera/ui/commandQueue.h"

#include <chrono>

namespace vera {

void CommandQueue::push(const std::string& _line, Callback _callback) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_items.push_back({_line, _callback});
}

bool CommandQueue::pushAndWait(const std::string& _line, CommandResult& _result, int _timeoutMs) {
    struct State {
        std::mutex              mutex;
        std::condition_variable cv;
        bool                    done = false;
        CommandResult           result;
    };
    std::shared_ptr<State> state = std::make_shared<State>();

    push(_line, [state](const CommandResult& _r) {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->result = _r;
        state->done = true;
        state->cv.notify_all();
    });

    std::unique_lock<std::mutex> lock(state->mutex);
    if (!state->cv.wait_for(lock, std::chrono::milliseconds(_timeoutMs), [&state]{ return state->done; })) {
        _result.line = _line;
        _result.status = COMMAND_ERROR;
        _result.error = "timeout: '" + _line + "' wasn't executed (is the app's loop running? ex: a minimised window)";
        return false;
    }
    _result = state->result;
    return true;
}

CommandResult CommandQueue::run(const std::string& _line, int _timeoutMs) {
    CommandResult result;
    pushAndWait(_line, result, _timeoutMs);
    return result;
}

size_t CommandQueue::process(CommandList& _commands, std::mutex* _mutex, CommandFallback _fallback, size_t _max) {
    size_t count = 0;
    while (_max == 0 || count < _max) {
        Item item;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_items.empty())
                break;
            item = m_items.front();
            m_items.pop_front();
        }

        CommandResult result = executeCommand(_commands, item.line, _mutex, _fallback);
        if (item.callback)
            item.callback(result);
        count++;
    }
    return count;
}

size_t CommandQueue::size() {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_items.size();
}

void CommandQueue::clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_items.clear();
}

}
