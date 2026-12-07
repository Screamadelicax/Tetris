#pragma once

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <WiFiS3.h>
#include <WiFiUdp.h>
#include "TetrisGame.h"

#ifdef TESTING // unit testing turned on: use the network doubles
#include "TestNetwork.h"
#define modem testModem
#define WiFi testWiFi
#define WiFiUDP TestUDP
#define millis testMillis
#endif

namespace tetris {

class VersusGame {
public:
  enum State : uint8_t { CONNECTING, PLAYING, FINISHED };

  void begin(uint32_t now, Game::RandFn rnd) {
    state_ = CONNECTING;                    // T0: reset or menu confirmation -> CONNECTING.
    networkState_ = MODEM_INIT;             // T0: each new versus session starts modem setup.
    lastDiscovery_ = 0;
    nextStatusPoll_ = now;
    retryAt_ = now;
    wifiReady_ = false;
    udpReady_ = false;
    opponentWon_ = false;
    localLossPending_ = false;
    rnd_ = rnd;
    deviceId_ = "";
  }

  void updateSM(uint32_t now, Game &game) {
    // Owns runtime state transitions; helpers only return events or prepare retries.
    if (state_ == FINISHED) return;

    if (localLossPending_) {
      localLossPending_ = false;
      state_ = FINISHED;                    // T9: local game over -> finish this versus session.
      return;
    }

    if (state_ == PLAYING) {
      if (updatePlaying(now, game)) {
        opponentWon_ = true;
        state_ = FINISHED;                  // T10: receive opponent's L packet -> finish as winner.
        Serial.println(F("You win! Reset the board to play again."));
      }
      return;
    }

    switch (networkState_) {
      case MODEM_INIT:
        if (!modem.beginned) modem.begin(115200, 1);
        if (!modem.beginned) {
          prepareRetry(millis(), F("ERROR INITIALIZING WIFI MODEM"));
          networkState_ = RETRY_WAIT;       // T11: modem init failure -> wait before retrying.
          return;
        }
        modem.timeout(WIFI_COMMAND_TIMEOUT_MS);
        networkState_ = WIFI_START;         // T1: modem responds -> issue a bounded Wi-Fi join request.
        return;

      case WIFI_START: {
        WiFi.setTimeout(WIFI_BEGIN_WAIT_MS);
        int result = WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
        if (result != WL_CONNECTED) {
          Serial.println(F("Wi-Fi join pending; polling status."));
        }
        wifiConnectStartedAt_ = millis();
        nextStatusPoll_ = wifiConnectStartedAt_;
        networkState_ = WIFI_WAIT;          // T2: join request submitted -> poll connection asynchronously.
        return;
      }

      case WIFI_WAIT: {
        if ((int32_t)(now - nextStatusPoll_) < 0) return;

        uint8_t status = WiFi.status();
        uint32_t checkedAt = millis();
        nextStatusPoll_ = checkedAt + WIFI_STATUS_POLL_MS;
        if (status == WL_CONNECTED) {
          networkState_ = DEVICE_ID_READ;   // T3: Wi-Fi connected -> read this board's discovery ID.
          return;
        }
        if (checkedAt - wifiConnectStartedAt_ >= WIFI_CONNECT_TIMEOUT_MS) {
          prepareRetry(checkedAt, F("Wi-Fi connection timed out; retry scheduled."));
          networkState_ = RETRY_WAIT;       // T11: connection deadline expires -> wait before retrying.
        }
        return;
      }

      case DEVICE_ID_READ:
        if (!readDeviceId()) {
          prepareRetry(millis(), F("ERROR READING WIFI MAC ADDRESS"));
          networkState_ = RETRY_WAIT;       // T11: device ID read fails -> wait before retrying.
          return;
        }
        networkState_ = UDP_START;          // T4: MAC address read -> create the UDP discovery socket.
        return;

      case UDP_START:
        if (!udp_.begin(WIFI_PORT)) {
          prepareRetry(millis(), F("ERROR STARTING VERSUS UDP"));
          networkState_ = RETRY_WAIT;       // T11: UDP init fails -> wait before retrying.
          return;
        }
        udpReady_ = true;
        lastDiscovery_ = millis();
        nextStatusPoll_ = lastDiscovery_ + WIFI_STATUS_POLL_MS;
        networkState_ = DISCOVER;           // T5: UDP socket ready -> begin peer discovery.
        return;

      case DISCOVER:
        switch (updateDiscovery(now)) {
          case DISCOVERY_WIFI_LOST:
            prepareRetry(millis(), F("Wi-Fi disconnected during discovery; retry scheduled."));
            networkState_ = RETRY_WAIT;     // T11: Wi-Fi disconnects -> wait before retrying.
            break;
          case DISCOVERY_PEER_FOUND:
            state_ = PLAYING;               // T12: peer handshake succeeds -> start local game.
            networkState_ = ACTIVE;         // T12: enter active network service.
            nextPacketPoll_ = millis();
            game.begin(nextPacketPoll_, rnd_);
            Serial.print(F("Opponent found at "));
            Serial.println(opponentIp_);
            break;
          case DISCOVERY_PENDING:
            break;
        }
        return;

      case RETRY_WAIT:
        if ((int32_t)(now - retryAt_) < 0) return;
        networkState_ = MODEM_INIT;         // T6: retry backoff expires -> restart from modem initialization.
        return;

      case ACTIVE:
        return;
    }
  }

