#pragma once

#include <string>

// Lights and shadows for scene shaders: directional, point and spot lights, with the shadow-map atlas of
// vera::Light (one tile, 2..4 cascades or six cube faces). Embedded in the default scene shader and
// available to any shader as #include "vera/lights.glsl". It declares the u_light* uniforms it uses, except
// the ones the shader already declared above the #include.
//
//  float lightShadow(vec3 position, vec3 normal)   1.0 lit .. 0.0 in shadow (world space arguments)
//  float lightSpot(vec3 toLight)                   spot cone attenuation (1.0 for other lights)
//  vec4  lightPbr(Material material)               image based + direct (shadowed) lighting, like LYGIA's pbr()
const std::string vera_lights_glsl = R"(
#ifndef VERA_LIGHTS
#define VERA_LIGHTS

#define LIGHT_TYPE_DIRECTIONAL  0
#define LIGHT_TYPE_POINT        1
#define LIGHT_TYPE_SPOT         2

uniform vec3        u_light;
uniform vec3        u_lightColor;
uniform vec3        u_lightDirection;
uniform float       u_lightIntensity;
uniform float       u_lightFalloff;
uniform int         u_lightType;
uniform vec2        u_lightSpotCone;            // cos(outer angle), cos(inner angle)

#ifdef LIGHT_SHADOWMAP
uniform sampler2D   u_lightShadowMap;
uniform mat4        u_lightShadowMatrix[6];     // world -> atlas uv + depth, one per tile
uniform vec4        u_lightShadowRect[6];       // area of each tile in the atlas (offset, size)
uniform int         u_lightShadowTiles;         // 1, 2..4 cascades or 6 cube faces; 0 = no shadow map yet
uniform vec4        u_lightShadowTexel;         // world size of a texel: per cascade, or per unit of distance (point/spot)
uniform vec4        u_lightShadowParams;        // normal bias, depth bias (texels), filter radius (texels)
uniform vec2        u_lightShadowMapSize;

#if __VERSION__ >= 130
#define LIGHT_SHADOW_SAMPLE(UV) texture(u_lightShadowMap, UV).r
#else
#define LIGHT_SHADOW_SAMPLE(UV) texture2D(u_lightShadowMap, UV).r
#endif

