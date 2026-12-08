#pragma once

#include "node.h"
#include "boundingBox.h"

#include <map>
#include <vector>

// Camera — view + projection transform, inherits position/orientation from Node.
// ProjectionType selects the projection mode:
//   ORTHO                      — orthographic (no perspective foreshortening).
//   PERSPECTIVE                — standard pinhole perspective.
//   PERSPECTIVE_VIRTUAL_OFFSET — laterally-shifted perspective used by the
//                                Looking Glass HoloPlay multi-view display.
//   CUSTOM                     — matrix supplied by the caller.
//
// Physical camera parameters (aperture, shutterSpeed, sensitivity) are
// converted to an EV100 exposure value consumed by physically-based shaders.

namespace vera {

enum ProjectionType {
    ORTHO, 
    PERSPECTIVE,
    PERSPECTIVE_VIRTUAL_OFFSET,
    CUSTOM
};

class Camera: public Node {
public:
    Camera();
    virtual ~Camera();

    virtual void        setProjection(ProjectionType cam_mode);
    virtual void        setProjection(const glm::mat4& _M );
    virtual void        setProjection(  float x1, float y1, float z1, float w1,
                                        float x2, float y2, float z2, float w2,
                                        float x3, float y3, float z3, float w3,
                                        float x4, float y4, float z4, float w4) {
                            setProjection(glm::mat4(x1, y1, z1, w1, x2, y2, z2, w2, x3, y3, z3, w3, x4, y4, z4, w4));
                        }

    /// Vertical field of view in radians. On a CUSTOM perspective projection it rescales the
    /// focal lengths and keeps the principal point.
    virtual void        setFOV(double _fov);
    virtual void        setAspect(float _aspect) { m_aspect = _aspect; }
    virtual void        setViewport(int _width, int _height);
    virtual void        setViewport(glm::vec4 _viewport);
    virtual void        setClipping(double _near_clip_distance, double _far_clip_distance);

    // Locks this camera's displayed aspect ratio (width/height) to a fixed
    // value -- e.g. a COLMAP-derived CUSTOM projection whose matrix already
    // bakes in the source image's aspect. Once set, setViewport(w,h) covers
    // the viewport with a centered rectangle matching this aspect (cropping
    // whichever axis overflows) instead of stretching the projection to fill
    // an arbitrarily-shaped viewport. 0 (the default) disables this and uses
    // the raw viewport aspect as-is. Immediately re-derives the viewport
    // rectangle for the current window size, since callers that clone one
    // camera's locked aspect onto another (camera selection, transitions)
    // otherwise leave that other camera's crop rectangle stale until the
    // next resize.
    virtual void        setLockedAspect(float _aspect);
    virtual float        getLockedAspect() const { return m_lockedAspect; }

    virtual void        setVirtualOffset(float _scale, int _currentViewIndex, int _totalViews, float aspect = 1.0f);

    virtual void        setExposure(float _aperture, float _shutterSpeed, float _sensitivity);

    virtual glm::vec3   worldToCamera(const glm::vec3* _world, glm::mat4* _model = nullptr) const;
    virtual glm::vec3   worldToCamera(const glm::vec3& _world, glm::mat4* _model = nullptr) const;
    virtual glm::vec3   worldToScreen(const glm::vec3* _world, glm::mat4* _model = nullptr) const;
    virtual glm::vec3   worldToScreen(const glm::vec3& _world, glm::mat4* _model = nullptr) const;
    virtual BoundingBox worldToScreen(const BoundingBox& _bbox, glm::mat4* _model = nullptr) const;

    //Getting Functions
    virtual const ProjectionType&   getProjectionType() const { return m_projectionType;};

    /// Vertical field of view in radians (derived from the matrix for CUSTOM perspective projections).
    virtual float               getFOV() const;
    virtual const float         getAspect() const { return m_aspect; }
    virtual const float         getFarClip() const { return m_farClip; }
    virtual const float         getNearClip() const { return m_nearClip; }

    virtual const float         getEv100() const { return m_ev100; }
    virtual const double        getExposure() const { return m_exposure; }
    virtual const float         getAperture() const { return m_aperture; }          //! returns this camera's aperture in f-stops
    virtual const float         getShutterSpeed() const { return m_shutterSpeed; }  //! returns this camera's shutter speed in seconds
    virtual const float         getSensitivity() const { return m_sensitivity; }    //! returns this camera's sensitivity in ISO
    
