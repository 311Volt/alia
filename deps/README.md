# Bundled dependencies

Each dependency is a Git submodule under this directory. Initialize them with
`git submodule update --init --recursive` before configuring the project.

`ALIA_DEP_<NAME>_ENABLE` controls whether a dependency is added to the build.
Dependencies used by the enabled alia features are required and produce a clear
configure error if disabled. `ALIA_DEP_<NAME>_BUILD_TYPE` defaults to `inherit`
and can be set to a CMake build type; named values set the subproject-scoped
`CMAKE_BUILD_TYPE` variable. The CMake generator still selects the compiler
build configuration for the full build. `ALIA_DEP_<NAME>_CMAKE_OPTS` accepts
semicolon-separated `-DNAME[:TYPE]=VALUE` options.

| Dependency | Upstream pin | Release or stable snapshot |
| --- | --- | --- |
| FreeType | `freetype` | `VER-2-15-0` |
| GoogleTest | `google/googletest` | `v1.18.0` |
| Kokkos mdspan | `kokkos/mdspan` | `mdspan-0.6.0` |
| stb | `nothings/stb` | Stable upstream snapshot `21866938dc8288aec83f31bb02e655a0d3847cd7` (upstream does not publish tags or GitHub releases) |
| dr_libs | `mackron/dr_libs` | Stable upstream snapshot `dfbebc36e7a17a0f9511798c1bd77d96f0e74413`, containing `dr_flac` 0.13.4, `dr_mp3` 0.7.4, and `dr_wav` 0.14.6; upstream publishes per-library tags rather than a combined release |
