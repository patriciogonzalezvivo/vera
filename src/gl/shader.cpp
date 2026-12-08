#include <cstring>
#include <cctype>
#include <chrono>
#include <algorithm>
#include <iostream>
#include <mutex>
#include <deque>
#include <map>
#include <functional>
#include <condition_variable>

#include "vera/window.h"
#include "vera/ops/string.h"
#include "vera/gl/shader.h"
#include "vera/shaders/defaultShaders.h"
#include "vera/xr/xr.h"

#include "glm/gtc/type_ptr.hpp"

namespace vera {

// SHADER DIAGNOSTICS
// ----------------------------------------------------------------------------

namespace {

struct ShaderLogState {
    std::mutex                              mutex;
    std::condition_variable                 cv;
    uint64_t                                serial = 0;
    std::map<const void*, ShaderReport>     latest;
    std::deque<ShaderReport>                history;
};

ShaderLogState& shaderLog() {
    static ShaderLogState* log = new ShaderLogState();
    return *log;
}

const size_t SHADER_LOG_HISTORY = 256;

void publishShaderReport(ShaderReport& _report) {
    ShaderLogState& log = shaderLog();
    {
        std::lock_guard<std::mutex> lock(log.mutex);
        _report.serial = ++log.serial;
        log.latest[_report.shader] = _report;
        log.history.push_back(_report);
        while (log.history.size() > SHADER_LOG_HISTORY)
            log.history.pop_front();
    }
    log.cv.notify_all();
}

void forgetShader(const void* _shader) {
    ShaderLogState& log = shaderLog();
    std::lock_guard<std::mutex> lock(log.mutex);
    log.latest.erase(_shader);
}

std::string trim(const std::string& _str) {
    size_t start = _str.find_first_not_of(" \t\r\n");
    if (start == std::string::npos)
        return "";
    size_t end = _str.find_last_not_of(" \t\r\n");
    return _str.substr(start, end - start + 1);
}

bool startsWithNoCase(const std::string& _str, const std::string& _prefix) {
    if (_str.size() < _prefix.size())
        return false;
    for (size_t i = 0; i < _prefix.size(); i++)
        if (std::tolower((unsigned char)_str[i]) != std::tolower((unsigned char)_prefix[i]))
            return false;
    return true;
}

// Read an unsigned integer at _pos, advancing it. Returns -1 if there is none
int readInt(const std::string& _str, size_t& _pos) {
    size_t start = _pos;
    int value = 0;
    while (_pos < _str.size() && std::isdigit((unsigned char)_str[_pos])) {
        value = value * 10 + (_str[_pos] - '0');
        _pos++;
    }
    return (_pos == start) ? -1 : value;
}

bool readChar(const std::string& _str, size_t& _pos, char _c) {
    while (_pos < _str.size() && _str[_pos] == ' ')
        _pos++;
    if (_pos < _str.size() && _str[_pos] == _c) {
        _pos++;
        return true;
    }
    return false;
}

// Parse "error: msg" / "warning: msg" / "error C0000: msg", returns false if it's not a severity tag
bool readSeverity(const std::string& _str, size_t& _pos, bool& _error, std::string& _message) {
    std::string rest = trim(_str.substr(_pos));
    if (startsWithNoCase(rest, "error"))
        _error = true;
    else if (startsWithNoCase(rest, "warning"))
        _error = false;
    else
        return false;
    size_t colon = rest.find(':');
    if (colon == std::string::npos)
        return false;
    _message = trim(rest.substr(colon + 1));
    return true;
}

bool parseShaderLogLine(const std::string& _line, ShaderDiagnostic& _diag) {
    std::string line = trim(_line);
    size_t pos = 0;

    // Apple, ANGLE, WebGL, AMD, Intel (Windows)
    //      ERROR: 0:41: 'color' : syntax error: syntax error
    //      WARNING: 0:12: extension 'GL_OES_standard_derivatives' is not supported
    if (startsWithNoCase(line, "ERROR:") || startsWithNoCase(line, "WARNING:")) {
        _diag.error = startsWithNoCase(line, "ERROR:");
        pos = line.find(':') + 1;
        size_t save = pos;
        while (pos < line.size() && line[pos] == ' ') pos++;
        int file = readInt(line, pos);
        if (file >= 0 && readChar(line, pos, ':')) {
            int ln = readInt(line, pos);
            if (ln >= 0 && readChar(line, pos, ':')) {
                _diag.line = ln;
                _diag.message = trim(line.substr(pos));
                return true;
            }
        }
        _diag.message = trim(line.substr(save));
        return true;
    }

    int file = readInt(line, pos);
    if (file < 0)
        return false;

    // Mesa
    //      0:41(2): error: syntax error, unexpected IDENTIFIER, expecting ',' or ';'
    if (readChar(line, pos, ':')) {
        int ln = readInt(line, pos);
        if (ln < 0)
            return false;
        int col = -1;
        if (readChar(line, pos, '(')) {
            col = readInt(line, pos);
            readChar(line, pos, ')');
        }
        if (!readChar(line, pos, ':'))
            return false;
        if (!readSeverity(line, pos, _diag.error, _diag.message))
            return false;
        _diag.line = ln;
        _diag.column = col;
        return true;
    }

    // NVIDIA
    //      0(41) : error C0000: syntax error, unexpected '.', expecting "::" at token "."
    if (readChar(line, pos, '(')) {
        int ln = readInt(line, pos);
        if (ln < 0 || !readChar(line, pos, ')') || !readChar(line, pos, ':'))
            return false;
        if (!readSeverity(line, pos, _diag.error, _diag.message))
            return false;
        _diag.line = ln;
        return true;
    }

    return false;
}

}

bool ShaderReport::hasErrors() const {
    for (size_t i = 0; i < diagnostics.size(); i++)
        if (diagnostics[i].error)
            return true;
    return state != SHADER_STATE_OK && state != SHADER_STATE_NOT_COMPILED;
}

bool ShaderReport::hasWarnings() const {
    for (size_t i = 0; i < diagnostics.size(); i++)
        if (!diagnostics[i].error)
            return true;
    return false;
}

std::string toString(ShaderStage _stage) {
    switch (_stage) {
        case SHADER_STAGE_VERTEX:   return "vertex";
        case SHADER_STAGE_FRAGMENT: return "fragment";
        case SHADER_STAGE_PROGRAM:  return "link";
    }
    return "unknown";
}

std::string toString(ShaderState _state) {
    switch (_state) {
        case SHADER_STATE_NOT_COMPILED: return "not_compiled";
        case SHADER_STATE_OK:           return "ok";
        case SHADER_STATE_ERROR_SCREEN: return "error_screen";
        case SHADER_STATE_REVERTED:     return "reverted";
        case SHADER_STATE_BROKEN:       return "broken";
    }
    return "unknown";
}

std::string toString(const ShaderDiagnostic& _diag) {
    std::string rta = toString(_diag.stage) + (_diag.error ? " error" : " warning");
    if (_diag.line >= 0) {
        rta += " at line " + std::to_string(_diag.line);
        if (_diag.column >= 0)
            rta += ":" + std::to_string(_diag.column);
    }
    rta += ": " + _diag.message;
    if (!_diag.sourceLine.empty())
        rta += "\n    " + trim(_diag.sourceLine);
    return rta;
}

std::vector<ShaderDiagnostic> parseShaderLog(const std::string& _log, ShaderStage _stage, bool _failed) {
    std::vector<ShaderDiagnostic> rta;
    std::vector<std::string> lines = split(_log, '\n', true);
    for (size_t i = 0; i < lines.size(); i++) {
        std::string line = trim(lines[i]);
        if (line.empty() || line[0] == '\0')
            continue;

        // Summary lines don't add information
        if (line.find("compilation error") != std::string::npos ||
            line.find("No code generated") != std::string::npos)
            continue;

        ShaderDiagnostic diag;
        diag.stage = _stage;
        diag.raw = line;
        if (!parseShaderLogLine(line, diag)) {
            diag.error = _failed;
            diag.message = line;
        }
        rta.push_back(diag);
    }
    return rta;
}

uint64_t getShaderCompileCount() {
    ShaderLogState& log = shaderLog();
    std::lock_guard<std::mutex> lock(log.mutex);
    return log.serial;
}

std::vector<ShaderReport> getShaderReports(bool _onlyWithIssues) {
    ShaderLogState& log = shaderLog();
    std::lock_guard<std::mutex> lock(log.mutex);
    std::vector<ShaderReport> rta;
    for (std::map<const void*, ShaderReport>::const_iterator it = log.latest.begin(); it != log.latest.end(); ++it)
        if (!_onlyWithIssues || it->second.hasErrors() || it->second.hasWarnings())
            rta.push_back(it->second);
    std::sort(rta.begin(), rta.end(), [](const ShaderReport& a, const ShaderReport& b) { return a.serial < b.serial; });
    return rta;
}

std::vector<ShaderReport> getShaderReportHistory(uint64_t _afterSerial) {
    ShaderLogState& log = shaderLog();
    std::lock_guard<std::mutex> lock(log.mutex);
    std::vector<ShaderReport> rta;
    for (size_t i = 0; i < log.history.size(); i++)
        if (log.history[i].serial > _afterSerial)
            rta.push_back(log.history[i]);
    return rta;
}

uint64_t waitForShaderCompile(uint64_t _afterSerial, int _timeoutMs, int _settleMs) {
    ShaderLogState& log = shaderLog();
    std::unique_lock<std::mutex> lock(log.mutex);
    log.cv.wait_for(lock, std::chrono::milliseconds(_timeoutMs), [&log, _afterSerial]{ return log.serial > _afterSerial; });
    if (_settleMs > 0 && log.serial > _afterSerial) {
        uint64_t last;
        do {
            last = log.serial;
            log.cv.wait_for(lock, std::chrono::milliseconds(_settleMs), [&log, last]{ return log.serial > last; });
        } while (log.serial > last);
    }
    return log.serial;
}

void clearShaderReportHistory() {
    ShaderLogState& log = shaderLog();
    std::lock_guard<std::mutex> lock(log.mutex);
    log.history.clear();
}

// Shader: Manages an OpenGL program composed of a vertex and a fragment stage.
// The object caches the last-compiled GLSL source and an ordered set of #defines
// (HaveDefines), and re-links the program lazily when either changes.
// Uniforms are stored in m_uniforms/m_textures and are replayed automatically
// every time use() is called (updateUniforms), so callers may set uniforms
// before or after binding without worrying about order.

Shader::Shader():
    m_fragmentSource(""),
    m_vertexSource(""),
    m_previousFragmentSource(""),
    m_previousVertexSource(""),
    m_program(0), m_fragmentShader(0), m_vertexShader(0),
    m_error_screen(SHOW_MAGENTA_SHADER),
    m_needsReloading(true),
    m_state(SHADER_STATE_NOT_COMPILED),
    m_loadDepth(0) {

    // Define PLATFORM
    #if defined(__APPLE__)
    addDefine("PLATFORM_OSX");

    #elif defined(_WIN32)
    addDefine("PLATFORM_WIN");

    #elif defined(PLATFORM_RPI)
    addDefine("PLATFORM_RPI");

    #elif defined(__EMSCRIPTEN__)
    addDefine("PLATFORM_WEBGL");//, toString(getWebGLVersionNumber()));

    if (getXR() != NONE_XR_MODE)
        addDefine("PLATFORM_WEBXR", toString((int)getXR()));

    #else
    addDefine("PLATFORM_LINUX");

    #endif

    m_defineChange = true;
}

Shader::~Shader() {
    forgetShader(this);

    // Avoid crash when no command line arguments supplied
    if (isLoaded())
        glDeleteProgram(m_program);
}

bool Shader::hasErrors() const {
    if (m_state != SHADER_STATE_OK && m_state != SHADER_STATE_NOT_COMPILED)
        return true;
    for (size_t i = 0; i < m_diagnostics.size(); i++)
        if (m_diagnostics[i].error)
            return true;
    return false;
}

void Shader::operator = (const Shader &_parent ) {
    // Skip the update only when sources AND defines are both already identical.
    // Checking them separately (as two early returns) was a bug: if sources differ
    // but defines happen to match, the second return fired without copying the new
    // sources, leaving this shader stale indefinitely.
    if (m_fragmentSource == _parent.m_fragmentSource &&
        m_vertexSource   == _parent.m_vertexSource   &&
        m_defines        == _parent.m_defines)
        return;

    m_fragmentSource = _parent.m_fragmentSource;
    m_vertexSource   = _parent.m_vertexSource;
    m_defines        = _parent.m_defines;  // copy defines so the define stack stays in sync
    m_defineChange   = true;
    m_needsReloading = true;
}

// setSource — store new source strings and flag the program for rebuild.
// Does not compile immediately; the next use() will trigger reload().
void Shader::setSource(const std::string& _fragmentSrc, const std::string& _vertexSrc) {
    if (m_fragmentSource == _fragmentSrc && m_vertexSource == _vertexSrc)
        return;

    m_fragmentSource = _fragmentSrc;
    m_vertexSource = _vertexSrc;
    m_needsReloading = true;
}

// load — compile and link. Only the top level call records diagnostics and publishes
// a report; the recursive loads used to fall back (magenta/previous shader) don't
// overwrite the errors of the sources that were actually requested.
bool Shader::load(const std::string& _fragmentSrc, const std::string& _vertexSrc, ShaderErrorResolve _onError, bool _verbose) {
    bool topLevel = (m_loadDepth == 0);
    ShaderReport report;
    if (topLevel) {
        m_diagnostics.clear();
        m_state = SHADER_STATE_OK;
        std::hash<std::string> hasher;
        report.fragmentHash = hasher(_fragmentSrc);
        report.vertexHash = hasher(_vertexSrc);
    }

    m_loadDepth++;
    bool ok = loadProgram(_fragmentSrc, _vertexSrc, _onError, _verbose);
    m_loadDepth--;

    if (topLevel) {
        if (ok)
            m_state = SHADER_STATE_OK;
        else if (m_state == SHADER_STATE_OK)
            m_state = SHADER_STATE_BROKEN;

        report.shader = this;
        report.label = m_label;
        report.state = m_state;
        report.diagnostics = m_diagnostics;
        publishShaderReport(report);
    }
    return ok;
}

bool Shader::loadProgram(const std::string& _fragmentSrc, const std::string& _vertexSrc, ShaderErrorResolve _onError, bool _verbose) {
    bool topLevel = (m_loadDepth == 1);

    // Attempt to 
    setVersionFromCode(_fragmentSrc);

    if (m_fragmentSource == "" || m_vertexSource == "") {
        m_fragmentSource = getDefaultSrc(FRAG_ERROR);
        m_vertexSource = getDefaultSrc(VERT_ERROR);
    }
    
    std::string vertexSrc = _vertexSrc;
    int vertexOffset = 0;
    if (!haveVersion(vertexSrc)) {
        vertexSrc = getVersionLine() + "\n" + vertexSrc;
        vertexOffset = 1;
    }
    else if (getVersionNumber(vertexSrc) != getVersionNumber()) {
        std::cout << "Shader version mismatch, using version " << getVersionNumber() << std::endl;
    }

    std::string fragmentSrc = _fragmentSrc;
    int fragmentOffset = 0;
    if (!haveVersion(_fragmentSrc)) {
        fragmentSrc = getVersionLine() + "\n" + fragmentSrc;
        fragmentOffset = 1;
    }

    // VERTEX
    m_vertexShader = compileShader(vertexSrc, GL_VERTEX_SHADER, _verbose, vertexOffset);
    if (!m_vertexShader) {
        if (topLevel && m_diagnostics.empty()) {
            ShaderDiagnostic diag;
            diag.stage = SHADER_STAGE_VERTEX;
            diag.message = "compilation failed";
            m_diagnostics.push_back(diag);
        }
        if (topLevel)
            m_state = (_onError == SHOW_MAGENTA_SHADER) ? SHADER_STATE_ERROR_SCREEN : (_onError == REVERT_TO_PREVIOUS_SHADER) ? SHADER_STATE_REVERTED : SHADER_STATE_BROKEN;

        if (_onError == SHOW_MAGENTA_SHADER) {
            if (_verbose)
                printf("Error compiling vertex shader, loading magenta shader\n");
            load(getDefaultSrc(FRAG_ERROR), getDefaultSrc(VERT_ERROR), DONT_KEEP_SHADER, _verbose);
            return false;
        }
        else if (_onError == REVERT_TO_PREVIOUS_SHADER) {
            if (_verbose)
                printf("Error compiling vertex shader, reverting to default shader\n");
            load(m_previousFragmentSource, m_previousVertexSource, SHOW_MAGENTA_SHADER, _verbose);
            return false;
        }
    }

    // FRAGMENT
    m_fragmentShader = compileShader(fragmentSrc, GL_FRAGMENT_SHADER, _verbose, fragmentOffset);
    if (!m_fragmentShader) {
        if (topLevel && m_diagnostics.empty()) {
            ShaderDiagnostic diag;
            diag.stage = SHADER_STAGE_FRAGMENT;
            diag.message = "compilation failed";
            m_diagnostics.push_back(diag);
        }
        if (topLevel)
            m_state = (_onError == SHOW_MAGENTA_SHADER) ? SHADER_STATE_ERROR_SCREEN : (_onError == REVERT_TO_PREVIOUS_SHADER) ? SHADER_STATE_REVERTED : SHADER_STATE_BROKEN;

        if (_onError == SHOW_MAGENTA_SHADER) {
            if (_verbose)
                printf("Error compiling fragment shader, loading magenta shader\n");
            load(getDefaultSrc(FRAG_ERROR), getDefaultSrc(VERT_ERROR), DONT_KEEP_SHADER, _verbose);
            return false;
        }
        else if (_onError == REVERT_TO_PREVIOUS_SHADER) {
            if (_verbose)
                printf("Error compiling fragment shader, reverting to default shader\n");
            load(m_previousFragmentSource, m_previousVertexSource, SHOW_MAGENTA_SHADER, _verbose);
            return false;
        }
    }

    // PROGRAM
    if (m_program != 0)
        glDeleteProgram(m_program);
    m_program = glCreateProgram();
    resetProgramCache();
    glAttachShader(m_program, m_vertexShader);
    glAttachShader(m_program, m_fragmentShader);
    glLinkProgram(m_program);

    // SUCCESS
    if (_onError != DONT_KEEP_SHADER) {
        // we need to explicitely remember the previous shader or REVERT_TO_PREVIOUS_SHADER always falls through to SHOW_MAGENTA_SHADER.
        m_fragmentSource = _fragmentSrc;
        m_vertexSource = _vertexSrc;
        m_previousFragmentSource = _fragmentSrc;
        m_previousVertexSource = _vertexSrc;
    }

    GLint isLinked;
    glGetProgramiv(m_program, GL_LINK_STATUS, &isLinked);

    if (isLinked == GL_FALSE) {
        GLint infoLength = 0;
        glGetProgramiv(m_program, GL_INFO_LOG_LENGTH, &infoLength);

        #if !defined(SWIG)
        if (infoLength > 1) {
            std::vector<GLchar> infoLog(infoLength);
            glGetProgramInfoLog(m_program, infoLength, NULL, &infoLog[0]);
            std::string error(infoLog.begin(),infoLog.end());
            // printf("Error linking shader:\n%s\n", error);
            std::cerr << "Error linking shader: " << error << std::endl;

            if (topLevel) {
                std::vector<ShaderDiagnostic> diags = parseShaderLog(std::string(error.c_str()), SHADER_STAGE_PROGRAM, true);
                m_diagnostics.insert(m_diagnostics.end(), diags.begin(), diags.end());
            }
        }
        #endif

        if (topLevel) {
            m_state = SHADER_STATE_ERROR_SCREEN;
            if (m_diagnostics.empty()) {
                ShaderDiagnostic diag;
                diag.stage = SHADER_STAGE_PROGRAM;
                diag.message = "linking failed";
                m_diagnostics.push_back(diag);
            }
        }

        if (_verbose)
            printf("Linking fail, deleting program and loading error shader\n");
        glDeleteProgram(m_program);
        load(getDefaultSrc(FRAG_ERROR), getDefaultSrc(VERT_ERROR), DONT_KEEP_SHADER, _verbose);
        return false;
    }
    else {
        glDeleteShader(m_vertexShader);
        glDeleteShader(m_fragmentShader);

        m_needsReloading = false;
        // m_defineChange = false;
        m_version = getVersionNumber(fragmentSrc);

        return true;
    }
}

const GLint Shader::getAttribLocation(const std::string& _attribute) const {
    return glGetAttribLocation(m_program, _attribute.c_str());
}

// reload — re-compile and re-link from the currently stored source strings.
// Unbinds the program first when it happens to be the active program, since
// glUseProgram(0) is required before glDeleteProgram on some drivers.
bool Shader::reload() {
    if (inUse() && isLoaded()) {
        // std::cout << "Reloading shader program " << getProgram() << std::endl;
        glUseProgram(0); // Unbind the current shader progra;
    } 
    return load(m_fragmentSource, m_vertexSource, m_error_screen, false);
}

// use — bind the program for rendering.
// If the program is dirty (source changed, defines changed, or never compiled)
// it is recompiled/relinked first. After binding, all queued uniforms and
// textures are re-applied via updateUniforms(). textureIndex is reset to 0
// so texture slots assigned in the same frame are contiguous.
void Shader::use() {
    if (isDirty()) {
        // if (m_needsReloading)
        //     std::cout << "Shader needs reloading" << std::endl;

        // if (m_defineChange)
        //     std::cout << "Shader defines changed" << std::endl;

        // if (m_program == 0)
        //     std::cout << "Shader program is 0" << std::endl;

        reload();
    }
    
    if (!inUse()) {
        glUseProgram(getProgram());
    }
    
    updateUniforms();

    textureIndex = 0;
}

// inUse — returns true when this program is the one currently bound on the GPU.
// Queries GL_CURRENT_PROGRAM via glGetIntegerv, so avoid calling inside tight
// per-vertex loops. setUniform variants call this once per invocation to decide
// whether to forward the value to the driver immediately or defer it to the
// next updateUniforms().
bool Shader::inUse() const {
    if (getProgram() == 0) 
        return false;
    
    GLint currentProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &currentProgram);
    return (getProgram() == (GLuint)currentProgram);
}

