#pragma once

#include <memory>
#include <vector>
#include <string>
#include <map>

#include "node.h"
#include "boundingBox.h"
#include "../gl/fbo.h"

namespace vera {

class Camera;
class Shader;

// LIGHT_DIRECTIONAL: parallel rays (sun). `direction` is where the light travels; for these lights the
//                    position is kept at -direction * distance so legacy shaders can use normalize(u_light).
// LIGHT_POINT:       omnidirectional light at its position (six shadow-map faces).
// LIGHT_SPOT:        cone of light at its position pointing at `direction` (see spotAngle/spotBlend).
enum LightType {
    LIGHT_DIRECTIONAL = 0, LIGHT_POINT = 1, LIGHT_SPOT = 2
};

// Maximum number of shadow-map tiles of a light (six cube faces for a point light).
const int LIGHT_SHADOW_TILES_MAX = 6;
const int LIGHT_SHADOW_CASCADES_MAX = 4;

// Light, plus its shadow map.
//
// Every light owns one depth texture (an atlas) split into tiles:
//  - directional: 1 tile fit to the scene, or 2..4 cascades fit to slices of the camera frustum;
//  - spot:        1 perspective tile covering the cone;
//  - point:       6 perspective tiles (+X, -X, +Y, -Y, +Z, -Z), laid out 3x2.
// Typical use: updateShadowMap(sceneBox, camera), then for each tile bindShadowMap(i) + render the casters
// with getShadowViewMatrix(i)/getShadowProjectionMatrix(i), then unbindShadowMap(). Shaders get the tiles
// through feedTo() (u_lightShadowMatrix[i] maps world positions to atlas uv + depth).
class Light : public Node {
public:
    Light();
    Light(glm::vec3 _dir);
    Light(glm::vec3 _pos, float _falloff);
    Light(glm::vec3 _pos, glm::vec3 _dir, float _falloff = -1.0);
    virtual ~Light();

    void                setType(LightType _type);
    void                setColor(float _r, float _g, float _b) { color = glm::vec3(_r, _g, _b); bChange = true; }
    void                setDirection(float _x, float _y, float _z) { setDirection(glm::vec3(_x, _y, _z)); }
    void                setDirection(const glm::vec3& _dir);
    void                setIntensity(float _intensity) { intensity = _intensity; bChange = true; }
    void                setFallOff(float _falloff) { falloff = _falloff; bChange = true; }
    // Spot cone: _angle is the half angle of the cone in radians, _blend the fraction of it (0..1) that fades out.
    void                setSpotAngle(float _angle, float _blend = 0.15f);

    const LightType&    getLightType() const { return m_lightType; }

    // Shadow settings (texels are of the shadow map: they scale with the resolution and the area covered)
    void                setShadowResolution(int _size);         // tile size: the shadow map, or each cascade (default 2048, 512 on Raspberry Pi). Point lights split it in 3x2 faces of half of it
    void                setShadowCascades(int _cascades);       // 1..4, directional lights only
    void                setShadowBias(float _normal, float _depth);
    void                setShadowSoftness(float _texels);       // PCF radius, 0 = hard shadows
    int                 getShadowResolution() const { return m_shadowResolution; }
    int                 getShadowCascades() const { return m_shadowCascades; }
    float               getShadowNormalBias() const { return m_shadowNormalBias; }
    float               getShadowDepthBias() const { return m_shadowDepthBias; }
    float               getShadowSoftness() const { return m_shadowSoftness; }

    // Fit the shadow tiles to the shadow casters (world space bounding box). The camera is only needed by
    // cascades (directional lights with more than one cascade).
    void                updateShadowMap(const BoundingBox& _casters, const Camera* _camera = nullptr);
    bool                needsCameraForShadows() const { return m_lightType == LIGHT_DIRECTIONAL && m_shadowCascades > 1; }

    int                 getShadowTilesTotal() const { return m_shadowTiles; }
    const glm::mat4&    getShadowViewMatrix(int _tile) const { return m_tiles[_tile].view; }
    const glm::mat4&    getShadowProjectionMatrix(int _tile) const { return m_tiles[_tile].projection; }
    const glm::mat4&    getShadowMatrix(int _tile) const { return m_tiles[_tile].atlas; }     // world -> atlas uv + depth (0..1)
    const glm::vec4&    getShadowRect(int _tile) const { return m_tiles[_tile].rect; }        // tile area in the atlas (uv offset, size)
    float               getShadowTexelSize(int _tile) const { return m_tiles[_tile].texel; }

    void                bindShadowMap();            // binds the atlas and clears it
    void                bindShadowMap(int _tile);   // binds the atlas (clearing it on tile 0) and restricts drawing to one tile
    void                unbindShadowMap();

    const Fbo*          getShadowMap() const { return &m_shadowMap; }
    float               getShadowMapNear() const { return m_near; }
    float               getShadowMapFar() const { return m_far; }

    // Upload the light uniforms (_prefix + Color, Intensity, Direction, Type, ... see UNIFORMS.md) and, when
    // _shadows is true and the shadow map exists, the shadow map and its tiles.
    void                feedTo(Shader* _shader, const std::string& _prefix = "u_light", bool _shadows = true) const;

    // Legacy single orthographic shadow map around the origin (radius _area). Returns projection * view.
    const glm::mat4&    getMVPMatrix( const glm::mat4 &_model, float _area);
    const glm::mat4&    getViewMatrix() const { return m_tiles[0].view; };
    const glm::mat4&    getProjectionMatrix() const { return m_tiles[0].projection; };
    // u_lightMatrix: world -> atlas coordinates of the tile that covers the most (the whole scene, the last cascade or the -Z face)
    const glm::mat4&    getBiasMVPMatrix() const { return m_tiles[m_legacyTile].atlas; };

    glm::vec3           color;
    glm::vec3           direction;
    float               intensity;
    float               falloff;
    float               spotAngle;      // half angle of the cone, radians
    float               spotBlend;      // 0..1 fraction of the cone that fades out

protected:
    virtual void        onPositionChanged();
    virtual void        onOrientationChanged() { bChange = true; };
    virtual void        onScaleChanged() { bChange = true; };

    void                init();
    void                layoutTiles(int _tiles, int _columns, int _rows, int _tileSize);
    void                setTile(int _tile, const glm::mat4& _view, const glm::mat4& _projection, float _texel);

    struct Tile {
        glm::mat4   view;
        glm::mat4   projection;
        glm::mat4   atlas;
        glm::vec4   rect;
        glm::ivec4  viewport;
        float       texel;
    };

    Fbo                 m_shadowMap;
    Tile                m_tiles[LIGHT_SHADOW_TILES_MAX];
    int                 m_shadowTiles;
    glm::ivec2          m_atlasRequest;         // asked size (WebGL1 rounds the real one up to a power of two)
    int                 m_legacyTile;
    glm::mat4           m_mvp;

    float               m_near;
    float               m_far;

    int                 m_shadowResolution;
    int                 m_shadowCascades;
    float               m_shadowNormalBias;
    float               m_shadowDepthBias;
    float               m_shadowSoftness;
    float               m_perspectiveTexel;     // 2 * tan(fov/2) / tile size (world texel size per unit of distance)

    LightType           m_lightType;
    
    GLint               m_viewport[4];
    bool                m_scissor;
};

typedef std::shared_ptr<Light>          LightPtr;
typedef std::shared_ptr<const Light>    LightConstPtr;
typedef std::map<std::string, Light*>   LightsMap;

}
