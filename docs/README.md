# Documentation

So far this covers events and timers only; the rest waits for the API to settle.

- Tutorial: [Events and timers](tutorials/events.md)
- API reference: generated into `build/docs/reference` by

  ```sh
  cmake -P docs/build_docs.cmake
  ```

  or by the `alia_docs` target of a configured build, which writes to
  `docs/reference` in the build directory. The first run downloads
  [MrDocs](https://mrdocs.com/) (about 100 MB on Windows).

## Writing documentation

- The reference shows `///` comments; plain `//` comments stay internal.
- To cover another area, add its directory to `input` and its symbols to
  `include-symbols` in [mrdocs.yml](mrdocs.yml). Warnings are errors, so every
  listed symbol needs a comment.
- Tutorial code comes from programs in `examples/tutorial/`. Do not edit the
  code blocks between `<!-- snippet: ... -->` and `<!-- /snippet -->`: the
  documentation build overwrites them.
