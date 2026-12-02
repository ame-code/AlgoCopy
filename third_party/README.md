# third_party

AlgoCopy links against the official LLVM/Clang Windows release, which does not ship
the zlib and zstd static libraries that `LLVMSupport` depends on.

`scripts/build-deps.ps1` downloads the sources and builds them into `dist/`:

- `dist/zlib.lib` from zlib 1.3.1 (`win32/Makefile.msc`)
- `dist/zstd.lib` from zstd 1.5.7 (MSVC build of `lib/{common,compress,decompress,dictBuilder}`)
- `zstd/include/*.h`

Do **not** use the prebuilt `libzstd_static.lib` from the official zstd win64 zip:
it is built with MinGW and references `___chkstk_ms`, which the MSVC toolchain
cannot resolve.
