#pragma once

#include <string>
#include <vector>
#include <functional>

#include "command.h"
#include "vera/ops/string.h"

namespace vera {

// A setting of the app exposed as a command: "<name>" prints its value and "<name>,<value>" sets it.
// Values travel as doubles: booleans are 0/1 and enums the index of their name. That keeps a single
// get/set pair per app (handy for WASM exports and settings panels).
struct CommandOption {
    enum Type { BOOL = 0, ENUM, NUMBER };

    std::string                 name;
    std::string                 description;
    Type                        type = NUMBER;
    std::vector<std::string>    names;              // ENUM: name of each value (index = value)
    std::string                 hint = "<value>";   // NUMBER: placeholder shown in the usage (ex: "<fps>")
    std::function<double()>     get;
    std::function<bool(double)> set;                // false rejects the value

    static CommandOption boolean(const std::string& _name, const std::string& _description, std::function<double()> _get, std::function<bool(double)> _set);
    static CommandOption enumeration(const std::string& _name, const std::vector<std::string>& _names, const std::string& _description, std::function<double()> _get, std::function<bool(double)> _set);
    static CommandOption number(const std::string& _name, const std::string& _hint, const std::string& _description, std::function<double()> _get, std::function<bool(double)> _set);

    std::string values() const;     // "on|off", "a|b|c" or the hint
    std::string formula() const;    // "<name>[,<values>]"
};
typedef std::vector<CommandOption> CommandOptionList;

// Text <-> value: BOOL takes parseBool() words, ENUM a name (case insensitive) or its index, NUMBER any number
bool        parseOptionValue(const CommandOption& _option, const std::string& _str, double& _value);
std::string formatOptionValue(const CommandOption& _option, double _value);

const CommandOption* findOption(const CommandOptionList& _options, const std::string& _name);

// The command of one option
Command     optionCommand(const CommandOption& _option, bool _mutex = false, int _flags = COMMAND_NONE);

// One command per option, plus (when _listTrigger is not empty) a read only command printing every
// "<name>,<value>". The options are copied into the commands.
void        addOptionCommands(CommandList& _commands, const CommandOptionList& _options, const std::string& _listTrigger = "options", bool _mutex = false);

}