    virtual const glm::vec3&    getPosition() const;
    virtual const glm::mat4&    getViewMatrix() const;
    virtual const glm::mat3&    getNormalMatrix() const { return m_normalMatrix; }
    virtual const glm::mat4&    getInverseViewMatrix() const { return m_inverseViewMatrix; }
    virtual const glm::mat4&    getProjectionMatrix() const { return m_projectionMatrix; }
    virtual const glm::mat4&    getProjectionViewMatrix() const { return m_projectionViewMatrix; }
    virtual const glm::mat4&    getInverseProjectionMatrix() const { return m_inverseProjectionMatrix; }

    virtual glm::ivec4          getViewport() const;

    // Camera Controls
    virtual void                setTarget(glm::vec3 _target);
    virtual const glm::vec3&    getTarget() const { return m_target; }

    // Sets the orbit pivot without reorienting the camera (setTarget() calls
    // lookAt(), which rebuilds orientation from (target, worldUp) -- fine
    // when worldUp matches this exact camera's own roll, but a single
    // worldUp is at best an average across a set of loaded cameras, so this
    // would quietly re-roll any camera whose real roll differs from that
    // average. Use this to set up an orbit pivot while preserving the
    // camera's true, as-loaded orientation until it actually orbits (which
    // inherently can't preserve arbitrary roll -- orbit()/lookAt() reconstruct
    // orientation from (target, distance, azimuth, elevation, worldUp), a
    // 5-DOF parameterization of a 6-DOF pose).
    virtual void                setOrbitTarget(const glm::vec3& _target) { m_target = _target; bChange = true; }
    virtual float               getDistance() const { return glm::length(m_position + m_target); }

    virtual void                move(float right, float up, float forward); // move both camera and target in camera's local space
    virtual void                moveTarget(float x, float y); // move target in camera's local space (screen-relative)
    virtual void                moveTarget(const glm::vec3& delta) { setTarget(m_target + delta); } // move target in world space
    virtual void                orbit(float _azimuth, float _elevation, float _distance);

    // Reference "up" direction orbit()/lookAt() rotate around. Defaults to
    // world +Y, correct for ordinary Y-up scenes. A scene loaded from an
    // arbitrary-gauge COLMAP reconstruction has no guaranteed relationship
    // between its world axes and "up" -- set this to that scene's actual
    // up direction (e.g. the average up vector of its loaded cameras) so
    // mouse-orbit interaction doesn't roll the view as soon as it's touched.
    virtual void                setWorldUp(const glm::vec3& _up) { m_worldUp = glm::length(_up) > 0.0001f ? glm::normalize(_up) : glm::vec3(0.0f, 1.0f, 0.0f); }
    virtual const glm::vec3&    getWorldUp() const { return m_worldUp; }

    // Derives azimuth/elevation (matching orbit()'s parameterization and
    // current getWorldUp()) from this camera's current position/target, so
    // callers can resume orbiting from wherever the camera currently is
    // without assuming world +Y is up.
    virtual void                getOrbitAngles(float& _azimuth, float& _elevation) const;

    virtual void                begin();
    virtual void                end();


    bool                        bFlipped = false;
protected:
    virtual void        onPositionChanged();
    virtual void        onOrientationChanged();
    virtual void        onScaleChanged();

    virtual void        updateCameraSettings();
    virtual void        updateProjectionViewMatrix();

private:
    // Orthonormal basis for the azimuth=0/elevation=0 orbit reference frame:
    // _up is m_worldUp itself; _right/_forward complete a right-handed basis
    // matching the world-+Y-up case exactly when m_worldUp is (0,1,0).
    void                getOrbitBasis(glm::vec3& _right, glm::vec3& _up, glm::vec3& _forward) const;


    glm::mat4   m_viewMatrix;
    glm::mat4   m_inverseViewMatrix;
    
    glm::mat3   m_normalMatrix;
    
    glm::mat4   m_projectionMatrix;
    glm::mat4   m_projectionViewMatrix;
    glm::mat4   m_inverseProjectionMatrix;

    glm::ivec4  m_viewport;
    glm::ivec4  m_viewport_old;
    
    glm::vec3   m_position_offset;

    glm::vec3   m_target;
    glm::vec3   m_worldUp = glm::vec3(0.0f, 1.0f, 0.0f);

    float       m_aspect;
    float       m_lockedAspect = 0.0f;
    float       m_fov;
    float       m_nearClip;
    float       m_farClip;

    double      m_exposure; 
    float       m_ev100;
    float       m_aperture;
    float       m_shutterSpeed;
    float       m_sensitivity;

    ProjectionType m_projectionType;
};

typedef std::shared_ptr<Camera>         CameraPtr;
typedef std::shared_ptr<const Camera>   CameraConstPtr;
typedef std::map<std::string, Camera*>  CamerasMap;

}