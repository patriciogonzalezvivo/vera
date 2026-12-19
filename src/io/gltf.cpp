#include "vera/io/gltf.h"

#include <iostream>
#include <fstream>
#include <string>
#include <map>

// GsplatData / gsplatSHCoeffCount are a format-neutral payload usable even when
// SUPPORT_GSPLAT is off (the point-cloud fallback still reads splat centers);
// the Gsplat class itself is only touched under SUPPORT_GSPLAT.
#include "vera/types/gsplat.h"

#include "vera/gl/vbo.h"
#include "vera/ops/fs.h"
#include "vera/ops/pixel.h"
#include "vera/ops/string.h"

#include "stb_image.h"
#include "stb_image_write.h"

#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#include "glm/glm.hpp"
#include "glm/gtc/matrix_transform.hpp"
#include "glm/gtc/type_ptr.hpp"
#include "glm/gtx/quaternion.hpp"

#define TINYGLTF_IMPLEMENTATION
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define TINYGLTF_NOEXCEPTION
#define JSON_NOEXCEPTION
#include "tiny_gltf.h"

#define BUFFER_OFFSET(i) ((char *)NULL + (i))

namespace vera {

bool loadModel(const std::string& _filename, tinygltf::Model& _model) {
    tinygltf::TinyGLTF loader;
    std::string err;
    std::string warn;
    std::string ext = getExt(_filename);

    bool res = false;

    // assume binary glTF.
    if (ext == "glb" || ext == "GLB")
        res = loader.LoadBinaryFromFile(&_model, &err, &warn, _filename.c_str());

    // assume ascii glTF.
    else
        res = loader.LoadASCIIFromFile(&_model, &err, &warn, _filename.c_str());

    if (!warn.empty())
        std::cout << "Warn: " << warn.c_str() << std::endl;

    if (!err.empty())
        std::cout << "ERR: " << err.c_str() << std::endl;

    return res;
}

DrawMode extractMode(const tinygltf::Primitive& _primitive) {
    if (_primitive.mode == TINYGLTF_MODE_TRIANGLES)
      return TRIANGLES;
    else if (_primitive.mode == TINYGLTF_MODE_TRIANGLE_STRIP)
      return TRIANGLE_STRIP;
    else if (_primitive.mode == TINYGLTF_MODE_TRIANGLE_FAN)
      return TRIANGLE_FAN;
    else if (_primitive.mode == TINYGLTF_MODE_POINTS)
      return POINTS;
    else if (_primitive.mode == TINYGLTF_MODE_LINE)
      return LINES;
    else if (_primitive.mode == TINYGLTF_MODE_LINE_LOOP)
      return LINE_LOOP;
    
    return TRIANGLES;
}

void extractIndices(const tinygltf::Model& _model, const tinygltf::Accessor& _indexAccessor, Mesh& _mesh) {
    const tinygltf::BufferView &buffer_view = _model.bufferViews[_indexAccessor.bufferView];
    const tinygltf::Buffer &buffer = _model.buffers[buffer_view.buffer];
    const uint8_t* base = &buffer.data.at(buffer_view.byteOffset + _indexAccessor.byteOffset);

    switch (_indexAccessor.componentType) {
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT: {
            const uint32_t *p = (uint32_t*) base;
            for (size_t i = 0; i < _indexAccessor.count; ++i) {
                _mesh.addIndex( p[i] );
            }
        }; break;
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: {
            const uint16_t *p = (uint16_t*) base;
            for (size_t i = 0; i < _indexAccessor.count; ++i) {
                _mesh.addIndex( p[i] );
            }
        }; break;
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE: {
            const uint8_t *p = (uint8_t*) base;
            for (size_t i = 0; i < _indexAccessor.count; ++i) {
                _mesh.addIndex( p[i] );
            }
        }; break;
    }
}

void extractVertexData(uint32_t v_pos, const uint8_t *base, int accesor_componentType, int accesor_type, bool accesor_normalized, uint32_t byteStride, float *output, uint8_t max_num_comp) {
    float v[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    uint32_t ncomp = 1;
    switch (accesor_type) {
        case TINYGLTF_TYPE_SCALAR: ncomp = 1; break;
        case TINYGLTF_TYPE_VEC2:   ncomp = 2; break;
        case TINYGLTF_TYPE_VEC3:   ncomp = 3; break;
        case TINYGLTF_TYPE_VEC4:   ncomp = 4; break;
        default:
            assert(!"invalid type");
    }
    switch (accesor_componentType) {
        case TINYGLTF_COMPONENT_TYPE_FLOAT: {
            const float *data = (float*)(base+byteStride*v_pos);
            for (uint32_t i = 0; (i < ncomp); ++i) {
                v[i] = data[i];
            }
        }
        // TODO SUPPORT OTHER FORMATS
        break;
        default:
            assert(!"Conversion Type from float to -> ??? not implemented yet");
            break;
    }
    for (uint32_t i = 0; i < max_num_comp; ++i) {
        output[i] = v[i];
    }
}

Material* extractMaterial(const tinygltf::Model& _model, const tinygltf::Material& _material, Scene* _scene, bool _verbose) {
    std::string mat_name = toLower( toUnderscore( purifyString( _material.name ) ) );

    if (_scene->materials.find(mat_name) != _scene->materials.end())
        return _scene->materials[mat_name];
        
    int texCounter = 0;
    Material* mat = new Material(mat_name);

    mat->addDefine("MATERIAL_NAME_" + toUpper(mat->name) );
    mat->addDefine("MATERIAL_BASECOLOR", (double*)_material.pbrMetallicRoughness.baseColorFactor.data(), 4);
    if (_material.pbrMetallicRoughness.baseColorTexture.index >= 0) {
        const tinygltf::Texture &tex = _model.textures[_material.pbrMetallicRoughness.baseColorTexture.index];
        const tinygltf::Image &image = _model.images[tex.source];
        std::string name = image.name + image.uri;
        if (name.empty())
            name = mat_name + toString(texCounter++);
        name = getUniformName(name);

        if (_verbose)
            std::cout << "Loading " << mat_name << " BASECOLORMAP as " << name << std::endl;

        Image* img = new Image(&image.image.at(0), image.width, image.height, image.component);
        img->name = name;
        mat->set("diffuse", img);

        if (_scene->textures.find(name) == _scene->textures.end())
            _scene->textures[name] = new Texture(img);

        mat->addDefine("MATERIAL_BASECOLORMAP", name);
    } 
    else {
        std::vector<double> c = _material.pbrMetallicRoughness.baseColorFactor;
        mat->set("diffuse", glm::vec4(float(c[0]), float(c[1]), float(c[2]), float(c[3])));
    }

    mat->addDefine("MATERIAL_EMISSIVE", (double*)_material.emissiveFactor.data(), 3);
    if (_material.emissiveTexture.index >= 0) {
        const tinygltf::Image &image = _model.images[_model.textures[_material.emissiveTexture.index].source];
        std::string name = image.name + image.uri;
        if (name.empty())
            name = mat_name + toString(texCounter++);
        name = getUniformName(name);

        Image* img = new Image(&image.image.at(0), image.width, image.height, image.component);
        img->name = name;
        mat->set("emissive", img);

        if (_verbose)
            std::cout << "Loading " << name << "for EMISSIVEMAP as " << name << std::endl;

        if (_scene->textures.find(name) == _scene->textures.end())
            _scene->textures[name] = new Texture(img);
        
        mat->addDefine("MATERIAL_EMISSIVEMAP", name);
    }
    else {
        std::vector<double> c = _material.emissiveFactor;
        mat->set("emissive", glm::vec3(float(c[0]), float(c[1]), float(c[2])));
    }

    bool isOcclusionRoughnessMetallic = false;
    mat->addDefine("MATERIAL_ROUGHNESS", _material.pbrMetallicRoughness.roughnessFactor);
    mat->addDefine("MATERIAL_METALLIC", _material.pbrMetallicRoughness.metallicFactor);
    if (_material.pbrMetallicRoughness.metallicRoughnessTexture.index >= 0) {
        tinygltf::Texture tex = _model.textures[_material.pbrMetallicRoughness.metallicRoughnessTexture.index];
        const tinygltf::Image &image = _model.images[tex.source];
        std::string name = image.name + image.uri;
        if (name.empty())
            name = mat_name + toString(texCounter++);
        name = getUniformName(name);

        if (_verbose)
            std::cout << "Loading " << name << "for METALLICROUGHNESSMAP as " << name << std::endl;

        if (_scene->textures.find(name) == _scene->textures.end()) {
            Texture* texture = new Texture();
            texture->load(image.width, image.height, image.component, image.bits, &image.image.at(0));
            _scene->textures[name] = texture;
        }

        if (_material.occlusionTexture.index >= 0) {
            const tinygltf::Image &occlussionImage = _model.images[_model.textures[_material.occlusionTexture.index].source];
            if (image.uri != "" && image.uri == occlussionImage.uri)
                isOcclusionRoughnessMetallic = true;
        }

        if (isOcclusionRoughnessMetallic) {
            mat->addDefine("MATERIAL_OCCLUSIONROUGHNESSMETALLICMAP", name);
            if (_material.occlusionTexture.strength != 1.0)
                mat->addDefine("MATERIAL_OCCLUSIONMAP_STRENGTH", _material.occlusionTexture.strength);
        }
        else
            mat->addDefine("MATERIAL_ROUGHNESSMETALLICMAP", name);
    }

     // OCCLUSION
    if (!isOcclusionRoughnessMetallic && _material.occlusionTexture.index >= 0) {
        const tinygltf::Image &image = _model.images[_model.textures[_material.occlusionTexture.index].source];
        std::string name = image.name + image.uri;
        if (name.empty())
            name = mat_name + toString(texCounter++);
        name = getUniformName(name);

        if (_verbose)
            std::cout << "Loading " << name << "for OCCLUSIONMAP as " << name << std::endl;

        if (_scene->textures.find(name) == _scene->textures.end()) {
            Texture* texture = new Texture();
            texture->load(image.width, image.height, image.component, image.bits, &image.image.at(0));
            _scene->textures[name] = texture;
        }
        mat->addDefine("MATERIAL_OCCLUSIONMAP", name);

        if (_material.occlusionTexture.strength != 1.0)
            mat->addDefine("MATERIAL_OCCLUSIONMAP_STRENGTH", _material.occlusionTexture.strength);
    }

    // NORMALMAP
    if (_material.normalTexture.index >= 0) {
        const tinygltf::Image &image = _model.images[_model.textures[_material.normalTexture.index].source];
        std::string name = image.name + image.uri;
        if (name.empty())
            name = mat_name + toString(texCounter++);
        name = getUniformName(name);

        if (_verbose)
            std::cout << "Loading " << name << "for NORMALMAP as " << name << std::endl;

        if (_scene->textures.find(name) == _scene->textures.end()) {
            Texture* texture = new Texture();
            texture->load(image.width, image.height, image.component, image.bits, &image.image.at(0));
            _scene->textures[name] = texture;
        }
        mat->addDefine("MATERIAL_NORMALMAP", name);

        if (_material.normalTexture.scale != 1.0)
            mat->addDefine("MATERIAL_NORMALMAP_SCALE", glm::vec3(_material.normalTexture.scale, _material.normalTexture.scale, 1.0));
    }

    return mat;
}

// Spherical-harmonics degree-0 constant (matches Gsplat's PLY reader), used to
// turn an SH DC coefficient into a base RGB color.
static constexpr float GLTF_SH_C0 = 0.28209479177387814f;

// Reads a glTF accessor into a flat float array (accessor.count * ncomp),
// converting component type and applying glTF normalization for integer types.
// Covers every component type KHR_gaussian_splatting permits for splat
// attributes (float, plus (un)signed byte/short, normalized or raw).
static std::vector<float> readAccessorFloats(const tinygltf::Model& _model, int _accessorIndex, int& _outNComp) {
    std::vector<float> out;
    _outNComp = 0;
    if (_accessorIndex < 0 || _accessorIndex >= (int)_model.accessors.size())
        return out;

    const tinygltf::Accessor& acc = _model.accessors[_accessorIndex];
    if (acc.bufferView < 0 || acc.bufferView >= (int)_model.bufferViews.size())
        return out;

    const tinygltf::BufferView& bv = _model.bufferViews[acc.bufferView];
    if (bv.buffer < 0 || bv.buffer >= (int)_model.buffers.size())
        return out;
    const tinygltf::Buffer& buf = _model.buffers[bv.buffer];

    int ncomp = tinygltf::GetNumComponentsInType(acc.type);
    if (ncomp <= 0)
        return out;
    _outNComp = ncomp;

    int compSize = tinygltf::GetComponentSizeInBytes(acc.componentType);
    int stride = acc.ByteStride(bv);
    if (stride <= 0)
        stride = ncomp * compSize;

    // Guard against a truncated/overrun buffer view (defensive, per the TODO).
    size_t needed = bv.byteOffset + acc.byteOffset + (acc.count > 0 ? (acc.count - 1) * (size_t)stride + ncomp * (size_t)compSize : 0);
    if (acc.count == 0 || needed > buf.data.size())
        return out;

    const uint8_t* base = buf.data.data() + bv.byteOffset + acc.byteOffset;
    out.resize(acc.count * ncomp);
    for (size_t i = 0; i < acc.count; i++) {
        const uint8_t* p = base + i * (size_t)stride;
        for (int c = 0; c < ncomp; c++) {
            const uint8_t* e = p + c * (size_t)compSize;
            float v = 0.0f;
            switch (acc.componentType) {
                case TINYGLTF_COMPONENT_TYPE_FLOAT: {
                    float f; std::memcpy(&f, e, sizeof(float)); v = f;
                } break;
                case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE: {
                    uint8_t x = *e; v = acc.normalized ? x / 255.0f : (float)x;
                } break;
                case TINYGLTF_COMPONENT_TYPE_BYTE: {
                    int8_t x; std::memcpy(&x, e, 1); v = acc.normalized ? std::max(x / 127.0f, -1.0f) : (float)x;
                } break;
                case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: {
                    uint16_t x; std::memcpy(&x, e, 2); v = acc.normalized ? x / 65535.0f : (float)x;
                } break;
                case TINYGLTF_COMPONENT_TYPE_SHORT: {
                    int16_t x; std::memcpy(&x, e, 2); v = acc.normalized ? std::max(x / 32767.0f, -1.0f) : (float)x;
                } break;
                case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT: {
                    uint32_t x; std::memcpy(&x, e, 4); v = (float)x;
                } break;
                default: v = 0.0f; break;
            }
            out[i * ncomp + c] = v;
        }
    }
    return out;
}

// First matching attribute index among a set of candidate semantic names, or -1.
static int findSplatAttrib(const tinygltf::Primitive& _primitive, std::initializer_list<const char*> _names) {
    for (const char* n : _names) {
        std::map<std::string, int>::const_iterator it = _primitive.attributes.find(n);
        if (it != _primitive.attributes.end())
            return it->second;
    }
    return -1;
}

// Classifies a primitive as a Gaussian splat: either it carries the ratified
// KHR_gaussian_splatting extension object, a KHR-namespaced attribute, or the
// older exporter convention (_SCALE / _ROTATION / _OPACITY). Parsed manually
// and defensively -- tinygltf has no semantic understanding of these.
static bool primitiveIsGaussianSplat(const tinygltf::Primitive& _primitive) {
    if (_primitive.extensions.find("KHR_gaussian_splatting") != _primitive.extensions.end())
        return true;
    for (std::map<std::string, int>::const_iterator it = _primitive.attributes.begin(); it != _primitive.attributes.end(); ++it) {
        const std::string& k = it->first;
        if (k.rfind("KHR_gaussian_splatting:", 0) == 0)
            return true;
        if (k == "_SCALE" || k == "_ROTATION" || k == "_OPACITY")
            return true;
    }
    return false;
}

// Decodes a splat primitive into a format-neutral GsplatData (positions/scales/
// rotations in the file's own frame; the node transform + frame are applied by
// Gsplat::set()). Colors come from the degree-0 SH DC term (or COLOR_0) and
// OPACITY; higher-order SH (degree 1..3) is captured for view-dependent color
// (Phase 2). Returns false only if positions can't be read.
static bool readSplatPrimitive(const tinygltf::Model& _model, const tinygltf::Primitive& _primitive, GsplatData& _data) {
    int posIdx = findSplatAttrib(_primitive, {"POSITION"});
    int nc = 0;
    std::vector<float> pos = readAccessorFloats(_model, posIdx, nc);
    if (pos.empty() || nc < 3)
        return false;
    size_t n = pos.size() / nc;

    _data.positions.resize(n);
    for (size_t i = 0; i < n; i++)
        _data.positions[i] = glm::vec3(pos[i * nc + 0], pos[i * nc + 1], pos[i * nc + 2]);

    // SCALE (linear per-axis spread; KHR stores it directly, unlike the log
    // scale in a 3DGS .ply).
    int scaleIdx = findSplatAttrib(_primitive, {"KHR_gaussian_splatting:SCALE", "_SCALE"});
    int sc_nc = 0;
    std::vector<float> sc = readAccessorFloats(_model, scaleIdx, sc_nc);
    if (sc.size() == n * (size_t)sc_nc && sc_nc >= 3) {
        _data.scales.resize(n);
        for (size_t i = 0; i < n; i++)
            _data.scales[i] = glm::vec3(sc[i * sc_nc + 0], sc[i * sc_nc + 1], sc[i * sc_nc + 2]);
    }

    // ROTATION (unit quaternion, glTF component order x,y,z,w).
    int rotIdx = findSplatAttrib(_primitive, {"KHR_gaussian_splatting:ROTATION", "_ROTATION"});
    int rot_nc = 0;
    std::vector<float> ro = readAccessorFloats(_model, rotIdx, rot_nc);
    if (ro.size() == n * (size_t)rot_nc && rot_nc >= 4) {
        _data.rotations.resize(n);
        for (size_t i = 0; i < n; i++) {
            float x = ro[i * rot_nc + 0], y = ro[i * rot_nc + 1], z = ro[i * rot_nc + 2], w = ro[i * rot_nc + 3];
            _data.rotations[i] = glm::normalize(glm::quat(w, x, y, z)); // glm quat is (w,x,y,z)
        }
    }

    // Base color: degree-0 SH DC term, else COLOR_0, else white.
    _data.colors.assign(n, glm::u8vec4(255));
    int shDCIdx = findSplatAttrib(_primitive, {"KHR_gaussian_splatting:SH_DEGREE_0_COEF_0"});
    int col0Idx = findSplatAttrib(_primitive, {"COLOR_0"});
    if (shDCIdx >= 0) {
        int cc = 0;
        std::vector<float> dc = readAccessorFloats(_model, shDCIdx, cc);
        if (dc.size() == n * (size_t)cc && cc >= 3)
            for (size_t i = 0; i < n; i++) {
                _data.colors[i].r = (uint8_t)glm::clamp((0.5f + GLTF_SH_C0 * dc[i * cc + 0]) * 255.0f, 0.0f, 255.0f);
                _data.colors[i].g = (uint8_t)glm::clamp((0.5f + GLTF_SH_C0 * dc[i * cc + 1]) * 255.0f, 0.0f, 255.0f);
                _data.colors[i].b = (uint8_t)glm::clamp((0.5f + GLTF_SH_C0 * dc[i * cc + 2]) * 255.0f, 0.0f, 255.0f);
            }
    }
    else if (col0Idx >= 0) {
        int cc = 0;
        std::vector<float> col = readAccessorFloats(_model, col0Idx, cc);
        if (col.size() == n * (size_t)cc && cc >= 3)
            for (size_t i = 0; i < n; i++) {
                _data.colors[i].r = (uint8_t)glm::clamp(col[i * cc + 0] * 255.0f, 0.0f, 255.0f);
                _data.colors[i].g = (uint8_t)glm::clamp(col[i * cc + 1] * 255.0f, 0.0f, 255.0f);
                _data.colors[i].b = (uint8_t)glm::clamp(col[i * cc + 2] * 255.0f, 0.0f, 255.0f);
                if (cc >= 4)
                    _data.colors[i].a = (uint8_t)glm::clamp(col[i * cc + 3] * 255.0f, 0.0f, 255.0f);
            }
    }

    // OPACITY (KHR: linear 0..1) overrides alpha when present.
    int opIdx = findSplatAttrib(_primitive, {"KHR_gaussian_splatting:OPACITY", "_OPACITY"});
    int op_nc = 0;
    std::vector<float> op = readAccessorFloats(_model, opIdx, op_nc);
    if (op.size() == n && op_nc == 1)
        for (size_t i = 0; i < n; i++)
            _data.colors[i].a = (uint8_t)glm::clamp(op[i] * 255.0f, 0.0f, 255.0f);

    // Higher-order SH (Phase 2): highest contiguous degree present (1..3), each
    // coefficient a VEC3 (RGB). Flattened degree-major: sh[i*total + c].
    int shDegree = 0;
    for (int d = 1; d <= 3; d++) {
        int coeffs = 2 * d + 1;
        bool all = true;
        for (int k = 0; k < coeffs && all; k++) {
            std::string nm = "KHR_gaussian_splatting:SH_DEGREE_" + toString(d) + "_COEF_" + toString(k);
            if (_primitive.attributes.find(nm) == _primitive.attributes.end())
                all = false;
        }
        if (all) shDegree = d;
        else break;
    }
    if (shDegree > 0) {
        int total = gsplatSHCoeffCount(shDegree);
        _data.sh.assign(n * (size_t)total, glm::vec3(0.0f));
        int outC = 0;
        bool ok = true;
        for (int d = 1; d <= shDegree && ok; d++) {
            int coeffs = 2 * d + 1;
            for (int k = 0; k < coeffs; k++, outC++) {
                std::string nm = "KHR_gaussian_splatting:SH_DEGREE_" + toString(d) + "_COEF_" + toString(k);
                int cc = 0;
                std::vector<float> v = readAccessorFloats(_model, _primitive.attributes.at(nm), cc);
                if (v.size() != n * (size_t)cc || cc < 3) { ok = false; break; }
                for (size_t i = 0; i < n; i++)
                    _data.sh[i * total + outC] = glm::vec3(v[i * cc + 0], v[i * cc + 1], v[i * cc + 2]);
            }
        }
        if (ok) _data.shDegree = shDegree;
        else { _data.sh.clear(); _data.shDegree = 0; }
    }

    return true;
}

void extractMesh(const tinygltf::Model& _model, const tinygltf::Mesh& _mesh, glm::mat4 _matrix, Scene* _scene, bool _verbose, const std::string& _prefix) {
    if (_verbose)
        std::cout << "  Parsing Mesh " << _mesh.name << std::endl;

    glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(_matrix)));

