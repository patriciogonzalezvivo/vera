#include <iostream>

#include "vera/gl/texture.h"
#include "vera/ops/fs.h"
#include "vera/ops/pixel.h"

#include "vera/window.h"

// Texture — wraps a single OpenGL 2D texture object.
// Supports 8-bit, 16-bit and 32-bit (float) RGBA/RGB/RG/R pixel formats.
// On Raspberry Pi the maximum dimension is clamped to 1024 and the image is
// rescaled if necessary. On desktop, 32-bit RGBA uses GL_RGBA32F for full
// HDR precision.
//
// Typical usage:
//   Texture tex;
//   tex.load("image.png");   // auto-detects format from extension
//   tex.bind();              // glBindTexture before a draw call
//   tex.unbind();
//
// The load(width, height, id) overload wraps an externally managed texture id
// without taking ownership of the pixel data.

namespace vera {

// TEXTURE
Texture::Texture() : m_path(""), m_width(0), m_height(0), m_id(0), m_vFlip(false), m_format(0), m_type(0), m_filter(LINEAR), m_wrap(REPEAT) {
}

Texture::Texture(const Image& _img, TextureFilter _filter, TextureWrap _wrap) : Texture() {
    load(_img, _filter, _wrap);
}

Texture::Texture(const Image* _img, TextureFilter _filter, TextureWrap _wrap) : Texture() {
    load(_img, _filter, _wrap);
}

Texture::~Texture() {
    clear();
}

void Texture::clear() {
    if (m_id != 0 && m_ownsId)
        glDeleteTextures(1, &m_id);
    m_id = 0;
    m_ownsId = true;
}

bool Texture::load(const std::string& _path, bool _vFlip, TextureFilter _filter, TextureWrap _wrap) {

    if (!urlExists(_path))
        return false;
    
    std::string ext = getExt(_path);
    bool loaded = false;

    // BMP non-1bpp, non-RLE
    // GIF (*comp always reports as 4-channel)
    // JPEG baseline & progressive (12 bpc/arithmetic not supported, same as stock IJG lib)
    if (ext == "bmp"    || ext == "BMP" ||
        ext == "gif"    || ext == "GIF" ||
        ext == "jpg"    || ext == "JPG" ||
        ext == "jpeg"   || ext == "JPEG" ) {

        int w, h;
        unsigned char* pixels = loadPixels(_path, &w, &h, RGB_ALPHA, _vFlip);
        loaded = load(w, h, 4, 8, pixels, _filter, _wrap);
        freePixels(pixels);
    }

    // PNG 1/2/4/8/16-bit-per-channel
    // TGA (not sure what subset, if a subset)
    // PSD (composited view only, no extra channels, 8/16 bit-per-channel)
    else if (   ext == "png" || ext == "PNG" ||
                ext == "psd" || ext == "PSD" ||
                ext == "tga" || ext == "TGA") {
#if defined(PLATFORM_RPI) || defined(__EMSCRIPTEN__)
        // If we are in a Raspberry Pi don't take the risk of loading a 16bit image
        int w, h;
        unsigned char* pixels = loadPixels(_path, &w, &h, RGB_ALPHA, _vFlip);
        loaded = load(w, h, 4, 8, pixels, _filter, _wrap);
        freePixels(pixels);
#else
        int w, h;
        uint16_t* pixels = loadPixels16(_path, &w, &h, RGB_ALPHA, _vFlip);
        loaded = load(w, h, 4, 16, pixels, _filter, _wrap);
        freePixels(pixels);
#endif
    }

    // HDR (radiance rgbE format)
    else if (   ext == "hdr" || ext == "HDR" ||
                ext == "exr" || ext == "EXR" ) {
        int channels = 3;
        int w, h;
        float* pixels = loadPixelsFloat(_path, &w, &h, &channels, _vFlip);
        loaded = load(w, h, channels, 32, pixels, _filter, _wrap);
        freePixels(pixels);
    }

    if (loaded) {
        m_vFlip = _vFlip;
        m_path = _path;
    }

    return loaded;
}

bool Texture::load(const Image& _img, TextureFilter _filter, TextureWrap _wrap) { return load(&_img, _filter, _wrap); }
bool Texture::load(const Image* _img, TextureFilter _filter, TextureWrap _wrap) {
    m_path = _img->m_path;
    return load(_img->m_width, _img->m_height, _img->m_channels, 32, &_img->m_data[0], _filter, _wrap);
}

bool Texture::load(int _width, int _height, GLuint _id, TextureFilter _filter, TextureWrap _wrap) {
    if (_id != m_id)
        clear();
    m_width     = _width;
    m_height    = _height;
    m_id        = _id;
    m_ownsId    = false;

    m_filter    = _filter;
    m_wrap      = _wrap;

    return true;
}

bool Texture::load(int _width, int _height, int _channels, int _bits, const void* _data, TextureFilter _filter, TextureWrap _wrap) {
    GLenum format = GL_RGBA;
    if (_channels == 4)         format = GL_RGBA;
    else if (_channels == 3)    format = GL_RGB;
#if !defined(PLATFORM_RPI) && !defined(DRIVER_DRM)
    else if (_channels == 2)    format = GL_RG;
    else if (_channels == 1)    format = GL_RED;
#endif
    else std::cout << "Unrecognize GLenum format " << _channels << std::endl;

    GLenum type = GL_UNSIGNED_BYTE;
    if (_bits == 32)        type = GL_FLOAT;
    else if (_bits == 16)   type = GL_UNSIGNED_SHORT;
    else if (_bits == 8)    type = GL_UNSIGNED_BYTE;
    else std::cout << "Unrecognize GLenum type for " << _bits << " bits" << std::endl;

    GLenum internalFormat = format;
    if (_bits == 32 && _channels == 4) {
        #if defined(PLATFORM_RPI) || defined(DRIVER_DRM)
        #else
        // if ( haveExtension("OES_texture_float") )
            internalFormat = GL_RGBA32F;
        // else if ( haveExtension("OES_texture_half_float") )
            // internalFormat = GL_RGBA16F;
        // else
            // internalFormat = GL_RGBA16;
        #endif
    }

    // never write pixels into a borrowed texture: make one of our own
    if (!m_ownsId) {
        clear();
        m_width = m_height = 0;
    }

    if (_width  == m_width  && _height  == m_height &&
        _filter == m_filter && _wrap    == m_wrap   &&
        format  == m_format && type     == m_type   )
        return update(0, 0, _width, _height, _data);

    m_width     = _width;
    m_height    = _height;
    m_filter    = _filter;
    m_format    = format;
    m_type      = type;
    m_wrap      = _wrap;

    // Generate an OpenGL texture ID for this texturez
    if (m_id == 0)
        glGenTextures(1, &m_id);
    glBindTexture(GL_TEXTURE_2D, m_id);

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, getMinificationFilter(m_filter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, getMagnificationFilter(m_filter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, getWrap(m_wrap));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, getWrap(m_wrap));

    
#if defined(PLATFORM_RPI) //|| defined(__EMSCRIPTEN__)
    int max_size = std::max(m_width, m_height);
    if ( max_size > 1024) {
        float factor = max_size/1024.0;
        int w = m_width/factor;
        int h = m_height/factor;

        if (_bits == 32) {
            float * data = new float [w * h * _channels];
            rescalePixels((float*)_data, m_width, m_height, _channels, w, h, data);
            glTexImage2D(GL_TEXTURE_2D, 0, format, w, h, 0, format, type, data);
            delete[] data;
        }
        else if (_bits == 16) {
            unsigned short * data = new unsigned short [w * h * _channels];
            rescalePixels((unsigned short *)_data, m_width, m_height, _channels, w, h, data);
            glTexImage2D(GL_TEXTURE_2D, 0, format, w, h, 0, format, type, data);
            delete[] data;
        }
        else if (_bits == 8) {
            unsigned char * data = new unsigned char [w * h * _channels];
            rescalePixels((unsigned char*)_data, m_width, m_height, _channels, w, h, data);
            glTexImage2D(GL_TEXTURE_2D, 0, format, w, h, 0, format, type, data);
            delete[] data;
        }
        m_width = w;
        m_height = h;
    }
    else
        glTexImage2D(GL_TEXTURE_2D, 0, format, m_width, m_height, 0, format, type, _data);
#else
    glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, m_width, m_height, 0, format, type, _data);
#endif
    return true;
}

bool Texture::update(int _x, int _y, int _width, int _height, const void* _data) {
    glBindTexture(GL_TEXTURE_2D, m_id);
    glTexSubImage2D(GL_TEXTURE_2D, 0, _x, _y, _width, _height, m_format, m_type, _data);
    return true;
}

void Texture::bind() { glBindTexture(GL_TEXTURE_2D, m_id); }
void Texture::unbind() { glBindTexture(GL_TEXTURE_2D, 0); }

}