# Zig supplies glibc import stubs only. Keep the SDK static and glibc dynamic.
set(CMAKE_SYSTEM_NAME Linux)
set(QCHUNK_LINUX_STATIC OFF CACHE BOOL "Link Linux executables with the static C runtime")
set(CMAKE_TRY_COMPILE_PLATFORM_VARIABLES QCHUNK_ARCH)
set(QCHUNK_ARCH x86_64 CACHE STRING "Target CPU: x86_64 or aarch64")
if(NOT QCHUNK_ARCH MATCHES "^(x86_64|aarch64)$")
    message(FATAL_ERROR "Choose -DQCHUNK_ARCH=x86_64 or aarch64")
endif()

set(CMAKE_SYSTEM_PROCESSOR "${QCHUNK_ARCH}")
find_program(ZIG_COMPILER zig)
if(NOT ZIG_COMPILER)
    message(FATAL_ERROR "Put the Zig compiler on PATH to use linux-zig.cmake")
endif()
set(CMAKE_C_COMPILER "${ZIG_COMPILER}" cc -target "${QCHUNK_ARCH}-linux-gnu.2.34")
# Zig 0.14's driver does not forward GNU ld's --dependency-file option.
set(CMAKE_LINK_DEPENDS_USE_LINKER FALSE)
