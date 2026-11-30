#include "RuntimeTasks.h"

#include <Arduino.h>

#include "CameraManager.h"
#include "LatestFrameSlot.h"
#include "SerialLog.h"
#include "TcpFrameSender.h"

void cameraTask(void *parameter)
{
  RuntimeContext *context = static_cast<RuntimeContext *>(parameter);
  CameraManager &cameraManager = *context->camera;
  LatestFrameSlot &latestFrame = *context->slot;
  const uint32_t statusLogIntervalMs = context->statusLogIntervalMs;
  const uint32_t frameIntervalMs = context->frameIntervalMs;

  TickType_t lastWake = xTaskGetTickCount();
  uint32_t capturedFrames = 0;
  uint32_t captureFailures = 0;
  uint32_t lastStatusAt = millis();

  for (;;)
  {
    camera_fb_t *frame = cameraManager.capture();
    if (frame == nullptr)
    {
      ++captureFailures;
      serial_log::warn("Camera capture failed");
      vTaskDelay(pdMS_TO_TICKS(250));
      lastWake = xTaskGetTickCount();
      continue;
    }

    ++capturedFrames;
    latestFrame.put(frame, CameraManager::releaseBuffer);

    const uint32_t now = millis();
    if (now - lastStatusAt >= statusLogIntervalMs)
    {
      serial_log::info(
          "Camera task: captured=%lu capture_failures=%lu stale_drops=%lu stack_hwm=%lu",
          static_cast<unsigned long>(capturedFrames),
          static_cast<unsigned long>(captureFailures),
          static_cast<unsigned long>(latestFrame.staleDrops()),
          static_cast<unsigned long>(uxTaskGetStackHighWaterMark(nullptr)));
      lastStatusAt = now;
    }

    if (xTaskDelayUntil(&lastWake, pdMS_TO_TICKS(frameIntervalMs)) == pdFALSE)
    {
      // The capture overran the period. Drop the backlog rather than
      // free-running at full rate until the deadline catches up.
      lastWake = xTaskGetTickCount();
    }
  }
}

void senderTask(void *parameter)
{
  RuntimeContext *context = static_cast<RuntimeContext *>(parameter);
  CameraManager &cameraManager = *context->camera;
  LatestFrameSlot &latestFrame = *context->slot;
  TcpFrameSender &frameSender = *context->sender;

  frameSender.begin();

  for (;;)
  {
    if (!frameSender.ensureConnected())
    {
      continue;
    }

    camera_fb_t *frame = latestFrame.takeLatest(pdMS_TO_TICKS(1000));
    if (frame == nullptr)
    {
      continue;
    }

    const TcpFrameSender::SendResult result = frameSender.sendFrame(frame->buf, frame->len);
    cameraManager.release(frame);
    if (result == TcpFrameSender::SendResult::Failed)
    {
      frameSender.backoffAfterFailedSend();
    }
  }
}
