#pragma once

#include <string>
#include <vector>
#include <cstdint>

#include "gl.h"
#include "fbo.h"
#include "texture.h"
#include "defines.h"
#include "textureCube.h"
#include "uniform.h"

#include "glm/glm.hpp"

// tmp
#include <iostream>

// ShaderErrorResolve — controls what the shader system does when compilation
// or linking fails.
//   REVERT_TO_PREVIOUS_SHADER – re-load the last known-good source.
//   SHOW_MAGENTA_SHADER       – substitute a bright magenta unlit shader so
//                               broken content is immediately visible (default).
//   DONT_KEEP_SHADER          – load error shader once; do not remember new src.
//   KEEP_BROKEN_SHADER        – leave the broken (possibly zero) program.

namespace vera {

enum ShaderErrorResolve {
    REVERT_TO_PREVIOUS_SHADER = 0,
    SHOW_MAGENTA_SHADER,
    DONT_KEEP_SHADER,
    KEEP_BROKEN_SHADER,
};

enum ShaderStage {
    SHADER_STAGE_VERTEX = 0,
    SHADER_STAGE_FRAGMENT,
    SHADER_STAGE_PROGRAM        // link errors
};

// State of the program after the last load()
enum ShaderState {
    SHADER_STATE_NOT_COMPILED = 0,
    SHADER_STATE_OK,                // the requested sources compiled and linked
    SHADER_STATE_ERROR_SCREEN,      // failed, the magenta error shader is in use
    SHADER_STATE_REVERTED,          // failed, the previous good sources are in use
    SHADER_STATE_BROKEN             // failed, no fallback (KEEP_BROKEN_SHADER)
};

struct ShaderDiagnostic {
    ShaderStage stage   = SHADER_STAGE_FRAGMENT;
    bool        error   = true;     // false for warnings
    int         line    = -1;       // 1-based line on the source passed to load()/setSource(), -1 if unknown
    int         column  = -1;
    std::string message;
    std::string sourceLine;         // content of that line, when known
    std::string raw;                // original line of the driver log
};

struct ShaderReport {
    uint64_t                        serial      = 0;    // global compile counter when it was produced
    const void*                     shader      = nullptr;
    std::string                     label;
    ShaderState                     state       = SHADER_STATE_NOT_COMPILED;
    std::vector<ShaderDiagnostic>   diagnostics;
    size_t                          fragmentHash = 0;   // std::hash of the requested sources
    size_t                          vertexHash   = 0;

    bool    hasErrors() const;
    bool    hasWarnings() const;
};

std::string toString(ShaderStage _stage);
std::string toString(ShaderState _state);
std::string toString(const ShaderDiagnostic& _diagnostic);

// Parse the info log of a shader compiler/linker. Understands the formats used by
// Apple/ANGLE/WebGL/AMD/Intel (ERROR: 0:41: msg), Mesa (0:41(2): error: msg) and
// NVIDIA (0(41) : error C0000: msg).
std::vector<ShaderDiagnostic> parseShaderLog(const std::string& _log, ShaderStage _stage, bool _failed = true);

// GLOBAL SHADER LOG (thread safe)
// Every top level Shader::load() publishes a report. Useful to inspect errors from
// other threads (consoles, remote control, MCP, ...) since compilation happens lazily on the GL thread.
uint64_t                    getShaderCompileCount();
std::vector<ShaderReport>   getShaderReports(bool _onlyWithIssues = false);     // latest report of every live shader
std::vector<ShaderReport>   getShaderReportHistory(uint64_t _afterSerial = 0);   // recent reports newer than _afterSerial
// Blocks until a compilation newer than _afterSerial happens (or _timeoutMs). With _settleMs > 0 it
// keeps waiting until no new compilation happens for _settleMs (passes/buffers compile in bursts).
// Returns the latest serial (== _afterSerial on timeout)
uint64_t                    waitForShaderCompile(uint64_t _afterSerial, int _timeoutMs, int _settleMs = 0);
void                        clearShaderReportHistory();

class Shader : public HaveDefines {
public:
    Shader();
    virtual ~Shader();

    void    operator = (const Shader &_parent );
    void    setSource(const std::string& _fragmentSrc, const std::string& _vertexSrc);
    void    setDefaultErrorBehaviour(ShaderErrorResolve _error) { m_error_screen = _error; }

    bool    load(const std::string& _fragmentSrc, const std::string& _vertexSrc, ShaderErrorResolve _onError = SHOW_MAGENTA_SHADER, bool _verbose = false);
    bool    reload();
    void    use();

    const   GLuint  getProgram() const { return m_program; };
    const   GLuint  getFragmentShader() const { return m_fragmentShader; };
    const   GLuint  getVertexShader() const { return m_vertexShader; };
    const   GLint   getAttribLocation(const std::string& _attribute) const;
    const   int     getVersion() const { return m_version;}

