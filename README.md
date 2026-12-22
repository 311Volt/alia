# alia

Welcome!

This is the **Advanced Layer for Interactive Applications**, or **ALIA** for short. The goal of this library is to deliver a platform-independent C++23 API for programming interactive applications (particularly video games) in a way that takes maximum advantage of programming techniques made possible by recent C++ standards.

# Status and plans

The project is in a very early stage. Do NOT use it yet.

### Backends

  - Graphics
    - Direct3D 9
    - OpenGL
    - Software
    - In the future: modern APIs (D3D12, Vulkan, Metal)
  - OS 
    - Win32
    - In progress: Linux/X11
    - Future: macOS
    - Future: Android, iPhone OS?
  - Audio
    - ALSA
    - MME
    - WASAPI

# Goals

 - Maximum portability and compatibility
 - "Simple by default, powerful when needed" as the primary design principle
 - Flexibility: can be configured to use any combination of compatible backends for each subsystem

# Building

Third-party libraries are pinned as Git submodules and built from their CMake
projects. Initialize the dependencies before configuring:

```sh
git submodule update --init --recursive
cmake -S . -B build
cmake --build build
```

alia and its dependencies are built as shared libraries by default, and on
Windows their DLLs are copied next to the example executables, along with the
compiler's runtime DLLs when building with MinGW. Pass
`-DALIA_STATIC=ON`, `-DALIA_DEP_FREETYPE_STATIC=ON` or
`-DALIA_DEP_GTEST_STATIC=ON` for static libraries.

Dependency options and pinned versions are documented in [deps/README.md](deps/README.md).


# Documentation

See [docs/](docs/README.md).

# Is it for me?

This library is for you if you're looking to:
 - program some games the old-fashioned way
 - make your own game engine
 - test out technical ideas outside of constraints of a game engine
  
ALIA only serves to abstract away the underlying platform and is not a game engine. You are responsible for the structure of your program.