    for (size_t i = 0; i < _mesh.primitives.size(); ++i) {
        if (_verbose)
            std::cout << "   primitive " << i + 1 << "/" << _mesh.primitives.size() << std::endl;

        const tinygltf::Primitive &primitive = _mesh.primitives[i];

        // Unique per-primitive key. A single glTF mesh can hold several
        // primitives (potentially of different types -- mesh + points + splat),
        // which would collide when keyed by mesh name alone. Only suffix when
        // there's more than one primitive, to keep existing single-primitive
        // names stable.
        std::string base = _prefix.empty() ? _mesh.name : _prefix + "_" + _mesh.name;
        std::string key = (_mesh.primitives.size() > 1) ? base + "_p" + toString(i) : base;

        // Gaussian-splat primitive? Route it to a Gsplat model; if splats aren't
        // compiled in (SUPPORT_GSPLAT) or the data can't be built, fall back to
        // rendering the splat centers as a colored POINTS cloud.
        if (primitiveIsGaussianSplat(primitive)) {
            GsplatData sdata;
            bool ok = readSplatPrimitive(_model, primitive, sdata);
#ifdef SUPPORT_GSPLAT
            if (ok) {
                Gsplat* gsplat = new Gsplat();
                // glTF is Y-up: no COLMAP flip; the node's world matrix places
                // the splats (baked in, like mesh verts get _matrix * pos).
                if (gsplat->set(sdata, _matrix, GSPLAT_FRAME_GLTF)) {
                    _scene->models[key] = new Model(key, gsplat);
                    if (_verbose)
                        std::cout << "    . splat primitive -> Gsplat '" << key << "' ("
                                  << gsplat->count() << " splats, SH degree " << sdata.shDegree << ")" << std::endl;
                    continue;
                }
                delete gsplat;
            }
#endif
            if (ok) {
                Mesh pc;
                pc.setDrawMode(POINTS);
                for (size_t v = 0; v < sdata.positions.size(); v++) {
                    pc.addVertex( glm::vec3(_matrix * glm::vec4(sdata.positions[v], 1.0f)) );
                    const glm::u8vec4& c = sdata.colors[v];
                    pc.addColor( glm::vec4(c.r, c.g, c.b, c.a) / 255.0f );
                }
                if (_scene->materials.find("default") == _scene->materials.end())
                    _scene->materials["default"] = new Material("default");
                _scene->models[key] = new Model(key, pc, _scene->materials["default"]);
                if (_verbose)
                    std::cout << "    . splat primitive -> POINTS fallback '" << key << "' ("
                              << pc.getVertices().size() << " points)" << std::endl;
                continue;
            }
            // Couldn't read positions -- fall through to the generic mesh path.
        }

        Mesh mesh;
        if (primitive.indices >= 0)
            extractIndices(_model, _model.accessors[primitive.indices], mesh);
        mesh.setDrawMode(extractMode(primitive));

        // Extract Vertex Data
        for (auto &attrib : primitive.attributes) {
            const tinygltf::Accessor &accessor = _model.accessors[attrib.second];
            const tinygltf::BufferView &bufferView = _model.bufferViews[accessor.bufferView];
            const tinygltf::Buffer &buffer = _model.buffers[bufferView.buffer];
            int byteStride = accessor.ByteStride(bufferView);

            if (attrib.first.compare("POSITION") == 0)  {
                for (size_t v = 0; v < accessor.count; v++) {
                    glm::vec4 pos = glm::vec4(1.0);
                    extractVertexData(v, &buffer.data.at(bufferView.byteOffset + accessor.byteOffset), accessor.componentType, accessor.type, accessor.normalized, byteStride, &pos[0], 3);
                    mesh.addVertex( glm::vec3(_matrix * pos) );
                }
            }

            else if (attrib.first.compare("COLOR_0") == 0)  {
                for (size_t v = 0; v < accessor.count; v++) {
                    glm::vec4 col = glm::vec4(1.0f);
                    extractVertexData(v, &buffer.data.at(bufferView.byteOffset + accessor.byteOffset), accessor.componentType, accessor.type, accessor.normalized, byteStride, &col[0], 4);
                    mesh.addColor(col);
                }
            }

            else if (attrib.first.compare("NORMAL") == 0)  {
                for (size_t v = 0; v < accessor.count; v++) {
                    glm::vec3 nor;
                    extractVertexData(v, &buffer.data.at(bufferView.byteOffset + accessor.byteOffset), accessor.componentType, accessor.type, accessor.normalized, byteStride, &nor[0], 3);
                    mesh.addNormal( normalize(normalMatrix * nor) );
                }
            }

            else if (attrib.first.compare("TEXCOORD_0") == 0)  {
                for (size_t v = 0; v < accessor.count; v++) {
                    glm::vec2 uv;
                    extractVertexData(v, &buffer.data.at(bufferView.byteOffset + accessor.byteOffset), accessor.componentType, accessor.type, accessor.normalized, byteStride, &uv[0], 2);
                    mesh.addTexCoord(uv);
                }
            }

            else if (attrib.first.compare("TANGENT") == 0)  {
                for (size_t v = 0; v < accessor.count; v++) {
                    glm::vec4 tan;
                    extractVertexData(v, &buffer.data.at(bufferView.byteOffset + accessor.byteOffset), accessor.componentType, accessor.type, accessor.normalized, byteStride, &tan[0], 4);
                    mesh.addTangent(tan);
                }
            }

            else {
                std::cout << " " << std::endl;
                std::cout << "Attribute: " << attrib.first << std::endl;
                std::cout << "  type        :" << accessor.type << std::endl;
                std::cout << "  component   :" << accessor.componentType << std::endl;
                std::cout << "  normalize   :" << accessor.normalized << std::endl;
                std::cout << "  bufferView  :" << accessor.bufferView << std::endl;
                std::cout << "  byteOffset  :" << accessor.byteOffset << std::endl;
                std::cout << "  count       :" << accessor.count << std::endl;
                std::cout << "  byteStride  :" << byteStride << std::endl;
                std::cout << " "<< std::endl;
            }
        }

        if (_verbose) {
            std::cout << "    vertices = " << mesh.getVertices().size() << std::endl;
            std::cout << "    colors   = " << mesh.getColors().size() << std::endl;
            std::cout << "    normals  = " << mesh.getNormals().size() << std::endl;
            std::cout << "    uvs      = " << mesh.getTexCoords().size() << std::endl;
            std::cout << "    indices  = " << mesh.getIndices().size() << std::endl;

            if (mesh.getDrawMode() == GL_TRIANGLES) {
                std::cout << "    triang.  = " << mesh.getIndices().size()/3 << std::endl;
            }
            else if (mesh.getDrawMode() == GL_LINES ) {
                std::cout << "    lines    = " << mesh.getIndices().size()/2 << std::endl;
            }
        }

        if ( !mesh.haveNormals() )
            if ( mesh.computeNormals() )
                if ( _verbose )
                    std::cout << "    . Compute normals" << std::endl;

        if ( mesh.computeTangents() )
            if ( _verbose )
                std::cout << "    . Compute tangents" << std::endl;

        // A primitive without an assigned material has material index -1;
        // indexing _model.materials with it is out of bounds (crash). Fall
        // back to a shared "default" material in that case.
        Material* mat = nullptr;
        if (primitive.material >= 0 && primitive.material < (int)_model.materials.size())
            mat = extractMaterial( _model, _model.materials[primitive.material], _scene, _verbose );
        else {
            if (_scene->materials.find("default") == _scene->materials.end())
                _scene->materials["default"] = new Material("default");
            mat = _scene->materials["default"];
        }

        // Namespace by prefix (several glTFs coexisting) + per-primitive suffix
        // (computed as `key` above).
        _scene->models[key] = new Model(key, mesh, mat);
    }
};

