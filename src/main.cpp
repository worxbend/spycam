#include <Arduino.h>

#include "AppConfig.h"
#include "CameraManager.h"
#include "LatestFrameSlot.h"
#include "RuntimeTasks.h"
#include "SerialLog.h"
#include "TcpFrameSender.h"

namespace
{

  // Composition root: the only place that reads AppConfig.h and the only place
  // that decides which concrete objects exist.
  CameraManager cameraManager(app_config::cameraSettings());
  LatestFrameSlot latestFrame;
  TcpFrameSender frameSender(app_config::senderSettings());

  RuntimeContext runtimeContext{
      .camera = &cameraManager,
      .slot = &latestFrame,
      .sender = &frameSender,
      .statusLogIntervalMs = app_config::STATUS_LOG_INTERVAL_MS,
      .frameIntervalMs = app_config::FRAME_INTERVAL_MS,
  };

} // namespace

void setup()
{
  serial_log::begin(app_config::SERIAL_BAUD, app_config::LOG_LEVEL);
  // The AI-Thinker board has no USB-CDC; a host terminal reattaching after
  // reset can miss the first bytes. One short settle beats losing the banner.
  delay(500);
  serial_log::info("ESP32-CAM TCP JPEG client starting");
  serial_log::info("Target: tcp://%s:%u camera_id=%lu target_fps=%lu",
                   app_config::SERVER_HOST,
                   app_config::SERVER_PORT,
                   static_cast<unsigned long>(app_config::CAMERA_ID),
                   static_cast<unsigned long>(app_config::TARGET_FPS));

  if (!latestFrame.begin())
  {
    serial_log::error("Failed to create frame slot synchronization primitives");
    delay(1000);
    ESP.restart();
  }

  if (!cameraManager.begin())
  {
    serial_log::error("Failed to initialize camera");
    delay(1000);
    ESP.restart();
  }

  BaseType_t taskCreated = xTaskCreatePinnedToCore(cameraTask,
                                                   "camera",
                                                   app_config::CAMERA_TASK_STACK,
                                                   &runtimeContext,
                                                   app_config::CAMERA_TASK_PRIORITY,
                                                   nullptr,
                                                   app_config::CAMERA_TASK_CORE);
  if (taskCreated != pdPASS)
  {
    serial_log::error("Failed to create camera task");
    delay(1000);
    ESP.restart();
  }
  serial_log::info("Camera task started");

  taskCreated = xTaskCreatePinnedToCore(senderTask,
                                        "tcp_sender",
                                        app_config::SENDER_TASK_STACK,
                                        &runtimeContext,
                                        app_config::SENDER_TASK_PRIORITY,
                                        nullptr,
                                        app_config::SENDER_TASK_CORE);
  if (taskCreated != pdPASS)
  {
    serial_log::error("Failed to create TCP sender task");
    delay(1000);
    ESP.restart();
  }
  serial_log::info("TCP sender task started");
}

void loop()
{
  vTaskDelay(pdMS_TO_TICKS(1000));
}