bool Shader::isLoaded() const {
    return m_program != 0;
}

GLuint Shader::compileShader(const std::string& _src, GLenum _type, bool _verbose, int _lineOffset) {
    std::string prolog = "";

    //
    // detect #version directive at the beginning of the shader, move it to the prolog and remove it from the shader
    //

    std::string srcBody; // _src stripped of any #version directive at the beginning
    bool zeroBasedLineDirective; // true for GLSL core 1.10 to 1.50
    bool srcVersionFound = _src.substr(0, 8) == "#version"; // true if user provided a #version directive at the beginning of _src

    if (srcVersionFound) {
        //
        // split _src into srcVersion and srcBody
        //

        std::istringstream srcIss(_src);

        // the version line can be read without checking the result of getline(), srcVersionFound == true implies this
        std::string srcVersion;
        std::getline(srcIss,srcVersion);

        // move the #version directive to the top of the prolog
        prolog += srcVersion + '\n';

        // copy the rest of the shader into srcBody
        std::ostringstream srcOss("");
        std::string dataRead;
        while (std::getline(srcIss,dataRead)) {
            srcOss << dataRead << '\n';
        }
        srcBody = srcOss.str();

        //
        // try to determine which version are we actually using
        //

        size_t glslVersionNumber = 0;
        std::istringstream versionIss(srcVersion);
        versionIss >> dataRead; // consume the "#version" string which is guaranteed to be there
        versionIss >> glslVersionNumber; // try to read the next token and convert it to a number

        //
        // determine if the glsl version number starts numbering the #line directive from 0 or from 1
        //
        // #version 100        : "es"   profile, numbering starts from 1
        // #version 110 to 150 : "core" profile, numbering starts from 0
        // #version 200        : "es"   profile, numbering starts from 1
        // #version 300 to 320 : "es"   profile, numbering starts from 1
        // #version 330+       : all           , numbering starts from 1
        //
        // Any malformed or invalid #version directives are of no interest here, the shader compiler
        // will take care of reporting this to the user later.
        //

        zeroBasedLineDirective = (glslVersionNumber >= 110 && glslVersionNumber <= 150);

    } else {
        // no #version directive found at the beginning of _src, which means...
        srcBody = _src; // ... _src contains the whole shader body and ...
        zeroBasedLineDirective = true; // ... glsl defaults to version 1.10, which starts numbering #line directives from 0.
    }

    // Only update the define stack string when it change
    if (m_defineChange) {
        m_defineStack = "";
        for (DefinesMap_it it = m_defines.begin(); it != m_defines.end(); it++)
            m_defineStack += "#define " + it->first + " " + it->second + '\n';
        m_defineChange = false;
    }
    prolog += m_defineStack;

    //
    // determine the #line offset to be used for conciliating lines in glsl error messages and the line number in the editor
    //
    // #line 0 : no version specified by user, glsl defaults to version 1.10, shader source used without modifications
    // #line 1 : user specified #version 1.10 to 1.50, which start numbering #line from 0, version line removed from _src
    // #line 2 : user specified a version #version other than 1.10 to 1.50, those start numbering #line from 1, version line removed from _src
    //

    size_t startLine = (srcVersionFound ? 1 : 0) + (zeroBasedLineDirective ? 0 : 1);
    prolog += "#line " + std::to_string(startLine) + "\n";

    // if (_verbose) {
    //     if (_type == GL_VERTEX_SHADER) {
    //         std::cout << "// ---------- Vertex Shader" << std::endl;
    //     }
    //     else {
    //         std::cout << "// ---------- Fragment Shader" << std::endl;
    //     }
    //     std::cout << prolog << std::endl;
    //     std::cout << srcBody << std::endl;
    // }

    const GLchar* sources[2] = {
        (const GLchar*) prolog.c_str(),
        (const GLchar*) srcBody.c_str()
    };

    GLuint shader = glCreateShader(_type);
    glShaderSource(shader, 2, sources, NULL);
    glCompileShader(shader);

    GLint isCompiled;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &isCompiled);

    GLint infoLength = 0;
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &infoLength);

