# CMake Options
option(ENABLE_LIBAV "Enable LIBAV/FFmpeg support for audio/video streaming" ON)

# Main folders
set(SOURCE_FOLDER "${PROJECT_SOURCE_DIR}/src")
set(DEPS_FOLDER "${PROJECT_SOURCE_DIR}/deps")
set(INCLUDE_FOLDER "${PROJECT_SOURCE_DIR}/include")
set(INCLUDE_DEPS_FOLDERS
    "${PROJECT_SOURCE_DIR}/deps/glm"
    "${PROJECT_SOURCE_DIR}/deps/stb"
    "${PROJECT_SOURCE_DIR}/deps/glob"
    "${PROJECT_SOURCE_DIR}/deps/skymodel"
    "${PROJECT_SOURCE_DIR}/deps/fontstash"
    "${PROJECT_SOURCE_DIR}/deps/miniaudio"
    "${PROJECT_SOURCE_DIR}/deps/phonedepth"
    "${PROJECT_SOURCE_DIR}/deps/tinygltf"
    "${PROJECT_SOURCE_DIR}/deps/tinyobjloader"
    "${PROJECT_SOURCE_DIR}/deps/tinyply"
    "${PROJECT_SOURCE_DIR}/deps/miniz"
    "${PROJECT_SOURCE_DIR}/deps/tinyexr"
    "${PROJECT_SOURCE_DIR}/deps/earcut"
)

# HEADERS files (re-globbed at build time so new headers show up without re-running cmake)
set(VERA_GLOB_FLAGS "")
if (NOT CMAKE_VERSION VERSION_LESS 3.12)
    set(VERA_GLOB_FLAGS CONFIGURE_DEPENDS)
endif()
file(GLOB ${VERA_GLOB_FLAGS} ROOT_HEADER "${INCLUDE_FOLDER}/vera/*.h")
file(GLOB ${VERA_GLOB_FLAGS} UI_HEADER "${INCLUDE_FOLDER}/vera/ui/*.h")
file(GLOB ${VERA_GLOB_FLAGS} GL_HEADER "${INCLUDE_FOLDER}/vera/gl/*.h")
file(GLOB ${VERA_GLOB_FLAGS} IO_HEADER "${INCLUDE_FOLDER}/vera/io/*.h")
file(GLOB ${VERA_GLOB_FLAGS} OPS_HEADER "${INCLUDE_FOLDER}/vera/ops/*.h")
file(GLOB ${VERA_GLOB_FLAGS} SHADERS_HEADER "${INCLUDE_FOLDER}/vera/shaders/*.h")
file(GLOB ${VERA_GLOB_FLAGS} TYPES_HEADER "${INCLUDE_FOLDER}/vera/types/*.h")
file(GLOB ${VERA_GLOB_FLAGS} XR_HEADER "${INCLUDE_FOLDER}/vera/xr/*.h")

# Detect BROADCOM early to conditionally exclude incompatible sources
set(IS_BROADCOM_GLES2 FALSE)
if (${CMAKE_SYSTEM_PROCESSOR} STREQUAL "arm32" OR 
    ${CMAKE_SYSTEM_PROCESSOR} STREQUAL "armv7l" )
    find_package(BROADCOM)
    if (BROADCOM_FOUND)
        set(IS_BROADCOM_GLES2 TRUE)
    endif()
endif()

