#----------------------------------------------------------------
# Generated CMake target import file for configuration "Release".
#----------------------------------------------------------------

# Commands may need to know the format version.
set(CMAKE_IMPORT_FILE_VERSION 1)

# Import target "Qziplib::Qziplib" for configuration "Release"
set_property(TARGET Qziplib::Qziplib APPEND PROPERTY IMPORTED_CONFIGURATIONS RELEASE)
set_target_properties(Qziplib::Qziplib PROPERTIES
  IMPORTED_IMPLIB_RELEASE "${_IMPORT_PREFIX}/lib/windows/amd64/libqzip.dll.a"
  IMPORTED_LOCATION_RELEASE "${_IMPORT_PREFIX}/lib/windows/amd64/libqzip-3.dll"
  )

list(APPEND _cmake_import_check_targets Qziplib::Qziplib )
list(APPEND _cmake_import_check_files_for_Qziplib::Qziplib "${_IMPORT_PREFIX}/lib/windows/amd64/libqzip.dll.a" "${_IMPORT_PREFIX}/lib/windows/amd64/libqzip-3.dll" )

# Import target "Qziplib::Static" for configuration "Release"
set_property(TARGET Qziplib::Static APPEND PROPERTY IMPORTED_CONFIGURATIONS RELEASE)
set_target_properties(Qziplib::Static PROPERTIES
  IMPORTED_LINK_INTERFACE_LANGUAGES_RELEASE "C"
  IMPORTED_LOCATION_RELEASE "${_IMPORT_PREFIX}/lib/windows/amd64/libqzip.a"
  )

list(APPEND _cmake_import_check_targets Qziplib::Static )
list(APPEND _cmake_import_check_files_for_Qziplib::Static "${_IMPORT_PREFIX}/lib/windows/amd64/libqzip.a" )

# Commands beyond this point should not need to know the version.
set(CMAKE_IMPORT_FILE_VERSION)
