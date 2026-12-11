# Writes the plugin.json of an engine plugin folder: every file in it, with
# its size and SHA-256 (see src/plugins/PluginStore.h).
#
#   cmake -DDIR=<folder> -DID=<id> -DVERSION=<x.y.z> -DAPI=<n> -DNAME=<name>
#         -DPLATFORM=<windows-x64> -P plugin-manifest.cmake

foreach(var DIR ID VERSION API NAME PLATFORM)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "plugin-manifest.cmake: ${var} is not set")
    endif()
endforeach()

file(GLOB_RECURSE files RELATIVE "${DIR}" "${DIR}/*")
list(REMOVE_ITEM files plugin.json)
list(SORT files)
set(entries "")
foreach(file IN LISTS files)
    file(SHA256 "${DIR}/${file}" sha)
    file(SIZE "${DIR}/${file}" size)
    string(APPEND entries "    {\"path\": \"${file}\", \"sha256\": \"${sha}\", \"size\": ${size}},\n")
endforeach()
string(REGEX REPLACE ",\n$" "\n" entries "${entries}")

file(CONFIGURE OUTPUT "${DIR}/plugin.json" CONTENT [=[{
  "id": "@ID@",
  "version": "@VERSION@",
  "kind": "engine",
  "engine": "@ID@",
  "platform": "@PLATFORM@",
  "api": @API@,
  "name": "@NAME@",
  "files": [
@entries@  ]
}
]=] @ONLY)
