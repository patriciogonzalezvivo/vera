#pragma once

#include <vector>
#include <string>
#include <mutex>
#include <functional>
#include <streambuf>

namespace vera {

// Hints about what a command does. Used by remote front-ends (MCP, OSC, etc)
// to decide how to expose or guard a command.
enum CommandFlags {
    COMMAND_NONE            = 0,
    COMMAND_READ_ONLY       = 1 << 0,   // only queries state
    COMMAND_WRITES_FILES    = 1 << 1,   // writes to disk (screenshots, exports, ...)
    COMMAND_BLOCKING        = 1 << 2,   // may block the calling thread for a while
    COMMAND_EXIT            = 1 << 3    // terminates the application
};

typedef std::function<bool(const std::string&)> CommandFunction;

struct Command {
    Command() : mutex(true), flags(COMMAND_NONE) {}

    Command(const std::string &_trigger, CommandFunction _do, const std::string &_formula, const std::string &_description, bool _mutex = true, int _flags = COMMAND_NONE) :
        trigger(_trigger), formula(_formula), description(_description), exec(_do), mutex(_mutex), flags(_flags) {}

    std::string     trigger;
    std::string     formula;
    std::string     description;
    CommandFunction exec;
    bool            mutex;
    int             flags;
};

typedef std::vector<Command> CommandList;

enum CommandStatus {
    COMMAND_OK = 0,         // a handler (or the fallback) accepted the line
    COMMAND_ERROR,          // a command matched, but rejected the arguments
    COMMAND_UNKNOWN         // nothing matched the line
};

struct CommandResult {
    CommandResult() : status(COMMAND_UNKNOWN) {}

    bool        ok() const { return status == COMMAND_OK; }
    std::string statusString() const;

    CommandStatus   status;
    std::string     line;       // the original command line
    std::string     handledBy;  // trigger of the command that resolved it ("fallback" for the fallback)
    std::string     output;     // what was written to std::cout while running it (only when captured)
    std::string     error;      // what was written to std::cerr while running it, or a dispatch error
};

// Called when no command handles a line (ex: glslViewer sets uniforms with "u_name,1.0,2.0")
typedef std::function<bool(const std::string&)> CommandFallback;

// Dispatch a line on the calling thread. Commands whose trigger is a prefix of the line are tried
// in order until one returns true. If none does, and no trigger is equal to the first token of the
// line, the fallback is used. Output is NOT captured.
CommandResult   runCommand(CommandList& _commands, const std::string& _line, std::mutex* _mutex = nullptr, CommandFallback _fallback = nullptr);

// Same as runCommand(), but whatever the command writes to std::cout / std::cerr on this thread
// is captured into the result instead of reaching the terminal.
CommandResult   executeCommand(CommandList& _commands, const std::string& _line, std::mutex* _mutex = nullptr, CommandFallback _fallback = nullptr);

const Command*  findCommand(const CommandList& _commands, const std::string& _trigger);
std::vector<const Command*> suggestCommands(const CommandList& _commands, const std::string& _prefix);

// Human readable help. Empty _trigger lists all commands
std::string     commandsHelp(const CommandList& _commands, const std::string& _trigger = "");

// Add a standard "help[,<command>]" command to the list
void            addHelpCommand(CommandList& _commands, const std::string& _intro = "");

// OUTPUT CAPTURE
// --------------
// installCommandOutputRouter() wraps std::cout and std::cerr so that output produced inside a
// CommandOutputCapture scope is kept per thread, while everything else passes through untouched.
// It is idempotent: call it again if something else replaced std::cout/std::cerr rdbuf()
// (ex: an ncurses console) and the router will wrap the new buffers.
void            installCommandOutputRouter();

// Change where non captured output goes (ex: in MCP stdio mode std::cout needs to go to stderr).
// Passing nullptr keeps the current target.
void            setCommandOutputPassthrough(std::streambuf* _cout, std::streambuf* _cerr);

// Streambuf of the original stdout/stderr before the router was installed
std::streambuf* getCommandOutputPassthrough(bool _cerr = false);

class CommandOutputCapture {
public:
    CommandOutputCapture();
    ~CommandOutputCapture();

    std::string out() const { return m_out; }
    std::string err() const { return m_err; }

    void append(bool _err, const char* _s, std::streamsize _n);

private:
    std::string             m_out;
    std::string             m_err;
    CommandOutputCapture*   m_prev;
};

}
