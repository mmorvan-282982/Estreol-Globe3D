cmake_minimum_required(VERSION 3.24)
project(GlobeFusion VERSION 0.5.1 LANGUAGES C CXX)

option(GF_ENABLE_CUDA "Calcul du relief sur GPU NVIDIA si CUDA est installé" ON)
option(GF_ENABLE_GDAL "Lire d'autres formats et projections si GDAL est installé" ON)
option(GF_BUILD_APP "Construire l'application Qt 6" ON)
option(GF_BUILD_TESTS "Construire les tests" ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
if(MSVC)
  add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:/utf-8> $<$<COMPILE_LANGUAGE:C,CXX>:/W3>)
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
  file(GLOB _gf_msvc_include_dirs
    "C:/Program Files (x86)/Microsoft Visual Studio/2022/*/VC/Tools/MSVC/*/include")
  list(SORT _gf_msvc_include_dirs COMPARE NATURAL ORDER DESCENDING)
  foreach(_gf_msvc_include_dir IN LISTS _gf_msvc_include_dirs)
    if(EXISTS "${_gf_msvc_include_dir}")
      include_directories("${_gf_msvc_include_dir}")
    endif()
  endforeach()

  file(GLOB _gf_windows_sdk_include_dirs
    "C:/Program Files (x86)/Windows Kits/10/Include/*/ucrt"
    "C:/Program Files (x86)/Windows Kits/10/Include/*/shared"
    "C:/Program Files (x86)/Windows Kits/10/Include/*/um"
    "C:/Program Files (x86)/Windows Kits/10/Include/*/winrt"
    "C:/Program Files (x86)/Windows Kits/10/Include/*/cppwinrt")
  list(SORT _gf_windows_sdk_include_dirs COMPARE NATURAL ORDER DESCENDING)
  foreach(_gf_windows_sdk_include_dir IN LISTS _gf_windows_sdk_include_dirs)
    if(EXISTS "${_gf_windows_sdk_include_dir}")
      include_directories("${_gf_windows_sdk_include_dir}")
    endif()
  endforeach()

  file(GLOB _gf_msvc_lib_dirs
    "C:/Program Files (x86)/Microsoft Visual Studio/2022/*/VC/Tools/MSVC/*/lib/x64")
  list(SORT _gf_msvc_lib_dirs COMPARE NATURAL ORDER DESCENDING)
  if(_gf_msvc_lib_dirs)
    list(GET _gf_msvc_lib_dirs 0 _gf_msvc_lib_dir)
    link_directories("${_gf_msvc_lib_dir}")
  endif()

  file(GLOB _gf_windows_sdk_lib_dirs
    "C:/Program Files (x86)/Windows Kits/10/Lib/*/um/x64")
  list(SORT _gf_windows_sdk_lib_dirs COMPARE NATURAL ORDER DESCENDING)
  foreach(_gf_windows_sdk_lib_dir IN LISTS _gf_windows_sdk_lib_dirs)
    if(EXISTS "${_gf_windows_sdk_lib_dir}")
      link_directories("${_gf_windows_sdk_lib_dir}")
    endif()
  endforeach()
  file(GLOB _gf_windows_ucrt_lib_dirs
    "C:/Program Files (x86)/Windows Kits/10/Lib/*/ucrt/x64")
  list(SORT _gf_windows_ucrt_lib_dirs COMPARE NATURAL ORDER DESCENDING)
  foreach(_gf_windows_ucrt_lib_dir IN LISTS _gf_windows_ucrt_lib_dirs)
    if(EXISTS "${_gf_windows_ucrt_lib_dir}")
      link_directories("${_gf_windows_ucrt_lib_dir}")
    endif()
  endforeach()
else()
  add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:-Wall> $<$<COMPILE_LANGUAGE:C,CXX>:-Wextra>)
endif()

find_package(Qt6 6.5 CONFIG REQUIRED COMPONENTS Core)