// Bilinear depth comparison that never reads outside the tile
float lightShadowTap(vec2 uv, float z, vec4 rect) {
    vec2 texel = 1.0 / u_lightShadowMapSize;
    vec2 lo = rect.xy + texel * 0.5;
    vec2 hi = rect.xy + rect.zw - texel * 0.5;
    vec2 st = uv * u_lightShadowMapSize - 0.5;
    vec2 f = fract(st);
    vec2 base = (floor(st) + 0.5) * texel;
    float a = step(z, LIGHT_SHADOW_SAMPLE(clamp(base, lo, hi)));
    float b = step(z, LIGHT_SHADOW_SAMPLE(clamp(base + vec2(texel.x, 0.0), lo, hi)));
    float c = step(z, LIGHT_SHADOW_SAMPLE(clamp(base + vec2(0.0, texel.y), lo, hi)));
    float d = step(z, LIGHT_SHADOW_SAMPLE(clamp(base + texel, lo, hi)));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float lightShadowFilter(vec4 coord, vec4 rect) {
    if (coord.w <= 0.0)
        return 1.0;
    vec3 p = coord.xyz / coord.w;
    // what's past the far plane can still be shadowed by what's in the map
    float z = clamp(p.z, 0.0, 1.0);
    float radius = u_lightShadowParams.z;
    if (radius <= 0.0)
        return lightShadowTap(p.xy, z, rect);

    vec2 offset = vec2(radius) / u_lightShadowMapSize;
    float sum = 0.0;
    for (int x = -1; x <= 1; x++)
        for (int y = -1; y <= 1; y++)
            sum += lightShadowTap(p.xy + vec2(float(x), float(y)) * offset, z, rect);
    return sum / 9.0;
}

bool lightShadowInside(vec4 coord, vec4 rect) {
    if (coord.w <= 0.0)
        return false;
    vec2 p = coord.xy / coord.w;
    vec2 inset = vec2(u_lightShadowParams.z + 1.0) / u_lightShadowMapSize;
    return all(greaterThanEqual(p, rect.xy + inset)) && all(lessThanEqual(p, rect.xy + rect.zw - inset));
}

float lightShadow(vec3 _position, vec3 _normal) {
    if (u_lightShadowTiles <= 0)
        return 1.0;

    vec3 toLight = -normalize(u_lightDirection);
    float dist = 1.0;
    if (u_lightType != LIGHT_TYPE_DIRECTIONAL) {
        toLight = u_light - _position;
        dist = length(toLight);
        toLight /= max(dist, 0.00001);
    }

    // Offset the lookup along the normal (more at grazing angles) and towards the light, in texels
    vec3 N = normalize(_normal);
    float NoL = dot(N, toLight);
    if (NoL < 0.0) {
        N = -N;
        NoL = -NoL;
    }
    float sinNL = sqrt(clamp(1.0 - NoL * NoL, 0.0, 1.0));
    vec3 offset = N * (u_lightShadowParams.x * sinNL) + toLight * u_lightShadowParams.y;

    if (u_lightType == LIGHT_TYPE_DIRECTIONAL) {
        // cascades go from near to far: use the first (sharpest) one that covers the point
        for (int i = 0; i < 4; i++) {
            if (i >= u_lightShadowTiles)
                break;
            vec4 coord = u_lightShadowMatrix[i] * vec4(_position + offset * u_lightShadowTexel[i], 1.0);
            if (lightShadowInside(coord, u_lightShadowRect[i]))
                return lightShadowFilter(coord, u_lightShadowRect[i]);
        }
        return 1.0;
    }

    vec3 p = _position + offset * (u_lightShadowTexel.x * dist);
    if (u_lightType == LIGHT_TYPE_SPOT)
        return lightShadowFilter(u_lightShadowMatrix[0] * vec4(p, 1.0), u_lightShadowRect[0]);

    // point light: one face of the cube per axis direction (+X, -X, +Y, -Y, +Z, -Z)
    vec3 d = p - u_light;
    vec3 a = abs(d);
    int face = 0;
    if (a.x >= a.y && a.x >= a.z)
        face = d.x > 0.0 ? 0 : 1;
    else if (a.y >= a.z)
        face = d.y > 0.0 ? 2 : 3;
    else
        face = d.z > 0.0 ? 4 : 5;

    for (int i = 0; i < 6; i++)
        if (i == face)
            return lightShadowFilter(u_lightShadowMatrix[i] * vec4(p, 1.0), u_lightShadowRect[i]);
    return 1.0;
}
#else
float lightShadow(vec3 _position, vec3 _normal) { return 1.0; }
#endif

float lightSpot(vec3 _toLight) {
    if (u_lightType != LIGHT_TYPE_SPOT)
        return 1.0;
    return smoothstep(u_lightSpotCone.x, u_lightSpotCone.y, dot(-_toLight, normalize(u_lightDirection)));
}

#include "lygia/lighting/pbr.glsl"

vec4 lightPbr(Material _mat, vec3 _normal) {
    ShadingData shadingData = shadingDataNew();
    shadingData.V = normalize(CAMERA_POSITION - _mat.position);
    shadingDataNew(_mat, shadingData);

    lightIBLEvaluate(_mat, shadingData);

    float shadow = lightShadow(_mat.position, _normal);
    if (u_lightType == LIGHT_TYPE_DIRECTIONAL) {
        LightDirectional L;
        L.direction = -normalize(u_lightDirection);
        L.color = u_lightColor;
        L.intensity = u_lightIntensity * shadow;
        lightResolve(L, _mat, shadingData);
    }
    else {
        LightPoint L;
        L.position = u_light - _mat.position;
        L.color = u_lightColor;
        L.intensity = u_lightIntensity * shadow * lightSpot(normalize(L.position));
        L.falloff = u_lightFalloff;
        lightResolve(L, _mat, shadingData);
    }

    vec4 color = vec4(0.0, 0.0, 0.0, _mat.albedo.a);
    color.rgb = shadingData.indirectDiffuse + shadingData.directDiffuse + 
                shadingData.indirectSpecular + shadingData.directSpecular + _mat.emissive;
    return color;
}

vec4 lightPbr(Material _mat) { return lightPbr(_mat, _mat.normal); }

#endif
)";
