#pragma once

#include "gl.h"
#include "textureProps.h"

// FboType — selects the attachment configuration of an Fbo:
//   COLOR_TEXTURE              — colour texture, no depth.
//   COLOR_TEXTURE_DEPTH_BUFFER — colour texture + depth renderbuffer (default).
//   COLOR_FLOAT_TEXTURE        — HDR float colour, no depth.
//   COLOR_DEPTH_TEXTURES       — both colour and depth as samplable textures.
//   GBUFFER_TEXTURE            — float colour + depth (nearest filter, clamped).
//   DEPTH_TEXTURE              — depth-only (for shadow maps).
//   COLOR_HALF_TEXTURE         — RGBA 16-bit float colour, no depth (half the memory and bandwidth of COLOR_FLOAT_TEXTURE).
//   RED_HALF_TEXTURE           — one 16-bit float channel (.r), no depth: distance fields, masks. Falls back to RGBA16F, then RGBA32F.

namespace vera {

enum FboType {
    COLOR_TEXTURE = 0,
    COLOR_TEXTURE_DEPTH_BUFFER,
    COLOR_FLOAT_TEXTURE,
    COLOR_DEPTH_TEXTURES,
    GBUFFER_TEXTURE,
    DEPTH_TEXTURE,
    COLOR_HALF_TEXTURE,
    RED_HALF_TEXTURE
};

class Fbo {
public:
    Fbo();
    virtual ~Fbo();

    virtual void    allocate(const unsigned int _width, const unsigned int _height, FboType _type, TextureFilter _filter = LINEAR, TextureWrap _wrap = REPEAT, bool _autoclear = true);
    virtual void    bind();
    virtual void    unbind();
    
    const GLuint    getId() const { return m_fbo_id; }
    const FboType&  getType() const { return m_type; }
    const GLuint    getTextureId() const { return m_id; }

    const bool      isAllocated() const { return m_allocated; }
    const bool      haveDepthBuffer() const { return m_depth; }
    const bool      haveDepthTexture() const { return m_depth_id != 0; }
    const GLuint    getDepthTextureId() const { return m_depth_id; }

    virtual int     getWidth() const { return m_width; };
    virtual int     getHeight() const { return m_height; };

    float           scale;
    bool            enabled;

protected:
    GLint       m_prev_viewport[4];

    GLuint      m_id;
    GLuint      m_fbo_id;
    GLuint      m_old_fbo_id;

    GLuint      m_depth_id;
    GLuint      m_depth_buffer;

    FboType     m_type;
    TextureFilter m_filter;
    TextureWrap m_wrap;

    int         m_width;
    int         m_height;

    bool        m_allocated;
    bool        m_binded;
    bool        m_depth;
    
    bool        m_autoclear;
};

}
