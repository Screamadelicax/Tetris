#pragma once
// Ordered record of what the modules did to each other. Only used when
// TESTING is defined. The doubles append to it; the integration tests compare
// it with the arrows of the sequence diagrams.

#include <Arduino.h>

enum TestEvent : uint8_t {
  EV_GAME_BEGIN,
  EV_GAME_UPDATE,     // routine: happens on every pass of the main loop
  EV_GAME_RENDER,     // routine
  EV_VERSUS_BEGIN,
  EV_VERSUS_UPDATE,   // routine
  EV_SEND_GARBAGE,    // detail: number of rows
  EV_SEND_LOSS,
  EV_PACKET_SENT,     // detail: first character of the packet ('H', 'A', 'G', 'L')
  EV_FRAME,           // routine: any frame sent to the LED matrix
  EV_SCREEN,          // detail: the screen that appeared ('M', 'C', 'G', 'W', 'L')
  EV_MUSIC_START,
  EV_RESULT_SOUND,    // detail: 'W' or 'L'
  EV_MOTOR            // detail: 1 on, 0 off
};

struct TestLog {
  static const uint8_t CAPACITY = 64;

  struct Entry {
    uint8_t event;
    uint8_t detail;
  };

  Entry entries[CAPACITY];
  uint8_t count = 0;
  bool overflowed = false;
  bool routine = false;   // set to also record the routine events

  void add(uint8_t event, uint8_t detail = 0) {
    if (count >= CAPACITY) {
      overflowed = true;
      return;
    }
    entries[count].event = event;
    entries[count].detail = detail;
    count++;
  }

  void addRoutine(uint8_t event) {
    if (routine) add(event);
  }

  void clear() {
    count = 0;
    overflowed = false;
  }
};

TestLog testLog;
