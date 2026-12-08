#include "vera/ops/time.h"
#include "vera/ops/string.h"

#include <cstdlib>

#ifdef _WIN32
    #define NOMINMAX
    #include <windows.h>
    #include <chrono>
    #include <thread>
    #include <ctime>
#else
    #include <unistd.h>
    #include <time.h>
#endif 

// Standard C++ libraries
namespace vera {

void sleep_ms(uint64_t value) {
#if defined(_WIN32)
    std::this_thread::sleep_for(std::chrono::microseconds(value));
#else
    usleep(value);
#endif 
}

std::string getDateTimeString(const std::string& format) {
    time_t now = time(nullptr);
    struct tm tstruct;
    char buf[80];
    #ifdef _WIN32
    localtime_s(&tstruct, &now);
    #else
    localtime_r(&now, &tstruct);
    #endif
    strftime(buf, sizeof(buf), format.c_str(), &tstruct);
    return std::string(buf);
}

namespace {

bool parseInts(const std::string& _str, char _sep, size_t _min, size_t _max, std::vector<int>& _out) {
    std::vector<std::string> parts = split(_str, _sep, true);
    if (parts.size() < _min || parts.size() > _max)
        return false;
    _out.clear();
    for (const std::string& p : parts) {
        if (p.empty() || p.size() > 9 || p.find_first_not_of("0123456789") != std::string::npos)
            return false;
        _out.push_back(std::atoi(p.c_str()));
    }
    return true;
}

}

bool parseDateTime(const std::string& _date, const std::string& _time, DateTime& _dt) {
    std::vector<int> d, t;
    if (!parseInts(_date, '-', 3, 3, d) || !parseInts(_time, ':', 2, 3, t))
        return false;
    int s = t.size() > 2 ? t[2] : 0;
    if (d[1] < 1 || d[1] > 12 || d[2] < 1 || d[2] > 31 || t[0] > 23 || t[1] > 59 || s > 59)
        return false;
    _dt.year = d[0]; _dt.month = d[1]; _dt.day = d[2];
    _dt.hour = t[0]; _dt.minute = t[1]; _dt.second = s;
    return true;
}

bool parseDateTime(const std::vector<std::string>& _args, size_t _first, DateTime& _dt) {
    if (_first >= _args.size())
        return false;

    std::string date = _args[_first], time;
    bool utc = false;
    size_t next = _first + 1;
    size_t tpos = date.find_first_of("Tt");
    if (tpos != std::string::npos) {
        time = date.substr(tpos + 1);
        date = date.substr(0, tpos);
        if (!time.empty() && (time.back() == 'Z' || time.back() == 'z')) {
            time.pop_back();
            utc = true;
        }
    }
    else if (next < _args.size())
        time = _args[next++];

    if (next < _args.size()) {
        std::string zone = toLower(_args[next++]);
        if (zone != "local" && zone != "utc")
            return false;
        utc = zone == "utc";
    }
    if (next < _args.size())
        return false;

    DateTime dt = _dt;
    if (!parseDateTime(date, time, dt))
        return false;
    dt.utc = utc;
    _dt = dt;
    return true;
}

}
