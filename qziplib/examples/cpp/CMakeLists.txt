# C++17 examples use the optional, header-only RAII wrapper.
add_executable(qzip_cpp_block_roundtrip block_roundtrip.cpp)
add_executable(qzip_cpp_file_records file_records.cpp)
add_executable(qzip_cpp_blolck_reference blolck_reference.cpp)
add_executable(qzip_cpp_stream_recompress stream_recompress.cpp)

add_executable(qzip_cpp_pipeline_roundtrip pipeline_roundtrip.cpp)

foreach(target
        qzip_cpp_pipeline_roundtrip qzip_cpp_block_roundtrip qzip_cpp_file_records
        qzip_cpp_blolck_reference qzip_cpp_stream_recompress)
    target_link_libraries(${target} PRIVATE Qziplib::Qziplib)
    set_target_properties(${target} PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED YES
        CXX_EXTENSIONS NO
    )
endforeach()