add_library(gf_engine STATIC
  src/core/Quadtree.cpp src/core/Synthetic.cpp src/core/Flora.cpp
  src/capture/AviWriter.cpp
  src/data/Codecs.cpp src/data/Tiff.cpp src/data/Raster.cpp src/data/LocalLayer.cpp src/data/Mvt.cpp src/data/Greenery.cpp src/data/LidarRoof.cpp src/data/StreetPhoto.cpp src/data/Vegetation.cpp src/data/VectorTile.cpp src/data/WorldWindConfig.cpp
  src/app/LayerState.cpp
  src/compute/relief_cpu.c src/compute/ReliefProcessor.cpp
  src/render/GlobeRenderer.cpp src/render/Vk.cpp src/render/Upscaler.cpp src/render/TreeModels.cpp)
target_include_directories(gf_engine PUBLIC src)
target_link_libraries(gf_engine PUBLIC Qt6::Core)
find_package(Vulkan QUIET)
if(Vulkan_FOUND)
  target_link_libraries(gf_engine PUBLIC Vulkan::Headers)
elseif(DEFINED ENV{VULKAN_SDK})
  target_include_directories(gf_engine PUBLIC "$ENV{VULKAN_SDK}/Include")
endif()
if(UNIX)
  target_link_libraries(gf_engine PUBLIC m)
endif()

if(GF_ENABLE_GDAL)
  find_package(GDAL 3.0 QUIET)
  if(GDAL_FOUND)
    target_sources(gf_engine PRIVATE src/data/GdalRaster.cpp)
    target_compile_definitions(gf_engine PUBLIC GF_WITH_GDAL)
    target_link_libraries(gf_engine PUBLIC GDAL::GDAL)
    message(STATUS "GDAL ${GDAL_VERSION} activé")
  else()
    message(STATUS "GDAL absent : fichiers locaux limités aux GeoTIFF et ASC")
  endif()
endif()

if(GF_ENABLE_CUDA)
  include(CheckLanguage)
  check_language(CUDA)
  if(CMAKE_CUDA_COMPILER)
    if(NOT DEFINED CMAKE_CUDA_ARCHITECTURES)
      # RTX 50 (Blackwell) = compute capability 12.0, à partir de CUDA 12.8.
      set(CMAKE_CUDA_ARCHITECTURES 120 CACHE STRING "Architectures CUDA")
    endif()
    enable_language(CUDA)
    if(CMAKE_CUDA_COMPILER_VERSION VERSION_LESS 12.8 AND "120" IN_LIST CMAKE_CUDA_ARCHITECTURES)
      message(FATAL_ERROR "CUDA 12.8 ou plus récent requis pour une RTX 50 "
                          "(ou -DGF_ENABLE_CUDA=OFF, ou -DCMAKE_CUDA_ARCHITECTURES=<autre>).")
    endif()
    # Bibliothèque séparée : nvcc ne voit jamais les options de compilation de Qt.
    add_library(gf_cuda STATIC src/compute/relief_cuda.cu)
    target_compile_definitions(gf_cuda PUBLIC GF_WITH_CUDA)
    target_link_libraries(gf_engine PUBLIC gf_cuda)
    message(STATUS "CUDA ${CMAKE_CUDA_COMPILER_VERSION} activé, architectures : ${CMAKE_CUDA_ARCHITECTURES}")
  else()
    message(STATUS "CUDA absent : le relief sera calculé en C sur le processeur")
  endif()
endif()

