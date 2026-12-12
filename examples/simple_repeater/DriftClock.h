#pragma once
// ---------------------------------------------------------------------------------------------------------------
// DriftClock.h - sits between the hardware clock and the mesh (see main.cpp). It reads the real clock and takes off what it runs
// too fast (or adds what it runs too slow): ClockCorr in ClockGuard.h. The correction (ppm) is learned from your messages by MyMesh.cpp
// ("clock guard" section) and kept in flash (/clock). Setting the clock (CLI 'clock sync', 'time', a
// <...> sync by item 44, a correction by the guard) sets the real clock and starts the correction again from that moment.
// ---------------------------------------------------------------------------------------------------------------
#include <MeshCore.h>
#include "ClockGuard.h"

class DriftRTCClock : public mesh::RTCClock {
  mesh::RTCClock* base;
  ClockCorr corr;

public:
  explicit DriftRTCClock(mesh::RTCClock& b) : base(&b) { corr.init(); }

  uint32_t getCurrentTime() override { return corr.apply(base->getCurrentTime()); }

  void setCurrentTime(uint32_t t) override {
    base->setCurrentTime(t);
    corr.restart(base->getCurrentTime());   // right after a set the corrected time is the real time
  }

  void tick() override { base->tick(); }

  int32_t ppm() const { return corr.ppm; }
  void setPpm(int32_t p) { corr.setPpm(base->getCurrentTime(), p); }
  void addPpm(int32_t d) { corr.setPpm(base->getCurrentTime(), corr.ppm + d); }
};
