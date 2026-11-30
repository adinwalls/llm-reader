add_executable(RateConverterTest
  RateConverterTest.cpp
)

target_include_directories(RateConverterTest PRIVATE
  ${CMAKE_SOURCE_DIR}/../src/audio
)

target_link_libraries(RateConverterTest PRIVATE
  GTest::gtest_main
)

gtest_discover_tests(RateConverterTest)