#if defined(PLATFORM_RPI) || defined(__EMSCRIPTEN__)
    if (infoLength > 1 && !isCompiled) {
#else
    if (infoLength > 1) {
#endif
        std::vector<GLchar> infoLog(infoLength);
        glGetShaderInfoLog(shader, infoLength, NULL, &infoLog[0]);
        std::cerr << "Found " << (isCompiled ? "warning " : "error") << " while compiling " << ((_type == GL_FRAGMENT_SHADER)? "fragment" : "vertex") << " shader" << std::endl;
        std::string error_msg = &infoLog[0];
        std::cerr << error_msg << std::endl;

        ShaderStage stage = (_type == GL_FRAGMENT_SHADER) ? SHADER_STAGE_FRAGMENT : SHADER_STAGE_VERTEX;
        std::vector<ShaderDiagnostic> diags = parseShaderLog(error_msg, stage, isCompiled == GL_FALSE);
        std::vector<std::string> lines = vera::split(_src, '\n', true);

        // Print the first offending line (-/+ lines for context)
        size_t line_number = 0;
        for (size_t i = 0; i < diags.size(); i++) {
            if (diags[i].line > 0) {
                line_number = diags[i].line;
                break;
            }
        }
        if (line_number > 1) {
            line_number -= 2;
            for (size_t i = line_number; i < lines.size() && i < line_number + 3; i++)
                std::cerr << i + 1 << " " << lines[i] << std::endl;
        }

        if (m_loadDepth == 1) {
            for (size_t i = 0; i < diags.size(); i++) {
                if (diags[i].line > 0) {
                    if ((size_t)diags[i].line <= lines.size())
                        diags[i].sourceLine = lines[diags[i].line - 1];
                    diags[i].line -= _lineOffset;
                }
                m_diagnostics.push_back(diags[i]);
            }
        }
    }

    if (isCompiled == GL_FALSE) {
        glDeleteShader(shader);
        return 0;
    }

    return shader;
}

