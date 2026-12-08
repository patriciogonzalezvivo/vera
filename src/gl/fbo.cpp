#include "vera/gl/fbo.h"
#include <iostream>

#include "glm/gtc/round.hpp"
#include "vera/ops/string.h"
#include "vera/window.h"

// Fbo — Framebuffer Object wrapper.
// Supports several attachment configurations (see FboType):
//   COLOR_TEXTURE              – RGBA colour attachment only
//   COLOR_TEXTURE_DEPTH_BUFFER – colour + depth renderbuffer (most common)
//   COLOR_FLOAT_TEXTURE        – HDR floating-point colour
//   COLOR_DEPTH_TEXTURES       – colour + depth both as samplable textures
//   GBUFFER_TEXTURE            – floating-point colour + depth (for G-buffers)
//   DEPTH_TEXTURE              – depth-only (shadow maps)
//
// Bind/unbind saves and restores the previous viewport so nested FBOs work
// correctly. WebGL1 dimensions are rounded up to the next power of two.

namespace vera {

Fbo::Fbo():
    scale(1.0),
    enabled(true),
    m_id(0), 
    m_fbo_id(0), m_old_fbo_id(0), 
    m_depth_id(0), m_depth_buffer(0),  
    m_type(COLOR_TEXTURE), m_filter(LINEAR), m_wrap(REPEAT), m_width(0), m_height(0), 
    m_allocated(false), m_binded(false), m_depth(false) {
}

Fbo::~Fbo() {
    unbind();
    if (m_allocated) {
        glDeleteTextures(1, &m_id);
        if (m_depth_id != 0)
            glDeleteTextures(1, &m_depth_id);
        glDeleteRenderbuffers(1, &m_depth_buffer);
        glDeleteFramebuffers(1, &m_fbo_id);
        m_allocated = false;
    }
}

void Fbo::allocate(const uint32_t _width, const uint32_t _height, FboType _type, TextureFilter _filter, TextureWrap _wrap, bool _autoclear) {
    bool color_texture = true;
    bool depth_texture = false;
    
    m_autoclear = _autoclear;
    
    switch(_type) {
        case COLOR_TEXTURE:
        case COLOR_FLOAT_TEXTURE:
        case COLOR_HALF_TEXTURE:
        case RED_HALF_TEXTURE:
            m_depth = false;
            color_texture = true;
            depth_texture = false;
        break;
        case GBUFFER_TEXTURE:
            _filter = NEAREST;
            _wrap = CLAMP;
        case COLOR_TEXTURE_DEPTH_BUFFER:
            m_depth = true;
            color_texture = true;
            depth_texture = false;
        break;
        case COLOR_DEPTH_TEXTURES:
            m_depth = true;
            color_texture = true;
            depth_texture = true;
        break;
        case DEPTH_TEXTURE:
            m_depth = true;
            color_texture = false;
            depth_texture = true;
        break;
    }

    if (!m_allocated) {
        // Create a frame buffer

        glGenFramebuffers(1, &m_fbo_id);
    }
    // If it's already declare skip
    else if (m_width == _width && m_height == _height && m_type == _type && m_filter == _filter && m_wrap == _wrap)
        return;

    // Create a render buffer to hold the depth (also when a reallocation turns it on)
    if (m_depth && m_depth_buffer == 0)
        glGenRenderbuffers(1, &m_depth_buffer);

    m_type = _type;
    m_width = _width;
    m_height = _height;
    m_filter = _filter;
    m_wrap = _wrap;

    #if defined(__EMSCRIPTEN__)
    if ( getWebGLVersionNumber() == 1 ) {
        m_width = glm::ceilPowerOfTwo( glm::max(m_width, m_height) );
        m_height = m_width;
    } 
    #endif

    bind();
    
    if (color_texture) {

        // Generate a texture to hold the colour buffer
        if (m_id == 0) 
            glGenTextures(1, &m_id);

        // Color
        glBindTexture(GL_TEXTURE_2D, m_id);

        GLenum format = GL_RGBA;
        GLenum layout = GL_RGBA;
        GLenum type = GL_UNSIGNED_BYTE;

#if defined(PLATFORM_RPI) || defined(DRIVER_DRM)
#else
        bool half = (_type == COLOR_HALF_TEXTURE || _type == RED_HALF_TEXTURE);
        if (half) {
            // 16-bit float: renderable and blendable with EXT_color_buffer_float on WebGL2 (no EXT_float_blend needed, unlike 32-bit);
            // on desktop with float textures (the legacy macOS 2.1 context included). One channel needs texture_rg (core in GL3 / WebGL2).
            #if defined(__EMSCRIPTEN__)
            bool hasHalf = getWebGLVersionNumber() >= 2 && enableExtension("EXT_color_buffer_float");
            bool hasRed = hasHalf;
            #else
            bool hasHalf = haveExtension("GL_ARB_texture_float") || haveExtension("GL_APPLE_float_pixels") ||
                           haveExtension("OES_texture_half_float") || haveExtension("GL_ARB_half_float_pixel");
            bool hasRed = haveExtension("GL_ARB_texture_rg");
            #endif
            if (hasHalf) {
                type = GL_FLOAT;            // no data is uploaded; FLOAT is a valid source type for 16F on GL and WebGL2
                if (_type == RED_HALF_TEXTURE && hasRed) {
                    format = GL_R16F;
                    layout = GL_RED;
                }
                else
                    format = GL_RGBA16F;
            }
            else
                half = false;
        }
        if (_type == COLOR_FLOAT_TEXTURE ||
            (_type == COLOR_HALF_TEXTURE && !half) || (_type == RED_HALF_TEXTURE && !half) ||
            _type == GBUFFER_TEXTURE) {
            #if defined(__EMSCRIPTEN__)
            // In WebGL2, float color-buffer rendering requires EXT_color_buffer_float.
            // Blending into float attachments additionally requires EXT_float_blend.
            bool hasFloatBuffer = enableExtension("EXT_color_buffer_float");
            bool hasFloatBlend  = enableExtension("EXT_float_blend");
            if ( hasFloatBuffer && hasFloatBlend ) {
                format = GL_RGBA32F;  // prefer 32-bit for precision parity with desktop
                type = GL_FLOAT;
            }
            #else
            // macOS exposes a legacy 2.1 context (GL_ARB_texture_float / GL_APPLE_float_pixels,
            // never the OES_ names), which used to fall through to an 8-bit buffer
            if ( haveExtension("OES_texture_float") ||
                 haveExtension("GL_ARB_texture_float") ||
                 haveExtension("GL_APPLE_float_pixels") ) {
                format = GL_RGBA32F;
                type = GL_FLOAT;
            }
            else if ( haveExtension("OES_texture_half_float") ) {
                format = GL_RGBA16F;
                type = GL_FLOAT;
            }
            #endif
        }
#endif

        glTexImage2D(GL_TEXTURE_2D, 0, format, m_width, m_height, 0, layout, type, NULL);

        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, getWrap(_wrap));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, getWrap(_wrap));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, getMinificationFilter(_filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, getMagnificationFilter(_filter));
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_id, 0);
    }

