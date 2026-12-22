cmake_minimum_required(VERSION 3.16)
project(alia VERSION 0.1.0)
include(GNUInstallDirs)

if (NOT DEFINED ALIA_MASTER_PROJECT)
	set(ALIA_MASTER_PROJECT OFF)
	if (CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
		set(ALIA_MASTER_PROJECT ON)
	endif ()
endif ()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED TRUE)
set(CMAKE_CXX_EXTENSIONS OFF)


include(CheckCXXSourceCompiles)
check_cxx_source_compiles([[
  #if __cpp_lib_mdspan < 202207L
  #error "__cpp_lib_mdspan is too old"
  #endif
  #if __cpp_lib_submdspan < 202403L
  #error "__cpp_lib_submdspan is too old"
  #endif
  int main() { return 0; }
]] ALIA_MDSPAN_FEATURE_TEST_OK)

file(GLOB_RECURSE alia_headers CONFIGURE_DEPENDS "src/*.hpp" "src/*.h" "src/*.inc")
file(GLOB_RECURSE alia_sources CONFIGURE_DEPENDS "src/*.cpp" "src/*.c")

option(ALIA_STATIC "Build alia as a static library" OFF)
option(ALIA_USE_KOKKOS_MDSPAN "Use Kokkos MDSPAN implementation instead of std::mdspan (for libstdc++ <16 and libc++ <18)" ON)
option(ALIA_BUILD_EXAMPLES "Build example programs" ON)
option(ALIA_BUILD_TESTS "Build tests" ON)
option(ALIA_STATIC_RUNTIME "Statically link the C/C++ runtime (useful with MinGW to avoid DLL mismatch)" OFF)

if(NOT ALIA_MDSPAN_FEATURE_TEST_OK)
  set(ALIA_USE_KOKKOS_MDSPAN ON)
endif()

add_subdirectory("deps")

if(ALIA_STATIC)
  add_library(alia STATIC ${alia_headers} ${alia_sources})
