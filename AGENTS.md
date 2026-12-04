# Global Project Rules
Reference architecture: @[Master Spec](MASTER_SPEC.md)

- **Language & Toolchain:** Strictly C++20 (MSVC v145 on Windows, Clang/NDK on Android). No Python scripts in the build or test pipeline; use CMake/CTest or C++ test binaries.
- **Zero-Bloat Mandate:** No heavy web frameworks, no ORMs, no garbage-collected runtimes in core paths, and no unapproved dependencies outside `vcpkg.json`.
- **Phase Gating:** Never start Phase N+1 until Phase N's automated acceptance gate compiles cleanly and passes with zero memory leaks.
- **No Shortcuts:** Do not stub out cryptographic checks, BLAKE3 verification, or double-entry SQL constraints to make a test pass.
