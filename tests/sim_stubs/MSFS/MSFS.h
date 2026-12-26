// Native test stubs for the MSFS WASM runtime headers. These exist only so
// sim/src/module.cpp can be linked into the native module test; the real build
// uses the SDK headers.
#pragma once

#ifdef _WIN32
#define MSFS_CALLBACK
#else
#define MSFS_CALLBACK
#endif
