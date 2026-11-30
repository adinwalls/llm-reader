#pragma once

// Text replies of the Metalio Bluetooth audio module, one line at a time.
// Pure parsing with no hardware dependency; covered by test/bt_audio_reply.
//
// Reply strings follow the vendor firmware (CloudZao/Metalio-E-INK4,
// bluetooth_uart.cc). A found device is reported as "AT+BT:" followed by a
// 12-digit hex address and then the name, with no separator.

#include <cstddef>
#include <cstring>

namespace btaudio {

inline constexpr size_t ADDRESS_LENGTH = 12;

struct Device {
  char address[ADDRESS_LENGTH + 1];
  char name[40];
};

enum class Reply : unsigned char { Other, ScanStarted, DeviceFound, ScanDone, Connecting, Connected, ConnectFailed };

inline bool isHexDigit(const char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

// Classifies one reply line. `found` is filled for Reply::DeviceFound.
inline Reply classify(const char* line, Device& found) {
  static constexpr char DEVICE_PREFIX[] = "AT+BT:";
  if (const char* device = strstr(line, DEVICE_PREFIX)) {
    device += sizeof(DEVICE_PREFIX) - 1;
    for (size_t i = 0; i < ADDRESS_LENGTH; ++i) {
      if (!isHexDigit(device[i])) return Reply::Other;
      found.address[i] = device[i];
    }
    found.address[ADDRESS_LENGTH] = '\0';
    const char* name = device + ADDRESS_LENGTH;
    size_t length = strlen(name);
    while (length > 0 && (name[length - 1] == ' ' || name[length - 1] == '\r' || name[length - 1] == '\n')) --length;
    if (length >= sizeof(found.name)) length = sizeof(found.name) - 1;
    memcpy(found.name, name, length);
    found.name[length] = '\0';
    return Reply::DeviceFound;
  }
  if (strstr(line, "INQUIRING START")) return Reply::ScanStarted;
  if (strstr(line, "INQ COMPLETE")) return Reply::ScanDone;
  // "RECONNECT ..." is sent when the module rejoins a remembered device.
  if (strstr(line, "CONNECT SUCCESS") || strstr(line, "RECONNECT")) return Reply::Connected;
  if (strstr(line, "CONNECT TIMEOUT")) return Reply::ConnectFailed;
  if (strstr(line, "CONNECTING")) return Reply::Connecting;
  return Reply::Other;
}

}  // namespace btaudio
