cmake_minimum_required(VERSION 3.21)
project(cesium_igc_viewer LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Prevent Windows macro collisions (min/max, etc.)
add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)

# Default search prefixes for cesium-native, its static-md vcpkg deps, and global vcpkg (wxWidgets/glad)
set(_DEFAULT_PREFIXES
    "${CMAKE_CURRENT_SOURCE_DIR}/cesium-install"
    "${CMAKE_CURRENT_SOURCE_DIR}/./cesium-native/build/vcpkg_installed/x64-windows-static-md"
)

set(_VCPKG_X64_DIR "")
if(DEFINED ENV{VCPKG_ROOT} AND EXISTS "$ENV{VCPKG_ROOT}/installed/x64-windows")
    set(_VCPKG_X64_DIR "$ENV{VCPKG_ROOT}/installed/x64-windows")
    list(APPEND _DEFAULT_PREFIXES "${_VCPKG_X64_DIR}")
endif()

foreach(_prefix IN LISTS _DEFAULT_PREFIXES)
    if(EXISTS "${_prefix}")
        list(APPEND CMAKE_PREFIX_PATH "${_prefix}")
    endif()
endforeach()

# Required packages
find_package(OpenGL REQUIRED)
find_package(cesium-native CONFIG REQUIRED)
find_package(glad CONFIG REQUIRED)
find_package(wxWidgets CONFIG REQUIRED COMPONENTS core base gl)
find_package(ZLIB REQUIRED)

# Map Debug configuration of imported cesium-native targets to cesium-install/debug/lib/*.lib
set(_CESIUM_DEBUG_LIB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/cesium-install/debug/lib")
if(EXISTS "${_CESIUM_DEBUG_LIB_DIR}")
    set(_CESIUM_TARGETS
        Cesium3DTiles Cesium3DTilesSelection CesiumAsync CesiumClientCommon
        CesiumCurl CesiumGeometry CesiumGeospatial CesiumGltf CesiumGltfContent
        CesiumGltfConverters CesiumGltfReader CesiumGltfWriter CesiumImage
        CesiumIonClient CesiumITwinClient CesiumJsonReader CesiumJsonWriter
        CesiumQuantizedMeshTerrain CesiumRasterOverlays CesiumTilesetJson
        CesiumTilesetJsonReader CesiumTilesetJsonWriter CesiumUtility
        CesiumVectorData CesiumVectorOverlays
    )
    foreach(_cesium_target IN LISTS _CESIUM_TARGETS)
        set(_dbg_lib "${_CESIUM_DEBUG_LIB_DIR}/${_cesium_target}.lib")
        if(TARGET "${_cesium_target}" AND EXISTS "${_dbg_lib}")
            set_property(TARGET "${_cesium_target}" APPEND PROPERTY IMPORTED_CONFIGURATIONS DEBUG)
            set_target_properties("${_cesium_target}" PROPERTIES
                IMPORTED_LINK_INTERFACE_LANGUAGES_DEBUG "CXX"
                IMPORTED_LOCATION_DEBUG "${_dbg_lib}"
            )
        endif()
    endforeach()
endif()

# Core library (Cesium 3D Tiles streaming, async task pool, globe camera, IGC parser, disk cache, prefetch, settings)
add_library(terrain_core STATIC
    src/core/AppPaths.hpp
    src/core/AppPaths.cpp
    src/core/TaskProcessor.hpp
    src/core/TaskProcessor.cpp
    src/core/GlobeCamera.hpp
    src/core/GlobeCamera.cpp
    src/core/TerrainEngine.hpp
    src/core/TerrainEngine.cpp
    src/core/IgcTrack.hpp
    src/core/IgcTrack.cpp
    src/core/OsmDiskCacheAccessor.hpp
    src/core/OsmDiskCacheAccessor.cpp
    src/core/TilePrefetcher.hpp
    src/core/TilePrefetcher.cpp
    src/core/ViewerSettings.hpp
    src/core/ViewerSettings.cpp
)
target_include_directories(terrain_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(terrain_core PUBLIC
    Cesium3DTilesSelection
    CesiumRasterOverlays
    CesiumGltfContent
    CesiumGltfReader
    CesiumGeospatial
    CesiumGeometry
    CesiumImage
    CesiumAsync
    CesiumCurl
    CesiumUtility
    CURL::libcurl
    glm::glm
)

# Application executable (OpenGL 3.3 Core renderer + wxWidgets UI)
add_executable(cesium_igc_viewer WIN32
    src/render/GLTileMesh.hpp
    src/render/GLRendererResources.hpp
    src/render/GLRendererResources.cpp
    src/render/TerrainRenderer.hpp
    src/render/TerrainRenderer.cpp
    src/render/VideoRecorder.hpp
    src/render/VideoRecorder.cpp
    src/ui/AltitudeProfilePanel.hpp
    src/ui/AltitudeProfilePanel.cpp
    src/ui/FlightControlFrame.hpp
    src/ui/FlightControlFrame.cpp
    src/ui/GLViewport.hpp
    src/ui/GLViewport.cpp
    src/ui/MainFrame.hpp
    src/ui/MainFrame.cpp
    src/ui/App.cpp
)
target_link_libraries(cesium_igc_viewer PRIVATE
    terrain_core
    glad::glad
    OpenGL::GL
    wx::core
    wx::base
    wx::gl
    mfplat
    mfreadwrite
    mfuuid
    ole32
)

# SRTM (.hgt / .hgt.zip) -> Cesium Quantized-Mesh 1.0 converter CLI tool
add_executable(srtm_to_terrain
    tools/srtm_to_terrain.cpp
)
target_link_libraries(srtm_to_terrain PRIVATE
    CesiumGeospatial
    CesiumUtility
    glm::glm
    ZLIB::ZLIB
)

if(MSVC)
    target_compile_options(terrain_core PUBLIC /utf-8 /bigobj /W3)
    target_compile_options(cesium_igc_viewer PRIVATE /utf-8 /W3)
    target_compile_options(srtm_to_terrain PRIVATE /utf-8 /W3)
    # Match cesium-native's dynamic CRT (/MD)
    set_property(TARGET terrain_core PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    set_property(TARGET cesium_igc_viewer PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    set_property(TARGET srtm_to_terrain PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    # Prevent global MSBuild vcpkg integration (e.g. vcpkg-v141) from auto-linking unrelated/debug libs
    set_target_properties(terrain_core PROPERTIES VS_GLOBAL_VcpkgEnabled "false")
    set_target_properties(cesium_igc_viewer PROPERTIES VS_GLOBAL_VcpkgEnabled "false")
    set_target_properties(srtm_to_terrain PROPERTIES VS_GLOBAL_VcpkgEnabled "false")
endif()

# Copy direct + transitive runtime DLLs (wxWidgets, tiff, libpng, jpeg, webp, zlib, etc.)
if(_VCPKG_X64_DIR)
    add_custom_command(TARGET cesium_igc_viewer POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            -DTARGET_EXE=$<TARGET_FILE:cesium_igc_viewer>
            -DDEST_DIR=$<TARGET_FILE_DIR:cesium_igc_viewer>
            -DSEARCH_DIR=${_VCPKG_X64_DIR}/$<IF:$<CONFIG:Debug>,debug/bin,bin>
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyRuntimeDeps.cmake"
        COMMENT "Copying direct and transitive runtime DLLs to output directory"
    )
endif()