# SOURCE files
set(VERA_SOURCES
    ${DEPS_FOLDER}/miniz/miniz.cpp
    ${DEPS_FOLDER}/glob/glob.cpp
    ${DEPS_FOLDER}/phonedepth/extract_depthmap.cpp
    ${DEPS_FOLDER}/skymodel/ArHosekSkyModel.cpp
    ${DEPS_FOLDER}/stb/stb_image_write.cpp
    ${DEPS_FOLDER}/stb/stb_image.cpp
    ${SOURCE_FOLDER}/app.cpp
    ${SOURCE_FOLDER}/window.cpp
    ${SOURCE_FOLDER}/ui/command.cpp
    ${SOURCE_FOLDER}/ui/commandQueue.cpp
    ${SOURCE_FOLDER}/ui/commandOption.cpp
    ${SOURCE_FOLDER}/gl/gl.cpp 
    ${SOURCE_FOLDER}/gl/fbo.cpp
    ${SOURCE_FOLDER}/gl/vbo.cpp
    ${SOURCE_FOLDER}/gl/shader.cpp
    ${SOURCE_FOLDER}/gl/defines.cpp 
    ${SOURCE_FOLDER}/gl/pingpong.cpp
    ${SOURCE_FOLDER}/gl/pyramid.cpp
    ${SOURCE_FOLDER}/gl/flood.cpp
    ${SOURCE_FOLDER}/gl/texture.cpp 
    ${SOURCE_FOLDER}/gl/textureBump.cpp
    ${SOURCE_FOLDER}/gl/textureCube.cpp 
    ${SOURCE_FOLDER}/gl/textureProps.cpp 
    ${SOURCE_FOLDER}/gl/textureStreamAV.cpp
    ${SOURCE_FOLDER}/gl/textureStreamOMX.cpp
    ${SOURCE_FOLDER}/gl/textureStreamMMAL.cpp
    ${SOURCE_FOLDER}/gl/textureStreamAudio.cpp 
    ${SOURCE_FOLDER}/gl/textureStreamSequence.cpp
    ${SOURCE_FOLDER}/gl/uniform.cpp
    ${SOURCE_FOLDER}/gl/vertexLayout.cpp 
    ${SOURCE_FOLDER}/io/gltf.cpp
    ${SOURCE_FOLDER}/io/obj.cpp
    ${SOURCE_FOLDER}/io/ply.cpp
    ${SOURCE_FOLDER}/io/stl.cpp
    ${SOURCE_FOLDER}/ops/color.cpp
    ${SOURCE_FOLDER}/ops/draw.cpp
    ${SOURCE_FOLDER}/ops/env.cpp
    ${SOURCE_FOLDER}/ops/fs.cpp 
    ${SOURCE_FOLDER}/ops/geom.cpp
    ${SOURCE_FOLDER}/ops/image.cpp
    ${SOURCE_FOLDER}/ops/intersection.cpp
    ${SOURCE_FOLDER}/ops/math.cpp
    ${SOURCE_FOLDER}/ops/meshes.cpp
    ${SOURCE_FOLDER}/ops/pixel.cpp 
    ${SOURCE_FOLDER}/ops/string.cpp
    ${SOURCE_FOLDER}/ops/time.cpp
    ${SOURCE_FOLDER}/types/bvh.cpp
    ${SOURCE_FOLDER}/types/camera.cpp
    ${SOURCE_FOLDER}/types/font.cpp
    ${SOURCE_FOLDER}/types/image.cpp
    ${SOURCE_FOLDER}/types/line.cpp
    ${SOURCE_FOLDER}/types/light.cpp
    ${SOURCE_FOLDER}/types/label.cpp
    ${SOURCE_FOLDER}/types/material.cpp
    ${SOURCE_FOLDER}/types/mesh.cpp 
    ${SOURCE_FOLDER}/types/model.cpp
    ${SOURCE_FOLDER}/types/node.cpp
    ${SOURCE_FOLDER}/types/polarPoint.cpp
    ${SOURCE_FOLDER}/types/polyline.cpp
    ${SOURCE_FOLDER}/types/shape.cpp
    ${SOURCE_FOLDER}/types/scene.cpp
    ${SOURCE_FOLDER}/types/triangle.cpp
    ${SOURCE_FOLDER}/shaders/defaultShaders.cpp
    ${SOURCE_FOLDER}/xr/holoPlay.cpp 
    ${SOURCE_FOLDER}/xr/xr.cpp 
)