#if !defined(DRIVER_DRM)
    // Depth Buffer
    if (m_depth) {
        
        GLenum depth_format = GL_DEPTH_COMPONENT;
        GLenum depth_type = GL_UNSIGNED_SHORT;

#if defined(PLATFORM_RPI) || defined(DRIVER_DRM)
        depth_format = GL_DEPTH_COMPONENT16;

    #if GL_OES_depth32
        if ( haveExtension("GL_OES_depth32") )
            depth_format = GL_DEPTH_COMPONENT32_OES;
    #elif GL_OES_depth24
        if ( haveExtension("GL_OES_depth24") )
            depth_format = GL_DEPTH_COMPONENT24_OES;
    #endif

#elif defined(__EMSCRIPTEN__)
        // Force 16-bit depth for maximum compatibility in WASM/WebGL
        depth_format = GL_DEPTH_COMPONENT16;
        depth_type = GL_UNSIGNED_SHORT;

#else 
        depth_format = GL_DEPTH_COMPONENT32F;
        depth_type = GL_UNSIGNED_INT;

#endif
        if (depth_texture) {
            // Generate a texture to hold the depth buffer
            if (m_depth_id == 0)
                glGenTextures(1, &m_depth_id);

            glBindTexture(GL_TEXTURE_2D, m_depth_id);
            
            glTexImage2D(GL_TEXTURE_2D, 0, depth_format, m_width, m_height, 0, GL_DEPTH_COMPONENT, depth_type, 0);

            #if defined(__EMSCRIPTEN__)
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            #else
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            #endif
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_depth_id, 0);
        }
        else {
            glBindRenderbuffer(GL_RENDERBUFFER, m_depth_buffer);
            glRenderbufferStorage(GL_RENDERBUFFER, depth_format, m_width, m_height);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_depth_buffer);
        }
    }
    #endif

    // A depth-only FBO (no color attachment) must explicitly disable the
    // color draw/read buffer, or GL considers it incomplete (looking for the
    // default GL_COLOR_ATTACHMENT0 that was never attached) -- core-profile
    // desktop GL enforces this strictly (GL_FRAMEBUFFER_INCOMPLETE_DRAW_BUFFER).
    if (!color_texture) {
        // Use glDrawBuffers (array form) instead of glDrawBuffer (singular):
        // the latter is desktop-GL only and doesn't exist in OpenGL ES /
        // WebGL2 (Emscripten), causing an "undefined symbol: glDrawBuffer"
        // link error. glDrawBuffers exists on both desktop GL2+ and ES3.
        GLenum none = GL_NONE;
        glDrawBuffers(1, &none);
        glReadBuffer(GL_NONE);
    }

    // CHECK
    GLenum result = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (result == GL_FRAMEBUFFER_COMPLETE) 
        m_allocated = true;
    else 
        std::cout << "FBO: not complete " << result << std::endl;
    
    unbind();

    if (m_depth)
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
}

void Fbo::bind() {
    if (!m_binded) {
        glGetIntegerv(GL_VIEWPORT, m_prev_viewport);
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, (GLint *)&m_old_fbo_id);
        glBindTexture(GL_TEXTURE_2D, 0);

        glBindFramebuffer(GL_FRAMEBUFFER, m_fbo_id);
        glViewport(0.0f, 0.0f, m_width, m_height);

        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);

        if (m_id != 0)
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_id, 0);

        if (m_depth_id != 0) 
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_depth_id, 0);

        // Also on WebGL: skipping it there left the scene/normal/position buffers
        // holding the previous frame (trails), unlike native.
        if (m_autoclear) {
            if (m_depth)
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            else
                glClear(GL_COLOR_BUFFER_BIT);
        }

        m_binded = true;
    }
}

void Fbo::unbind() {
    if (m_binded) {
        glBindFramebuffer(GL_FRAMEBUFFER, m_old_fbo_id);
        glBindTexture(GL_TEXTURE_2D, 0);
        m_binded = false;
        glViewport( (GLint)m_prev_viewport[0], (GLint)m_prev_viewport[1], (GLsizei)m_prev_viewport[2], (GLsizei)m_prev_viewport[3] );
    }
}

}
