# Engine plugins: the engines are not shipped with Glimpse but as plugins,
# each with a version of its own, installed into plugins/<id>/ beside
# config.ini (src/plugins/PluginStore.h). Each is a library implementing
# plugin-api/glimpse_plugin.h, its entry, with what the engine needs beside
# it.
#
#   glimpse_plugin_library(<target> <source>...)
#
# makes the shared library of an entry: built with Glimpse's compiler and
# Qt (which the plugin takes from Glimpse at run time), finding the other
# libraries of its folder on Linux through RUNPATH $ORIGIN.
#
#   glimpse_engine_plugin(<id> LIBRARY <target or file> [FILES <file>...] [DEPENDS <target>...])
#
# lays the plugin out in <build>/plugins/<id>/ with its plugin.json after it
# is built, so that a build runs its engines as an installed Glimpse does;
# the target plugin-zips packs each into
#   <build>/plugin-zips/glimpse-plugin-<id>-<version>-api<api>-<platform>.zip
# (the name is all the package registry keeps: deploy/nginx/ reads the
# plugin's version, interface version and system from it).
#
# Each is also installed, as the "engines" component, into plugins/<id>/
# beside the executable: the full package has them (and then needs no
# download for an engine), the minimal one has the "glimpse" component only
# (see the packages in CMakeLists.txt).
#
# A plugin's version is raised whenever what it holds changes; the interface
# version is GP_API_VERSION of plugin-api/glimpse_plugin.h.

set(GLIMPSE_PLUGIN_VERSION_ocr-paddle 2.0.0)
set(GLIMPSE_PLUGIN_VERSION_ocr-tesseract 2.0.0)
set(GLIMPSE_PLUGIN_VERSION_translate-llama 2.0.0)
set(GLIMPSE_PLUGIN_VERSION_translate-firefox 2.0.0)

file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/../plugin-api/glimpse_plugin.h" _api REGEX "^#define GP_API_VERSION ")
string(REGEX REPLACE "^#define GP_API_VERSION ([0-9]+).*" "\\1" GLIMPSE_PLUGIN_API "${_api}")

if(WIN32)
    set(GLIMPSE_PLUGIN_PLATFORM windows-x64)
else()
    set(GLIMPSE_PLUGIN_PLATFORM linux-x64)
endif()
set(GLIMPSE_PLUGIN_BUILD_DIR "${CMAKE_BINARY_DIR}/plugins")
set(GLIMPSE_PLUGIN_ZIP_DIR "${CMAKE_BINARY_DIR}/plugin-zips")
set_property(GLOBAL PROPERTY GLIMPSE_ENGINE_PLUGINS "")

function(glimpse_plugin_library target)
    add_library(${target} SHARED ${ARGN} "${PROJECT_SOURCE_DIR}/plugin-api/glimpse_plugin.h")
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/plugin-api")
    target_compile_definitions(${target} PRIVATE GLIMPSE_PLUGIN_PLATFORM="${GLIMPSE_PLUGIN_PLATFORM}")
    set_target_properties(${target} PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        AUTOMOC OFF
        # The import library stays out of the plugin's folder.
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugin-libs")
    if(WIN32)
        set_target_properties(${target} PROPERTIES PREFIX "")
    else()
        set_target_properties(${target} PROPERTIES
            BUILD_WITH_INSTALL_RPATH ON
            INSTALL_RPATH "$ORIGIN")
    endif()
endfunction()

function(glimpse_engine_plugin id)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "LIBRARY" "FILES;DEPENDS")
    set(version "${GLIMPSE_PLUGIN_VERSION_${id}}")
    if(NOT version)
        message(FATAL_ERROR "glimpse_engine_plugin(${id}): no version set in cmake/Plugins.cmake")
    endif()
    set(dir "${GLIMPSE_PLUGIN_BUILD_DIR}/${id}")
    if(TARGET ${arg_LIBRARY})
        set(library "$<TARGET_FILE:${arg_LIBRARY}>")
        set(library_name "$<TARGET_FILE_NAME:${arg_LIBRARY}>")
        list(APPEND arg_DEPENDS ${arg_LIBRARY})
    else()
        set(library "${arg_LIBRARY}")
        get_filename_component(library_name "${arg_LIBRARY}" NAME)
    endif()
    set(commands COMMAND ${CMAKE_COMMAND} -E make_directory "${dir}")
    foreach(file IN LISTS library arg_FILES)
        list(APPEND commands COMMAND ${CMAKE_COMMAND} -E copy_if_different "${file}" "${dir}")
    endforeach()
    add_custom_target(plugin-${id} ALL
        ${commands}
        COMMAND ${CMAKE_COMMAND} -DDIR=${dir} -DID=${id} -DVERSION=${version} -DLIBRARY=${library_name}
                -P "${PROJECT_SOURCE_DIR}/tools/plugin-manifest.cmake"
        COMMENT "Engine plugin ${id} ${version}"
        VERBATIM)
    if(arg_DEPENDS)
        add_dependencies(plugin-${id} ${arg_DEPENDS})
    endif()
    set_property(GLOBAL APPEND PROPERTY GLIMPSE_ENGINE_PLUGINS "${id}")
    install(DIRECTORY "${dir}/" DESTINATION "${GLIMPSE_INSTALL_BINDIR}/plugins/${id}" COMPONENT engines
            USE_SOURCE_PERMISSIONS)
endfunction()

# After every glimpse_engine_plugin() call.
function(glimpse_plugin_zips)
    get_property(ids GLOBAL PROPERTY GLIMPSE_ENGINE_PLUGINS)
    set(commands "")
    set(depends "")
    foreach(id IN LISTS ids)
        set(name "glimpse-plugin-${id}-${GLIMPSE_PLUGIN_VERSION_${id}}-api${GLIMPSE_PLUGIN_API}-${GLIMPSE_PLUGIN_PLATFORM}.zip")
        list(APPEND commands COMMAND ${CMAKE_COMMAND} -DDIR=${GLIMPSE_PLUGIN_BUILD_DIR}/${id}
             "-DZIP=${GLIMPSE_PLUGIN_ZIP_DIR}/${name}" -P "${PROJECT_SOURCE_DIR}/tools/pack-plugin.cmake")
        list(APPEND depends plugin-${id})
    endforeach()
    add_custom_target(plugin-zips
        COMMAND ${CMAKE_COMMAND} -E rm -rf "${GLIMPSE_PLUGIN_ZIP_DIR}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${GLIMPSE_PLUGIN_ZIP_DIR}"
        ${commands}
        COMMENT "Packing the engine plugins"
        VERBATIM)
    if(depends)
        add_dependencies(plugin-zips ${depends})
    endif()
endfunction()
