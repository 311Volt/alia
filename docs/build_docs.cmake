# Builds the documentation:
#
#   cmake [-DOUTPUT_DIR=<dir>] [-DMRDOCS=<mrdocs executable>] -P docs/build_docs.cmake
#
# First refreshes the code blocks in docs/tutorials from the programs they quote,
# then generates the API reference with MrDocs. Without -DMRDOCS, the pinned
# release is downloaded into OUTPUT_DIR.
cmake_minimum_required(VERSION 3.16)

get_filename_component(source_dir "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT OUTPUT_DIR)
  set(OUTPUT_DIR "${source_dir}/build/docs")
endif()
get_filename_component(OUTPUT_DIR "${OUTPUT_DIR}" ABSOLUTE)

# -- Tutorial snippets --------------------------------------------------------
#
# In a tutorial, everything between these two lines is generated:
#
#   <!-- snippet: path/from/repository/root.cpp#name -->
#   <!-- /snippet -->
#
# from the lines of that file between two `//! [name]` markers.
#
# C++ is full of semicolons and brackets, so it is only ever handled as whole,
# quoted strings, never as CMake lists.
function(alia_read_snippet reference result)
  if(NOT reference MATCHES "^([^#]+)#(.+)$")
    message(FATAL_ERROR "Bad snippet reference: ${reference}")
  endif()
  set(file "${source_dir}/${CMAKE_MATCH_1}")
  set(marker "//! [${CMAKE_MATCH_2}]")
  file(READ "${file}" code)
  string(REPLACE "\r\n" "\n" code "${code}")

  string(FIND "${code}" "${marker}" begin)
  string(FIND "${code}" "${marker}" end REVERSE)
  if(begin EQUAL -1 OR begin EQUAL end)
    message(FATAL_ERROR "${file} needs two '${marker}' lines")
  endif()
  string(SUBSTRING "${code}" ${begin} -1 rest)
  string(FIND "${rest}" "\n" newline)
  math(EXPR begin "${begin} + ${newline} + 1")
  math(EXPR length "${end} - ${begin}")
  string(SUBSTRING "${code}" ${begin} ${length} snippet)

  # Drop the closing marker's indentation, then the first line's indentation
  # from every line.
  string(REGEX REPLACE "\n[ \t]*$" "\n" snippet "${snippet}")
  string(REGEX MATCH "^[ \t]+" indent "${snippet}")
  if(indent)
    string(REPLACE "\n${indent}" "\n" snippet "\n${snippet}")
    string(SUBSTRING "${snippet}" 1 -1 snippet)
  endif()
  set(${result} "${snippet}" PARENT_SCOPE)
endfunction()

function(alia_update_tutorial tutorial)
  file(READ "${tutorial}" rest)
  string(REPLACE "\r\n" "\n" rest "${rest}")
  set(original "${rest}")
  set(updated "")
  set(open "<!-- snippet: ")
  set(close "<!-- /snippet -->")
  while(TRUE)
    string(FIND "${rest}" "${open}" at)
    if(at EQUAL -1)
      break()
    endif()
    string(SUBSTRING "${rest}" 0 ${at} before)
    string(SUBSTRING "${rest}" ${at} -1 rest)
    if(NOT rest MATCHES "^<!-- snippet: ([^\n]+) -->\n")
      message(FATAL_ERROR "Bad snippet line in ${tutorial}")
    endif()
    set(reference "${CMAKE_MATCH_1}")
    string(FIND "${rest}" "${close}" end)
    if(end EQUAL -1)
      message(FATAL_ERROR "Unclosed snippet ${reference} in ${tutorial}")
    endif()
    string(LENGTH "${close}" close_length)
    math(EXPR end "${end} + ${close_length}")
    string(SUBSTRING "${rest}" ${end} -1 rest)

    alia_read_snippet("${reference}" snippet)
    string(APPEND updated
        "${before}${open}${reference} -->\n```cpp\n${snippet}```\n${close}")
  endwhile()
  string(APPEND updated "${rest}")

  if(NOT updated STREQUAL original)
    file(WRITE "${tutorial}" "${updated}")
    message(STATUS "Updated ${tutorial}")
  endif()
endfunction()

file(GLOB tutorials "${source_dir}/docs/tutorials/*.md")
foreach(tutorial IN LISTS tutorials)
  alia_update_tutorial("${tutorial}")
endforeach()

# -- API reference ------------------------------------------------------------

set(version 2026.11.10)
if(CMAKE_HOST_WIN32)
  set(archive MrDocs-${version}-win64.7z)
  set(hash 9e1074965866c994c0603b62b2ffd4f5d6be6b6e222f01e6a5cdf3133375dc18)
elseif(CMAKE_HOST_APPLE)
  set(archive MrDocs-${version}-Darwin.tar.xz)
  set(hash 43531f3071be4291c54e8fe0658fd9daafd2079c75584c4af76854d1df28a4b5)
else()
  set(archive MrDocs-${version}-Linux.tar.xz)
  set(hash c7e24b9986ec27740582a01b8ca6f86efcda105d0eaedb5faf10d9acf563ef14)
endif()

if(NOT MRDOCS)
  set(tool_dir "${OUTPUT_DIR}/mrdocs-${version}")
  # The directory inside the archive is named after another version number.
  file(GLOB MRDOCS "${tool_dir}/*/bin/mrdocs" "${tool_dir}/*/bin/mrdocs.exe")
  if(NOT MRDOCS)
    message(STATUS "Downloading ${archive}")
    file(DOWNLOAD
        "https://github.com/cppalliance/mrdocs/releases/download/${version}/${archive}"
        "${tool_dir}/${archive}"
        EXPECTED_HASH SHA256=${hash}
        STATUS status
        SHOW_PROGRESS)
    list(GET status 0 code)
    if(NOT code EQUAL 0)
      message(FATAL_ERROR "Download failed: ${status}")
    endif()
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E tar xf "${archive}"
        WORKING_DIRECTORY "${tool_dir}"
        RESULT_VARIABLE code)
    file(GLOB MRDOCS "${tool_dir}/*/bin/mrdocs" "${tool_dir}/*/bin/mrdocs.exe")
    if(NOT code EQUAL 0 OR NOT MRDOCS)
      message(FATAL_ERROR "Could not extract ${tool_dir}/${archive}")
    endif()
    file(REMOVE "${tool_dir}/${archive}")
  endif()
endif()

# Start clean, so pages of removed symbols do not linger.
file(REMOVE_RECURSE "${OUTPUT_DIR}/reference")
execute_process(
    COMMAND "${MRDOCS}" "${source_dir}/docs/mrdocs.yml" "--output=${OUTPUT_DIR}/reference"
    RESULT_VARIABLE code)
if(NOT code EQUAL 0)
  message(FATAL_ERROR "MrDocs failed (${code})")
endif()
message(STATUS "API reference: ${OUTPUT_DIR}/reference/index.html")
