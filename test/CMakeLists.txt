# Test configuration for alia library

include(GoogleTest)

add_executable(stub_tests stub_test.cpp)
target_link_libraries(stub_tests PRIVATE alia GTest::gtest GTest::gtest_main)
# Test discovery runs the executable at build time, so the DLLs must be there first.
alia_add_runtime_dll_target(stub_test_dlls alia freetype gtest gtest_main)
add_dependencies(stub_tests stub_test_dlls)
gtest_discover_tests(stub_tests)