else()
  add_library(alia SHARED ${alia_headers} ${alia_sources})
  # The sources carry no export annotations, so export everything.
  set_target_properties(alia PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
endif()

if(ALIA_STATIC_RUNTIME)
  if(MINGW)
    target_link_options(alia PUBLIC -static-libgcc -static-libstdc++
      -Wl,-Bstatic,-lwinpthread,-Bdynamic)
  elseif(MSVC)
    set_property(TARGET alia PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()
endif()

if (ALIA_USE_KOKKOS_MDSPAN)
  if(NOT ALIA_DEP_MDSPAN_ENABLE)
    message(FATAL_ERROR "ALIA_USE_KOKKOS_MDSPAN requires ALIA_DEP_MDSPAN_ENABLE")
  endif()
  target_include_directories(alia SYSTEM PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/deps/mdspan/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
  target_compile_definitions(alia PUBLIC ALIA_USE_KOKKOS_MDSPAN)
endif()

if(NOT ALIA_DEP_FREETYPE_ENABLE)
  message(FATAL_ERROR "The alia library requires FreeType; set ALIA_DEP_FREETYPE_ENABLE=ON")
endif()
target_link_libraries(alia PRIVATE freetype)

if(NOT ALIA_DEP_STB_ENABLE)
  message(FATAL_ERROR "The alia library requires stb; set ALIA_DEP_STB_ENABLE=ON")
endif()

if(NOT ALIA_DEP_DR_LIBS_ENABLE)
  message(FATAL_ERROR "The alia library requires dr_libs; set ALIA_DEP_DR_LIBS_ENABLE=ON")
endif()
target_include_directories(alia SYSTEM PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/deps/stb"
  "${CMAKE_CURRENT_SOURCE_DIR}/deps/dr_libs")
get_target_property(alia_dr_libs_compile_options dr_libs_interface INTERFACE_COMPILE_OPTIONS)
get_target_property(alia_dr_libs_compile_definitions dr_libs_interface INTERFACE_COMPILE_DEFINITIONS)
get_target_property(alia_dr_libs_link_options dr_libs_interface INTERFACE_LINK_OPTIONS)
if(alia_dr_libs_compile_options)
  target_compile_options(alia PRIVATE ${alia_dr_libs_compile_options})
endif()
if(alia_dr_libs_compile_definitions)
  target_compile_definitions(alia PRIVATE ${alia_dr_libs_compile_definitions})
endif()
if(alia_dr_libs_link_options)
  target_link_options(alia PRIVATE ${alia_dr_libs_link_options})
endif()

find_package(Threads REQUIRED)
target_link_libraries(alia PRIVATE Threads::Threads)

target_include_directories(alia PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
  $<INSTALL_INTERFACE:include>)

# Platform backend options
if(WIN32)
  option(ALIA_COMPILE_PLATFORM_BACKEND_WIN32 "Compile Win32 platform backend" ON)
  option(ALIA_COMPILE_PLATFORM_BACKEND_X11   "Compile X11 platform backend"   OFF)
else()
  option(ALIA_COMPILE_PLATFORM_BACKEND_WIN32 "Compile Win32 platform backend" OFF)
  option(ALIA_COMPILE_PLATFORM_BACKEND_X11   "Compile X11 platform backend"   ON)
endif()

if(ALIA_COMPILE_PLATFORM_BACKEND_WIN32)
  if(NOT WIN32)
    message(FATAL_ERROR "The Win32 OS backend requires Windows")
  endif()
  target_compile_definitions(alia PUBLIC ALIA_COMPILE_PLATFORM_BACKEND_WIN32)
  target_link_libraries(alia PRIVATE user32 gdi32 ole32 shell32 uuid comdlg32)
endif()

if(ALIA_COMPILE_PLATFORM_BACKEND_X11)
  if(NOT UNIX)
    message(FATAL_ERROR "The X11 OS backend requires a Unix-like platform")
  endif()
  find_package(X11 REQUIRED)
  set(alia_x11_Xrandr_header X11/extensions/Xrandr.h)
  set(alia_x11_Xi_header X11/extensions/XInput2.h)
  set(alia_x11_Xcursor_header X11/Xcursor/Xcursor.h)
  set(alia_x11_Xss_header X11/extensions/scrnsaver.h)
  foreach(alia_x11_component Xrandr Xi Xcursor Xss)
    find_path(alia_x11_${alia_x11_component}_include NAMES ${alia_x11_${alia_x11_component}_header} HINTS ${X11_INCLUDE_DIR})
    find_library(alia_x11_${alia_x11_component}_library NAMES ${alia_x11_component})
    if(NOT alia_x11_${alia_x11_component}_include OR NOT alia_x11_${alia_x11_component}_library)
      message(FATAL_ERROR "The X11 OS backend requires ${alia_x11_component} development files")
    endif()
    target_include_directories(alia PRIVATE ${alia_x11_${alia_x11_component}_include})
    target_link_libraries(alia PRIVATE ${alia_x11_${alia_x11_component}_library})
  endforeach()
  target_compile_definitions(alia PUBLIC ALIA_COMPILE_PLATFORM_BACKEND_X11)
  target_include_directories(alia PRIVATE ${X11_INCLUDE_DIR})
  target_link_libraries(alia PRIVATE ${X11_LIBRARIES})
endif()

# Graphics backend options
if(WIN32)
  option(ALIA_COMPILE_GFX_BACKEND_D3D9   "Compile D3D9 graphics backend"   ON)
  option(ALIA_COMPILE_GFX_BACKEND_OPENGL "Compile OpenGL graphics backend" ON)
else()
  option(ALIA_COMPILE_GFX_BACKEND_D3D9   "Compile D3D9 graphics backend"   OFF)
  option(ALIA_COMPILE_GFX_BACKEND_OPENGL "Compile OpenGL graphics backend" ON)
endif()

if(ALIA_COMPILE_GFX_BACKEND_D3D9)
  target_compile_definitions(alia PUBLIC ALIA_COMPILE_GFX_BACKEND_D3D9)
  target_link_libraries(alia PRIVATE d3d9 d3dcompiler)
endif()

if(ALIA_COMPILE_GFX_BACKEND_OPENGL)
  target_compile_definitions(alia PUBLIC ALIA_COMPILE_GFX_BACKEND_OPENGL)
  if(WIN32)
    target_link_libraries(alia PRIVATE opengl32)
  else()
    target_link_libraries(alia PRIVATE GL)
  endif()
endif()

# Audio backends.
option(ALIA_COMPILE_AUDIO_BACKEND_WASAPI "Compile WASAPI audio backend (Windows)" ${WIN32})
option(ALIA_COMPILE_AUDIO_BACKEND_MME "Compile MME audio backend (Windows)" ${WIN32})
set(alia_alsa_default OFF)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(alia_alsa_default ON)
endif()
option(ALIA_COMPILE_AUDIO_BACKEND_ALSA "Compile ALSA audio backend (Linux)" ${alia_alsa_default})
if(ALIA_COMPILE_AUDIO_BACKEND_WASAPI)
  if(NOT WIN32)
    message(FATAL_ERROR "The WASAPI audio backend requires Windows")
  endif()
  target_compile_definitions(alia PUBLIC ALIA_COMPILE_AUDIO_BACKEND_WASAPI)
  target_link_libraries(alia PRIVATE ole32)
endif()
if(ALIA_COMPILE_AUDIO_BACKEND_MME)
  if(NOT WIN32)
    message(FATAL_ERROR "The MME audio backend requires Windows")
  endif()
  target_compile_definitions(alia PUBLIC ALIA_COMPILE_AUDIO_BACKEND_MME)
  target_link_libraries(alia PRIVATE winmm)
endif()
if(ALIA_COMPILE_AUDIO_BACKEND_ALSA)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "The ALSA audio backend requires Linux")
  endif()
  find_package(ALSA 1.0.27 REQUIRED)
  target_compile_definitions(alia PUBLIC ALIA_COMPILE_AUDIO_BACKEND_ALSA)
  target_include_directories(alia PRIVATE ${ALSA_INCLUDE_DIRS})
  target_link_libraries(alia PRIVATE ${ALSA_LIBRARIES})
endif()

install(TARGETS alia
    EXPORT alia-targets
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

foreach(header ${alia_headers})
    file(RELATIVE_PATH relative_header "${CMAKE_CURRENT_SOURCE_DIR}/src" "${header}")
    get_filename_component(header_dir "${relative_header}" DIRECTORY)
    install(FILES "${header}" DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/${header_dir}")
endforeach()

install(EXPORT alia-targets
    FILE alia-config.cmake
    NAMESPACE alia::
    DESTINATION lib/cmake/alia
)

# MinGW links its runtime DLLs dynamically, and whichever copies come first on
# PATH get loaded, often ones shipped by an unrelated program. Collect the
# compiler's own, so they can be copied along with the libraries. Toolchains
# which lack a file (static builds, other exception models) just skip it.
set(alia_mingw_runtime_dlls "")
if(MINGW)
  get_filename_component(alia_compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
  foreach(dll
      libstdc++-6.dll libgcc_s_seh-1.dll libgcc_s_dw2-1.dll libgcc_s_sjlj-1.dll
      libc++.dll libunwind.dll libwinpthread-1.dll)
    # Cross toolchains keep the DLLs in library directories, native ones in bin.
    execute_process(
        COMMAND "${CMAKE_CXX_COMPILER}" "-print-file-name=${dll}"
        OUTPUT_VARIABLE dll_path OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT IS_ABSOLUTE "${dll_path}")
      set(dll_path "${alia_compiler_dir}/${dll}")
    endif()
    if(EXISTS "${dll_path}")
      list(APPEND alia_mingw_runtime_dlls "${dll_path}")
    endif()
  endforeach()
endif()

# Windows has no rpath, so DLLs have to sit next to the executables that load them.
# Adds a target which copies the DLLs of the given libraries, and the MinGW
# runtime, to the output directory of the calling CMakeLists. It runs on every build, so a relinked DLL
# is never left stale, and copies each file once, so parallel builds do not race.
function(alia_add_runtime_dll_target name)
  add_custom_target(${name})
  if(NOT WIN32)
    return()
  endif()
  set(destination "${CMAKE_CURRENT_BINARY_DIR}")
  get_property(multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
  if(multi_config)
    string(APPEND destination "/$<CONFIG>")
  endif()
  if(alia_mingw_runtime_dlls)
    add_custom_command(TARGET ${name} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${destination}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${alia_mingw_runtime_dlls} "${destination}"
        VERBATIM)
  endif()
  foreach(library IN LISTS ARGN)
    get_target_property(library_type ${library} TYPE)
    if(library_type STREQUAL "SHARED_LIBRARY")
      add_custom_command(TARGET ${name} POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E make_directory "${destination}"
          COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${library}>" "${destination}"
          VERBATIM)
      add_dependencies(${name} ${library})
    endif()
  endforeach()
endfunction()

if(ALIA_BUILD_EXAMPLES)
  add_custom_target(alia_examples)
  add_subdirectory("examples")
endif()

add_custom_target(alia_docs
    COMMAND ${CMAKE_COMMAND} "-DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/docs"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/docs/build_docs.cmake"
    USES_TERMINAL
    VERBATIM)

include(CTest)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Testing
if(ALIA_BUILD_TESTS)
  enable_testing()
  if(NOT ALIA_DEP_GTEST_ENABLE)
    message(FATAL_ERROR "ALIA_BUILD_TESTS requires ALIA_DEP_GTEST_ENABLE")
  endif()
  add_subdirectory("test")
endif()