void Shader::detach(GLenum _type) {
#ifndef __EMSCRIPTEN__
    bool vert = (GL_VERTEX_SHADER & _type) == GL_VERTEX_SHADER;
    bool frag = (GL_FRAGMENT_SHADER & _type) == GL_FRAGMENT_SHADER;

    if (vert) {
        glDeleteShader(m_vertexShader);
        glDetachShader(m_vertexShader, GL_VERTEX_SHADER);
    }

    if (frag) {
        glDeleteShader(m_fragmentShader);
        glDetachShader(m_fragmentShader, GL_FRAGMENT_SHADER);
    }
#endif
}

// getUniformLocation — glGetUniformLocation cached per program (the cache is
// cleared when the program is recreated). Returns -1 for uniforms that were
// optimised away by the driver (dead code); glUniform* ignores location -1.
GLint Shader::getUniformLocation(const std::string& _uniformName) const {
    if (m_program == 0)
        return -1;
    std::map<std::string, GLint>::const_iterator it = m_uniformLocations.find(_uniformName);
    if (it != m_uniformLocations.end())
        return it->second;
    GLint loc = glGetUniformLocation(m_program, _uniformName.c_str());
    m_uniformLocations[_uniformName] = loc;
    return loc;
}

// A new program has no uniform values yet and its own locations.
void Shader::resetProgramCache() {
    m_uniformLocations.clear();
    for (UniformDataMap::iterator it = m_uniforms.begin(); it != m_uniforms.end(); ++it)
        it->second.bDirty = true;
}

