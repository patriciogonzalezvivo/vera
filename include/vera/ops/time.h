#pragma once

#include <cinttypes>
#include <string>
#include <vector>

namespace vera {

/// Sleep for a specified number of milliseconds
/// @param value Duration to sleep in milliseconds
void sleep_ms(uint64_t value);

/// Get the current date and time as a formatted string
/// @param format strftime-compatible format string (default: "%Y-%m-%d %H:%M:%S")
/// @return Formatted date/time string
/// @see strftime(3) for format specifiers
std::string getDateTimeString(const std::string& format = "%Y-%m-%d %H:%M:%S");

/// A calendar date and time, as parsed by parseDateTime()
struct DateTime {
    int     year    = 1970;
    int     month   = 1;        ///< 1..12
    int     day     = 1;        ///< 1..31
    int     hour    = 0;        ///< 0..23
    int     minute  = 0;        ///< 0..59
    int     second  = 0;        ///< 0..59
    bool    utc     = false;    ///< otherwise local (whatever the app considers local)
};

/// Parse "YYYY-MM-DD" and "HH:MM[:SS]" (negative years are not supported). Leaves _dt.utc untouched.
/// @return False, leaving _dt untouched, if they are not valid
bool parseDateTime(const std::string& _date, const std::string& _time, DateTime& _dt);

/// Parse a date and time from a list of arguments (ex: a command split by commas), from _first on:
///   <YYYY-MM-DD>,<HH:MM[:SS]>[,local|utc]
///   <YYYY-MM-DDTHH:MM[:SS]>[Z][,local|utc]     (ISO 8601, a trailing Z means utc)
/// Nothing else may follow. Local by default.
/// @return False, leaving _dt untouched, if they are not valid
bool parseDateTime(const std::vector<std::string>& _args, size_t _first, DateTime& _dt);

}
