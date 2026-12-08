#pragma once

#include <string>
#include "gl.h"

namespace vera {

enum TextureFilter {
    LINEAR = 0,     // Bilinear, no mipmap.
    NEAREST        // Nearest neighbour, no mipmap.
    // NEAREST_NEAREST,// Nearest neighbour, closest mipmap.`
    // LINEAR_NEAREST, // Bilinear, closest mipmap.
    // NEAREST_LINEAR, // Nearest neighbour, linear blend of mipmaps.
    // LINEAR_LINEAR   // Bilinear, linear blend of mipmaps.
};

enum TextureWrap {
    REPEAT = 0,     // Repeat the texture.
    CLAMP          // Clamp to the edges of the texture.
    // MIRROR
};

GLenum  getFilter( TextureFilter _filter );
GLenum  getMagnificationFilter( TextureFilter _filter );
GLenum  getMinificationFilter( TextureFilter _filter );
GLenum  getWrap( TextureWrap _wrap );

/// Read back a region of the framebuffer _fbo (0: the default one) into _pixels, which must hold
/// _width * _height pixels of _format/_type. The framebuffer binding and GL_PACK_ALIGNMENT are
/// restored afterwards (rows are read tightly packed). Rows are bottom-up, as GL returns them.
void    readPixels(GLuint _fbo, int _x, int _y, int _width, int _height, GLenum _format, GLenum _type, void* _pixels);

/// Save the framebuffer _fbo (0: the default one) to an image: RGBA float for .hdr, RGBA 8 bits otherwise
bool    saveFramebuffer(const std::string& _filename, GLuint _fbo, int _width, int _height);

#ifndef __EMSCRIPTEN__
/// Save the currently bound framebuffer (the window's size by default)
bool    screenshot(const std::string& _filename );
bool    screenshot( const std::string& _filename, int _width, int _height); 
#endif

}