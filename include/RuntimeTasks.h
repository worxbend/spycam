#pragma once

#include <stdint.h>

class CameraManager;
class LatestFrameSlot;
class TcpFrameSender;

// Passed to both FreeRTOS tasks. The tasks do not include AppConfig.h.
struct RuntimeContext {
  CameraManager *camera;
  LatestFrameSlot *slot;
  TcpFrameSender *sender;
  uint32_t statusLogIntervalMs;
  uint32_t frameIntervalMs;
};

void cameraTask(void *parameter);
void senderTask(void *parameter);
