add_executable(BtAudioReplyTest
  BtAudioReplyTest.cpp
)

target_include_directories(BtAudioReplyTest PRIVATE
  ${CMAKE_SOURCE_DIR}/../lib/hal
)

target_link_libraries(BtAudioReplyTest PRIVATE
  GTest::gtest_main
)

gtest_discover_tests(BtAudioReplyTest)
