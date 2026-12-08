#include "vera/ui/commandOption.h"

#include <cmath>
#include <memory>
#include <sstream>
#include <iostream>

#include "vera/ops/string.h"

namespace vera {

CommandOption CommandOption::boolean(const std::string& _name, const std::string& _description, std::function<double()> _get, std::function<bool(double)> _set) {
    CommandOption o;
    o.name = _name;
    o.description = _description;
    o.type = BOOL;
    o.get = _get;
    o.set = _set;
    return o;
}

CommandOption CommandOption::enumeration(const std::string& _name, const std::vector<std::string>& _names, const std::string& _description, std::function<double()> _get, std::function<bool(double)> _set) {
    CommandOption o = boolean(_name, _description, _get, _set);
    o.type = ENUM;
    o.names = _names;
    return o;
}

CommandOption CommandOption::number(const std::string& _name, const std::string& _hint, const std::string& _description, std::function<double()> _get, std::function<bool(double)> _set) {
    CommandOption o = boolean(_name, _description, _get, _set);
    o.type = NUMBER;
    if (!_hint.empty())
        o.hint = _hint;
    return o;
}

std::string CommandOption::values() const {
    if (type == BOOL)
        return "on|off";
    if (type == ENUM) {
        std::string rta;
        for (size_t i = 0; i < names.size(); i++)
            rta += (i ? "|" : "") + names[i];
        return rta;
    }
    return hint;
}

std::string CommandOption::formula() const { return name + "[," + values() + "]"; }

bool parseOptionValue(const CommandOption& _option, const std::string& _str, double& _value) {
    if (_option.type == CommandOption::BOOL) {
        bool b;
        if (!parseBool(_str, b))
            return false;
        _value = b ? 1.0 : 0.0;
        return true;
    }
    if (_option.type == CommandOption::ENUM) {
        std::string v = toLower(_str);
        for (size_t i = 0; i < _option.names.size(); i++)
            if (toLower(_option.names[i]) == v) { _value = (double)i; return true; }
    }
    // NUMBER, or the index of an ENUM value
    return parseNumber(_str, _value);
}

std::string formatOptionValue(const CommandOption& _option, double _value) {
    if (_option.type == CommandOption::BOOL)
        return formatBool(_value > 0.5);
    if (_option.type == CommandOption::ENUM) {
        long i = std::lround(_value);
        if (i >= 0 && i < (long)_option.names.size())
            return _option.names[i];
    }
    std::ostringstream ss;
    ss << _value;
    return ss.str();
}

const CommandOption* findOption(const CommandOptionList& _options, const std::string& _name) {
    for (const CommandOption& o : _options)
        if (o.name == _name)
            return &o;
    return nullptr;
}

Command optionCommand(const CommandOption& _option, bool _mutex, int _flags) {
    return Command(_option.name, [_option](const std::string& _line) {
        std::vector<std::string> values = split(_line, ',');
        if (values.empty() || values[0] != _option.name)
            return false;
        if (values.size() == 1) {
            if (!_option.get)
                return false;
            std::cout << formatOptionValue(_option, _option.get()) << std::endl;
            return true;
        }
        double v;
        if (values.size() != 2 || !parseOptionValue(_option, values[1], v))
            return false;
        return _option.set ? _option.set(v) : false;
    }, _option.formula(), _option.description, _mutex, _flags);
}

void addOptionCommands(CommandList& _commands, const CommandOptionList& _options, const std::string& _listTrigger, bool _mutex) {
    for (const CommandOption& o : _options)
        _commands.push_back(optionCommand(o, _mutex));

    if (_listTrigger.empty())
        return;

    std::shared_ptr<CommandOptionList> list = std::make_shared<CommandOptionList>(_options);
    _commands.push_back(Command(_listTrigger, [list, _listTrigger](const std::string& _line) {
        if (_line != _listTrigger)
            return false;
        for (const CommandOption& o : *list)
            if (o.get)
                std::cout << o.name << "," << formatOptionValue(o, o.get()) << std::endl;
        return true;
    }, _listTrigger, "print every setting with its value", _mutex, COMMAND_READ_ONLY));
}

}