// storeUniform — remember a value for use(). Returns null when it equals the
// value already uploaded to the program (nothing to do), otherwise the stored
// entry, still dirty: the caller uploads it right away if the program is bound.
UniformData* Shader::storeUniform(const std::string& _name, const UniformData& _data) {
    UniformDataMap::iterator it = m_uniforms.find(_name);
    if (it == m_uniforms.end())
        return &(m_uniforms[_name] = _data);
    if (!it->second.bDirty && it->second.sameValue(_data))
        return nullptr;
    it->second = _data;
    return &it->second;
}

void Shader::setUniform(const std::string& _name, int _x) {
    UniformData* u = storeUniform(_name, UniformData(_x));
    if (u && inUse()) {
        glUniform1i(getUniformLocation(_name), _x);
        u->bDirty = false;
    }
}

void Shader::setUniform(const std::string& _name, int _x, int _y) {
    UniformData* u = storeUniform(_name, UniformData(_x, _y));
    if (u && inUse()) {
        glUniform2i(getUniformLocation(_name), _x, _y);
        u->bDirty = false;
    }
}

void Shader::setUniform(const std::string& _name, int _x, int _y, int _z) {
    UniformData* u = storeUniform(_name, UniformData(_x, _y, _z));
    if (u && inUse()) {
        glUniform3i(getUniformLocation(_name), _x, _y, _z);
        u->bDirty = false;
    }
}

