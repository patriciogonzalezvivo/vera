#include "vera/ui/command.h"

#include <iostream>
#include <sstream>
#include <iomanip>

#include "vera/ops/string.h"

namespace vera {

namespace {

thread_local CommandOutputCapture* tl_capture = nullptr;

class RouterBuf : public std::streambuf {
public:
    RouterBuf(bool _err) : target(nullptr), original(nullptr), m_err(_err) {}

    std::streambuf* target;
    std::streambuf* original;

protected:
    int_type overflow(int_type _c) override {
        if (traits_type::eq_int_type(_c, traits_type::eof()))
            return traits_type::not_eof(_c);

        char c = traits_type::to_char_type(_c);
        if (tl_capture) {
            tl_capture->append(m_err, &c, 1);
            return _c;
        }
        if (target)
            return target->sputc(c);
        return _c;
    }

    std::streamsize xsputn(const char* _s, std::streamsize _n) override {
        if (tl_capture) {
            tl_capture->append(m_err, _s, _n);
            return _n;
        }
        if (target)
            return target->sputn(_s, _n);
        return _n;
    }

    int sync() override {
        if (!tl_capture && target)
            return target->pubsync();
        return 0;
    }

private:
    bool m_err;
};

RouterBuf& coutRouter() { static RouterBuf r(false); return r; }
RouterBuf& cerrRouter() { static RouterBuf r(true); return r; }
std::mutex& routerMutex() { static std::mutex m; return m; }

void wrap(std::ostream& _stream, RouterBuf& _router) {
    std::streambuf* current = _stream.rdbuf();
    if (current == &_router)
        return;
    if (_router.original == nullptr)
        _router.original = current;
    _router.target = current;
    _stream.rdbuf(&_router);
}

std::string firstToken(const std::string& _line) {
    size_t comma = _line.find(',');
    return (comma == std::string::npos) ? _line : _line.substr(0, comma);
}

}

void installCommandOutputRouter() {
    std::lock_guard<std::mutex> lock(routerMutex());
    wrap(std::cout, coutRouter());
    wrap(std::cerr, cerrRouter());
}

void setCommandOutputPassthrough(std::streambuf* _cout, std::streambuf* _cerr) {
    installCommandOutputRouter();
    std::lock_guard<std::mutex> lock(routerMutex());
    if (_cout) coutRouter().target = _cout;
    if (_cerr) cerrRouter().target = _cerr;
}

std::streambuf* getCommandOutputPassthrough(bool _cerr) {
    installCommandOutputRouter();
    return _cerr ? cerrRouter().original : coutRouter().original;
}

CommandOutputCapture::CommandOutputCapture() : m_prev(tl_capture) {
    std::cout.flush();
    std::cerr.flush();
    tl_capture = this;
}

CommandOutputCapture::~CommandOutputCapture() {
    tl_capture = m_prev;
}

void CommandOutputCapture::append(bool _err, const char* _s, std::streamsize _n) {
    if (_err)
        m_err.append(_s, (size_t)_n);
    else
        m_out.append(_s, (size_t)_n);
}

std::string CommandResult::statusString() const {
    if (status == COMMAND_OK)       return "ok";
    else if (status == COMMAND_ERROR)    return "error";
    return "unknown";
}

CommandResult runCommand(CommandList& _commands, const std::string& _line, std::mutex* _mutex, CommandFallback _fallback) {
    CommandResult result;
    result.line = _line;

    std::string line = _line;
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r' || line.back() == ' '))
        line.pop_back();
    while (!line.empty() && line.front() == ' ')
        line.erase(0, 1);

    if (line.empty()) {
        result.status = COMMAND_ERROR;
        result.error = "empty command";
        return result;
    }

    std::string token = firstToken(line);
    const Command* exact = nullptr;

    for (size_t i = 0; i < _commands.size(); i++) {
        Command& cmd = _commands[i];
        if (cmd.trigger == token && exact == nullptr)
            exact = &cmd;

        if (!cmd.exec || !beginsWith(line, cmd.trigger))
            continue;

        bool resolved = false;
        if (cmd.mutex && _mutex) {
            std::lock_guard<std::mutex> lock(*_mutex);
            resolved = cmd.exec(line);
        }
        else
            resolved = cmd.exec(line);

        if (resolved) {
            result.status = COMMAND_OK;
            result.handledBy = cmd.trigger;
            return result;
        }
    }

    if (exact) {
        result.status = COMMAND_ERROR;
        result.handledBy = exact->trigger;
        result.error = "invalid arguments for '" + exact->trigger + "', usage: " + exact->formula;
        return result;
    }

    if (_fallback) {
        bool resolved = false;
        if (_mutex) {
            std::lock_guard<std::mutex> lock(*_mutex);
            resolved = _fallback(line);
        }
        else
            resolved = _fallback(line);

        if (resolved) {
            result.status = COMMAND_OK;
            result.handledBy = "fallback";
            return result;
        }
    }

    result.status = COMMAND_UNKNOWN;
    result.error = "unknown command '" + token + "'";
    return result;
}

CommandResult executeCommand(CommandList& _commands, const std::string& _line, std::mutex* _mutex, CommandFallback _fallback) {
    installCommandOutputRouter();

    CommandResult result;
    std::string out, err;
    {
        CommandOutputCapture capture;
        result = runCommand(_commands, _line, _mutex, _fallback);
        std::cout.flush();
        std::cerr.flush();
        out = capture.out();
        err = capture.err();
    }

    result.output = out;
    if (!err.empty()) {
        if (!result.error.empty())
            result.error = err + (err.back() == '\n' ? "" : "\n") + result.error;
        else
            result.error = err;
    }
    return result;
}

const Command* findCommand(const CommandList& _commands, const std::string& _trigger) {
    for (size_t i = 0; i < _commands.size(); i++)
        if (_commands[i].trigger == _trigger)
            return &_commands[i];
    return nullptr;
}

std::vector<const Command*> suggestCommands(const CommandList& _commands, const std::string& _prefix) {
    std::vector<const Command*> rta;
    for (size_t i = 0; i < _commands.size(); i++)
        if (beginsWith(_commands[i].trigger, _prefix) || beginsWith(_commands[i].formula, _prefix))
            rta.push_back(&_commands[i]);
    return rta;
}

std::string commandsHelp(const CommandList& _commands, const std::string& _trigger) {
    std::stringstream ss;
    if (_trigger.empty()) {
        ss << "Use:\n        help,<one_of_the_following_commands>" << std::endl;
        size_t n = 0;
        for (size_t i = 0; i < _commands.size(); i++) {
            if (_commands[i].trigger == "help")
                continue;
            if (n % 4 == 0)
                ss << std::endl;
            ss << std::left << std::setw(16) << _commands[i].trigger << " ";
            n++;
        }
        ss << std::endl;
    }
    else {
        for (size_t i = 0; i < _commands.size(); i++)
            if (_commands[i].trigger == _trigger)
                ss << _commands[i].formula << std::endl << "    " << _commands[i].description << std::endl;
    }
    return ss.str();
}

void addHelpCommand(CommandList& _commands, const std::string& _intro) {
    CommandList* list = &_commands;
    _commands.push_back(Command("help", [list, _intro](const std::string& _line) {
        if (_line == "help") {
            if (!_intro.empty())
                std::cout << _intro << std::endl;
            std::cout << commandsHelp(*list);
            return true;
        }
        std::vector<std::string> values = split(_line, ',');
        if (values.size() == 2) {
            std::string help = commandsHelp(*list, values[1]);
            if (help.empty()) {
                std::cerr << "unknown command '" << values[1] << "'" << std::endl;
                return false;
            }
            std::cout << help;
            return true;
        }
        return false;
    }, "help[,<command>]", "print help for one or all commands", false, COMMAND_READ_ONLY));
}

}
