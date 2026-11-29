add_executable(ReadAloudIndexTest
  ReadAloudIndexTest.cpp
)

target_include_directories(ReadAloudIndexTest PRIVATE
  ${CMAKE_SOURCE_DIR}/../src/audio
)

target_link_libraries(ReadAloudIndexTest PRIVATE
  GTest::gtest_main
)

gtest_discover_tests(ReadAloudIndexTest)
