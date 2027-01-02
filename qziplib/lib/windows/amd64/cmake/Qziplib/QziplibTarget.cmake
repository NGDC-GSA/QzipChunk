
####### Expanded from @PACKAGE_INIT@ by configure_package_config_file() #######
####### Any changes to this file will be overwritten by the next CMake run ####
####### The input file was Config.cmake.in                            ########

get_filename_component(PACKAGE_PREFIX_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../../../" ABSOLUTE)

macro(set_and_check _var _file)
  set(${_var} "${_file}")
  if(NOT EXISTS "${_file}")
    message(FATAL_ERROR "File or directory ${_file} referenced by variable ${_var} does not exist !")
  endif()
endmacro()

macro(check_required_components _NAME)
  foreach(comp ${${_NAME}_FIND_COMPONENTS})
    if(NOT ${_NAME}_${comp}_FOUND)
      if(${_NAME}_FIND_REQUIRED_${comp})
        set(${_NAME}_FOUND FALSE)
      endif()
    endif()
  endforeach()
endmacro()

####################################################################################

set(Qziplib_ABI_VERSION "3")

include(CMakeFindDependencyMacro)

# Each bundled archive provides one private target for the static SDK.
function(_qziplib_import_archive name archive)
    set(target QziplibPrivate::${name})
    if(TARGET ${target})
        return()
    endif()

    set(lib "${PACKAGE_PREFIX_DIR}/lib/windows/amd64/qziplib")
    set(filename "lib${archive}.a")

    add_library(${target} STATIC IMPORTED)
    set_target_properties(${target} PROPERTIES
        IMPORTED_LOCATION "${lib}/${filename}"
    )
endfunction()

function(_qziplib_import_system_libraries)
    find_path(_qzip_deflate_include libdeflate.h REQUIRED)
    find_library(_qzip_deflate_library NAMES deflate libdeflate REQUIRED)
    find_path(_qzip_sais_include libsais.h REQUIRED)
    find_library(_qzip_sais_library NAMES sais libsais REQUIRED)

    if(TARGET QziplibPrivate::Zlib)
        return()
    endif()

    add_library(QziplibPrivate::Zlib INTERFACE IMPORTED)
    target_link_libraries(QziplibPrivate::Zlib INTERFACE ZLIB::ZLIB)

    add_library(QziplibPrivate::Bzip2 INTERFACE IMPORTED)
    target_link_libraries(QziplibPrivate::Bzip2 INTERFACE BZip2::BZip2)

    add_library(QziplibPrivate::Deflate UNKNOWN IMPORTED)
    set_target_properties(QziplibPrivate::Deflate PROPERTIES
        IMPORTED_LOCATION "${_qzip_deflate_library}"
    )

    add_library(QziplibPrivate::Sais UNKNOWN IMPORTED)
    set_target_properties(QziplibPrivate::Sais PROPERTIES
        IMPORTED_LOCATION "${_qzip_sais_library}"
    )
endfunction()

# find_dependency() must be able to return from the package config on failure.
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_dependency(Threads)

if("BUNDLED" STREQUAL "BUNDLED")
    _qziplib_import_archive(Zlib qzip_vendor_z)
    _qziplib_import_archive(Bzip2 qzip_vendor_bz2)
    _qziplib_import_archive(Deflate qzip_vendor_deflate)
    _qziplib_import_archive(Sais qzip_vendor_sais)
else()
    find_dependency(ZLIB)
    find_dependency(BZip2)
    _qziplib_import_system_libraries()
endif()

include("${CMAKE_CURRENT_LIST_DIR}/QziplibTargets.cmake")

# Static-only installs retain their historical default target as well.
if(NOT ON AND TARGET Qziplib::Qziplib AND NOT TARGET Qziplib::Static)
    add_library(Qziplib::Static ALIAS Qziplib::Qziplib)
endif()

check_required_components(Qziplib)
