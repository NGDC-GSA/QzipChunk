if(TARGET Qziplib::Qziplib AND TARGET Qziplib::Static)
    return()
endif()

# -----------------------------------------------------------------------------
# Compiler target architecture
# -----------------------------------------------------------------------------
# Compile a static library so cross-builds need neither a target linker nor a runner.
function(_qziplib_check_arch result condition)
    include(CMakePushCheckState)
    cmake_push_check_state(RESET)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    set(CMAKE_REQUIRED_QUIET TRUE)

    string(CONFIGURE [=[
#if !(@condition@)
#error Unexpected compiler target
#endif
int main(void) { return 0; }
]=] source @ONLY)

    # Recheck the active compiler flags on each configure without leaving cache entries.
    unset(_qziplib_arch_matches CACHE)
    if(CMAKE_C_COMPILER_LOADED)
        include(CheckCSourceCompiles)
        check_c_source_compiles("${source}" _qziplib_arch_matches)
    elseif(CMAKE_CXX_COMPILER_LOADED)
        include(CheckCXXSourceCompiles)
        check_cxx_source_compiles("${source}" _qziplib_arch_matches)
    endif()

    set(${result} "${_qziplib_arch_matches}" PARENT_SCOPE)
    unset(_qziplib_arch_matches CACHE)
    cmake_pop_check_state()
endfunction()

# -----------------------------------------------------------------------------
# Select the SDK directory for the consuming toolchain
# -----------------------------------------------------------------------------
function(_qziplib_select_target output)
    # -------------------------------------------------------------------------
    # Platform and toolchain requirements
    # -------------------------------------------------------------------------
    string(TOLOWER "${CMAKE_SYSTEM_NAME}" platform)
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        set(platform macos)
        list(LENGTH CMAKE_OSX_ARCHITECTURES arch_count)
        if(arch_count GREATER 1)
            set(Qziplib_NOT_FOUND_MESSAGE
                "Select one macOS target architecture in CMAKE_OSX_ARCHITECTURES." PARENT_SCOPE
            )
            return()
        endif()
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows" AND NOT MINGW)
        set(Qziplib_NOT_FOUND_MESSAGE
            "The Windows SDK libraries require a MinGW-compatible toolchain." PARENT_SCOPE
        )
        return()
    elseif(NOT platform MATCHES "^(linux|windows)$")
        set(Qziplib_NOT_FOUND_MESSAGE "Unsupported Qziplib target platform: ${CMAKE_SYSTEM_NAME}" PARENT_SCOPE)
        return()
    endif()

    # -------------------------------------------------------------------------
    # Exactly one supported 64-bit architecture
    # -------------------------------------------------------------------------
    _qziplib_check_arch(is_amd64 "defined(__x86_64__) || defined(_M_X64)")
    _qziplib_check_arch(is_arm64 "defined(__aarch64__) || defined(_M_ARM64)")

    if(is_amd64 AND NOT is_arm64)
        set(arch amd64)
    elseif(is_arm64 AND NOT is_amd64)
        set(arch arm64)
    else()
        set(arch "")
    endif()

    if(NOT arch OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(Qziplib_NOT_FOUND_MESSAGE
            "Enable C or C++ with a toolchain targeting 64-bit amd64 or arm64." PARENT_SCOPE
        )
        return()
    endif()

    # Apple builds may select a different CPU through CMAKE_OSX_ARCHITECTURES.
    if(CMAKE_CROSSCOMPILING AND NOT APPLE)
        string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" processor)
        if((arch STREQUAL "amd64" AND processor MATCHES "^(arm64|aarch64)$") OR
           (arch STREQUAL "arm64" AND processor MATCHES "^(amd64|x86_64|x64)$"))
            set(Qziplib_NOT_FOUND_MESSAGE
                "Toolchain CMAKE_SYSTEM_PROCESSOR=${CMAKE_SYSTEM_PROCESSOR} disagrees with the compiler target ${arch}."
                PARENT_SCOPE
            )
            return()
        endif()
    endif()

    # -------------------------------------------------------------------------
    # Per-target package installed under lib/<platform>/<arch>
    # -------------------------------------------------------------------------
    set(libdir "${CMAKE_CURRENT_LIST_DIR}/../../${platform}/${arch}")
    set(config "${libdir}/cmake/Qziplib/QziplibTarget.cmake")
    if(NOT EXISTS "${config}")
        set(Qziplib_NOT_FOUND_MESSAGE "The SDK is missing libraries for ${platform}/${arch}." PARENT_SCOPE)
        return()
    endif()

    set(${output} "${config}" PARENT_SCOPE)
endfunction()

# Import at package scope so find_dependency() can report failures to find_package().
unset(Qziplib_NOT_FOUND_MESSAGE)
_qziplib_select_target(_qziplib_target)
if(Qziplib_NOT_FOUND_MESSAGE)
    set(Qziplib_FOUND FALSE)
    return()
endif()

include("${_qziplib_target}")
unset(_qziplib_target)
