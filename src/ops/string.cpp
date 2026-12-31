#include "vera/ops/string.h"

#include <algorithm>
#include <iterator>
#include <regex>
#include <cmath>
#include <cstdlib>
#include <cctype>

// String utility functions — case conversion, type testing, parsing and
// serialisation helpers used throughout the library.
//
// Conversions (toInt, toFloat, …) use std::istringstream so they handle
// leading whitespace and return the zero-value of the target type on parse
// failure rather than throwing.
//
// split() accepts an optional _tolerate_empty flag: when true, adjacent
// delimiters produce empty-string tokens; when false (default) they are
// collapsed, matching std::string behaviour.

namespace vera {

std::string toLower(const std::string& _string) {
    std::string result = _string;
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return result;
}

std::string toUpper(const std::string& _string) {
    std::string std = _string;
    for (int i = 0; _string[i]; i++) {
        std[i] = toupper(_string[i]);
    }
    return std;
}

std::string toUnderscore(const std::string& _string){
    std::string std = _string;
    std::replace(std.begin(), std.end(), ' ', '_');
    return std;
}

std::string purifyString(const std::string& _string) {
    std::string std = _string;
    for (std::string::iterator it = std.begin(), itEnd = std.end(); it!=itEnd; ++it) {
        if (static_cast<uint32_t>(*it) < 32 || 
            static_cast<uint32_t>(*it) > 127 || 
            *it == '.' ||
            *it == '-' ||
            *it == '\\'||
            *it == '/' ) {
            (*it) = '_';
        }
    }
    return std;
}

bool haveWildcard(const std::string& _str) {
    return  (_str.find('*') != std::string::npos) ||
            (_str.find('?') != std::string::npos);
}

// [+-]digits
bool isInt(const std::string& _string) {
    size_t i = (!_string.empty() && (_string[0] == '-' || _string[0] == '+')) ? 1 : 0;
    return i < _string.size() && _string.find_first_not_of("0123456789", i) == std::string::npos;
}

bool isDigit(const std::string& _string) {
  return _string.find_first_not_of( "0123456789" ) == std::string::npos;
}

// [+-](digits[.[digits]] | .digits)[(e|E)[+-]digits], ex: "3", "-0.5", ".5", "1.", "1e-3"
bool isNumber(const std::string& _string) {
    const size_t n = _string.size();
    size_t i = 0;
    if (i < n && (_string[i] == '-' || _string[i] == '+')) i++;
    size_t digits = 0;
    while (i < n && isdigit((unsigned char)_string[i])) { i++; digits++; }
    if (i < n && _string[i] == '.') {
        i++;
        while (i < n && isdigit((unsigned char)_string[i])) { i++; digits++; }
    }
    if (digits == 0)
        return false;
    if (i < n && (_string[i] == 'e' || _string[i] == 'E')) {
        i++;
        if (i < n && (_string[i] == '-' || _string[i] == '+')) i++;
        size_t expDigits = 0;
        while (i < n && isdigit((unsigned char)_string[i])) { i++; expDigits++; }
        if (expDigits == 0)
            return false;
    }
    return i == n;
}

bool isFloat(const std::string& _string) {
    std::istringstream iss(_string);
    float dummy;
    iss >> std::skipws >> dummy;
    // if it's a number
    if (iss && iss.eof()) {
        std::string::const_iterator it = _string.begin();
        while (it != _string.end()) {
            if (*it == '.') {
                // That contain a .
                return true;
            }
            ++it;
        }
    }
    return false;
}

//---------------------------------------- Conversions
int toInt(const std::string& _string) {
    int x = 0;
    std::istringstream cur(_string);
    cur >> x;
    return x;
}

float toFloat(const std::string& _string) {
    float x = 0;
    std::istringstream cur(_string);
    cur >> x;
    return x;
}

double toDouble(const std::string& _string) {
    double x = 0;
    std::istringstream cur(_string);
    cur >> x;
    return x;
}

bool toBool(const std::string& _string) {
    std::string lower = toLower(_string);

    if (lower == "true")
        return true;
    
    if (lower == "false")
        return false;

    bool x = false;
    std::istringstream cur(lower);
    cur >> x;
    return x;
}

char toChar(const std::string& _string) {
    char x = '\0';
    std::istringstream cur(_string);
    cur >> x;
    return x;
}

std::string toString(bool _bool) {
    std::ostringstream strStream;
    strStream << (_bool?"true":"false") ;
    return strStream.str();
}

std::string toString(const glm::vec2& _vec, char _sep, int _precision) {
    std::ostringstream strStream;
    strStream << std::fixed << std::setprecision(_precision) << _vec.x << _sep;
    strStream << std::fixed << std::setprecision(_precision) << _vec.y;
    return strStream.str();
}

std::string toString(const glm::vec3& _vec, char _sep, int _precision) {
    std::ostringstream strStream;
    strStream << std::fixed << std::setprecision(_precision) << _vec.x << _sep;
    strStream << std::fixed << std::setprecision(_precision) << _vec.y << _sep; 
    strStream << std::fixed << std::setprecision(_precision) << _vec.z;
    return strStream.str();
}

std::string toString(const glm::vec4& _vec, char _sep, int _precision) {
    std::ostringstream strStream;
    strStream << std::fixed << std::setprecision(_precision) << _vec.x << _sep;
    strStream << std::fixed << std::setprecision(_precision) << _vec.y << _sep;
    strStream << std::fixed << std::setprecision(_precision) << _vec.z << _sep; 
    strStream << std::fixed << std::setprecision(_precision) << _vec.w;
    return strStream.str();
}

// std::string toString(const glm::quat& _quat, char _sep, int _precision)) {
//     std::ostringstream strStream;
//     strStream << std::fixed << std::setprecision(_precision) << _quat.a << _sep;
//     strStream << std::fixed << std::setprecision(_precision) << _quat.x << _sep;
//     strStream << std::fixed << std::setprecision(_precision) << _quat.y << _sep; 
//     strStream << std::fixed << std::setprecision(_precision) << _quat.z;
//     return strStream.str();
// }

std::string toString(const glm::mat4& _mat, char _sep, int _precision) {
    std::ostringstream strStream;
    strStream << std::fixed << std::setprecision(_precision) << _mat[0] << _sep << std::fixed << std::setprecision(_precision) << _mat[4] << _sep << std::fixed << std::setprecision(_precision) << _mat[8]  << _sep << std::fixed << std::setprecision(_precision) << _mat[12] << '\n';
    strStream << std::fixed << std::setprecision(_precision) << _mat[1] << _sep << std::fixed << std::setprecision(_precision) << _mat[5] << _sep << std::fixed << std::setprecision(_precision) << _mat[9]  << _sep << std::fixed << std::setprecision(_precision) << _mat[13] << '\n';
    strStream << std::fixed << std::setprecision(_precision) << _mat[2] << _sep << std::fixed << std::setprecision(_precision) << _mat[6] << _sep << std::fixed << std::setprecision(_precision) << _mat[10] << _sep << std::fixed << std::setprecision(_precision) << _mat[14] << '\n'; 
    strStream << std::fixed << std::setprecision(_precision) << _mat[3] << _sep << std::fixed << std::setprecision(_precision) << _mat[7] << _sep << std::fixed << std::setprecision(_precision) << _mat[11] << _sep << std::fixed << std::setprecision(_precision) << _mat[15] << '\n';
    return strStream.str();
}

std::ostream& operator<<(std::ostream& os, const glm::vec3& vec) {
    os << vec.x << ", " << vec.y << ", " << vec.z; 
    return os;
}

std::istream& operator>>(std::istream& is, glm::vec3& vec) {
    is >> vec.x;
    is.ignore(2);
    is >> vec.y;
    is.ignore(2);
    is >> vec.z;
    return is;
}

bool parseBool(const std::string& _string, bool& _value) {
    std::string v = toLower(_string);
    if (v == "on" || v == "true" || v == "yes" || v == "1")     { _value = true; return true; }
    if (v == "off" || v == "false" || v == "no" || v == "0")    { _value = false; return true; }
    return false;
}

std::string formatBool(bool _value) { return _value ? "on" : "off"; }

bool parseNumber(const std::string& _string, double& _value) {
    if (!isNumber(_string))
        return false;
    double v = std::strtod(_string.c_str(), nullptr);
    if (!std::isfinite(v))
        return false;
    _value = v;
    return true;
}

bool parseLatLng(const std::string& _lat, const std::string& _lng, double& _latValue, double& _lngValue) {
    double lat, lng;
    if (!parseNumber(_lat, lat) || !parseNumber(_lng, lng))
        return false;
    if (lat < -90.0 || lat > 90.0 || lng < -180.0 || lng > 180.0)
        return false;
    _latValue = lat;
    _lngValue = lng;
    return true;
}

std::vector<std::string> split(const std::string& _string, char _sep, bool _tolerate_empty) {
    std::vector<std::string> tokens;
    std::size_t start = 0, end = 0;
    while ((end = _string.find(_sep, start)) != std::string::npos) {
        if (end != start || _tolerate_empty) {
          tokens.push_back(_string.substr(start, end - start));
        }
        start = end + 1;
    }
    if (end != start || _tolerate_empty) {
       tokens.push_back(_string.substr(start));
    }
    return tokens;
}

std::string replaceAll(std::string str, const std::string& from, const std::string& to) {
    size_t start_pos = 0;
    while((start_pos = str.find(from, start_pos)) != std::string::npos) {
        str.replace(start_pos, from.length(), to);
        start_pos += to.length(); // Handles case where 'to' is a substring of 'from'
    }
    return str;
}

bool beginsWith(const std::string& _stringA, const std::string& _stringB) {
    for (uint32_t i = 0; i < _stringB.size(); i++) {
        if (_stringB[i] != _stringA[i]) {
            return false;
        }
    }
    return true;
}

std::string getLineNumber(const std::string& _source, unsigned _lineNumber) {
    std::string delimiter = "\n";
    std::string::const_iterator substart = _source.begin(), subend;

    unsigned index = 1;
    while (true) {
        subend = search(substart, _source.end(), delimiter.begin(), delimiter.end());
        std::string sub(substart, subend);

        if (index == _lineNumber) {
            return sub;
        }
        index++;

        if (subend == _source.end()) {
            break;
        }

        substart = subend + delimiter.size();
    }

    return "NOT FOUND";
}

std::string getVersion(const std::string& _src, size_t& _versionNumber) {
    bool srcVersionFound = _src.substr(0, 8) == "#version"; 
    std::string srcVersion = "";

    if (srcVersionFound) {
        // split _src into srcVersion and srcBody
        std::istringstream srcIss(_src);

        // the version line can be read without checking the result of getline(), srcVersionFound == true implies this
        std::getline(srcIss, srcVersion);

        std::istringstream versionIss(srcVersion);
        std::string dataRead;
        versionIss >> dataRead;             // consume the "#version" string which is guaranteed to be there
        versionIss >> _versionNumber;    // try to read the next token and convert it to a number

    }
    else
        _versionNumber = 100;

    return srcVersion;
}


StringList mergeLists(const StringList &_A,const StringList &_B) {

#ifdef PLATFORM_WINDOWS
    // std::merge on Windows would expect _A and _B to be already sorted to work
    StringList rta(_A);

    rta.insert(rta.begin(), _B.begin(), _B.end());      // rta = _A + _B
    rta.erase(std::unique(rta.begin(), rta.end()), rta.end());  // remove duplicates
    std::sort(rta.begin(), rta.end());  // sort the resulting List
#else
    StringList rta;
    
    std::merge( _A.begin(), _A.end(),
                _B.begin(), _B.end(),
                std::back_inserter(rta) );

    std::sort( rta.begin(), rta.end() );

    rta.erase(std::unique(rta.begin(), rta.end()), rta.end());    
#endif
    return rta;
}

void addListElement(const std::string &_str, StringList &_list) {
    _list.push_back(_str);
    std::sort( _list.begin(), _list.end() );
    _list.erase(std::unique(_list.begin(), _list.end()), _list.end());    
}

void delListElement(const std::string &_str, StringList &_list) {
    for (size_t i = _list.size() - 1; i >= 0 ; i--)
        if ( _list[i] == _str )
            _list.erase(_list.begin() + i);
        
}

std::string getUniformName(const std::string& _str) {
    std::vector<std::string> values = vera::split(_str, '.');
    return "u_" + vera::toLower( vera::toUnderscore( vera::purifyString( values[0] ) ) );
}

}