void Shader::setUniform(const std::string& _name, int _x, int _y, int _z, int _w) {
    UniformData* u = storeUniform(_name, UniformData(_x, _y, _z, _w));
    if (u && inUse()) {
        glUniform4i(getUniformLocation(_name), _x, _y, _z, _w);
        u->bDirty = false;
    }
}

void Shader::setUniform(const std::string& _name, const int *_array, size_t _size) {
    UniformData* u = storeUniform(_name, UniformData(_array, _size));
    if (u && inUse()) {
        GLint loc = getUniformLocation(_name);
        u->bDirty = false;
        switch (_size) {
            case 1:
                glUniform1i(loc, _array[0]);
                break;
            case 2:
                glUniform2i(loc, _array[0], _array[1]);
                break;
            case 3:
                glUniform3i(loc, _array[0], _array[1], _array[2]);
                break;
            case 4:
                glUniform4i(loc, _array[0], _array[1], _array[2], _array[3]);
                break;
            default:
                std::cerr << "Passing matrix uniform as array, not supported yet" << std::endl;
                u->bDirty = true;
        }
    }
}

void Shader::setUniform(const std::string& _name, float _x) {
    UniformData* u = storeUniform(_name, UniformData(_x));
    if (u && inUse()) {
        glUniform1f(getUniformLocation(_name), _x);
        u->bDirty = false;
    }
}