  State state() const { return state_; }
  bool opponentWon() const { return opponentWon_; }

  void sendGarbage(uint16_t count) {
    char message[8];
    snprintf(message, sizeof(message), "G%u", count);
    if (!sendPacket(message)) {
      Serial.println(F("ERROR SENDING GARBAGE PACKET"));
    }
  }

  void sendLoss() {
    if (!sendPacket("L")) {
      Serial.println(F("ERROR SENDING LOSS PACKET"));
    }
    localLossPending_ = true;
  }

private:
  enum NetworkState : uint8_t {
    MODEM_INIT,
    WIFI_START,
    WIFI_WAIT,
    DEVICE_ID_READ,
    UDP_START,
    DISCOVER,
    RETRY_WAIT,
    ACTIVE
  };

  enum DiscoveryResult : uint8_t {
    DISCOVERY_PENDING,
    DISCOVERY_PEER_FOUND,
    DISCOVERY_WIFI_LOST
  };

  static const char WIFI_SSID[];
  static const char WIFI_PASSWORD[];
  static const uint16_t WIFI_PORT = 4210;
  static const uint32_t WIFI_COMMAND_TIMEOUT_MS = 250; // Bound WiFiS3 modem response waits.
  static const uint32_t WIFI_BEGIN_WAIT_MS = 1;        // Poll connection in WIFI_WAIT instead of blocking here.
  static const uint32_t WIFI_STATUS_POLL_MS = 250;
  static const uint32_t WIFI_CONNECT_TIMEOUT_MS = 15000;
  static const uint32_t WIFI_RETRY_MS = 5000;
  static const uint32_t DISCOVERY_INTERVAL_MS = 1000;
  static const uint32_t PLAYING_PACKET_POLL_MS = 50;
  static const uint8_t PACKET_SIZE = 32;

  DiscoveryResult updateDiscovery(uint32_t now) {
    if ((int32_t)(now - nextStatusPoll_) >= 0) {
      uint8_t status = WiFi.status();
      uint32_t checkedAt = millis();
      nextStatusPoll_ = checkedAt + WIFI_STATUS_POLL_MS;
      if (status != WL_CONNECTED) {
        return DISCOVERY_WIFI_LOST;
      }
      return DISCOVERY_PENDING;
    }

    if (now - lastDiscovery_ >= DISCOVERY_INTERVAL_MS) {
      lastDiscovery_ = now;
      if (!broadcastDiscovery()) {
        Serial.println(F("ERROR SENDING DISCOVERY PACKET"));
      }
      return DISCOVERY_PENDING;
    }

    int packet = udp_.parsePacket();
    if (!packet) return DISCOVERY_PENDING;

    char buffer[PACKET_SIZE] = {0};
    int bytesRead = udp_.read(buffer, sizeof(buffer) - 1);
    if (bytesRead <= 0) return DISCOVERY_PENDING;

    if (buffer[0] == 'H' &&
        strcmp(buffer + 1, deviceId_.c_str()) != 0) {
      opponentIp_ = udp_.remoteIP();
      wifiReady_ = true;
      if (!sendPacket("A")) {
        Serial.println(F("ERROR SENDING VERSUS ACK"));
      }
      return DISCOVERY_PEER_FOUND;           // T7: another board's H packet -> report peer found.
    }

    if (buffer[0] == 'A' &&
        udp_.remoteIP() != WiFi.localIP()) {
      opponentIp_ = udp_.remoteIP();
      wifiReady_ = true;
      return DISCOVERY_PEER_FOUND;           // T8: peer's A packet -> report peer found.
    }
    return DISCOVERY_PENDING;
  }