# Conditionally add gsplat.cpp - requires OpenGL ES 3.0+ features
# Exclude for old Raspberry Pi with BROADCOM/OpenGL ES 2.0
if (NOT IS_BROADCOM_GLES2)
    list(APPEND VERA_SOURCES ${SOURCE_FOLDER}/types/gsplat.cpp)
else()
    message(STATUS "Excluding gsplat.cpp - requires OpenGL ES 3.0+ (BROADCOM uses ES 2.0)")
endif()

# MCP (agent) support is native only: WASM builds keep just the commands (command.cpp,
# commandQueue.cpp) so modules stay small; web pages call them through exported functions
if (NOT EMSCRIPTEN)
    list(APPEND VERA_SOURCES
        ${SOURCE_FOLDER}/ui/mcpServer.cpp
        ${SOURCE_FOLDER}/ui/mcpTools.cpp
        ${SOURCE_FOLDER}/ui/mcpRegistry.cpp
        ${SOURCE_FOLDER}/ui/mcpBroker.cpp)
endif()

# C++ LIBRAY
#
add_library(vera ${VERA_SOURCES})
target_compile_definitions(vera PUBLIC SUPPORT_PLY_BINARY)
target_link_libraries(vera PRIVATE lygia)

set_target_properties(vera PROPERTIES
    CXX_STANDARD 14
    CXX_STANDARD_REQUIRED ON
)

target_compile_definitions(vera PRIVATE _LARGEFILE64_SOURCE=1)

# Define SUPPORT_GSPLAT when gsplat is included
if (NOT IS_BROADCOM_GLES2)
    target_compile_definitions(vera PUBLIC SUPPORT_GSPLAT)
endif()

message(STATUS "SYSTEM ${CMAKE_SYSTEM_PROCESSOR}")

# if it's arm32 or armv7l 
if (${CMAKE_SYSTEM_PROCESSOR} STREQUAL "arm32" OR 
    ${CMAKE_SYSTEM_PROCESSOR} STREQUAL "armv7l" )
    # BROADCOM was already detected earlier for source file exclusion
    if (BROADCOM_FOUND)
        message(STATUS "BROADCOM_DEFINITIONS:   ${BROADCOM_DEFINITIONS}")
        message(STATUS "BROADCOM_INCLUDE_DIRS:  ${BROADCOM_INCLUDE_DIRS}")
        message(STATUS "BROADCOM_LIBRARIES:     ${BROADCOM_LIBRARIES}")
        target_include_directories(vera PUBLIC   ${BROADCOM_INCLUDE_DIRS})
        target_link_libraries(vera PUBLIC        ${BROADCOM_LIBRARIES})
        target_compile_definitions(vera PUBLIC   ${BROADCOM_DEFINITIONS})
        
        # Disable VAO usage for old Raspberry Pi - OES_vertex_array_object may not be available
        target_compile_definitions(vera PUBLIC FONS_NO_VAO)
    endif()

    if (BROADCOM_INCLUDE_DIR)
    message(STATUS "PLATFORM RASPBERRYPI")
    target_compile_definitions(vera PUBLIC       PLATFORM_RPI)
    endif()
        
    find_package(ILCLIENT)
    if (ILCLIENT_FOUND)
        message(STATUS "OMAL Supported")
        target_include_directories(vera PUBLIC   ${ILCLIENT_INCLUDE_DIR} )
        target_link_libraries(vera PUBLIC        ${ILCLIENT_LIBRARY} )
    endif()      

    find_package(OMAX)
    if (OMAX_FOUND AND ILCLIENT_FOUND)
        message(STATUS "OMAL Supported")
        target_compile_definitions(vera PUBLIC   ${OMAX_DEFINITIONS})
        target_link_libraries(vera PUBLIC        ${OMAX_LIBRARIES})
        target_compile_definitions(vera PUBLIC   SUPPORT_OMAX)
    endif()

    find_package(MMAL)
    if (MMAL_FOUND)
        message(STATUS "MMAL Supported")
        target_link_libraries(vera PUBLIC        ${MMAL_LIBRARIES})
        target_compile_definitions(vera PUBLIC   SUPPORT_MMAL)
    endif()