    const std::string& getFragmentSource() const { return m_fragmentSource; };
    const std::string& getVertexSource() const { return m_vertexSource; };

    bool    inUse() const;
    bool    isDirty() const { return m_program == 0 || m_needsReloading || m_defineChange; }
    bool    isLoaded() const;

    // Name used to identify this shader on diagnostics (ex: "main", "buffer 0", "model:cube")
    void                setLabel(const std::string& _label) { m_label = _label; }
    const std::string&  getLabel() const { return m_label; }

    // Result of the last load()
    ShaderState                             getState() const { return m_state; }
    const std::vector<ShaderDiagnostic>&    getDiagnostics() const { return m_diagnostics; }
    bool                                    hasErrors() const;

    void    setUniform(const std::string& _name, int _x);
    void    setUniform(const std::string& _name, int _x, int _y);
    void    setUniform(const std::string& _name, int _x, int _y, int _z);
    void    setUniform(const std::string& _name, int _x, int _y, int _z, int _w);
    void    setUniform(const std::string& _name, const int *_array, size_t _size);

    void    setUniform(const std::string& _name, float _x);
    void    setUniform(const std::string& _name, float _x, float _y);
    void    setUniform(const std::string& _name, float _x, float _y, float _z);
    void    setUniform(const std::string& _name, float _x, float _y, float _z, float _w);
    void    setUniform(const std::string& _name, const float *_array, size_t _size);

    void    setUniform(const std::string& _name, const glm::vec2& _value) { setUniform(_name,_value.x,_value.y); }
    void    setUniform(const std::string& _name, const glm::vec3& _value) { setUniform(_name,_value.x,_value.y,_value.z); }
    void    setUniform(const std::string& _name, const glm::vec4& _value) { setUniform(_name,_value.x,_value.y,_value.z,_value.w); }

    void    setUniform(const std::string& _name, const glm::vec2 *_array, size_t _size);
    void    setUniform(const std::string& _name, const glm::vec3 *_array, size_t _size);
    void    setUniform(const std::string& _name, const glm::vec4 *_array, size_t _size);

    void    setUniform(const std::string& _name, const glm::mat2& _value, bool transpose = false);
    void    setUniform(const std::string& _name, const glm::mat3& _value, bool transpose = false);
    void    setUniform(const std::string& _name, const glm::mat4& _value, bool transpose = false);

    void    setUniformTexture(const std::string& _name, const Texture* _tex);
    void    setUniformTexture(const std::string& _name, const Fbo* _fbo);
    void    setUniformDepthTexture(const std::string& _name, const Fbo* _fbo);
    void    setUniformTextureCube(const std::string& _name, const TextureCube* _tex);

    void    setUniformTexture(const std::string& _name, GLuint _textureId, size_t _texLoc);
    void    setUniformTexture(const std::string& _name, const Texture* _tex, size_t _texLoc);
    void    setUniformTexture(const std::string& _name, const Fbo* _fbo, size_t _texLoc);
    void    setUniformDepthTexture(const std::string& _name, const Fbo* _fbo, size_t _texLoc);
    void    setUniformTextureCube(const std::string& _name, const TextureCube* _tex, size_t _texLoc);

    void    updateUniforms();

    void    detach(GLenum type);

    size_t  textureIndex;

protected:
    GLuint      compileShader(const std::string& _src, GLenum _type, bool _verbose, int _lineOffset = 0);
    bool        loadProgram(const std::string& _fragmentSrc, const std::string& _vertexSrc, ShaderErrorResolve _onError, bool _verbose);
    GLint       getUniformLocation(const std::string& _uniformName) const;
    UniformData* storeUniform(const std::string& _name, const UniformData& _data);
    void        resetProgramCache();

    UniformDataMap      m_uniforms;
    mutable std::map<std::string, GLint> m_uniformLocations;
    UniformTextureMap   m_textures;

    std::string         m_defineStack;
    std::string         m_fragmentSource;
    std::string         m_vertexSource;

    std::string         m_previousFragmentSource;
    std::string         m_previousVertexSource;

    GLuint              m_program;
    GLuint              m_fragmentShader;
    GLuint              m_vertexShader;

    int                 m_version;
    ShaderErrorResolve  m_error_screen;
    bool                m_needsReloading;

    std::string                     m_label;
    std::vector<ShaderDiagnostic>   m_diagnostics;
    ShaderState                     m_state;
    int                             m_loadDepth;
};

typedef std::shared_ptr<Shader>           ShaderPtr;
typedef std::shared_ptr<const Shader>     ShaderConstPtr;
typedef std::map<std::string, Shader*>    ShadersMap;

}