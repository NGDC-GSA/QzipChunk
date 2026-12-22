find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
find_program(QZIP_EXECUTABLE NAMES qzip DOC "Optional external Qzip CLI for compatibility tests")

# Only the private test binary redirects these calls. The installed program
# has no environment-controlled delays, faults or test-only block sizes.
add_library(test_faults OBJECT faults.c)
target_link_libraries(test_faults PRIVATE qchunk_common)
list(TRANSFORM QCHUNK_SOURCES PREPEND "${PROJECT_SOURCE_DIR}/")
add_executable(qchunk_fault ${QCHUNK_SOURCES} $<TARGET_OBJECTS:test_faults>)
target_compile_definitions(qchunk_fault PRIVATE
    qzip_fastq_open=test_fastq_open qzip_fastq_close=test_fastq_close
    qzip_qzip_open_io=test_open_io qzip_close=test_close
    threadpool_add=test_add fclose=test_fclose)
target_link_libraries(qchunk_fault PRIVATE qchunk_common)

add_executable(check_sdk check_sdk.c)
target_link_libraries(check_sdk PRIVATE qchunk_sdk)
add_executable(check_number check_number.c)
target_link_libraries(check_number PRIVATE qchunk_common)
add_test(NAME numbering COMMAND check_number)

set(test_script "${CMAKE_CURRENT_SOURCE_DIR}/test_qchunk.py"
    $<TARGET_FILE:qchunk> $<TARGET_FILE:qchunk_fault> $<TARGET_FILE:check_sdk>)
if(QZIP_EXECUTABLE)
    list(APPEND test_script --qzip "${QZIP_EXECUTABLE}")
endif()
foreach(group IN ITEMS Protocol Faults Boundaries)
    add_test(NAME ${group} COMMAND Python3::Interpreter ${test_script} ${group})
    set_tests_properties(${group} PROPERTIES TIMEOUT 300)
endforeach()
set_tests_properties(Boundaries PROPERTIES LABELS large RUN_SERIAL TRUE)