// Copy a glTF KHR_lights_punctual light's parameters (placed at a node's world
// transform) into a vera::Light.
void applyGltfLight(Light* _light, const tinygltf::Light& _l, const glm::mat4& _matrix) {
    // A glTF light shines down its node's local -Z; its position is the node's
    // world translation.
    if (_l.type == "directional")   _light->setType(LIGHT_DIRECTIONAL);
    else if (_l.type == "spot")     _light->setType(LIGHT_SPOT);
    else                            _light->setType(LIGHT_POINT); // "point"

    _light->setPosition( glm::vec3(_matrix[3]) );
    _light->setDirection( glm::mat3(_matrix) * glm::vec3(0.0f, 0.0f, -1.0f) );

    if (_l.type == "spot") {
        float outer = (float)_l.spot.outerConeAngle;
        float inner = glm::clamp((float)_l.spot.innerConeAngle, 0.0f, outer);
        _light->setSpotAngle(outer, outer > 0.0f ? 1.0f - inner / outer : 0.0f);
    }

    if (_l.color.size() == 3)
        _light->color = glm::vec3((float)_l.color[0], (float)_l.color[1], (float)_l.color[2]);

    // NOTE: glTF KHR_lights_punctual intensities are physical units (candela
    // for point/spot, lux for directional), routinely in the tens to thousands.
    // glslViewer's default shading treats u_lightIntensity as a ~1.0 multiplier,
    // so copying the raw value blows the scene out. Keep the viewer's neutral
    // default intensity instead (position/direction/color/type still come from
    // the glTF). A physically-based intensity mapping would need a calibrated
    // exposure pipeline that the default shaders don't have.
    if (_l.range > 0.0)
        _light->falloff = (float)_l.range;
}

