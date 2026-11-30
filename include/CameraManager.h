#pragma once

#include <Arduino.h>
#include "esp_camera.h"

#include "CameraSettings.h"

// Owns the ESP32 camera driver: initializes the sensor and hands out frame
// buffers. Every buffer returned by capture() must be given back with release().
class CameraManager {
public:
  explicit CameraManager(const camera::Settings &settings);

  bool begin();
  camera_fb_t *capture();
  // Function-pointer form so the frame slot can return a buffer without
  // including this class. `release` calls the same function.
  static void releaseBuffer(camera_fb_t *frame);
  void release(camera_fb_t *frame);

private:
  camera::Settings settings_;
};
