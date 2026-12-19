#include "vera/ops/fs.h"
#include "vera/ops/string.h"
#include "lygia.h"
#include "vera/shaders/lights.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sstream>
#include <set>
#include <iostream>     // cout
#include <fstream>      // File
#include <iterator>     // std::back_inserter
#include <algorithm>    // std::unique
#include <sys/stat.h>

#ifdef _WIN32
#include <errno.h>
#define WIN32_LEAN_AND_MEAN 1
#include <windows.h>
#else
#include "glob.h"
#endif


namespace vera {

// Name declared by a "uniform <type> <name>[...];" line, or "" for any other line
static std::string uniformName(const std::string& _line) {
    std::istringstream iss(_line);
    std::string keyword, type, name;
    if (!(iss >> keyword >> type >> name) || keyword != "uniform")
        return "";
    size_t end = name.find_first_of("[;");
    return name.substr(0, end);
}

// GLSL that ships with VERA (#include "vera/lights.glsl"), then LYGIA's bundle.
// VERA's files include LYGIA by its root ("lygia/..."), not relative to "vera/".
// vera/lights.glsl declares the u_light* uniforms it needs; the ones the shader
// already declared above the #include are left out instead of redefined.
static bool isBuiltinGlslFile(const std::string& _path) {
    const std::string lights = "vera/lights.glsl";
    return _path.size() >= lights.size() && _path.compare(_path.size() - lights.size(), lights.size(), lights) == 0;
}

static std::string getBuiltinGlslFile(const std::string& _path, const std::string& _before) {
    if (!isBuiltinGlslFile(_path))
        return getLygiaFile(_path);

    std::set<std::string> declared;
    std::istringstream before(_before);
    std::string line;
    while (std::getline(before, line)) {
        std::string name = uniformName(line);
        if (!name.empty())
            declared.insert(name);
    }
    if (declared.empty())
        return vera_lights_glsl;

    std::string rta;
    std::istringstream chunk(vera_lights_glsl);
    while (std::getline(chunk, line)) {
        if (declared.count(uniformName(line)))
            rta += "// " + line;
        else
            rta += line;
        rta += "\n";
    }
    return rta;
}


bool haveExt(const std::string& _file, const std::string& _ext){
    return _file.find( "." + _ext) != std::string::npos;
}

bool urlExists(const std::string& _name) {
    struct stat buffer;
    return (stat (_name.c_str(), &buffer) == 0);
}

std::string getExt(const std::string& _filename) {
    if (_filename.find_last_of(".") != std::string::npos)
        return _filename.substr(_filename.find_last_of(".") + 1);
    return "";
}

// Extract the filename from a path, without folder (for POSIX or Windows)
std::string getFilename(const std::string& _filepath) {
    std::string filename = _filepath;
    size_t pos = filename.find_last_of("/\\");
    if (pos != std::string::npos) {
        filename = filename.substr(pos + 1);
    }
    return filename;
}

bool isFolder(const std::string& _path) {
    struct stat info;

    if (stat( _path.c_str(), &info ) != 0)
        return false;
    else if (info.st_mode & S_IFDIR)  // S_ISDIR() doesn't exist on my windows 
        return true;
    else
        return false;
}

std::string getBaseDir(const std::string& filepath) {
    std::string base_dir = "";

    if (filepath.find_last_of("/\\") != std::string::npos)
        base_dir =  filepath.substr(0, filepath.find_last_of("/\\"));
    else 
        base_dir = ".";
    
#ifdef _WIN32
    base_dir += "\\";
#else
    base_dir += "/";
#endif

    return base_dir;
}

#if defined (_WIN32)
const char* realpath(const char* str, void*)
{
    return str;
}
#endif 

std::string getRealPath(const std::string& _path) {
#if defined(_WIN32)
    return _path;
#else
    char *res = realpath(_path.c_str(), NULL);
    if (res) {
        std::string s(res);
        free(res);
        return s;
    }
    return "";
#endif
}

std::string getAbsPath(const std::string& _path) {
    std::string abs_path = getRealPath(_path);
    std::size_t found = abs_path.find_last_of("\\/");
    if (found != std::string::npos) return abs_path.substr(0, found);
    else return "";
}

std::string urlResolve(const std::string& _path, const StringList &_include_folders) {
    // .. search on the include path
    for ( uint32_t i = 0; i < _include_folders.size(); i++) {
        std::string new_path = _include_folders[i] + "/" + _path;
        if (urlExists(new_path)) 
            return getRealPath(new_path);
    }

    return _path;
}

std::string urlResolve(const std::string& _path, const std::string& _pwd, const StringList &_include_folders) {
    std::string url = _pwd +'/'+ _path;

    // If the path is not in the same directory
    if (urlExists(url)) 
        return getRealPath(url);

    // .. search on the include path
    else
        return urlResolve(_path, _include_folders);
}

bool extractDependency(const std::string &_line, std::string *_dependency) {
    // Search for ocurences of #include or #pargma include (OF)
    if (_line.find("#include ") == 0 || _line.find("#pragma include ") == 0) {
        unsigned begin = _line.find_first_of("\"");
        unsigned end = _line.find_last_of("\"");
        if ((end - begin) > 4) {
            std::string sub = _line.substr(begin+1, end-begin-1);
            std::vector<std::string> subs = split(sub, '.');
            if (subs.size() > 1)
                if (subs[subs.size() - 1] == "glsl" || subs[subs.size() - 1] == "GLSL") {
                    (*_dependency) = sub;
                    return true;
                }
        }
    }
    return false;
}

bool alreadyInclude(const std::string &_path, StringList *_dependencies) {
    for (unsigned int i = 0; i < _dependencies->size(); i++) {
        if ( _path == (*_dependencies)[i]) {
            return true;
        }
    }
    return false;
}

std::string simplifyPath(const std::string& _path) {
    std::string path = _path;
    std::replace(path.begin(), path.end(), '\\', '/');
    std::vector<std::string> parts = split(path, '/', false);
    std::vector<std::string> stack;
    for (size_t i = 0; i < parts.size(); i++) {
        if (parts[i] == "." || parts[i].empty()) continue;
        if (parts[i] == "..") {
            if (!stack.empty() && stack.back() != "..")
                stack.pop_back();
            else
                stack.push_back(parts[i]);
        } else {
            stack.push_back(parts[i]);
        }
    }
    
    std::string result = "";
    if (!_path.empty() && _path[0] == '/') 
        result = "/";

    for (size_t i = 0; i < stack.size(); i++) {
        if (result.length() > 1 || (result.length() == 1 && result[0] != '/'))
            result += "/";
        result += stack[i];
    }
    return result;
}

// Origin of every line produced while resolving includes (only when a map is requested)
static thread_local GlslSourceMap* tl_glslMap = nullptr;

static void mapLine(const std::string& _file, int _line) {
    if (tl_glslMap)
        tl_glslMap->push_back({_file, _line});
}

static size_t mapMark() {
    return tl_glslMap ? tl_glslMap->size() : 0;
}

// An include was spliced as '\n' + buffer + '\n'
static void mapSplice(size_t _mark, const std::string& _file, int _line) {
    if (!tl_glslMap)
        return;
    tl_glslMap->insert(tl_glslMap->begin() + _mark, {_file, _line});
    tl_glslMap->push_back({_file, _line});
}

static void mapRollback(size_t _mark) {
    if (tl_glslMap && tl_glslMap->size() > _mark)
        tl_glslMap->resize(_mark);
}

static bool resolveGlslNamed(const std::string& _src, const std::string& _name, const std::string& _pwd, std::string *_into, const StringList& _include_folders, StringList *_dependencies);

GlslSourceLine lookupGlslSourceMap(const GlslSourceMap& _map, int _line) {
    if (_line >= 1 && (size_t)_line <= _map.size())
        return _map[_line - 1];
    return GlslSourceLine();
}

std::string loadGlslFrom(const std::string& _path, const StringList& _include_folders, StringList *_dependencies, GlslSourceMap* _map) {
    GlslSourceMap* prev = tl_glslMap;
    if (_map) _map->clear();
    tl_glslMap = _map;
    std::string str = "";
    loadGlslFrom(_path, &str, _include_folders, _dependencies);
    tl_glslMap = prev;
    addLygiaNotice(str, *_dependencies, _map);
    return str;
}

bool loadGlslFrom(const std::string& _path, std::string *_into, const StringList& _include_folders, StringList *_dependencies, GlslSourceMap* _map) {
    GlslSourceMap* prev = tl_glslMap;
    if (_map) _map->clear();
    tl_glslMap = _map;
    bool rta = loadGlslFrom(_path, _into, _include_folders, _dependencies);
    tl_glslMap = prev;
    return rta;
}

std::string resolveGlsl(const std::string& _src, const StringList& _include_folders, StringList *_dependencies, GlslSourceMap* _map, const std::string& _srcName, const std::string& _pwd) {
    GlslSourceMap* prev = tl_glslMap;
    if (_map) _map->clear();
    tl_glslMap = _map;
    std::string str = "";
    try {
        resolveGlslNamed(_src, _srcName, _pwd, &str, _include_folders, _dependencies);
    } catch (const std::exception& e) {
        std::cerr << "Top-level resolveGlsl error: " << e.what() << std::endl;
    }
    tl_glslMap = prev;
    addLygiaNotice(str, *_dependencies, _map);
    return str;
}

std::string loadGlslFrom(const std::string& _path) {
    const std::vector<std::string> folders;
    StringList deps;
    return loadGlslFrom(_path, folders, &deps);
}

std::string loadGlslFrom(const std::string &_path, const StringList& _include_folders, StringList *_dependencies) {
    std::string str = "";
    loadGlslFrom(_path, &str, _include_folders, _dependencies);
    addLygiaNotice(str, *_dependencies);
    return str;
}

bool loadGlslFrom(const std::string &_path, std::string *_into) {
    const std::vector<std::string> folders;
    StringList deps;
    _into->clear();
    return loadGlslFrom(_path, _into, folders, &deps);
}

bool loadGlslFrom(const std::string &_path, std::string *_into, const std::vector<std::string> &_include_folders, StringList *_dependencies) {
    std::ifstream file;
    file.open(_path.c_str());

    // Skip if it's already open
    if (!file.is_open()) 
        return false;

    // Get absolute home folder
    std::string original_path = getAbsPath(_path);

    // Get absolute home folder
    std::string line;
    std::string dependency;
    std::string newBuffer;
    int lineNumber = 0;
    while (!file.eof()) {
        try {
        if (_into->size() > 1024 * 1024 * 2) { // 2MB Limit
            std::cerr << "Error: Shader size exceeded 2MB (loadGlslFrom). Aborting resolution." << std::endl;
            return false;
        }

        dependency = "";
        getline(file, line);
        lineNumber++;

        if (extractDependency(line, &dependency)) {
            dependency = urlResolve(dependency, original_path, _include_folders);
            dependency = simplifyPath(dependency);
            newBuffer = "";

            if (_dependencies->size() > 200) {
                std::cerr << "Error: Cyclic dependency or too many includes. Stopping at: " << dependency << std::endl;
                return false; 
            }

            if (alreadyInclude(dependency, _dependencies)) 
                continue;
            
            _dependencies->push_back(dependency);

            size_t mark = mapMark();
            if (loadGlslFrom(dependency, &newBuffer, _include_folders, _dependencies)) {
                // Check size
                if (_into->size() + newBuffer.size() > 1024 * 1024 * 2) return false;
                // Insert the content of the dependency
                (*_into) += '\n';
                (*_into) += newBuffer;
                (*_into) += '\n';
                mapSplice(mark, _path, lineNumber);
            }
            else {
                mapRollback(mark);

                // Try to load from lygia
                newBuffer = getBuiltinGlslFile(dependency, *_into);
                
                if (newBuffer.empty()) {
                    std::cerr << "Error: " << dependency << " not found at " << original_path << std::endl;
                    continue;
                }

                // resolve lygia dependencies recursively
                std::string processedBuffer;

                // Get the folder of the dependency to be use as PWD for recursive calls
                std::string depFolder = isBuiltinGlslFile(dependency) ? "" : getBaseDir(dependency);

                resolveGlslNamed(newBuffer, dependency, depFolder, &processedBuffer, _include_folders, _dependencies);
                
                // Check size
                if (_into->size() + processedBuffer.size() > 1024 * 1024 * 2) return false;

                // Insert the content of the dependency
                (*_into) += '\n';
                (*_into) += processedBuffer;
                (*_into) += '\n';
                mapSplice(mark, _path, lineNumber);
            }
        }
        else {
            (*_into) += line + "\n";
            mapLine(_path, lineNumber);
        }
        } catch (const std::exception& e) {
            std::cerr << "Resolution error (loadGlslFrom): " << e.what() << std::endl;
            return false;
        }
    }

    file.close();
    return true;
}

// LYGIA's license asks that everyone who gets a copy of any part of it also gets
// the license and its source line. The bundled copy (lygia.cpp) is comment
// stripped, so add one notice per resolved shader -- not one per included file.
static const std::string LYGIA_NOTICE =
    "// This shader includes code from LYGIA, Copyright (c) Patricio Gonzalez Vivo\n"
    "// https://lygia.xyz -- dual-licensed under the Prosperity License 3.0.0\n"
    "// (https://prosperitylicense.com/versions/3.0.0) and the Patron License\n"
    "// (https://lygia.xyz/license). Source: https://github.com/patriciogonzalezvivo/lygia\n";

static bool isLygiaDependency(const std::string& _dep) {
    return _dep.rfind("lygia/", 0) == 0 || _dep.find("/lygia/") != std::string::npos;
}

void addLygiaNotice(std::string& _src, const StringList& _dependencies) {
    addLygiaNotice(_src, _dependencies, nullptr);
}

void addLygiaNotice(std::string& _src, const StringList& _dependencies, GlslSourceMap* _map) {
    bool usesLygia = false;
    for (const std::string& dep : _dependencies)
        if (isLygiaDependency(dep)) { usesLygia = true; break; }
    if (!usesLygia || _src.find("https://lygia.xyz") != std::string::npos)
        return;

    // Shader::load() only detects a #version on the very first line, so the
    // notice goes right after it, never before.
    size_t at = 0;
    if (_src.compare(0, 8, "#version") == 0) {
        at = _src.find('\n');
        at = (at == std::string::npos) ? _src.size() : at + 1;
    }
    _src.insert(at, LYGIA_NOTICE);

    if (_map) {
        size_t row = (at == 0) ? 0 : 1;
        if (row > _map->size()) row = _map->size();
        size_t noticeLines = (size_t)std::count(LYGIA_NOTICE.begin(), LYGIA_NOTICE.end(), '\n');
        _map->insert(_map->begin() + row, noticeLines, GlslSourceLine());
    }
}

std::string resolveGlsl(const std::string& _src, const StringList& _include_folders, StringList *_dependencies) {
    std::string str = "";
    try {
        resolveGlsl(_src, "", &str, _include_folders, _dependencies);
        addLygiaNotice(str, *_dependencies);
    } catch (const std::exception& e) {
        std::cerr << "Top-level resolveGlsl error: " << e.what() << std::endl;
    }
    return str;
}

bool resolveGlsl(const std::string& _src, std::string *_into, const StringList& _include_folders, StringList *_dependencies) {
    return resolveGlsl(_src, "", _into, _include_folders, _dependencies);
}

bool resolveGlsl(const std::string& _src, const std::string& _pwd, std::string *_into, const StringList& _include_folders, StringList *_dependencies) {
    return resolveGlslNamed(_src, "", _pwd, _into, _include_folders, _dependencies);
}

static bool resolveGlslNamed(const std::string& _src, const std::string& _name, const std::string& _pwd, std::string *_into, const StringList& _include_folders, StringList *_dependencies) {
    if (_src.size() > 1024 * 1024 * 2) { // 2MB Limit
        std::cerr << "Error: Source string too large (resolveGlsl) " << _src.size() << std::endl;
        return false;
    }
    
    // Empty lines are skipped, but their numbers are kept for the source map
    std::vector<std::string> lines;
    std::vector<int> lineNumbers;
    {
        std::vector<std::string> all = split(_src, '\n', true);
        for (size_t i = 0; i < all.size(); i++) {
            if (all[i].empty())
                continue;
            lines.push_back(all[i]);
            lineNumbers.push_back((int)i + 1);
        }
    }

    std::string dependency = "";
    std::string newBuffer;
    for (size_t i = 0; i < lines.size(); i++) {
        try {
        if (_into->size() > 1024 * 1024 * 2) { // 2MB Limit
            std::cerr << "Error: Shader size exceeded 2MB. Aborting resolution." << std::endl;
            return false;
        }

        dependency = "";
        if (extractDependency(lines[i], &dependency)) {
            // First check if it exist on one of the include folders
            std::string potentialDiskPath = urlResolve(dependency, _pwd, _include_folders);
            if (urlExists(potentialDiskPath)) {
                dependency = potentialDiskPath;
            }
            else {
                // If not, might be a virtual file reletive to the PWD
                if (!_pwd.empty())
                    dependency = _pwd + "/" + dependency;
            }

            dependency = simplifyPath(dependency);
            newBuffer = "";

            if (_dependencies->size() > 200) {
                std::cerr << "Error: Cyclic dependency or too many includes (resolveGlsl). Stopping at: " << dependency << std::endl;
                 // Stop processing this file to prevent further depth, but maybe continue gives a chance for other branches?
                 // But length_error is global size.
                 return false; 
            }

            if (alreadyInclude(dependency, _dependencies)) 
                continue;
            
            _dependencies->push_back(dependency);

            size_t mark = mapMark();
            if (loadGlslFrom(dependency, &newBuffer, _include_folders, _dependencies)) {
                // Check size
                if (_into->size() + newBuffer.size() > 1024 * 1024 * 2) return false;
                // Insert the content of the dependency
                (*_into) += '\n';
                (*_into) += newBuffer;
                (*_into) += '\n';
                mapSplice(mark, _name, lineNumbers[i]);
            }
            else  {
                mapRollback(mark);

                // Try to load from lygia
                newBuffer = getBuiltinGlslFile(dependency, *_into);
                
                if (newBuffer.empty()) {
                    std::cerr << "Error: " << dependency << " not found at " << std::endl;
                    continue;
                }

                // resolve lygia dependencies recursively
                std::string processedBuffer;
                
                // Get the folder of the dependency to be use as PWD for recursive calls
                std::string depFolder = isBuiltinGlslFile(dependency) ? "" : getBaseDir(dependency);

                resolveGlslNamed(newBuffer, dependency, depFolder, &processedBuffer, _include_folders, _dependencies);

                // Check size
                if (_into->size() + processedBuffer.size() > 1024 * 1024 * 2) return false;

                // Insert the content of the dependency
                (*_into) += '\n';
                (*_into) += processedBuffer;
                (*_into) += '\n';
                mapSplice(mark, _name, lineNumbers[i]);
            }
        }
        else {
            (*_into) += lines[i] + "\n";
            mapLine(_name, lineNumbers[i]);
        }
        } catch (const std::exception& e) {
            std::cerr << "Resolution error: " << e.what() << std::endl;
            return false;
        }
    }

    return true;
}

std::string resolveGlsl(const std::string& _src) {
    const std::vector<std::string> folders;
    StringList deps;
    std::string str = "";
    try {
        resolveGlsl(_src, "", &str, folders, &deps);
        addLygiaNotice(str, deps);
    } catch (const std::exception& e) {
        std::cerr << "Top-level resolveGlsl error: " << e.what() << std::endl;
    }
    return str;
}

std::vector<std::string> glob(const std::string& _pattern) {
    std::vector<std::string> files;

#if defined(_WIN32)
    int err = 0;
    WIN32_FIND_DATAA finddata;
    HANDLE hfindfile = FindFirstFileA(_pattern.c_str(), &finddata);

    if (hfindfile != INVALID_HANDLE_VALUE) {
        do {
            files.push_back(std::string(finddata.cFileName));
        } while (FindNextFileA(hfindfile, &finddata));
        FindClose(hfindfile);
    }

#else
    std::vector<std::string> folders = split(_pattern, '/', true);
    std::string folder = "";

    for (size_t i = 0; i < folders.size() - 1; i++)
        folder += folders[i] + "/";

    glob::glob glob(_pattern.c_str());
    while (glob) {
        files.push_back( folder + glob.current_match() );
        glob.next();
    }

#endif

    // Sort and remove duplicates
    std::sort(files.begin(), files.end());
    files.erase(std::unique(files.begin(), files.end()), files.end());
    std::sort(files.begin(), files.end());

    return files;
}


static const std::string base64_chars =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "abcdefghijklmnopqrstuvwxyz"
    "0123456789+/";

bool is_base64(unsigned char c) { return (isalnum(c) || (c == '+') || (c == '/')); }

std::string encodeBase64(const unsigned char* _src, size_t _size) {
    std::string ret;
    int i = 0;
    int j = 0;
    unsigned char char_array_3[3];
    unsigned char char_array_4[4];

    while (_size--) {
        char_array_3[i++] = *(_src++);
        if (i == 3) {
            char_array_4[0] = (char_array_3[0] & 0xfc) >> 2;
            char_array_4[1] = ((char_array_3[0] & 0x03) << 4) + ((char_array_3[1] & 0xf0) >> 4);
            char_array_4[2] = ((char_array_3[1] & 0x0f) << 2) + ((char_array_3[2] & 0xc0) >> 6);
            char_array_4[3] = char_array_3[2] & 0x3f;

            for(i = 0; (i <4) ; i++)
                ret += base64_chars[char_array_4[i]];
            i = 0;
        }
    }

    if (i) {
        for(j = i; j < 3; j++)
            char_array_3[j] = '\0';

        char_array_4[0] = (char_array_3[0] & 0xfc) >> 2;
        char_array_4[1] = ((char_array_3[0] & 0x03) << 4) + ((char_array_3[1] & 0xf0) >> 4);
        char_array_4[2] = ((char_array_3[1] & 0x0f) << 2) + ((char_array_3[2] & 0xc0) >> 6);
        char_array_4[3] = char_array_3[2] & 0x3f;

        for (j = 0; (j < i + 1); j++)
            ret += base64_chars[char_array_4[j]];

        while((i++ < 3))
            ret += '=';
    }

    return ret;
}

size_t decodeBase64(const std::string& _src, unsigned char *_to) {
    size_t in_len = _src.size();
    int i = 0;
    int j = 0;
    int in_ = 0;
    unsigned char char_array_4[4], char_array_3[3];
    unsigned char *p = _to;

    while (in_len-- && ( _src[in_] != '=') && is_base64(_src[in_])) {
        char_array_4[i++] = _src[in_]; in_++;
        if (i ==4) {
            for (i = 0; i <4; i++)
                char_array_4[i] = base64_chars.find(char_array_4[i]);

            char_array_3[0] = (char_array_4[0] << 2) + ((char_array_4[1] & 0x30) >> 4);
            char_array_3[1] = ((char_array_4[1] & 0xf) << 4) + ((char_array_4[2] & 0x3c) >> 2);
            char_array_3[2] = ((char_array_4[2] & 0x3) << 6) + char_array_4[3];

            for (i = 0; (i < 3); i++)
                *p++ = char_array_3[i] ;
            i = 0;
        }
    }

    if (i) {
        for (j = i; j <4; j++)
            char_array_4[j] = 0;

        for (j = 0; j <4; j++)
            char_array_4[j] = base64_chars.find(char_array_4[j]);

        char_array_3[0] = (char_array_4[0] << 2) + ((char_array_4[1] & 0x30) >> 4);
        char_array_3[1] = ((char_array_4[1] & 0xf) << 4) + ((char_array_4[2] & 0x3c) >> 2);
        char_array_3[2] = ((char_array_4[2] & 0x3) << 6) + char_array_4[3];

        for (j = 0; (j < i - 1); j++) 
            *p++ = char_array_3[j] ;
    }

    return (p - _to);
}

}