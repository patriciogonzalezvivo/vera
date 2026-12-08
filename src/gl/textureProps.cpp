#include <vector>
#include "vera/window.h"
#include "vera/ops/fs.h"
#include "vera/ops/pixel.h"
#include "vera/gl/textureProps.h"

namespace vera {

GLenum getFilter( TextureFilter _filter ) {
    static GLenum filters[6] = {
        GL_LINEAR, GL_NEAREST 
        // GL_NEAREST_MIPMAP_NEAREST, 
        // GL_LINEAR_MIPMAP_NEAREST, 
        // GL_NEAREST_MIPMAP_LINEAR, 
        // GL_LINEAR_MIPMAP_LINEAR 
    };
    return filters[_filter];
}

GLenum getMagnificationFilter( TextureFilter _filter ) {
    // if(_filter == NEAREST_NEAREST || _filter == NEAREST_LINEAR) {
    //     return getFilter(NEAREST);
    // }
    // if(_filter == LINEAR_NEAREST || _filter == LINEAR_LINEAR) {
    //     return getFilter(LINEAR);
    // }
    return getFilter(_filter);
}

GLenum getMinificationFilter( TextureFilter _filter )  {
    return getFilter(_filter);
}

GLenum getWrap( TextureWrap _wrap ) {
    static GLenum wraps[3] = {GL_REPEAT, GL_CLAMP_TO_EDGE, GL_MIRRORED_REPEAT };
    return wraps[_wrap];
}


void readPixels(GLuint _fbo, int _x, int _y, int _width, int _height, GLenum _format, GLenum _type, void* _pixels) {
    GLint previousFbo = 0, previousAlignment = 4;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFbo);
    glGetIntegerv(GL_PACK_ALIGNMENT, &previousAlignment);

    if ((GLuint)previousFbo != _fbo)
        glBindFramebuffer(GL_FRAMEBUFFER, _fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(_x, _y, _width, _height, _format, _type, _pixels);
    glPixelStorei(GL_PACK_ALIGNMENT, previousAlignment);
    if ((GLuint)previousFbo != _fbo)
        glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)previousFbo);
}

bool saveFramebuffer(const std::string& _filename, GLuint _fbo, int _width, int _height) {
    if (_width <= 0 || _height <= 0)
        return false;
    if (getExt(_filename) == "hdr") {
        std::vector<float> pixels((size_t)_width * _height * 4);
        readPixels(_fbo, 0, 0, _width, _height, GL_RGBA, GL_FLOAT, pixels.data());
        return savePixelsFloat(_filename, pixels.data(), _width, _height);
    }
    std::vector<unsigned char> pixels((size_t)_width * _height * 4);
    readPixels(_fbo, 0, 0, _width, _height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    return savePixels(_filename, pixels.data(), _width, _height);
}

#ifndef __EMSCRIPTEN__

bool screenshot( const std::string& _filename, int _width, int _height ) {
    GLint fbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
    std::vector<unsigned char> pixels((size_t)_width * _height * 4);
    readPixels((GLuint)fbo, 0, 0, _width, _height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    return savePixels(_filename, pixels.data(), _width, _height);
}

bool screenshot( const std::string& _filename ) {
    int width = getWindowWidth();
    int height = getWindowHeight();
    return screenshot(_filename, width, height);
}

#endif

}
