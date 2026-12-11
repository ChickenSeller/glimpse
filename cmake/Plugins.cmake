# Engine plugins (Windows): the engines' native libraries are not shipped
# with Glimpse but as plugins, each with a version of its own, installed into
# plugins/<id>/ beside config.ini (see src/plugins/PluginStore.h).
#
#   glimpse_engine_plugin(<id> NAME <name> FILES <file or $<TARGET_FILE:...>>...
#                         [DEPENDS <target>...])
#
# copies the files into <build>/plugins/<id>/ with its plugin.json after
# Glimpse is built, so that a build runs its engines as an installed Glimpse
# does; the target plugin-zips packs each into
# <build>/plugin-zips/glimpse-plugin-<id>-<version>-api<api>-windows-x64.zip
# (the name is all the package registry keeps: deploy/nginx/ reads the
# plugin's version and interface version from it).
#
# A plugin's version is raised whenever what it holds changes, and its api
# (src/plugins/PluginStore.cpp, Plugins::engineApi()) whenever Glimpse calls
# it differently.

set(GLIMPSE_PLUGIN_VERSION_ocr-paddle 1.0.0)
set(GLIMPSE_PLUGIN_API_ocr-paddle 1)
set(GLIMPSE_PLUGIN_VERSION_ocr-tesseract 1.0.0)
set(GLIMPSE_PLUGIN_API_ocr-tesseract 1)
set(GLIMPSE_PLUGIN_VERSION_translate-llama 1.0.0)
set(GLIMPSE_PLUGIN_API_translate-llama 1)
set(GLIMPSE_PLUGIN_VERSION_translate-firefox 1.0.0)
set(GLIMPSE_PLUGIN_API_translate-firefox 1)

set(GLIMPSE_PLUGIN_BUILD_DIR "${CMAKE_BINARY_DIR}/plugins")
set(GLIMPSE_PLUGIN_ZIP_DIR "${CMAKE_BINARY_DIR}/plugin-zips")
set_property(GLOBAL PROPERTY GLIMPSE_ENGINE_PLUGINS "")

function(glimpse_engine_plugin id)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "NAME" "FILES;DEPENDS")
    set(version "${GLIMPSE_PLUGIN_VERSION_${id}}")
    set(api "${GLIMPSE_PLUGIN_API_${id}}")
    if(NOT version OR NOT api)
        message(FATAL_ERROR "glimpse_engine_plugin(${id}): no version or api set in cmake/Plugins.cmake")
    endif()
    set(dir "${GLIMPSE_PLUGIN_BUILD_DIR}/${id}")
    set(commands COMMAND ${CMAKE_COMMAND} -E make_directory "${dir}")
    foreach(file IN LISTS arg_FILES)
        list(APPEND commands COMMAND ${CMAKE_COMMAND} -E copy_if_different "${file}" "${dir}")
    endforeach()
    add_custom_target(plugin-${id} ALL
        ${commands}
        COMMAND ${CMAKE_COMMAND} -DDIR=${dir} -DID=${id} -DVERSION=${version} -DAPI=${api}
                "-DNAME=${arg_NAME}" -DPLATFORM=windows-x64
                -P "${PROJECT_SOURCE_DIR}/tools/plugin-manifest.cmake"
        COMMENT "Engine plugin ${id} ${version}"
        VERBATIM)
    if(arg_DEPENDS)
        add_dependencies(plugin-${id} ${arg_DEPENDS})
    endif()
    set_property(GLOBAL APPEND PROPERTY GLIMPSE_ENGINE_PLUGINS "${id}")
endfunction()

# After every glimpse_engine_plugin() call.
function(glimpse_plugin_zips)
    get_property(ids GLOBAL PROPERTY GLIMPSE_ENGINE_PLUGINS)
    set(commands "")
    set(depends "")
    foreach(id IN LISTS ids)
        list(APPEND commands COMMAND ${CMAKE_COMMAND} -DDIR=${GLIMPSE_PLUGIN_BUILD_DIR}/${id}
             "-DZIP=${GLIMPSE_PLUGIN_ZIP_DIR}/glimpse-plugin-${id}-${GLIMPSE_PLUGIN_VERSION_${id}}-api${GLIMPSE_PLUGIN_API_${id}}-windows-x64.zip"
             -P "${PROJECT_SOURCE_DIR}/tools/pack-plugin.cmake")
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
