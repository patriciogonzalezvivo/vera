#include "vera/types/light.h"
#include "vera/types/camera.h"
#include "vera/gl/shader.h"
#include "vera/ops/string.h"

#include <cmath>
#include <algorithm>
#include <iostream>

#include "glm/gtc/matrix_transform.hpp"

namespace vera {

namespace {

const float SPOT_ANGLE_MAX = glm::radians(85.0f);

int maxTextureSize() {
    static GLint size = 0;
    if (size == 0) {
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &size);
        if (size <= 0)
            size = 2048;
    }
    return size;
}

void corners(const BoundingBox& _box, glm::vec3 _out[8]) {
    for (int c = 0; c < 8; c++)
        _out[c] = glm::vec3((c & 1) ? _box.max.x : _box.min.x,
                            (c & 2) ? _box.max.y : _box.min.y,
                            (c & 4) ? _box.max.z : _box.min.z);
}

void viewBounds(const glm::mat4& _view, const glm::vec3* _points, int _total, glm::vec3& _min, glm::vec3& _max) {
    _min = glm::vec3(std::numeric_limits<float>::max());
    _max = glm::vec3(-std::numeric_limits<float>::max());
    for (int i = 0; i < _total; i++) {
        glm::vec3 p = glm::vec3(_view * glm::vec4(_points[i], 1.0f));
        _min = glm::min(_min, p);
        _max = glm::max(_max, p);
    }
}

glm::vec3 upFor(const glm::vec3& _dir) {
    return (std::fabs(_dir.y) > 0.99f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
}

}

Light::Light() {
    init();
    m_lightType = LIGHT_DIRECTIONAL;
}

Light::Light(glm::vec3 _dir) {
    init();
    m_lightType = LIGHT_DIRECTIONAL;
    setDirection(_dir);
}

Light::Light(glm::vec3 _pos, float _falloff) {
    init();
    m_lightType = LIGHT_POINT;
    setPosition(_pos);
    falloff = _falloff;
}

Light::Light(glm::vec3 _pos, glm::vec3 _dir, float _falloff) {
    init();
    m_lightType = LIGHT_SPOT;
    setPosition(_pos);
    direction = glm::length(_dir) > 0.0f ? glm::normalize(_dir) : glm::vec3(0.0f, -1.0f, 0.0f);
    falloff = _falloff;
}

Light::~Light() {
}

void Light::init() {
    color = glm::vec3(1.0f);
    direction = glm::vec3(0.0f, -1.0f, 0.0f);
    intensity = 1.0f;
    falloff = -1.0f;
    spotAngle = glm::radians(30.0f);
    spotBlend = 0.15f;

    m_shadowTiles = 0;
    m_atlasRequest = glm::ivec2(0);
    m_legacyTile = 0;
    m_mvp = glm::mat4(1.0f);
    m_near = 0.0f;
    m_far = 1.0f;

    #if defined(PLATFORM_RPI)
    m_shadowResolution = 512;
    #else
    m_shadowResolution = 2048;
    #endif
    m_shadowCascades = 1;
    m_shadowNormalBias = 1.0f;
    m_shadowDepthBias = 1.0f;
    m_shadowSoftness = 1.0f;
    m_perspectiveTexel = 0.0f;

    for (int i = 0; i < LIGHT_SHADOW_TILES_MAX; i++) {
        m_tiles[i].view = glm::mat4(1.0f);
        m_tiles[i].projection = glm::mat4(1.0f);
        m_tiles[i].atlas = glm::mat4(1.0f);
        m_tiles[i].rect = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
        m_tiles[i].viewport = glm::ivec4(0);
        m_tiles[i].texel = 0.0f;
    }

    std::fill(m_viewport, m_viewport + 4, 0);
    m_scissor = false;
    m_lightType = LIGHT_DIRECTIONAL;
}

void Light::onPositionChanged() {
    bChange = true;
    // A directional light only has a direction: its position mirrors it (legacy shaders read normalize(u_light))
    if (m_lightType == LIGHT_DIRECTIONAL && glm::length(getPosition()) > 0.0f)
        direction = -glm::normalize(getPosition());
}

void Light::setType(LightType _type) {
    m_lightType = _type;
    if (m_lightType == LIGHT_DIRECTIONAL) {
        if (glm::length(getPosition()) > 0.0f)
            direction = -glm::normalize(getPosition());
        else
            setDirection(direction);
    }
    else if (glm::length(direction) == 0.0f)
        direction = glm::length(getPosition()) > 0.0f ? -glm::normalize(getPosition()) : glm::vec3(0.0f, -1.0f, 0.0f);
    bChange = true;
}

void Light::setDirection(const glm::vec3& _dir) {
    if (glm::length(_dir) == 0.0f)
        return;
    direction = glm::normalize(_dir);
    if (m_lightType == LIGHT_DIRECTIONAL)
        setPosition(-direction * std::max(glm::length(getPosition()), 1.0f));
    bChange = true;
}

void Light::setSpotAngle(float _angle, float _blend) {
    spotAngle = glm::clamp(_angle, glm::radians(1.0f), SPOT_ANGLE_MAX);
    spotBlend = glm::clamp(_blend, 0.0f, 1.0f);
    bChange = true;
}

void Light::setShadowResolution(int _size) {
    m_shadowResolution = glm::clamp(_size, 64, 16384);
    bChange = true;
}

void Light::setShadowCascades(int _cascades) {
    m_shadowCascades = glm::clamp(_cascades, 1, LIGHT_SHADOW_CASCADES_MAX);
    bChange = true;
}

void Light::setShadowBias(float _normal, float _depth) {
    m_shadowNormalBias = std::max(0.0f, _normal);
    m_shadowDepthBias = std::max(0.0f, _depth);
    bChange = true;
}

void Light::setShadowSoftness(float _texels) {
    m_shadowSoftness = glm::clamp(_texels, 0.0f, 16.0f);
    bChange = true;
}

void Light::layoutTiles(int _tiles, int _columns, int _rows, int _tileSize) {
    int maxSize = maxTextureSize();
    _tileSize = std::max(16, std::min(_tileSize, maxSize / std::max(_columns, _rows)));

    glm::ivec2 request(_tileSize * _columns, _tileSize * _rows);
    if (!m_shadowMap.isAllocated() || request != m_atlasRequest) {
        m_shadowMap.allocate(request.x, request.y, DEPTH_TEXTURE);
        m_atlasRequest = request;
    }

    // The atlas can be bigger than asked for (WebGL1 rounds it up to a square power of two)
    float width = (float)m_shadowMap.getWidth();
    float height = (float)m_shadowMap.getHeight();

    m_shadowTiles = _tiles;
    for (int i = 0; i < _tiles; i++) {
        int x = (i % _columns) * _tileSize;
        int y = (i / _columns) * _tileSize;
        m_tiles[i].viewport = glm::ivec4(x, y, _tileSize, _tileSize);
        m_tiles[i].rect = glm::vec4(x / width, y / height, _tileSize / width, _tileSize / height);
    }
}

void Light::setTile(int _tile, const glm::mat4& _view, const glm::mat4& _projection, float _texel) {
    // clip space (-1..1) to texture space (0..1), then into the tile
    const glm::mat4 bias(
        0.5, 0.0, 0.0, 0.0,
        0.0, 0.5, 0.0, 0.0,
        0.0, 0.0, 0.5, 0.0,
        0.5, 0.5, 0.5, 1.0
    );
    glm::mat4 rect(1.0f);
    rect[0][0] = m_tiles[_tile].rect.z;
    rect[1][1] = m_tiles[_tile].rect.w;
    rect[3][0] = m_tiles[_tile].rect.x;
    rect[3][1] = m_tiles[_tile].rect.y;

    m_tiles[_tile].view = _view;
    m_tiles[_tile].projection = _projection;
    m_tiles[_tile].atlas = rect * bias * _projection * _view;
    m_tiles[_tile].texel = _texel;
}

void Light::updateShadowMap(const BoundingBox& _casters, const Camera* _camera) {
    BoundingBox box = _casters;
    if (box.min.x > box.max.x || box.min.y > box.max.y || box.min.z > box.max.z) {
        box.min = glm::vec3(-1.0f);
        box.max = glm::vec3(1.0f);
    }
    glm::vec3 boxCorners[8];
    corners(box, boxCorners);
    glm::vec3 center = (box.min + box.max) * 0.5f;
    float radius = std::max(glm::length(box.max - box.min) * 0.5f, 0.001f);

    // texels kept free around each tile so blurring and offsetting the lookups never reach a neighbour tile
    float guard = std::ceil(m_shadowSoftness) + 2.0f;

    if (m_lightType == LIGHT_DIRECTIONAL) {
        glm::vec3 toLight = glm::length(direction) > 0.0f ? -glm::normalize(direction) : glm::vec3(0.0f, 1.0f, 0.0f);
        glm::mat4 view = glm::lookAt(center + toLight * radius * 2.0f, center, upFor(toLight));

        glm::vec3 sceneMin, sceneMax;
        viewBounds(view, boxCorners, 8, sceneMin, sceneMax);

        bool cascades = _camera != nullptr && m_shadowCascades > 1;
        int total = cascades ? m_shadowCascades : 1;
        layoutTiles(total, total > 1 ? 2 : 1, total > 2 ? 2 : 1, m_shadowResolution);
        int tileSize = m_tiles[0].viewport.z;

        // Fit an orthographic tile around the (light view space) xy area and the casters' depth range
        auto fit = [&](int _tile, glm::vec2 _min, glm::vec2 _max) {
            float extent = std::max(std::max(_max.x - _min.x, _max.y - _min.y), 0.001f);
            extent *= tileSize / std::max(tileSize - 2.0f * guard, 1.0f);
            float texel = extent / tileSize;
            // snap to whole texels so the shadow edges don't crawl when the area moves
            glm::vec2 c = glm::floor((_min + _max) * 0.5f / texel) * texel;
            float half = extent * 0.5f;
            float zPad = (sceneMax.z - sceneMin.z) * 0.01f + texel * 4.0f;
            glm::mat4 projection = glm::ortho(c.x - half, c.x + half, c.y - half, c.y + half, -sceneMax.z - zPad, -sceneMin.z + zPad);
            setTile(_tile, view, projection, texel);
        };

        if (!cascades) {
            fit(0, glm::vec2(sceneMin), glm::vec2(sceneMax));
            m_legacyTile = 0;
        }
        else {
            // Corners of the camera frustum (world space) at the near and far planes
            glm::mat4 inv = glm::inverse(_camera->getProjectionMatrix() * _camera->getViewMatrix());
            glm::vec3 nearC[4], farC[4];
            for (int c = 0; c < 4; c++) {
                glm::vec4 n = inv * glm::vec4((c & 1) ? 1.0f : -1.0f, (c & 2) ? 1.0f : -1.0f, -1.0f, 1.0f);
                glm::vec4 f = inv * glm::vec4((c & 1) ? 1.0f : -1.0f, (c & 2) ? 1.0f : -1.0f, 1.0f, 1.0f);
                nearC[c] = glm::vec3(n) / n.w;
                farC[c] = glm::vec3(f) / f.w;
            }

            // Only slice the part of the frustum that reaches the scene
            float n = _camera->getNearClip();
            float f = _camera->getFarClip();
            float sceneFar = n;
            for (int c = 0; c < 8; c++)
                sceneFar = std::max(sceneFar, -(_camera->getViewMatrix() * glm::vec4(boxCorners[c], 1.0f)).z);
            float last = glm::clamp(sceneFar, n + 0.001f, f);

            float prev = n;
            for (int i = 0; i < total; i++) {
                // practical split scheme: mostly logarithmic, a bit uniform
                float t = float(i + 1) / float(total);
                float logSplit = n * std::pow(last / n, t);
                float uniSplit = n + (last - n) * t;
                float split = (i == total - 1) ? last : glm::mix(uniSplit, logSplit, 0.75f);

                glm::vec3 slice[8];
                float t0 = (prev - n) / (f - n);
                float t1 = (split - n) / (f - n);
                for (int c = 0; c < 4; c++) {
                    slice[c] = glm::mix(nearC[c], farC[c], t0);
                    slice[c + 4] = glm::mix(nearC[c], farC[c], t1);
                }

                // Bounding sphere of the slice: unlike a box it keeps its size as the camera turns, so
                // (with the texel snapping in fit()) the shadow edges stay still
                glm::vec3 sphereCenter(0.0f);
                for (int c = 0; c < 8; c++)
                    sphereCenter += slice[c] / 8.0f;
                float r = 0.0f;
                for (int c = 0; c < 8; c++)
                    r = std::max(r, glm::length(slice[c] - sphereCenter));
                float sceneExtent = std::max(sceneMax.x - sceneMin.x, sceneMax.y - sceneMin.y);
                float step = std::max(sceneExtent / 64.0f, 1e-4f);
                r = std::ceil(r / step) * step;

                if (2.0f * r >= sceneExtent)
                    fit(i, glm::vec2(sceneMin), glm::vec2(sceneMax));
                else {
                    glm::vec2 c = glm::vec2(view * glm::vec4(sphereCenter, 1.0f));
                    fit(i, c - r, c + r);
                }
                prev = split;
            }
            m_legacyTile = total - 1;
        }

        m_near = -sceneMax.z;
        m_far = -sceneMin.z;
        m_perspectiveTexel = 0.0f;
    }
    else {
        glm::vec3 pos = getPosition();

        float farthest = 0.0f;
        for (int c = 0; c < 8; c++)
            farthest = std::max(farthest, glm::length(boxCorners[c] - pos));
        float far = (falloff > 0.0f) ? std::min(falloff, farthest) : farthest;
        far = std::max(far, 0.01f);
        glm::vec3 outside = glm::max(glm::max(box.min - pos, pos - box.max), glm::vec3(0.0f));
        float near = glm::clamp(glm::length(outside) * 0.9f, far * 0.002f, far * 0.5f);

        bool point = m_lightType == LIGHT_POINT;
        int tileSize = point ? m_shadowResolution / 2 : m_shadowResolution;
        layoutTiles(point ? 6 : 1, point ? 3 : 1, point ? 2 : 1, tileSize);
        tileSize = m_tiles[0].viewport.z;

        // widen the field of view so the guard band sits outside the area each tile is used for
        float halfAngle = point ? glm::radians(45.0f) : glm::clamp(spotAngle, glm::radians(1.0f), SPOT_ANGLE_MAX);
        float tanHalf = std::tan(halfAngle) * tileSize / std::max(tileSize - 2.0f * guard, 1.0f);
        float fov = 2.0f * std::atan(tanHalf);
        glm::mat4 projection = glm::perspective(fov, 1.0f, near, far);
        m_perspectiveTexel = 2.0f * tanHalf / tileSize;

        if (point) {
            static const glm::vec3 dirs[6] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
            static const glm::vec3 ups[6]  = { {0,-1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}, {0,-1,0}, {0,-1,0} };
            for (int i = 0; i < 6; i++)
                setTile(i, glm::lookAt(pos, pos + dirs[i], ups[i]), projection, m_perspectiveTexel);
            m_legacyTile = 3;   // -Y: what's under the light
        }
        else {
            glm::vec3 dir = glm::length(direction) > 0.0f ? glm::normalize(direction) : glm::vec3(0.0f, -1.0f, 0.0f);
            setTile(0, glm::lookAt(pos, pos + dir, upFor(dir)), projection, m_perspectiveTexel);
            m_legacyTile = 0;
        }

        m_near = near;
        m_far = far;
    }
}

const glm::mat4& Light::getMVPMatrix( const glm::mat4 &_model, float _area) {
    if (bChange || m_shadowTiles == 0) {
        // From http://www.opengl-tutorial.org/intermediate-tutorials/tutorial-16-shadow-mapping
        _area *= 2.0;
        m_near = -_area * 2.0;
        m_far = _area * 4.0;

        layoutTiles(1, 1, 1, m_shadowResolution);
        glm::mat4 projection = glm::ortho<float>(-_area, _area, -_area, _area, m_near, m_far);
        glm::mat4 view = glm::lookAt(glm::normalize(getPosition()), glm::vec3(0.0, 0.0, 0.0), upFor(-glm::normalize(getPosition())));
        setTile(0, view, projection, _area * 2.0f / m_tiles[0].viewport.z);
        m_mvp = projection * view;
        m_legacyTile = 0;
        m_perspectiveTexel = 0.0f;
    }
    return m_mvp;
}

void Light::bindShadowMap() {
    if (m_shadowTiles == 0)
        layoutTiles(1, 1, 1, m_shadowResolution);
    glGetIntegerv(GL_VIEWPORT, m_viewport);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    m_shadowMap.bind();
    glClear(GL_DEPTH_BUFFER_BIT);
}

void Light::bindShadowMap(int _tile) {
    if (_tile <= 0 || !m_scissor) {
        bindShadowMap();
        // Slope-scaled depth offset: most of the acne goes away before the shader even looks at it
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.5f, 2.0f);
        glEnable(GL_SCISSOR_TEST);
        m_scissor = true;
    }
    const glm::ivec4& v = m_tiles[glm::clamp(_tile, 0, LIGHT_SHADOW_TILES_MAX - 1)].viewport;
    glViewport(v.x, v.y, v.z, v.w);
    glScissor(v.x, v.y, v.z, v.w);
}

