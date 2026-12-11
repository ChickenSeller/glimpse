# Packs a plugin folder (plugin.json and its files) into a zip, the files at
# its top, as Glimpse installs them (see src/plugins/PluginStore.h).
#
#   cmake -DDIR=<folder> -DZIP=<file.zip> -P pack-plugin.cmake

if(NOT EXISTS "${DIR}/plugin.json")
    message(FATAL_ERROR "pack-plugin.cmake: ${DIR} has no plugin.json")
endif()
file(GLOB_RECURSE files RELATIVE "${DIR}" "${DIR}/*")
list(SORT files)
execute_process(
    COMMAND ${CMAKE_COMMAND} -E tar cf "${ZIP}" --format=zip -- ${files}
    WORKING_DIRECTORY "${DIR}"
    RESULT_VARIABLE result)
if(result)
    message(FATAL_ERROR "pack-plugin.cmake: could not pack ${DIR}")
endif()
message(STATUS "Packed ${ZIP}")
