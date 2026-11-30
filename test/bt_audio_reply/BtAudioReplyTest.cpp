#include <gtest/gtest.h>

#include "BtAudioReply.h"

using btaudio::Reply;

namespace {

Reply classify(const char* line) {
  btaudio::Device device;
  return btaudio::classify(line, device);
}

}  // namespace

TEST(BtAudioReply, FoundDeviceCarriesAddressAndName) {
  btaudio::Device device;
  // Format documented by the vendor: address and name with no separator.
  EXPECT_EQ(btaudio::classify("AT+BT:363154329632ble_chip_CY", device), Reply::DeviceFound);
  EXPECT_STREQ(device.address, "363154329632");
  EXPECT_STREQ(device.name, "ble_chip_CY");
}

TEST(BtAudioReply, FoundDeviceMayHaveNoName) {
  btaudio::Device device;
  EXPECT_EQ(btaudio::classify("AT+BT:A0B1C2D3E4F5", device), Reply::DeviceFound);
  EXPECT_STREQ(device.address, "A0B1C2D3E4F5");
  EXPECT_STREQ(device.name, "");
}

TEST(BtAudioReply, LongNameIsCutToFit) {
  btaudio::Device device;
  const std::string line = "AT+BT:363154329632" + std::string(100, 'n');
  EXPECT_EQ(btaudio::classify(line.c_str(), device), Reply::DeviceFound);
  EXPECT_EQ(strlen(device.name), sizeof(device.name) - 1);
}

TEST(BtAudioReply, ShortOrNonHexAddressIsNotADevice) {
  EXPECT_EQ(classify("AT+BT:3631"), Reply::Other);
  EXPECT_EQ(classify("AT+BT:36315432963Zname"), Reply::Other);
}

TEST(BtAudioReply, ScanAndConnectionReplies) {
  EXPECT_EQ(classify("INQUIRING START"), Reply::ScanStarted);
  EXPECT_EQ(classify("INQ COMPLETE"), Reply::ScanDone);
  EXPECT_EQ(classify("CONNECTING"), Reply::Connecting);
  EXPECT_EQ(classify("CONNECT SUCCESS"), Reply::Connected);
  EXPECT_EQ(classify("CONNECT TIMEOUT"), Reply::ConnectFailed);
  EXPECT_EQ(classify("RECONNECT DEVICE NAME"), Reply::Connected);
}

TEST(BtAudioReply, UnrelatedLinesAreIgnored) {
  EXPECT_EQ(classify("SET MODE 2"), Reply::Other);
  EXPECT_EQ(classify(""), Reply::Other);
  EXPECT_EQ(classify("AT+GVER=V1.08"), Reply::Other);
}
