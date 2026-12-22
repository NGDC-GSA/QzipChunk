# C99 examples exercise the C ABI without private or vendor headers.
add_executable(qzip_c_block_roundtrip block_roundtrip.c)
add_executable(qzip_c_blolck_reference blolck_reference.c)
add_executable(qzip_c_file_roundtrip file_roundtrip.c)
add_executable(qzip_c_stream_recompress stream_recompress.c)

add_executable(qzip_c_pipeline_roundtrip pipeline_roundtrip.c)

foreach(target
        qzip_c_pipeline_roundtrip qzip_c_block_roundtrip qzip_c_file_roundtrip
        qzip_c_blolck_reference qzip_c_stream_recompress)
    target_link_libraries(${target} PRIVATE Qziplib::Qziplib)
    set_target_properties(${target} PROPERTIES
        C_STANDARD 99
        C_STANDARD_REQUIRED YES
        C_EXTENSIONS NO
    )
endforeach()