endif()

if (EMSCRIPTEN)
    # Check in CMAKE_SOURCE_DIR (root of glslViewer) first
    set(FFMPEG_ROOT "${CMAKE_SOURCE_DIR}/deps/ffmpeg/install")
    if (NOT EXISTS "${FFMPEG_ROOT}/lib/libavformat.a")
        # Fallback to Vera's own deps if built standalone or differently
        set(FFMPEG_ROOT "${PROJECT_SOURCE_DIR}/deps/ffmpeg/install")
    endif()

    if (EXISTS "${FFMPEG_ROOT}/lib/libavformat.a")
        set(FFMPEG_INCLUDE_DIRS "${FFMPEG_ROOT}/include")
        set(FFMPEG_LIBRARIES
            "${FFMPEG_ROOT}/lib/libavformat.a"
            "${FFMPEG_ROOT}/lib/libavcodec.a"
            "${FFMPEG_ROOT}/lib/libavutil.a"
            "${FFMPEG_ROOT}/lib/libswscale.a"
        )
        set(FFMPEG_FOUND TRUE)
    else()
        message(WARNING "FFmpeg not found for Emscripten at ${FFMPEG_ROOT}. Please run 'scripts/build_ffmpeg_wasm.sh' to build it.")
    endif()
else()
    find_package(FFMPEG)
endif()

if (ENABLE_LIBAV)
    if (FFMPEG_FOUND)
        message(STATUS "LIBAV Supported")
        target_include_directories(vera PUBLIC ${FFMPEG_INCLUDE_DIRS})
        target_link_libraries(vera PUBLIC ${FFMPEG_LIBRARIES})
        target_compile_definitions(vera PUBLIC SUPPORT_LIBAV )
    else()
        # We could not find it ourself, so let's resort to pkg_config that is better when is present
        # but may be not available in some cases (I'm looking at you windows)
        find_package(PkgConfig)
        if (PkgConfig_FOUND)
            pkg_check_modules(FFPMEG
                IMPORTED_TARGET GLOBAL
                libavdevice
                libavfilter
                libavformat
                libavcodec
                libswresample
                libswscale
                libavutil
            )
            if (FFPMEG_FOUND)
                message(STATUS "LIBAV Supported")
                target_link_libraries(vera PUBLIC PkgConfig::FFPMEG)
                target_compile_definitions(vera PUBLIC SUPPORT_LIBAV)
            endif()
        endif()
    endif()
else()
    message(STATUS "LIBAV Support disabled via ENABLE_LIBAV option")
endif()

# find_package(exiv2lib CONFIG NAMES exiv2)
# if (exiv2lib_FOUND)
#     link_libraries(exiv2lib)
#     target_compile_definitions(vera PUBLIC SUPPORT_EXIV2)
#     target_link_libraries(vera PRIVATE exiv2lib)
#     message(STATUS "EXIV2 FOUNDED")
# endif()