if(GF_BUILD_APP)
  find_package(Qt6 6.5 CONFIG REQUIRED COMPONENTS Widgets OpenGLWidgets Network)
  qt_standard_project_setup()
  qt_add_executable(GlobeFusion WIN32
    src/app/main.cpp
    src/app/AppConfig.h src/app/AppConfig.cpp
    src/app/PlaceSearch.h src/app/PlaceSearch.cpp src/app/StreetPhotos.cpp
    src/app/GraphicsBackend.h src/app/GraphicsBackend.cpp
    src/app/LayerCatalog.h src/app/LayerCatalog.cpp
    src/app/TileFetcher.h src/app/TileFetcher.cpp
    src/app/GlobeWidget.h src/app/GlobeWidget.cpp
    src/app/Controls.h src/app/VideoRecorder.h src/app/VideoRecorder.cpp
    src/app/ColumnLayout.h src/app/OverlayPanel.h src/app/OverlayPanel.cpp src/app/DataPanel.h src/app/DataPanel.cpp
    src/app/ToolPanel.h src/app/ToolPanel.cpp
    src/app/MainWindow.h src/app/MainWindow.cpp)
  target_link_libraries(GlobeFusion PRIVATE gf_engine Qt6::Widgets Qt6::OpenGLWidgets Qt6::Network)
  # Shaders et couches lus à côté de l'exécutable.
  find_program(GF_GLSLC_EXECUTABLE
    NAMES glslc
    HINTS "$ENV{VULKAN_SDK}/Bin" "C:/VulkanSDK/*/Bin"
  )
  add_custom_command(TARGET GlobeFusion POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/shaders" "$<TARGET_FILE_DIR:GlobeFusion>/shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/data" "$<TARGET_FILE_DIR:GlobeFusion>/data"
    VERBATIM)
  if(GF_GLSLC_EXECUTABLE)
    file(GLOB GF_SHADER_SOURCES CONFIGURE_DEPENDS
      "${CMAKE_SOURCE_DIR}/shaders/*.vert"
      "${CMAKE_SOURCE_DIR}/shaders/*.frag"
      "${CMAKE_SOURCE_DIR}/shaders/*.comp")
    foreach(GF_SHADER_SOURCE IN LISTS GF_SHADER_SOURCES)
      get_filename_component(GF_SHADER_NAME "${GF_SHADER_SOURCE}" NAME)
      add_custom_command(TARGET GlobeFusion POST_BUILD
        COMMAND "${GF_GLSLC_EXECUTABLE}" --target-env=vulkan1.3 -O
          "${GF_SHADER_SOURCE}" -o "$<TARGET_FILE_DIR:GlobeFusion>/shaders/${GF_SHADER_NAME}.spv"
        DEPENDS "${GF_SHADER_SOURCE}"
        COMMENT "Compilation SPIR-V : ${GF_SHADER_NAME}"
        VERBATIM)
    endforeach()
  else()
    message(WARNING "glslc introuvable : les shaders seront recompilés au lancement si glslc est disponible")
  endif()
  if(WIN32 AND TARGET Qt6::windeployqt)
    add_custom_command(TARGET GlobeFusion POST_BUILD
      COMMAND Qt6::windeployqt --no-translations "$<TARGET_FILE:GlobeFusion>")
  endif()
endif()

if(GF_BUILD_TESTS)
  enable_testing()
  add_executable(core_tests tests/core_tests.cpp)
  target_link_libraries(core_tests PRIVATE gf_engine)
  add_test(NAME core COMMAND core_tests)
  add_executable(raster_tests tests/raster_tests.cpp)
  target_link_libraries(raster_tests PRIVATE gf_engine)
  add_test(NAME raster COMMAND raster_tests)
  add_executable(gf_mjpeg2avi tests/gf_mjpeg2avi.cpp)
  target_link_libraries(gf_mjpeg2avi PRIVATE gf_engine)
  add_executable(gf_rasterinfo tests/gf_rasterinfo.cpp)
  target_link_libraries(gf_rasterinfo PRIVATE gf_engine)
  if(UNIX AND NOT APPLE)
    add_executable(layer_tests tests/layer_tests.cpp)
    target_link_libraries(layer_tests PRIVATE gf_engine)
    add_test(NAME layers COMMAND layer_tests ${CMAKE_SOURCE_DIR}/shaders)
    set_tests_properties(layers PROPERTIES SKIP_RETURN_CODE 77)   # pas de GPU ni de Mesa récent
    add_executable(film tests/film.cpp)
    target_link_libraries(film PRIVATE gf_engine)
  endif()
endif()
