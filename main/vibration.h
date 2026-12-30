#pragma once

#include <cstdint>

// A mechanical switch may chatter for many frames after one knock.
struct VibrationCounter {
  static constexpr int64_t quietUs = 1500000;
  int64_t lastPulseUs = -quietUs;
  uint32_t count = 0;

  void pulse(int64_t nowUs) {
    if (nowUs - lastPulseUs >= quietUs) ++count;
    lastPulseUs = nowUs;
  }
};

void startVibrationSensor();
// Read and report new events. A forced report leaves the event pending.
bool reportVibration(bool force = false);