void Shader::setUniform(const std::string& _name, float _x, float _y) {
    UniformData* u = storeUniform(_name, UniformData(_x, _y));
    if (u && inUse()) {
        glUniform2f(getUniformLocation(_name), _x, _y);
        u->bDirty = false;
    }
}

void Shader::setUniform(const std::string& _name, float _x, float _y, float _z) {
    UniformData* u = storeUniform(_name, UniformData(_x, _y, _z));
    if (u && inUse()) {
        glUniform3f(getUniformLocation(_name), _x, _y, _z);
        u->bDirty = false;
    }
}

void Shader::setUniform(const std::string& _name, float _x, float _y, float _z, float _w) {
    UniformData* u = storeUniform(_name, UniformData(_x, _y, _z, _w));
    if (u && inUse()) {
        glUniform4f(getUniformLocation(_name), _x, _y, _z, _w);
        u->bDirty = false;
    }
}

void Shader::setUniform(const std::string& _name, const float *_array, size_t _size) {
    UniformData* u = storeUniform(_name, UniformData(_array, _size));
    if (u && inUse()) {
        GLint loc = getUniformLocation(_name);
        u->bDirty = false;
        switch (_size) {
            case 1:
                glUniform1f(loc, _array[0]);
                break;
            case 2:
                glUniform2f(loc, _array[0], _array[1]);
                break;
            case 3:
                glUniform3f(loc, _array[0], _array[1], _array[2]);
                break;
            case 4:
                glUniform4f(loc, _array[0], _array[1], _array[2], _array[3]);
                break;
            case 9:
                glUniformMatrix3fv(loc, 1, GL_FALSE, _array);
                break;
            case 16:
                glUniformMatrix4fv(loc, 1, GL_FALSE, _array);
                break;
            default:
                std::cerr << "Not supported yet arrays of " << _size << std::endl;
                u->bDirty = true;
        }
    }
}

void Shader::setUniform(const std::string& _name, const glm::vec2 *_array, size_t _size) {
    if (inUse()) {
        glUniform2fv(getUniformLocation(_name), _size, glm::value_ptr(_array[0]));
    }
}

void Shader::setUniform(const std::string& _name, const glm::vec3 *_array, size_t _size) {
    if (inUse()) {
        glUniform3fv(getUniformLocation(_name), _size, glm::value_ptr(_array[0]));
    }
}

void Shader::setUniform(const std::string& _name, const glm::vec4 *_array, size_t _size) {
    if (inUse()) {
        glUniform4fv(getUniformLocation(_name), _size, glm::value_ptr(_array[0]));
    }
}

void Shader::setUniformTexture(const std::string& _name, GLuint _textureId, size_t _texLoc) {
    m_textures[_name] = UniformTexture(UniformTextureType::TEXTURE_2D, _textureId, _texLoc);
    if (inUse()) {
        glActiveTexture(GL_TEXTURE0 + _texLoc);
        glBindTexture(GL_TEXTURE_2D, _textureId);
        glUniform1i(getUniformLocation(_name), _texLoc);
    }
}

void Shader::setUniformTexture(const std::string& _name, const Texture* _tex, size_t _texLoc) {
    setUniformTexture(_name, _tex->getTextureId(), _texLoc);
}

void Shader::setUniformTexture(const std::string& _name, const Fbo* _fbo, size_t _texLoc) {
    setUniformTexture(_name, _fbo->getTextureId(), _texLoc);
}

void Shader::setUniformDepthTexture(const std::string& _name, const Fbo* _fbo, size_t _texLoc) {
    setUniformTexture(_name, _fbo->getDepthTextureId(), _texLoc);
}

void Shader::setUniformTexture(const std::string& _name, const Texture* _tex) {
    setUniformTexture(_name, _tex->getTextureId(), textureIndex++);
}

void  Shader::setUniformTexture(const std::string& _name, const Fbo* _fbo) {
    setUniformTexture(_name, _fbo->getTextureId(), textureIndex++);
}

