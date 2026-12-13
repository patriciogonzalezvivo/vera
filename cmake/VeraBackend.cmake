# Chooses the window/GL backend on Linux/BSD. Preference order:
#   1. Wayland (X11 is kept as a runtime fallback when its headers are installed too: GLFW picks
#      Wayland first and falls back to X11 inside an X11 session)
#   2. X11 only
#   3. No desktop libraries on a Raspberry Pi: DRM/Broadcom console driver (NO_X11)
#
# Override with -DVERA_BACKEND=wayland|x11|drm (default: auto). The older switches still work:
#   -DWAYLAND=ON  = wayland only (no X11 backend);  -DNO_X11=ON / -DFORCE_DRM=ON = drm
#
# Results: GLFW_BUILD_WAYLAND / GLFW_BUILD_X11 (cache) and NO_X11 (cache, only for drm).

set(VERA_BACKEND "auto" CACHE STRING "Window backend: auto, wayland, x11 or drm")
set_property(CACHE VERA_BACKEND PROPERTY STRINGS auto wayland x11 drm)

if (UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    if (NO_X11 OR FORCE_DRM)
        set(_vera_backend drm)
    elseif (WAYLAND)
        set(_vera_backend wayland)
    else()
        set(_vera_backend ${VERA_BACKEND})
    endif()

    find_package(PkgConfig QUIET)
    set(_vera_has_wayland FALSE)
    set(_vera_has_x11 FALSE)
    if (PkgConfig_FOUND)
        find_program(WAYLAND_SCANNER_EXECUTABLE NAMES wayland-scanner)
        pkg_check_modules(_VERA_WL QUIET wayland-client wayland-cursor wayland-egl xkbcommon)
        if (WAYLAND_SCANNER_EXECUTABLE AND _VERA_WL_FOUND)
            set(_vera_has_wayland TRUE)
        endif()
        pkg_check_modules(_VERA_X11 QUIET x11 xrandr xinerama xcursor xi xext)
        if (_VERA_X11_FOUND)
            set(_vera_has_x11 TRUE)
        endif()
    endif()

    if (_vera_backend STREQUAL "auto")
        if (_vera_has_wayland AND _vera_has_x11)
            set(_vera_backend both)
        elseif (_vera_has_wayland)
            set(_vera_backend wayland)
        elseif (_vera_has_x11)
            set(_vera_backend x11)
        else()
            set(_vera_pi FALSE)
            if (EXISTS /proc/device-tree/model)
                file(READ /proc/device-tree/model _vera_model)
                if (_vera_model MATCHES "Raspberry Pi")
                    set(_vera_pi TRUE)
                endif()
            endif()
            if (_vera_pi)
                message(STATUS "No Wayland or X11 development libraries on a Raspberry Pi: using the console (DRM) driver")
                set(_vera_backend drm)
            else()
                message(FATAL_ERROR "Neither Wayland nor X11 development libraries were found.\n"
                    "Install libwayland-dev libxkbcommon-dev (Wayland) or xorg-dev (X11), "
                    "or pass -DVERA_BACKEND=drm for the console driver.")
            endif()
        endif()
    endif()

    if (_vera_backend STREQUAL "wayland" AND NOT _vera_has_wayland)
        message(FATAL_ERROR "Wayland backend requested but its development files are missing "
            "(libwayland-dev libxkbcommon-dev and wayland-scanner)")
    endif()
    if (_vera_backend STREQUAL "x11" AND NOT _vera_has_x11)
        message(FATAL_ERROR "X11 backend requested but its development files are missing (xorg-dev)")
    endif()

    if (_vera_backend STREQUAL "drm")
        set(NO_X11 ON CACHE BOOL "Console (DRM/Broadcom) driver, no windowing system" FORCE)
    else()
        set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "Build support for Wayland" FORCE)
        set(GLFW_BUILD_X11 OFF CACHE BOOL "Build support for X11" FORCE)
        if (_vera_backend STREQUAL "wayland" OR _vera_backend STREQUAL "both")
            set(GLFW_BUILD_WAYLAND ON CACHE BOOL "Build support for Wayland" FORCE)
        endif()
        if (_vera_backend STREQUAL "x11" OR _vera_backend STREQUAL "both")
            set(GLFW_BUILD_X11 ON CACHE BOOL "Build support for X11" FORCE)
        endif()
    endif()
    message(STATUS "VERA backend: ${_vera_backend}")
endif()