// Bring a glTF light into the scene. The FIRST glTF light is transferred INTO
// the built-in "default" light (reusing that object) rather than replacing it,
// so all the code that references lights["default"] keeps working and it still
// maps to u_light. Subsequent lights are added as "light1", "light2", ...
// (-> u_light1, u_light2 in Uniforms::feedTo). _counter tracks how many glTF
// lights have been seen so far across the (recursive) node traversal.
void extractLight(const tinygltf::Light& _l, const glm::mat4& _matrix, Scene* _scene, bool _verbose, int& _counter) {
    Light* light = nullptr;
    std::string name;

    if (_counter == 0) {
        name = "default";
        LightsMap::iterator it = _scene->lights.find("default");
        if (it != _scene->lights.end() && it->second != nullptr)
            light = it->second;                 // reuse the built-in default
        else {
            light = new Light();
            _scene->lights["default"] = light;
        }
    }
    else {
        name = "light" + toString(_counter);
        light = new Light();
        _scene->lights[name] = light;
    }

    applyGltfLight(light, _l, _matrix);
    _scene->setHaveLights(true);                // scene provides its own lighting
    _counter++;

    if (_verbose)
        std::cout << "// glTF light '" << _l.name << "' (" << _l.type << ") added as u_"
                  << (name == "default" ? "light" : name) << std::endl;
}

