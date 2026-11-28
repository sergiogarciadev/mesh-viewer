cmake_minimum_required(VERSION 3.20)
project(mesh-viewer LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

include(FetchContent)
find_package(PkgConfig REQUIRED)

if(EMSCRIPTEN)
    set(PLATFORM "Web" CACHE STRING "" FORCE)
    set(GRAPHICS "GRAPHICS_API_OPENGL_ES3" CACHE STRING "" FORCE)
    set(ASSIMP_BUILD_ZLIB ON CACHE BOOL "" FORCE)
    set(LIGHTUSD_NEXT_ENABLE_THREAD OFF CACHE BOOL "" FORCE)
    set(CMAKE_EXECUTABLE_SUFFIX ".html")
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fwasm-exceptions>)
    add_link_options(-fwasm-exceptions -sSTACK_SIZE=1048576)
else()
    # System libraries for SPZ/SOG/OpenGL/CAD
    find_package(ZLIB REQUIRED)
    find_package(OpenGL REQUIRED)
    pkg_check_modules(LIBZIP REQUIRED libzip)
    pkg_check_modules(LIBWEBP REQUIRED libwebp)
    find_package(nlohmann_json REQUIRED)
    find_package(OpenCASCADE REQUIRED)
endif()

# 1. raylib
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG 5.5
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(raylib)

# 2. Assimp (OBJ, FBX, GLTF/GLB, STL, PLY, DAE, 3DS, 3MF, VRML, etc.)
set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ASSIMP_TOOLS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
set(ASSIMP_INSTALL OFF CACHE BOOL "" FORCE)
set(ASSIMP_NO_EXPORT ON CACHE BOOL "" FORCE)
set(ASSIMP_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    assimp
    GIT_REPOSITORY https://github.com/assimp/assimp.git
    GIT_TAG v5.4.3
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(assimp)
if(EMSCRIPTEN)
    target_compile_options(assimp PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-include ostream>)
elseif(EXISTS "/usr/include/minizip")
    target_include_directories(assimp PRIVATE /usr/include/minizip)
endif()

# 3. TinyUSDZ (USD, USDA, USDC, USDZ)
set(TINYUSDZ_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(TINYUSDZ_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(TINYUSDZ_WITH_TOOL OFF CACHE BOOL "" FORCE)
set(TINYUSDZ_WITH_PYTHON OFF CACHE BOOL "" FORCE)
set(TINYUSDZ_WITH_OPENSUBDIV OFF CACHE BOOL "" FORCE)
set(TINYUSDZ_WITH_AUDIO OFF CACHE BOOL "" FORCE)
set(TINYUSDZ_WITH_COLORIO OFF CACHE BOOL "" FORCE)
set(TINYUSDZ_WITH_PXR_COMPAT_API OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    tinyusdz
    GIT_REPOSITORY https://github.com/lighttransport/tinyusdz.git
    GIT_TAG v1.0.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(tinyusdz)

set(VIEWER_SOURCES
    src/main.cpp
    src/camera.cpp
    src/mesh_loader.cpp
    src/usd_loader.cpp
    src/splat_loader.cpp
    src/splat_renderer.cpp
    src/extra_loaders.cpp
    src/point_loader.cpp
    src/point_renderer.cpp
    src/ui.cpp
)
if(NOT EMSCRIPTEN)
    list(APPEND VIEWER_SOURCES src/cad_loader.cpp)
endif()

add_executable(mesh-viewer ${VIEWER_SOURCES})

target_include_directories(mesh-viewer PRIVATE
    src
    ${tinyusdz_SOURCE_DIR}/src/c-api
)

if(EMSCRIPTEN)
    target_compile_options(mesh-viewer PRIVATE -sUSE_ZLIB=1)
    target_link_libraries(mesh-viewer PRIVATE
        raylib
        assimp
        lightusd_render_c
        lightusd_c
    )
    target_link_options(mesh-viewer PRIVATE
        -sUSE_GLFW=3
        -sUSE_WEBGL2=1
        -sFULL_ES3=1
        -sUSE_ZLIB=1
        -sALLOW_MEMORY_GROWTH=1
        -sINITIAL_MEMORY=67108864
        "-sEXPORTED_FUNCTIONS=['_main','_load_file_from_js']"
        "-sEXPORTED_RUNTIME_METHODS=['ccall','cwrap','FS']"
        --shell-file "${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html"
    )

    add_executable(mesh-viewer-npm ${VIEWER_SOURCES})
    set_target_properties(mesh-viewer-npm PROPERTIES
        OUTPUT_NAME "mesh-viewer"
        SUFFIX ".mjs"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/npm/dist"
    )
    target_include_directories(mesh-viewer-npm PRIVATE
        src
        ${tinyusdz_SOURCE_DIR}/src/c-api
    )
    target_compile_options(mesh-viewer-npm PRIVATE -sUSE_ZLIB=1)
    target_link_libraries(mesh-viewer-npm PRIVATE
        raylib
        assimp
        lightusd_render_c
        lightusd_c
    )
    target_link_options(mesh-viewer-npm PRIVATE
        -sUSE_GLFW=3
        -sUSE_WEBGL2=1
        -sFULL_ES3=1
        -sUSE_ZLIB=1
        -sALLOW_MEMORY_GROWTH=1
        -sINITIAL_MEMORY=67108864
        -sMODULARIZE=1
        -sEXPORT_ES6=1
        -sEXPORT_NAME=createMeshViewerModule
        "-sEXPORTED_FUNCTIONS=['_main','_load_file_from_js']"
        "-sEXPORTED_RUNTIME_METHODS=['ccall','cwrap','FS']"
    )
else()
    target_compile_definitions(mesh-viewer PRIVATE HAVE_CAD=1 HAVE_SOG=1)
    target_include_directories(mesh-viewer PRIVATE
        ${OpenCASCADE_INCLUDE_DIR}
        ${LIBZIP_INCLUDE_DIRS}
        ${LIBWEBP_INCLUDE_DIRS}
    )
    target_link_libraries(mesh-viewer PRIVATE
        raylib
        assimp
        lightusd_render_c
        lightusd_c
        TKDESTEP
        TKDEIGES
        TKXSBase
        TKMesh
        TKTopAlgo
        TKBRep
        TKG3d
        TKMath
        TKernel
        ZLIB::ZLIB
        OpenGL::GL
        ${LIBZIP_LIBRARIES}
        ${LIBWEBP_LIBRARIES}
        nlohmann_json::nlohmann_json
    )
endif()
