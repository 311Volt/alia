function(alia_dependency_options name default_enabled)
  string(TOUPPER "${name}" dep_name)

  option(ALIA_DEP_${dep_name}_ENABLE "Build the bundled ${name} dependency" "${default_enabled}")
  set(ALIA_DEP_${dep_name}_BUILD_TYPE "inherit" CACHE STRING
      "Build type used while configuring the ${name} subproject")
  set_property(CACHE ALIA_DEP_${dep_name}_BUILD_TYPE PROPERTY STRINGS
      inherit Debug Release RelWithDebInfo MinSizeRel)
  set(ALIA_DEP_${dep_name}_CMAKE_OPTS "" CACHE STRING
      "Additional -D options for the ${name} subproject, separated by semicolons")
endfunction()

function(alia_dependency_static_option name default_static)
  string(TOUPPER "${name}" dep_name)
  option(ALIA_DEP_${dep_name}_STATIC "Build the ${name} library as a static library" "${default_static}")
endfunction()

function(alia_dependency_apply_options name)
  string(TOUPPER "${name}" dep_name)
  set(options "${ALIA_DEP_${dep_name}_CMAKE_OPTS}")

  foreach(option_string IN LISTS options)
    separate_arguments(parsed_options NATIVE_COMMAND "${option_string}")
    foreach(option IN LISTS parsed_options)
      if(option MATCHES "^-D([^:=]+)(:([^=]+))?=(.*)$")
        set(cache_name "${CMAKE_MATCH_1}")
        set(cache_type "${CMAKE_MATCH_3}")
        set(cache_value "${CMAKE_MATCH_4}")
        if(cache_type STREQUAL "")
          set(cache_type STRING)
        endif()
        set(${cache_name} "${cache_value}" CACHE ${cache_type}
            "Set by ALIA_DEP_${dep_name}_CMAKE_OPTS" FORCE)
      elseif(option MATCHES "^-D([^:=]+)(:([^=]+))?$")
        set(cache_name "${CMAKE_MATCH_1}")
        set(cache_type "${CMAKE_MATCH_3}")
        if(cache_type STREQUAL "")
          set(cache_type BOOL)
        endif()
        set(${cache_name} ON CACHE ${cache_type}
            "Set by ALIA_DEP_${dep_name}_CMAKE_OPTS" FORCE)
      else()
        message(FATAL_ERROR
            "ALIA_DEP_${dep_name}_CMAKE_OPTS accepts only -D CMake cache options; got '${option}'")
      endif()
    endforeach()
  endforeach()
endfunction()

function(alia_add_dependency_project name source_dir binary_dir)
  string(TOUPPER "${name}" dep_name)
  if(NOT ALIA_DEP_${dep_name}_ENABLE)
    return()
  endif()

  alia_dependency_apply_options("${dep_name}")
  if(DEFINED ALIA_DEP_${dep_name}_STATIC)
    if(ALIA_DEP_${dep_name}_STATIC)
      set(BUILD_SHARED_LIBS OFF)
    else()
      set(BUILD_SHARED_LIBS ON)
    endif()
  endif()
  if(NOT ALIA_DEP_${dep_name}_BUILD_TYPE STREQUAL "inherit")
    set(CMAKE_BUILD_TYPE "${ALIA_DEP_${dep_name}_BUILD_TYPE}")
  endif()

  if(NOT EXISTS "${source_dir}/CMakeLists.txt")
    message(FATAL_ERROR
        "Dependency '${dep_name}' is not initialized at '${source_dir}'. Run 'git submodule update --init --recursive'.")
  endif()
  add_subdirectory("${source_dir}" "${CMAKE_CURRENT_BINARY_DIR}/${binary_dir}" EXCLUDE_FROM_ALL)
endfunction()
