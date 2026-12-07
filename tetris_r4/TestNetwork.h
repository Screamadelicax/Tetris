#pragma once
// Network doubles for unit testing VersusGame. Only used when TESTING is defined.
// They replace the Wi-Fi modem, the Wi-Fi connection and the UDP socket, so the
// tests need neither a hotspot nor a second board.

#include <Arduino.h>
#include <string.h>
#include "TestLog.h"

struct TestNetwork {
  static const uint8_t MAX_PACKETS = 4;
  static const uint8_t PACKET_SIZE = 32;

  struct Packet {
    char data[PACKET_SIZE];
    IPAddress address;      // sender of a received packet, destination of a sent one
  };

  // Set by the test.
  uint32_t clock = 0;       // what millis() returns inside the module under test
  bool modemOk = true;
  bool wifiConnected = true;
  uint8_t mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
  IPAddress localAddress = IPAddress(10, 0, 0, 1);

  // Packets waiting to be received by the module under test.
  Packet incoming[MAX_PACKETS];
  uint8_t incomingCount = 0;
  uint8_t incomingNext = 0;

  // Packets the module under test has sent.
  Packet sent[MAX_PACKETS];
  uint8_t sentCount = 0;

  void receive(const char *data, IPAddress from) {
    if (incomingCount >= MAX_PACKETS) return;
    strncpy(incoming[incomingCount].data, data, PACKET_SIZE - 1);
    incoming[incomingCount].data[PACKET_SIZE - 1] = 0;
    incoming[incomingCount].address = from;
    incomingCount++;
  }
};

TestNetwork testNet;

inline uint32_t testMillis() { return testNet.clock; }

struct TestModem {
  bool beginned = false;
  void begin(long, int) { beginned = testNet.modemOk; }
  void timeout(unsigned long) {}
};

struct TestWiFi {
  void setTimeout(unsigned long) {}
  int begin(const char *, const char *) { return status(); }
  uint8_t status() { return testNet.wifiConnected ? WL_CONNECTED : WL_DISCONNECTED; }
  void macAddress(uint8_t *mac) { memcpy(mac, testNet.mac, 6); }
  IPAddress localIP() { return testNet.localAddress; }
};

class TestUDP {
public:
  uint8_t begin(uint16_t) { return 1; }
  void stop() {}

  int parsePacket() {
    if (testNet.incomingNext >= testNet.incomingCount) return 0;
    current_ = testNet.incoming[testNet.incomingNext++];
    return (int)strlen(current_.data);
  }

  int read(char *buffer, size_t length) {
    size_t n = strlen(current_.data);
    if (n > length) n = length;
    memcpy(buffer, current_.data, n);
    return (int)n;
  }

  IPAddress remoteIP() { return current_.address; }

  int beginPacket(IPAddress address, uint16_t) {
    outgoing_.address = address;
    outgoing_.data[0] = 0;
    outgoingLength_ = 0;
    return 1;
  }

  size_t write(const uint8_t *data, size_t length) {
    size_t room = TestNetwork::PACKET_SIZE - 1 - outgoingLength_;
    size_t n = length < room ? length : room;
    memcpy(outgoing_.data + outgoingLength_, data, n);
    outgoingLength_ += n;
    outgoing_.data[outgoingLength_] = 0;
    return length;
  }

  int endPacket() {
    if (testNet.sentCount < TestNetwork::MAX_PACKETS) testNet.sent[testNet.sentCount++] = outgoing_;
    testLog.add(EV_PACKET_SENT, (uint8_t)outgoing_.data[0]);
    return 1;
  }

private:
  TestNetwork::Packet current_;
  TestNetwork::Packet outgoing_;
  size_t outgoingLength_ = 0;
};

TestModem testModem;
TestWiFi testWiFi;