// bind models
void extractNodes(const tinygltf::Model& _model, const tinygltf::Node& _node, glm::mat4 _matrix, Scene* _scene, bool _verbose, const std::string& _prefix, int& _lightCounter) {
    if (_verbose)
        std::cout << "Entering node " << _node.name << std::endl;

    glm::mat4 R = glm::mat4(1.0f);
    glm::mat4 S = glm::mat4(1.0f);
    glm::mat4 T = glm::mat4(1.0f);

    if (_node.rotation.size() == 4) {
        glm::quat q = glm::make_quat(_node.rotation.data());
        R = glm::toMat4( q );
    }

    if (_node.scale.size() == 3)
        S = glm::scale( glm::make_vec3(_node.scale.data()) );

    if (_node.translation.size() == 3)
        T = glm::translate( glm::make_vec3(_node.translation.data()) );

    glm::mat4 localMatrix = T * R * S; 

    if (_node.matrix.size() == 16)
        localMatrix = glm::make_mat4x4(_node.matrix.data());

    _matrix = _matrix * localMatrix;

    if (_node.mesh >= 0)
        extractMesh(_model, _model.meshes[ _node.mesh ], _matrix, _scene, _verbose, _prefix);

    // KHR_lights_punctual: a node points at a light via its extensions map
    // (tinygltf has no dedicated Node::light field).
    {
        tinygltf::ExtensionMap::const_iterator extIt = _node.extensions.find("KHR_lights_punctual");
        if (extIt != _node.extensions.end() && extIt->second.Has("light")) {
            int lightIdx = (int)extIt->second.Get("light").GetNumberAsInt();
            if (lightIdx >= 0 && lightIdx < (int)_model.lights.size())
                extractLight(_model.lights[lightIdx], _matrix, _scene, _verbose, _lightCounter);
        }
    }

    if (_node.camera >= 0)
        if (_verbose)
            std::cout << "  w camera" << std::endl;
        // TODO extract camera
    
    for (size_t i = 0; i < _node.children.size(); i++) {
        extractNodes(_model, _model.nodes[ _node.children[i] ], _matrix, _scene, _verbose, _prefix, _lightCounter);
    }
};

bool loadGLTF( const std::string& _filename, Scene* _scene, bool _verbose, const std::string& _prefix) {
    tinygltf::Model model;

    if ( !loadModel(_filename, model) ) {
        std::cout << "Failed to load .glTF : " << _filename << std::endl;
        return false;
    }

    // Shared across the whole (recursive) node traversal so the first glTF light
    // becomes the "default"/u_light and the rest become u_light1, u_light2, ...
    int lightCounter = 0;

    const tinygltf::Scene &scene = model.scenes[model.defaultScene];
    for (size_t i = 0; i < scene.nodes.size(); ++i)
        extractNodes(model, model.nodes[scene.nodes[i]], glm::mat4(1.0), _scene, _verbose, _prefix, lightCounter);

    return true;
}

}