if (NO_X11 OR FORCE_DRM)
    if (BROADCOM_FOUND AND NOT FORCE_DRM)
        message(STATUS "USING BROADCOM DRIVERS")        
        target_compile_definitions(vera PUBLIC  DRIVER_BROADCOM )

        target_link_libraries(vera PUBLIC        
            ${BCM_EGL} 
            ${BCM_GLESv2}
        )

    else()
        message(STATUS "USING DRM DRIVERS")
        target_compile_definitions(vera PUBLIC  DRIVER_DRM)

        find_package(DRM)
        message(STATUS "DRM_INCLUDE_DIRS:       ${DRM_INCLUDE_DIRS}")
        message(STATUS "DRM_LIBRARIES:          ${DRM_LIBRARIES}")

        find_package(GBM)
        message(STATUS "GBM_INCLUDE_DIRS:       ${GBM_INCLUDE_DIRS}")
        message(STATUS "GBM_LIBRARY:            ${GBM_LIBRARY}")

        # find_package(XCB)
        # message(STATUS "XCB_INCLUDE_DIRS:       ${XCB_INCLUDE_DIRS}")
        # message(STATUS "XCB_LIBRARIES:          ${XCB_LIBRARIES}")

        find_package(EGL)
        message(STATUS "EGL_INCLUDE_DIRS:       ${EGL_INCLUDE_DIRS}")
        message(STATUS "EGL_LIBRARIES:          ${EGL_LIBRARIES}")
        
        find_package(GLESv2)
        message(STATUS "GLESv2_INCLUDE_DIRS:    ${GLESv2_INCLUDE_DIRS}")
        message(STATUS "GLESv2_LIBRARIES:       ${GLESv2_LIBRARIES}")

        target_include_directories(vera PUBLIC
            ${DRM_INCLUDE_DIRS}
            ${GBM_INCLUDE_DIRS}
            # ${XCB_INCLUDE_DIRS}
            ${EGL_INCLUDE_DIRS}
            ${GLESv2_INCLUDE_DIRS}
        )
        
        target_link_libraries(vera PUBLIC
            ${DRM_LIBRARIES}
            ${GBM_LIBRARY}
            # ${XCB_LIBRARIES}
            ${EGL_LIBRARIES}
            ${GLESv2_LIBRARIES}
        )
    endif()

else()
    message(STATUS "USING GLFW DRIVERS")

    target_compile_definitions(vera PUBLIC 
        DRIVER_GLFW 
        GL_OPENGL
    )

    target_link_libraries(vera PUBLIC 
        glfw
        ${GLFW_LIBRARIES}
    )

    # OPENGL
    if (APPLE)
        message(STATUS "PLATFORM OSX")
        target_compile_definitions(vera PUBLIC   PLATFORM_OSX)
        target_link_libraries(vera PUBLIC 
            "-framework OpenGL"
        )

    elseif (MSVC)
        message(STATUS "PLATFORM WINDOWS")
        target_compile_definitions(vera PUBLIC   PLATFORM_WINDOWS)
        target_include_directories(vera PUBLIC 
            "${PROJECT_SOURCE_DIR}/deps/glew/include"
        )

        target_link_libraries(vera PUBLIC 
            libglew_static
        )

    # RASPBERRY PI
    elseif (BROADCOM_INCLUDE_DIR)
        find_package(EGL)
        find_package(GLESv2)
        message(STATUS "EGL_INCLUDE_DIRS:       ${EGL_INCLUDE_DIRS}")
        message(STATUS "EGL_LIBRARIES:          ${EGL_LIBRARIES}")
        message(STATUS "GLESv2_INCLUDE_DIRS:    ${GLESv2_INCLUDE_DIRS}")
        message(STATUS "GLESv2_LIBRARIES:       ${GLESv2_LIBRARIES}")
    
        target_include_directories(vera PUBLIC
            ${EGL_INCLUDE_DIRS}
            ${GLESv2_INCLUDE_DIRS}
        )
    
        target_link_libraries(vera PUBLIC
            ${EGL_LIBRARIES}
            ${GLESv2_LIBRARIES}
            ${OPENGL_LIBRARIES}
        )

    elseif (EMSCRIPTEN)
        message(STATUS "PLATFORM EMSCRIPTEN")
        target_compile_definitions(vera PUBLIC PLATFORM_EMSCRIPTEN)
        target_link_libraries(vera PUBLIC 
            ${OPENGL_LIBRARIES} 
            webxr
        )
        
    # #   UNCOMMENT FOR MULTIPLE THREAD SUPPORT FOR WASM
    # #   note: only works on desktop chrome 
    #     set(LFLAGS "${LFLAGS} -pthread")
    #     set(LFLAGS "${LFLAGS} -s USE_PTHREADS=1")
    #     set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${LFLAGS}")
    #     set_target_properties(vera PROPERTIES LINK_FLAGS "${LFLAGS}")
    #     target_link_libraries(vera PUBLIC -pthread )

    else()
        message(STATUS "PLATFORM LINUX")
        target_compile_definitions(vera PUBLIC   PLATFORM_LINUX)

        if (WAYLAND)
            find_package(OpenGL REQUIRED COMPONENTS OpenGL EGL)
            target_link_libraries(vera PUBLIC
                OpenGL::OpenGL
                OpenGL::EGL
            )
        else()
            set(OpenGL_GL_PREFERENCE GLVND)
            find_package(OpenGL REQUIRED)
            target_link_libraries(vera PUBLIC
                OpenGL::GL
            )
        endif()

    endif()

