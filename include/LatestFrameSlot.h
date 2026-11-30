#pragma once

#include <Arduino.h>
#include "esp_camera.h"

class LatestFrameSlot {
public:
  using Releaser = void (*)(camera_fb_t *);

  LatestFrameSlot();
  LatestFrameSlot(const LatestFrameSlot &) = delete;
  LatestFrameSlot &operator=(const LatestFrameSlot &) = delete;
  LatestFrameSlot(LatestFrameSlot &&) = delete;
  LatestFrameSlot &operator=(LatestFrameSlot &&) = delete;

  bool begin();
  // `release` runs on a buffer this slot will not keep, before frameReady_ is
  // signaled, so the sender cannot check out the new buffer while the old one
  // is still outstanding.
  void put(camera_fb_t *frame, Releaser release);
  camera_fb_t *takeLatest(TickType_t waitTicks);
  uint32_t staleDrops() const { return staleDrops_; }

private:
  SemaphoreHandle_t mutex_;
  SemaphoreHandle_t frameReady_;
  camera_fb_t *frame_;
  uint32_t staleDrops_;
};
