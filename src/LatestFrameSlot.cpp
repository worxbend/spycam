#include "LatestFrameSlot.h"

#include "SerialLog.h"

LatestFrameSlot::LatestFrameSlot()
    : mutex_(nullptr), frameReady_(nullptr), frame_(nullptr), staleDrops_(0)
{
}

bool LatestFrameSlot::begin()
{
  mutex_ = xSemaphoreCreateMutex();
  frameReady_ = xSemaphoreCreateBinary();
  return mutex_ != nullptr && frameReady_ != nullptr;
}

void LatestFrameSlot::put(camera_fb_t *frame, Releaser release)
{
  if (frame == nullptr) {
    return;
  }

  if (mutex_ == nullptr || frameReady_ == nullptr) {
    serial_log::warn("Dropping frame because latest-frame slot is not initialized");
    release(frame);
    return;
  }

  camera_fb_t *staleFrame = nullptr;
  xSemaphoreTake(mutex_, portMAX_DELAY);
  staleFrame = frame_;
  frame_ = frame;
  xSemaphoreGive(mutex_);

  if (staleFrame != nullptr) {
    ++staleDrops_;
    serial_log::debug("Dropping stale frame before sender consumed it");
    release(staleFrame);
  }

  xSemaphoreGive(frameReady_);
}

camera_fb_t *LatestFrameSlot::takeLatest(TickType_t waitTicks)
{
  if (mutex_ == nullptr || frameReady_ == nullptr) {
    return nullptr;
  }

  const TickType_t startedAt = xTaskGetTickCount();

  for (;;) {
    const TickType_t elapsed = xTaskGetTickCount() - startedAt;
    if (elapsed >= waitTicks) {
      return nullptr;
    }

    if (xSemaphoreTake(frameReady_, waitTicks - elapsed) != pdTRUE) {
      return nullptr;
    }

    camera_fb_t *frame = nullptr;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    frame = frame_;
    frame_ = nullptr;
    xSemaphoreGive(mutex_);

    if (frame != nullptr) {
      return frame;
    }
  }
}
