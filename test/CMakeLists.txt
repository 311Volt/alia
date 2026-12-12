# Test configuration for alia library

include(GoogleTest)

add_executable(stub_tests stub_test.cpp)
target_link_libraries(stub_tests PRIVATE alia GTest::gtest GTest::gtest_main)
gtest_discover_tests(stub_tests)
