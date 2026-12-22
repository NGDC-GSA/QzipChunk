# Examples use only installed public headers and consumer targets.
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.18)
    project(QziplibExamples LANGUAGES C CXX)
    find_package(Qziplib CONFIG REQUIRED HINTS "${CMAKE_CURRENT_SOURCE_DIR}/..")
endif()

add_subdirectory(c)
add_subdirectory(cpp)
