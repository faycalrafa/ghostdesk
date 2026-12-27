# Changes — reach-and-calls

## Slice 1 — Version, contracts document, shared library

Files changed: `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts`,
`icm/docs/{reach.md,nearby-services.md,CONTEXT.md}`, `shared/{CMakeLists.txt,CONTEXT.md}`,
`shared/reach/{lo_reach.h,lo_seal.c,lo_trace.c,lo_find.c}`, `shared/third_party/` (Monocypher, KCP,
libsecp256k1, README.md), `android/app/src/main/cpp/{CMakeLists.txt,lo_jni.c}`,
`android/app/src/main/java/com/ghostdesk/android/reach/ReachNative.kt`, `.github/workflows/{ci,release}.yml`,
`icm/_rules/11-stack-adapters.md`, `.blocks/{reach-vectors.py,INDEX.md}`, `.gitignore`.

Tests added: `linux/tests/test_reach_find.c`, `tests/fixtures/reach-find.json`.

Deviations:
- libsecp256k1's own `CMakeLists.txt` needs its `cmake/` folder, which the plan does not copy. The file is kept
  unchanged but not run: `shared/CMakeLists.txt` compiles the three source files, with small tables
  (`ECMULT_WINDOW_SIZE=6`, 22 KiB signing table). Test-vector files are left out with the tests.
- `externalNativeBuild.cmake.version = "3.31.6"` is set as well, else Gradle asks for another CMake.
- `.gitignore` gets `android/app/.cxx/`.
- `lo_seal` and `lo_open` refuse empty plain text, so 0 always means failure.
- `ReachNative.wipe` fills the Kotlin array; it needs no native call.
