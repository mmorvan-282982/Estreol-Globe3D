cmake_minimum_required(VERSION 3.24)
project(EstreolGlobe3D VERSION 2.1.0 LANGUAGES C CXX)

option(GF_ENABLE_CUDA "Calcul du relief sur GPU NVIDIA si CUDA est installé" ON)
option(GF_ENABLE_GDAL "Lire d'autres formats et projections si GDAL est installé" ON)
option(GF_BUILD_APP "Construire l'application Qt 6" ON)
option(GF_BUILD_TESTS "Construire les tests" ON)
set(GF_STREAMLINE_DIR "" CACHE PATH "Dossier du SDK NVIDIA Streamline (include, bin/x64), pour DLSS ; vide pour s'en passer")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
if(MSVC)
  add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:/utf-8> $<$<COMPILE_LANGUAGE:C,CXX>:/W3>)
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:-Wall> $<$<COMPILE_LANGUAGE:C,CXX>:-Wextra>)
endif()

# find_package(Qt6 6.5 REQUIRED COMPONENTS Core)
# En-têtes et compilateur de shaders du SDK Vulkan. Aucune bibliothèque à lier : le moteur charge Vulkan à l'exécution.
find_package(Vulkan 1.3 REQUIRED COMPONENTS glslc)

add_library(gf_engine STATIC
  src/core/Flora.cpp src/core/Crops.cpp src/core/Facades.cpp src/core/Quadtree.cpp
  src/capture/AviWriter.cpp
  src/data/Codecs.cpp src/data/Tiff.cpp src/data/HeightReply.cpp src/data/Raster.cpp src/data/LocalLayer.cpp src/data/WorldWindConfig.cpp
  src/data/Mvt.cpp src/data/VectorTile.cpp src/data/OpenModels.cpp src/data/HeritageModels.cpp src/data/HarbourModels.cpp src/data/Rivers.cpp src/data/Greenery.cpp src/data/Fields.cpp src/data/Vegetation.cpp
  src/data/LidarRoof.cpp src/data/StreetPhoto.cpp
  src/compute/relief_cpu.c src/compute/ReliefProcessor.cpp
  src/render/Vk.cpp src/render/Upscaler.cpp src/render/TreeModels.cpp src/render/VegetationLod.cpp src/render/FacadeModels.cpp src/render/GlobeRenderer.cpp src/render/GlobeRays.cpp)