void Light::unbindShadowMap() {
    if (m_scissor) {
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_POLYGON_OFFSET_FILL);
        m_scissor = false;
    }
    m_shadowMap.unbind();
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);

    glViewport(m_viewport[0], m_viewport[1], m_viewport[2], m_viewport[3]);
}

void Light::feedTo(Shader* _shader, const std::string& _prefix, bool _shadows) const {
    glm::vec3 dir = glm::length(direction) > 0.0f ? glm::normalize(direction) : glm::vec3(0.0f, -1.0f, 0.0f);

    _shader->setUniform(_prefix, getPosition());
    _shader->setUniform(_prefix + "Color", color);
    _shader->setUniform(_prefix + "Intensity", intensity);
    _shader->setUniform(_prefix + "Direction", dir);
    _shader->setUniform(_prefix + "Falloff", falloff);
    _shader->setUniform(_prefix + "Type", (int)m_lightType);
    float cosOuter = std::cos(spotAngle);
    _shader->setUniform(_prefix + "SpotCone", cosOuter, std::max(std::cos(spotAngle * (1.0f - spotBlend)), cosOuter + 1e-4f));

    if (!_shadows)
        return;

    bool ready = m_shadowMap.isAllocated() && m_shadowTiles > 0;
    _shader->setUniform(_prefix + "ShadowTiles", ready ? m_shadowTiles : 0);
    if (!ready)
        return;

    _shader->setUniform(_prefix + "Matrix", getBiasMVPMatrix());
    _shader->setUniformDepthTexture(_prefix + "ShadowMap", &m_shadowMap, _shader->textureIndex++);
    for (int i = 0; i < m_shadowTiles; i++) {
        _shader->setUniform(_prefix + "ShadowMatrix[" + toString(i) + "]", m_tiles[i].atlas);
        _shader->setUniform(_prefix + "ShadowRect[" + toString(i) + "]", m_tiles[i].rect);
    }

    glm::vec4 texel(m_perspectiveTexel);
    if (m_lightType == LIGHT_DIRECTIONAL)
        for (int i = 0; i < 4; i++)
            texel[i] = m_tiles[std::min(i, m_shadowTiles - 1)].texel;
    _shader->setUniform(_prefix + "ShadowTexel", texel);
    _shader->setUniform(_prefix + "ShadowParams", glm::vec4(m_shadowNormalBias, m_shadowDepthBias, m_shadowSoftness, 0.0f));
    _shader->setUniform(_prefix + "ShadowMapSize", glm::vec2((float)m_shadowMap.getWidth(), (float)m_shadowMap.getHeight()));
}

}
