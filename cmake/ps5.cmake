# CMake toolchain: PS5 title (x86_64-sie-ps5) with the payload SDK's headers.
# The console's system is a FreeBSD relative, and PPSSPP's FreeBSD paths are the closest fit.
set(CMAKE_SYSTEM_NAME FreeBSD)
set(CMAKE_SYSTEM_VERSION 11)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_CROSSCOMPILING TRUE)
set(PS5 ON)
set(UNIX ON)
set(BSD ON)

get_filename_component(_tools "${CMAKE_CURRENT_LIST_DIR}/../tools" ABSOLUTE)
set(CMAKE_C_COMPILER "${_tools}/ps5-cc")
set(CMAKE_CXX_COMPILER "${_tools}/ps5-cxx")
set(CMAKE_ASM_COMPILER "${_tools}/ps5-cc")
set(CMAKE_AR llvm-ar-18 CACHE STRING "")
set(CMAKE_RANLIB llvm-ranlib-18 CACHE STRING "")

# Titles are linked by link.sh, not by CMake.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_DL_LIBS "")

# -mno-vzeroupper and the combiner switch: as PS5SX2 (code for the console's Zen 2 made by Clang 18).
set(_f "-march=znver2 -mno-vzeroupper -mllvm -combiner-reduce-load-op-store-width=false -ffunction-sections -fdata-sections -fvisibility=hidden -fno-omit-frame-pointer")
set(CMAKE_C_FLAGS_INIT "${_f}")
set(CMAKE_CXX_FLAGS_INIT "${_f}")
set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG" CACHE STRING "")
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG" CACHE STRING "")

set(CMAKE_FIND_ROOT_PATH "/nonexistent-ps5-root")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(THREADS_PREFER_PTHREAD_FLAG OFF)
set(CMAKE_THREAD_LIBS_INIT "")
set(CMAKE_HAVE_THREADS_LIBRARY 1)
set(CMAKE_USE_PTHREADS_INIT 1)
set(Threads_FOUND TRUE)
