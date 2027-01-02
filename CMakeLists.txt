cmake_minimum_required(VERSION 3.1)
project(parafashion)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -pthread")

# GCC 13+ dropped transitive <cstdint> from standard headers, breaking unmodified
# third-party lib/libigl (e.g. file_utils.h: uint8_t). Force-include <cstdint>
# for C++ sources only (never C sources such as glew.c) without editing lib/libigl.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT CMAKE_CXX_FLAGS MATCHES "-include cstdint")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -include cstdint")
endif()

option(IGL_STATIC_LIBRARY     "Use libIGL as static librarie" ON)

find_package(OpenGL REQUIRED)
find_package(GLUT REQUIRED)
find_package(Qt5 COMPONENTS Widgets OpenGL Svg REQUIRED) # redundant with libigl ?
find_package(spdlog REQUIRED)

# glew
add_definitions(-DGLEW_STATIC)
add_library(libglew_static STATIC lib/glew-cmake/src/glew.c)
target_include_directories(libglew_static PUBLIC lib/glew-cmake/include)
target_compile_definitions(libglew_static PUBLIC GLEW_STATIC GLEW_NO_GLU)
include_directories(lib/glew-cmake/include)

if (NOT TARGET igl::core)
  add_subdirectory(lib/libigl)
endif()
if (NOT TARGET nlohmann_json)
  add_subdirectory(lib/json)
endif()
include_directories(lib/json/include)
add_subdirectory(lib/vcglib)
add_subdirectory(lib/garment-flattening)
add_subdirectory(lib/AntTweakBar)
include_directories(lib/vcglib)
include_directories(lib/xfield_tracer)
include_directories(lib/AntTweakBar/TweakBar/include)
include_directories(lib/Clipper)
include_directories(lib/libigl/include)

link_directories(AntTweakBar lib/AntTweakBar/lib)

include_directories(lib/Directional/include)

# libraries which will be included in all apps:
SET(VCG_UI_LIBS 
  Qt5::Widgets 
  Qt5::OpenGL 
  Qt5::Svg
  ${OPENGL_LIBRARIES} 
  ${GLUT_LIBRARY}
  vcglib
  AntTweakBar
  libglew_static
)

file(GLOB SRC_VCGLIB src/*.cpp 
    lib/vcglib/wrap/ply/plylib.cpp
    lib/vcglib/wrap/gui/trackball.cpp 
    lib/vcglib/wrap/gui/trackmode.cpp
    lib/vcglib/wrap/qt/anttweakbarMapperNew.cpp
    lib/vcglib/wrap/qt/Outline2ToQImage.cpp
    lib/Clipper/clipper.cpp
)

file(GLOB SRCPARAM src/param/*.cpp)

add_executable(parafashion ${SRC_VCGLIB} apps/parafashion.cpp ${SRCPARAM})
target_link_libraries(parafashion ${VCG_UI_LIBS} nlohmann_json woven_param ${CMAKE_DL_LIBS})
include_directories(include)

add_executable(param apps/param.cpp)
target_link_libraries(param woven_param igl::opengl_glfw igl::core igl::opengl_glfw_imgui)

enable_testing()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_texture_loading.cpp")
  add_executable(test_texture_loading tests/test_texture_loading.cpp)
  target_include_directories(test_texture_loading PRIVATE include)
  target_link_libraries(test_texture_loading Qt5::Core Qt5::Gui)
  add_test(NAME test_texture_loading
    COMMAND test_texture_loading
      --orientation-texture "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/texture_loading/txt.png"
      --v-sample 0.57
      --txt-priority-mesh "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/texture_loading/textured_both.obj"
      --mtl-fallback-mesh "${CMAKE_CURRENT_SOURCE_DIR}/data/wet_texture_test/wet-texture.obj"
      --mtl-expected-tex "fabric.png"
      --ply-mesh "${CMAKE_CURRENT_SOURCE_DIR}/data/leggins/leggins.ply"
      --untextured-mesh "${CMAKE_CURRENT_SOURCE_DIR}/data/katja/dress_09.obj"
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()

add_executable(test_unit_scale tests/test_unit_scale.cpp)
target_include_directories(test_unit_scale PRIVATE include)
add_test(NAME test_unit_scale COMMAND test_unit_scale)

add_executable(test_svg_scale_match tests/test_svg_scale_match.cpp)
target_include_directories(test_svg_scale_match PRIVATE include)
add_test(NAME test_svg_scale_match COMMAND test_svg_scale_match WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

add_executable(test_stage_logger
  tests/test_stage_logger.cpp
  src/xerror_limiter.cpp
  lib/garment-flattening/src/param/stage_logger.cpp)
target_include_directories(test_stage_logger PRIVATE include lib/garment-flattening/include)
target_link_libraries(test_stage_logger PRIVATE spdlog::spdlog ${CMAKE_DL_LIBS})
add_test(NAME test_stage_logger COMMAND test_stage_logger)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_texture_projection.cpp")
  add_executable(test_texture_projection
    tests/test_texture_projection.cpp
    src/pattern_texture.cpp
    src/xerror_limiter.cpp
    lib/vcglib/wrap/ply/plylib.cpp
    lib/vcglib/wrap/qt/Outline2ToQImage.cpp
    lib/Clipper/clipper.cpp)
  target_include_directories(test_texture_projection PRIVATE include lib/garment-flattening/include)
  target_link_libraries(test_texture_projection PRIVATE
    Qt5::Widgets
    Qt5::Svg
    ${OPENGL_LIBRARIES}
    vcglib
    libglew_static
    nlohmann_json
    woven_param
    spdlog::spdlog
    ${CMAKE_DL_LIBS})
  add_test(NAME test_texture_projection
    COMMAND test_texture_projection
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  set_tests_properties(test_texture_projection PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