  bool updatePlaying(uint32_t now, Game &game) {
    if ((int32_t)(now - nextPacketPoll_) < 0) return false;
    nextPacketPoll_ = now + PLAYING_PACKET_POLL_MS;

    int packet = udp_.parsePacket();
    if (!packet) return false;

    char buffer[PACKET_SIZE] = {0};
    int bytesRead = udp_.read(buffer, sizeof(buffer) - 1);
    if (bytesRead <= 0) return false;

    if (buffer[0] == 'G') {
      game.addGarbage((uint8_t)atoi(buffer + 1), now);
    } else if (buffer[0] == 'L') {
      return true;
    }
    return false;
  }

  void prepareRetry(uint32_t now, const __FlashStringHelper *reason) {
    if (udpReady_) {
      udp_.stop();
      udpReady_ = false;
    }
    wifiReady_ = false;
    retryAt_ = now + WIFI_RETRY_MS;
    Serial.println(reason);
  }

  bool readDeviceId() {
    uint8_t mac[6] = {0};
    WiFi.macAddress(mac);

    bool nonzero = false;
    for (uint8_t i = 0; i < sizeof(mac); i++) {
      if (mac[i] != 0) nonzero = true;
    }
    if (!nonzero) return false;

    char text[18];
    snprintf(text, sizeof(text),
             "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    deviceId_ = String(text);
    return true;
  }

  bool broadcastDiscovery() {
    char message[PACKET_SIZE];
    snprintf(message, sizeof(message), "H%s", deviceId_.c_str());
    if (!udp_.beginPacket(IPAddress(255, 255, 255, 255), WIFI_PORT)) return false;
    size_t length = strlen(message);
    bool wrote = udp_.write((const uint8_t *)message, length) == length;
    bool sent = udp_.endPacket() == 1;
    return wrote && sent;
  }

  bool sendPacket(const char *message) {
    if (!wifiReady_ || !udpReady_) return false;
    if (!udp_.beginPacket(opponentIp_, WIFI_PORT)) return false;
    size_t length = strlen(message);
    bool wrote = udp_.write((const uint8_t *)message, length) == length;
    bool sent = udp_.endPacket() == 1;
    return wrote && sent;
  }

  WiFiUDP udp_;
  IPAddress opponentIp_;
  String deviceId_;
  Game::RandFn rnd_ = 0;
  State state_ = CONNECTING;
  NetworkState networkState_ = MODEM_INIT;
  bool wifiReady_ = false;
  bool udpReady_ = false;
  bool opponentWon_ = false;
  bool localLossPending_ = false;
  uint32_t wifiConnectStartedAt_ = 0;
  uint32_t retryAt_ = 0;
  uint32_t nextStatusPoll_ = 0;
  uint32_t lastDiscovery_ = 0;
  uint32_t nextPacketPoll_ = 0;
};

const char VersusGame::WIFI_SSID[] = "ztriphone";       // TODO: Use the actual wifi SSID
const char VersusGame::WIFI_PASSWORD[] = "ztr12345";   // TODO: Use the actual wifi password

}  // namespace tetris

#ifdef TESTING
#undef modem
#undef WiFi
#undef WiFiUDP
#undef millis
#endif
