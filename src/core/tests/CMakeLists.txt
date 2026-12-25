add_executable(unit_tests unit_tests.cpp)
target_link_libraries(unit_tests PRIVATE utm)
add_test(NAME unit COMMAND unit_tests)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME cli COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_cli.py $<TARGET_FILE:utm-core> -v)