void  Shader::setUniformDepthTexture(const std::string& _name, const Fbo* _fbo) {
    setUniformTexture(_name, _fbo->getDepthTextureId(), textureIndex++);
}

void Shader::setUniformTextureCube(const std::string& _name, const TextureCube* _tex, size_t _texLoc) {
    m_textures[_name] = UniformTexture(UniformTextureType::TEXTURE_CUBE, _tex->getTextureId(), _texLoc);
    if (inUse()) {
        glActiveTexture(GL_TEXTURE0 + _texLoc);
        glBindTexture(GL_TEXTURE_CUBE_MAP, _tex->getTextureId());
        glUniform1i(getUniformLocation(_name), _texLoc);
    }
}

void  Shader::setUniformTextureCube(const std::string& _name, const TextureCube* _tex) {
    setUniformTextureCube(_name, _tex, textureIndex++);
}

void Shader::setUniform(const std::string& _name, const glm::mat2& _value, bool _transpose) {
    if (inUse()) {
        glUniformMatrix2fv(getUniformLocation(_name), 1, _transpose, &_value[0][0]);
    }
}

void Shader::setUniform(const std::string& _name, const glm::mat3& _value, bool _transpose) {
    UniformData* u = storeUniform(_name, UniformData(_value, _transpose));
    if (u && inUse()) {
        glUniformMatrix3fv(getUniformLocation(_name), 1, _transpose, &_value[0][0]);
        u->bDirty = false;
    }
}

void Shader::setUniform(const std::string& _name, const glm::mat4& _value, bool _transpose) {
    UniformData* u = storeUniform(_name, UniformData(_value, _transpose));
    if (u && inUse()) {
        glUniformMatrix4fv(getUniformLocation(_name), 1, _transpose, &_value[0][0]);
        u->bDirty = false;
    }
}

// updateUniforms — re-apply all cached uniform values and texture bindings
// to the currently bound program.  Called from use() every frame so that
// values set before use() (or while a different program was bound) are
// forwarded to the driver.
void Shader::updateUniforms() {
    for (UniformDataMap::iterator it = m_uniforms.begin(); it != m_uniforms.end(); ++it) {
        if (!it->second.bDirty) continue;
        it->second.bDirty = false;
        GLint loc = getUniformLocation(it->first);
        if (loc == -1) continue;

        if (it->second.bInt) {
            switch (it->second.size) {
                case 1:
                    glUniform1i(loc, static_cast<GLint>(it->second.value[0]));
                    break;
                case 2:
                    glUniform2i(loc,
                        static_cast<GLint>(it->second.value[0]),
                        static_cast<GLint>(it->second.value[1]));
                    break;
                case 3:
                    glUniform3i(loc,
                        static_cast<GLint>(it->second.value[0]),
                        static_cast<GLint>(it->second.value[1]),
                        static_cast<GLint>(it->second.value[2]));
                    break;
                case 4:
                    glUniform4i(loc,
                        static_cast<GLint>(it->second.value[0]),
                        static_cast<GLint>(it->second.value[1]),
                        static_cast<GLint>(it->second.value[2]),
                        static_cast<GLint>(it->second.value[3]));
                    break;
                default:
                    // For arrays larger than 4, use glUniform1iv
                    std::cout << "Unsupported float uniform size: " << it->second.size << std::endl;
                    glUniform1iv(loc, it->second.size, reinterpret_cast<const GLint*>(it->second.value.data()));
                    break;
            }
        }
        else {
            switch (it->second.size) {
                case 1:
                    glUniform1f(loc, it->second.value[0]);
                    break;
                case 2:
                    glUniform2f(loc, it->second.value[0], it->second.value[1]);
                    break;
                case 3:
                    glUniform3f(loc, it->second.value[0], it->second.value[1], it->second.value[2]);
                    break;
                case 4:
                    glUniform4f(loc, it->second.value[0], it->second.value[1], it->second.value[2], it->second.value[3]);
                    break;
                case 9:
                    glUniformMatrix3fv(loc, 1, it->second.bTranspose ? GL_TRUE : GL_FALSE, glm::value_ptr(glm::make_mat3(it->second.value.data())));
                    break;
                case 16:
                    glUniformMatrix4fv(loc, 1, it->second.bTranspose ? GL_TRUE : GL_FALSE, glm::value_ptr(glm::make_mat4(it->second.value.data())));
                    break;
                default:
                    // For arrays larger than 4, use glUniform1fv
                    std::cout << "Unsupported float uniform size: " << it->second.size << std::endl;
                    glUniform1fv(loc, it->second.size, reinterpret_cast<const GLfloat*>(it->second.value.data()));
                    break;
            }
        }

    }

    for (UniformTextureMap::iterator it = m_textures.begin(); it != m_textures.end(); ++it) {
        GLint loc = getUniformLocation(it->first);
        if (loc == -1) continue;
        glActiveTexture(GL_TEXTURE0 + it->second.texLoc);
        if (it->second.type == UniformTextureType::TEXTURE_2D) {
            glBindTexture(GL_TEXTURE_2D, it->second.id);
        } else if (it->second.type == UniformTextureType::TEXTURE_CUBE) {
            glBindTexture(GL_TEXTURE_CUBE_MAP, it->second.id);
        }
        glUniform1i(loc, it->second.texLoc);
    }
}

}