endif()

# We need this directory, and users of our library will need it too
target_include_directories(vera PUBLIC ${INCLUDE_DEPS_FOLDERS} ${INCLUDE_FOLDER} ${PROJECT_SOURCE_DIR}/.. )

# target_compile_definitions(vera PRIVATE DEBUG)
target_compile_definitions(vera PRIVATE VERA_VERSION_MAJOR=${VERSION_MAJOR})
target_compile_definitions(vera PRIVATE VERA_VERSION_MINOR=${VERSION_MINOR})
target_compile_definitions(vera PRIVATE VERA_VERSION_PATCH=${VERSION_PATCH})

# vera-mcp: MCP broker to every VERA app listening on this machine (no graphics dependencies)
if (NOT EMSCRIPTEN AND NOT WIN32)
    add_executable(vera-mcp
        ${SOURCE_FOLDER}/ui/vera-mcp.cpp
        ${SOURCE_FOLDER}/ui/mcpBroker.cpp
        ${SOURCE_FOLDER}/ui/mcpRegistry.cpp
        ${SOURCE_FOLDER}/ui/mcpServer.cpp
        ${SOURCE_FOLDER}/ui/command.cpp
        ${SOURCE_FOLDER}/ops/string.cpp
    )
    target_include_directories(vera-mcp PRIVATE ${INCLUDE_FOLDER} "${PROJECT_SOURCE_DIR}/deps/tinygltf" "${PROJECT_SOURCE_DIR}/deps/glm")
    find_package(Threads REQUIRED)
    target_link_libraries(vera-mcp PRIVATE Threads::Threads)
    set_target_properties(vera-mcp PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
endif()

# IDEs should put the headers in a nice place
# source_group(   TREE ${INCLUDE_FOLDER} 
#                 PREFIX "Header Files" FILES ${ROOT_HEADER})
                
if(CMAKE_PROJECT_NAME STREQUAL PROJECT_NAME)

    install(TARGETS ${PROJECT_NAME}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    install(FILES ${ROOT_HEADER} DESTINATION include/vera)
    install(FILES ${UI_HEADER} DESTINATION include/vera/ui)
    install(FILES ${GL_HEADER} DESTINATION include/vera/gl)
    install(FILES ${IO_HEADER} DESTINATION include/vera/io)
    install(FILES ${OPS_HEADER} DESTINATION include/vera/ops)
    install(FILES ${SHADERS_HEADER} DESTINATION include/vera/shaders)
    install(FILES ${TYPES_HEADER} DESTINATION include/vera/types)
    install(FILES ${XR_HEADER} DESTINATION include/vera/xr)

    # # PYTHON BINDINGS 
    # #
    # find_package(SWIG)
    # if(SWIG_FOUND)
    #     include(${SWIG_USE_FILE})
    #     include(UseSWIG)

    #     if(POLICY CMP0078)
    #         cmake_policy(SET CMP0078 OLD)
    #     endif(POLICY CMP0078)

    #     if(POLICY CMP0086)
    #         cmake_policy(SET CMP0086 OLD)
    #     endif(POLICY CMP0086)

    #     set(INCLUDE_SWIG_FILE "${PROJECT_SOURCE_DIR}/${PROJECT_NAME}.i")

    #     find_package(PythonLibs REQUIRED)
    #     include_directories(${PYTHON_INCLUDE_DIRS})

    #     if(NOT PYTHON_NUMPY_INCLUDE_DIR)
    #         execute_process(COMMAND python3 -c "import numpy; print(numpy.get_include())"
    #                         RESULT_VARIABLE PYTHON_NUMPY_PROCESS
    #                         OUTPUT_VARIABLE PYTHON_NUMPY_INCLUDE_DIR
    #                         OUTPUT_STRIP_TRAILING_WHITESPACE)

    #         if(PYTHON_NUMPY_PROCESS EQUAL 0)
    #             file(TO_CMAKE_PATH "${PYTHON_NUMPY_INCLUDE_DIR}" PYTHON_NUMPY_INCLUDE_CMAKE_PATH)
    #             set(PYTHON_NUMPY_INCLUDE_DIR ${PYTHON_NUMPY_INCLUDE_CMAKE_PATH} CACHE PATH "Numpy include directory")
    #         else()
    #             message(SEND_ERROR "Could not determine the NumPy include directory, verify that NumPy was installed correctly.")
    #         endif()
    #     endif()
        
    #     include_directories(${PYTHON_NUMPY_INCLUDE_DIR} 
    #                         ${DEPS_FOLDER}/glfw/include 
    #                         ${INCLUDE_DEPS_FOLDERS} 
    #                         ${INCLUDE_FOLDER})
        
    #     set_property(SOURCE ${INCLUDE_SWIG_FILE} PROPERTY CPLUSPLUS ON)

    #     if (CMAKE_VERSION VERSION_LESS "3.8")
    #         swig_add_module(${PROJECT_NAME} 
    #                         python 
    #                         ${INCLUDE_SWIG_FILE} ${VERA_SOURCES})
    #     else()
    #         swig_add_library(${PROJECT_NAME} 
    #                         LANGUAGE python
    #                         SOURCES ${INCLUDE_SWIG_FILE} ${VERA_SOURCES})
    #     endif()
    #     swig_link_libraries(${PROJECT_NAME} glfw ${GLFW_LIBRARIES} ${PYTHON_LIBRARIES})
    #     # set_property(TARGET _${PROJECT_NAME} PROPERTY SWIG_COMPILE_DEFINITIONS DRIVER_GLFW GL_OPENGL PLATFORM_LINUX)
    #     # set_property(TARGET _${PROJECT_NAME} PROPERTY SWIG_COMPILE_OPTIONS -DSWIG -DDRIVER_GLFW -DGL_OPENGL -DPLATFORM_LINUX)

    #     # INSTALL PYTHON BINDINGS
    #     # Get the python site packages directory by invoking python
    #     execute_process(COMMAND python3 -c "import site; print(site.getsitepackages()[0])" OUTPUT_VARIABLE PYTHON_SITE_PACKAGES OUTPUT_STRIP_TRAILING_WHITESPACE)
    #     message("Installing at ${SITE_PACKAGES}")

    #     install(TARGETS _${PROJECT_NAME} DESTINATION ${PYTHON_SITE_PACKAGES}/${PROJECT_NAME})
    #     install(FILES ${PROJECT_SOURCE_DIR}/__init__.py DESTINATION ${PYTHON_SITE_PACKAGES}/${PROJECT_NAME})
    #     install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.py DESTINATION ${PYTHON_SITE_PACKAGES}/${PROJECT_NAME})

    # endif()

endif()
