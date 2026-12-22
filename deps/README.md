# Bundled dependencies

Each dependency is a Git submodule under this directory. Initialize them before
configuring the project:

```sh
git submodule update --init --recursive
```

## CMake options

Each dependency exposes `ALIA_DEP_<NAME>_*` options, where `<NAME>` is one of
`FREETYPE`, `GTEST`, `MDSPAN`, `STB`, or `DR_LIBS`:

- **`ALIA_DEP_<NAME>_ENABLE`** — Controls whether the dependency is added to the
  build. Dependencies required by enabled alia features produce a configure
  error if disabled.
- **`ALIA_DEP_<NAME>_BUILD_TYPE`** (default: `inherit`) — Sets the
  subproject-scoped `CMAKE_BUILD_TYPE` when given a named CMake build type
  (`Debug`, `Release`, `RelWithDebInfo`, or `MinSizeRel`). The CMake generator
  still selects the compiler build configuration for the full build.
- **`ALIA_DEP_<NAME>_CMAKE_OPTS`** — Semicolon-separated `-DNAME[:TYPE]=VALUE`
  options applied when configuring the dependency.
- **`ALIA_DEP_FREETYPE_STATIC`**, **`ALIA_DEP_GTEST_STATIC`** (default: `OFF`) —
  Builds FreeType or GoogleTest as a static rather than a shared library. Header-only dependencies
  have no static/shared choice.

## Pinned versions

| Dependency | `<NAME>` | Upstream | Pinned release / commit |
| --- | --- | --- | --- |
| FreeType | `FREETYPE` | `freetype/freetype` | `VER-2-15-0` |
| GoogleTest | `GTEST` | `google/googletest` | `v1.18.0` |
| Kokkos mdspan | `MDSPAN` | `kokkos/mdspan` | `mdspan-0.6.0` |
| stb | `STB` | `nothings/stb` | `21866938` (snapshot) |
| dr_libs | `DR_LIBS` | `mackron/dr_libs` | `dfbebc36` (snapshot) |

Snapshot notes:

- **stb** — Pinned to stable upstream commit
  `21866938dc8288aec83f31bb02e655a0d3847cd7` (upstream does not publish tags or
  GitHub releases).
- **dr_libs** — Pinned to stable upstream commit
  `dfbebc36e7a17a0f9511798c1bd77d96f0e74413`, containing `dr_flac` 0.13.4,
  `dr_mp3` 0.7.4, and `dr_wav` 0.14.6 (upstream publishes per-library tags
  rather than a combined release).