target_include_directories(gf_engine PUBLIC src)
target_link_libraries(gf_engine PUBLIC Qt6::Core Vulkan::Headers)
target_compile_definitions(gf_engine PUBLIC VK_NO_PROTOTYPES GF_VERSION=\"${PROJECT_VERSION}\")
if(UNIX)
  target_link_libraries(gf_engine PUBLIC m)
endif()

# DLSS. Le programme démarre aussi sans les bibliothèques de Streamline : elles sont chargées à l'exécution si elles sont présentes.
if(GF_STREAMLINE_DIR)
  if(NOT EXISTS "${GF_STREAMLINE_DIR}/include/sl_dlss.h")
    message(FATAL_ERROR "GF_STREAMLINE_DIR : ${GF_STREAMLINE_DIR}/include/sl_dlss.h est introuvable")
  endif()
  target_compile_definitions(gf_engine PRIVATE GF_WITH_STREAMLINE)
  target_include_directories(gf_engine PRIVATE "${GF_STREAMLINE_DIR}/include")
  include(CheckCXXSourceCompiles)
  set(CMAKE_REQUIRED_INCLUDES "${GF_STREAMLINE_DIR}/include")
  check_cxx_source_compiles("
    #include <sl.h>
    #include <sl_dlss_nr.h>
    int main() {
      sl::DLSSNRConstants options{};
      options.mode = sl::DLSSNRMode::eOn;
      options.intensity = 1.0f;
      options.localToneStrength = 1.0f;
      options.localStructureStrength = 1.0f;
      options.globalToneStrength = 1.0f;
      options.skinStructureStrength = 1.0f;
      using OptionsFunction = decltype(&slDLSSNRSetOptions);
      return int(sizeof(options) == 0 || sizeof(OptionsFunction) == 0);
    }" GF_STREAMLINE_HAS_DLSS_NR)
  unset(CMAKE_REQUIRED_INCLUDES)
  if(GF_STREAMLINE_HAS_DLSS_NR)
    target_compile_definitions(gf_engine PRIVATE GF_WITH_DLSS_NR)
    message(STATUS "DLSS neural rendering enabled by sl_dlss_nr.h")
  else()
    message(STATUS "Streamline DLSS neural-rendering API unavailable: DLSS-NR disabled")
  endif()
  message(STATUS "Streamline activé : ${GF_STREAMLINE_DIR}")
else()
  message(STATUS "Streamline absent : pas de DLSS, le moteur utilise son propre cumul temporel")
endif()

# Shaders : chaque source devient un fichier .spv, contrôlé à la compilation et non au démarrage.
set(GF_SPIRV "${CMAKE_BINARY_DIR}/spirv")
file(GLOB GF_SHADERS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/shaders/*.vert" "${CMAKE_SOURCE_DIR}/shaders/*.frag" "${CMAKE_SOURCE_DIR}/shaders/*.comp")
file(GLOB GF_SHADER_PARTS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/shaders/*.glsl")
set(GF_SPIRV_FILES)
foreach(shader ${GF_SHADERS})
  get_filename_component(name "${shader}" NAME)
  add_custom_command(OUTPUT "${GF_SPIRV}/${name}.spv"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${GF_SPIRV}"
    COMMAND Vulkan::glslc --target-env=vulkan1.3 -O "${shader}" -o "${GF_SPIRV}/${name}.spv"
    DEPENDS "${shader}" ${GF_SHADER_PARTS} VERBATIM)
  list(APPEND GF_SPIRV_FILES "${GF_SPIRV}/${name}.spv")
endforeach()
# Variantes qui lancent des rayons (VK_KHR_ray_query) ; le moteur ne les lit que si la carte sait le faire.
foreach(name terrain building tree light reflect)
  add_custom_command(OUTPUT "${GF_SPIRV}/${name}.rays.frag.spv"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${GF_SPIRV}"
    COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -DGF_RAYS=1 "${CMAKE_SOURCE_DIR}/shaders/${name}.frag" -o "${GF_SPIRV}/${name}.rays.frag.spv"
    DEPENDS "${CMAKE_SOURCE_DIR}/shaders/${name}.frag" ${GF_SHADER_PARTS} VERBATIM)
  list(APPEND GF_SPIRV_FILES "${GF_SPIRV}/${name}.rays.frag.spv")
endforeach()
# Le programme lit les shaders dans ce dossier. La copie est faite ici, et non après l'édition de liens : sinon, modifier un shader sans toucher au
# C++ laisserait l'ancien en place. GF_SPIRV passe en dernier : un .spv oublié dans les sources donnerait une Terre toute bleue.
set(GF_SHADER_RUNTIME "${CMAKE_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${GF_SHADER_RUNTIME}")
file(GENERATE OUTPUT "${GF_SHADER_RUNTIME}/version.txt" CONTENT "${PROJECT_VERSION}\n")   # lu au démarrage, par le programme et par les tests
add_custom_target(gf_shaders ALL
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/shaders" "${GF_SHADER_RUNTIME}"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${GF_SPIRV}" "${GF_SHADER_RUNTIME}"
  DEPENDS ${GF_SPIRV_FILES} VERBATIM)
file(GLOB GF_STRAY_SPIRV "${CMAKE_SOURCE_DIR}/shaders/*.spv")
if(GF_STRAY_SPIRV)
  message(WARNING "Shaders compilés périmés dans les sources, à supprimer : ${GF_STRAY_SPIRV}")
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
  find_package(Qt6 6.5 REQUIRED COMPONENTS Gui Network Qml Quick QuickControls2 LinguistTools)
  qt_standard_project_setup()
  set(GF_APP_SOURCES
    src/app/main.cpp
    src/app/Backend.h src/app/Backend.cpp src/app/LayerModel.h src/app/LayerModel.cpp src/app/Controls.h src/app/Controls.cpp
    src/app/GlobeView.h src/app/GlobeView.cpp
    src/app/LayerCatalog.h src/app/LayerCatalog.cpp
    src/app/AppConfig.h src/app/AppConfig.cpp src/app/LayerState.cpp
    src/app/Coordinates.h src/app/PlaceSearch.h src/app/PlaceSearch.cpp
    src/app/FetchQueue.h src/app/TileFetcher.h src/app/TileFetcher.cpp
    src/app/StreetPhotos.h src/app/StreetPhotos.cpp
    src/app/VideoRecorder.h src/app/VideoRecorder.cpp
    src/app/Language.h src/app/Language.cpp)
  qt_add_executable(EstreolGlobe3D WIN32 ${GF_APP_SOURCES})
  # Interface QML et traductions, intégrées à l'exécutable par estreol.qrc. Les .ts sont des sources : lrelease les compile en .qm, seul format lu par Qt.
  set(GF_TS translations/estreol_en.ts translations/estreol_es.ts)
  foreach(ts ${GF_TS})
    string(REGEX REPLACE "[.]ts$" ".qm" qm "${CMAKE_SOURCE_DIR}/${ts}")
    add_custom_command(OUTPUT "${qm}" COMMAND Qt6::lrelease "${CMAKE_SOURCE_DIR}/${ts}" -qm "${qm}" DEPENDS "${CMAKE_SOURCE_DIR}/${ts}" VERBATIM)
  endforeach()
  qt_add_resources(GF_RESOURCES estreol.qrc)
  target_sources(EstreolGlobe3D PRIVATE ${GF_RESOURCES})
  # Un fichier oublié dans estreol.qrc ne se verrait qu'à l'exécution.
  file(GLOB GF_QML RELATIVE "${CMAKE_SOURCE_DIR}" CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/qml/*.qml")
  file(READ estreol.qrc GF_QRC)
  foreach(file ${GF_QML})
    string(FIND "${GF_QRC}" ">${file}<" found)
    if(found EQUAL -1)
      message(FATAL_ERROR "${file} manque dans estreol.qrc")
    endif()
  endforeach()
  # Ancienne interface Qt Widgets : ces fichiers ne sont plus compilés.
  file(GLOB GF_OLD_UI src/app/MainWindow.* src/app/GlobeWidget.* src/app/OverlayPanel.* src/app/ColumnLayout.h src/app/DataPanel.* src/app/ToolPanel.*
       src/app/TerrainPanels.* src/app/SettingsPanel.* src/app/LogPanel.*)
  if(GF_OLD_UI)
    message(STATUS "Anciens fichiers d'interface, à supprimer : ${GF_OLD_UI}")
  endif()
  # Copie intégrée du catalogue, utilisée si le dossier data manque ou est illisible.
  qt_add_resources(EstreolGlobe3D defaults PREFIX "/" FILES data/worldwind.json)
  # Met à jour les .ts après un changement de texte. Les sources sont en français ; catalog_names.h n'est lu qu'ici, pour les noms venus des fichiers de données.
  get_target_property(GF_ENGINE_SOURCES gf_engine SOURCES)
  set(GF_TRANSLATED ${GF_APP_SOURCES} ${GF_QML} ${GF_ENGINE_SOURCES} src/data/GdalRaster.cpp translations/catalog_names.h)
  list(REMOVE_DUPLICATES GF_TRANSLATED)
  add_custom_target(update_translations COMMAND Qt6::lupdate ${GF_TRANSLATED} -ts ${GF_TS} WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
  target_link_libraries(EstreolGlobe3D PRIVATE gf_engine Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2)
  add_dependencies(EstreolGlobe3D gf_shaders)
  # Shaders et couches lus à côté de l'exécutable.
  add_custom_command(TARGET EstreolGlobe3D POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${GF_SHADER_RUNTIME}" "$<TARGET_FILE_DIR:EstreolGlobe3D>/shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/data" "$<TARGET_FILE_DIR:EstreolGlobe3D>/data")
  # Bibliothèques signées de NVIDIA. sl.dlss_nr et son modèle ne sont copiés que s'ils sont dans le SDK : ils ne sont pas publics.
  if(GF_STREAMLINE_DIR)
    if(WIN32)
      file(GLOB streamline "${GF_STREAMLINE_DIR}/bin/x64/sl.interposer.dll" "${GF_STREAMLINE_DIR}/bin/x64/sl.common.dll" "${GF_STREAMLINE_DIR}/bin/x64/sl.dlss.dll"
           "${GF_STREAMLINE_DIR}/bin/x64/sl.dlss_nr.dll" "${GF_STREAMLINE_DIR}/bin/x64/nvngx_dlss.dll" "${GF_STREAMLINE_DIR}/bin/x64/nvngx_dlssnr.dll")
    else()
      file(GLOB streamline "${GF_STREAMLINE_DIR}/lib/*.so*")
    endif()
    add_custom_command(TARGET EstreolGlobe3D POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:EstreolGlobe3D>/streamline"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different ${streamline} "$<TARGET_FILE_DIR:EstreolGlobe3D>/streamline")
  endif()
  if(WIN32 AND TARGET Qt6::windeployqt)
    add_custom_command(TARGET EstreolGlobe3D POST_BUILD
      COMMAND Qt6::windeployqt --qmldir "${CMAKE_SOURCE_DIR}/src/qml" "$<TARGET_FILE:EstreolGlobe3D>")
  endif()
endif()

if(GF_BUILD_TESTS)
  enable_testing()
  add_executable(core_tests tests/core_tests.cpp tests/Synthetic.cpp src/app/LayerState.cpp)
  target_link_libraries(core_tests PRIVATE gf_engine)
  add_test(NAME core COMMAND core_tests)
  add_executable(raster_tests tests/raster_tests.cpp)
  target_link_libraries(raster_tests PRIVATE gf_engine)
  add_test(NAME raster COMMAND raster_tests)
  add_executable(gf_mjpeg2avi tests/gf_mjpeg2avi.cpp)
  target_link_libraries(gf_mjpeg2avi PRIVATE gf_engine)
  add_executable(gf_rasterinfo tests/gf_rasterinfo.cpp)
  target_link_libraries(gf_rasterinfo PRIVATE gf_engine)
  add_executable(street_tests tests/street_tests.cpp)
  target_link_libraries(street_tests PRIVATE gf_engine)
  add_test(NAME street COMMAND street_tests)
  if(GF_BUILD_APP)
    qt_add_executable(street_photo_tests tests/street_photo_tests.cpp src/app/StreetPhotos.cpp src/app/StreetPhotos.h)
    target_link_libraries(street_photo_tests PRIVATE gf_engine Qt6::Gui Qt6::Network)
    add_test(NAME street_photos COMMAND street_photo_tests)
  endif()
  # Rendu sans fenêtre, sur toute carte ou pilote logiciel offrant Vulkan 1.3 ; ignoré sinon.
  foreach(name layer building vegetation vulkan light)
    add_executable(${name}_tests tests/${name}_tests.cpp tests/Synthetic.cpp)
    target_link_libraries(${name}_tests PRIVATE gf_engine)
    add_dependencies(${name}_tests gf_shaders)
    add_test(NAME ${name}s COMMAND ${name}_tests "${GF_SHADER_RUNTIME}")
    set_tests_properties(${name}s PROPERTIES SKIP_RETURN_CODE 77)
  endforeach()
  add_executable(film tests/film.cpp tests/Synthetic.cpp)
  target_link_libraries(film PRIVATE gf_engine)
  add_dependencies(film gf_shaders)
endif()
