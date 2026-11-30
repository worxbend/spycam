# Tasks

Implemented on 2026-11-29. Not flashed.

Source of truth for behavior: `docs/review/DEEP-REVIEW.md`.
Decisions: `tasks/plan.md`.
One task per edit. Do not start the next task in the same change.
Do not flash. Do not add a dependency. Forbidden list is in the plan.

Base: `main` at `518a969`.

## Task 1: Baseline proof

**Description:** Prove the tree builds and the host tests pass before any edit. Record the commands and the results in the task notes you leave for the next agent. Do not change source.

**Acceptance criteria:**

- [x] `pio test -e native` exits 0 (9 tests at review time: frame protocol and frame writer).
- [x] `pio run -e esp32cam` exits 0.
- [x] No file under `include/`, `src/`, `test/`, or `README.md` changed.

**Verification:**

- [x] Tests pass: `pio test -e native`
- [x] Build succeeds: `pio run -e esp32cam`
- [x] Manual check: `git status` shows no source edits from this task.

**Dependencies:** None

**Files likely touched:** none

**Estimated scope:** XS

## Task 2: Test the backoff step without changing delays

**Description:** `waitBackoff` sleeps the current `backoffMs_`, then stores `min(backoffMs_ * 2, max)`. `resetBackoff` stores the minimum. Move that arithmetic into `include/ReconnectBackoff.h` with no Arduino include. `TcpFrameSender` calls it and still calls `vTaskDelay` itself. Pin the current formula with host tests, including the cap and a value already at the cap.

**Acceptance criteria:**

- [x] Sleep duration is still the value from before the double, not the doubled value.
- [x] Stored value doubles until `max`, then stays at `max`.
- [x] Reset stores `min`.
- [x] `include/ReconnectBackoff.h` includes only C++ standard headers.

**Verification:**

- [x] Tests pass: `pio test -e native`
- [x] Build succeeds: `pio run -e esp32cam`
- [x] Manual check: `waitBackoff` still calls `vTaskDelay` with the pre-double value.

**Dependencies:** Task 1

**Files likely touched:**

- `include/ReconnectBackoff.h`
- `src/TcpFrameSender.cpp`
- `test/test_reconnect_backoff/test_reconnect_backoff.cpp`

**Estimated scope:** S

## Task 3: Test rotation flags without changing the sensor calls

**Description:** `CameraManager::begin` maps `camera::Rotation` to `set_vflip` and `set_hmirror`. `include/CameraSettings.h` includes `esp_camera.h`, so native tests cannot include it. Move the `Rotation` enum to `include/CameraRotation.h` (no `esp_camera.h`). Put a pure function there: None → (0,0), FlipV → (1,0), FlipH → (0,1), Rotate180 → (1,1). `CameraSettings.h` includes the new header so existing `camera::Rotation` names still work. `CameraManager` calls the function. Same `set_vflip` / `set_hmirror` arguments as today.

**Acceptance criteria:**

- [x] The four mappings match the list above.
- [x] Native test does not include `esp_camera.h` or `CameraSettings.h`.
- [x] `CameraManager::begin` still applies vflip and hmirror only when `esp_camera_sensor_get()` is non-null.

**Verification:**

- [x] Tests pass: `pio test -e native`
- [x] Build succeeds: `pio run -e esp32cam`
- [x] Manual check: diff of `CameraManager::begin` is the mapping call, not a new sensor API.

**Dependencies:** Task 1

**Files likely touched:**

- `include/CameraRotation.h`
- `include/CameraSettings.h`
- `src/CameraManager.cpp`
- `test/test_camera_rotation/test_camera_rotation.cpp`

**Estimated scope:** S

## Checkpoint: After Tasks 1–3

- [x] Native tests pass
- [x] Firmware builds
- [x] No delay or sensor-flag behavior changed

## Task 4: Set TCP_NODELAY after connect

**Description:** `begin()` calls `setNoDelay(true)` and `setTimeout(sendTimeoutMs / 1000)` while `WiFiClient::fd()` is still -1. On Arduino-ESP32 2.0.16 those socket options do not stick, and `connect(host, port, tcpConnectTimeoutMs)` overwrites `_timeout`. Delete both calls from `begin()`. After `client_.connect` returns true, call `setNoDelay(true)`. Do not call `setTimeout` anywhere. `sendAll` keeps its `millis` budget. Do not rewrite `WiFiClient::write`.

**Acceptance criteria:**

- [x] `begin()` does not call `setNoDelay` or `setTimeout`.
- [x] `setNoDelay(true)` runs only after a successful TCP connect.
- [x] JPGD bytes are unchanged. No test in `test/test_frame_writer` or `test/test_frame_protocol` is edited.
- [x] `sendFrame` still does not sleep.

**Verification:**

- [x] Tests pass: `pio test -e native`
- [x] Build succeeds: `pio run -e esp32cam`
- [x] Manual check: `rg setTimeout src include` finds no call.

**Dependencies:** Task 1

**Files likely touched:**

- `src/TcpFrameSender.cpp`

**Estimated scope:** XS

## Task 5: Back off after a failed send, outside the buffer hold

**Description:** A failed `sendFrame` disconnects and returns. The sender loop calls `ensureConnected()` immediately. A TCP connect that succeeds calls `resetBackoff()`, so a peer that accepts and then drops the stream is retried with no growing delay.

Add a flag the sender sets on send failure and clears on send success. The sender task, after `cameraManager.release`, calls `waitBackoff()` when the flag is set, then clears it. `ensureTcpConnected` must not call `resetBackoff()`. Wi-Fi connect success and a successful send still reset backoff. Use the helper from Task 2. Do not call `waitBackoff` from `sendFrame`.

**Acceptance criteria:**

- [x] `sendFrame` contains no `waitBackoff` and no `vTaskDelay`.
- [x] A failed send delays the next connect by the current backoff, after the frame is released.
- [x] A successful TCP connect does not reset backoff.
- [x] A successful Wi-Fi connect and a successful send still reset backoff to the minimum.
- [x] README is not updated in this task (Task 12).

**Verification:**

- [x] Tests pass: `pio test -e native` (backoff unit tests still describe the arithmetic)
- [x] Build succeeds: `pio run -e esp32cam`
- [x] Manual check: read `senderTask` and confirm `release` is before `waitBackoff`.

**Dependencies:** Task 2

**Files likely touched:**

- `include/TcpFrameSender.h`
- `src/TcpFrameSender.cpp`
- `src/main.cpp`

**Estimated scope:** S

## Checkpoint: After Tasks 4–5

- [x] Native tests pass
- [x] Firmware builds
- [x] `sendFrame` still does not sleep

## Task 6: Pass bytes into the sender

**Description:** Change `sendFrame(camera_fb_t *)` to `sendFrame(const uint8_t *payload, size_t len)`. Remove `#include "esp_camera.h"` from `include/TcpFrameSender.h`. The null or zero-length check stays, and it still returns false before `sequence_++`. `senderTask` passes `frame->buf` and `frame->len` and still `release`s the `camera_fb_t` after `sendFrame` returns, including when send returns false. Do not copy the JPEG.

**Acceptance criteria:**

- [x] `include/TcpFrameSender.h` does not include `esp_camera.h`.
- [x] A null or empty payload does not increment `sequence_`.
- [x] A connected attempt that fails the write still increments `sequence_` (same as today).
- [x] The caller still releases the driver buffer on both results.

**Verification:**

- [x] Tests pass: `pio test -e native`
- [x] Build succeeds: `pio run -e esp32cam`
- [x] Manual check: `rg camera_fb_t include/TcpFrameSender.h src/TcpFrameSender.cpp` is empty.

**Dependencies:** Task 5 (both edit the sender and `main.cpp`; do Task 5 first)

**Files likely touched:**

- `include/TcpFrameSender.h`
- `src/TcpFrameSender.cpp`
- `src/main.cpp`

**Estimated scope:** S

## Task 7: Move the driver free out of the slot

**Description:** `LatestFrameSlot::put` calls `esp_camera_fb_return` for a frame it will not store and for the frame it displaces. Replace that with `void (*release)(camera_fb_t *)` passed into `put` or stored from `begin`. `main` passes a function that calls `CameraManager::release`.

Call `release` on the rejected or displaced pointer before `xSemaphoreGive(frameReady_)`. If the slot is not initialized, release the incoming frame and do not signal. Do not change the mutex protocol. Do not return the displaced pointer to `cameraTask` for a later free: that runs after the signal and holds an extra buffer.

**Acceptance criteria:**

- [x] `src/LatestFrameSlot.cpp` does not call `esp_camera_fb_return` and does not include the camera driver beyond the `camera_fb_t` pointer it already stores.
- [x] Release of a displaced frame happens before the binary semaphore is given.
- [x] Uninitialized `put` does not give `frameReady_`.
- [x] No JPEG is copied. The slot still stores one `camera_fb_t *`.

**Verification:**

- [x] Tests pass: `pio test -e native`
- [x] Build succeeds: `pio run -e esp32cam`
- [x] Manual check: the `release(...)` call is textually above `xSemaphoreGive(frameReady_)` in `put`.

**Dependencies:** Task 6 is not required, but do not edit `main.cpp` in parallel with Task 6. Finish Task 6 first.

**Files likely touched:**

- `include/LatestFrameSlot.h`
- `src/LatestFrameSlot.cpp`
- `src/main.cpp`

**Estimated scope:** S

## Task 8: Delete copy and move on the owners

**Description:** `LatestFrameSlot` owns semaphore handles. `TcpFrameSender` owns a `WiFiClient`. Declare copy construct, copy assign, move construct, and move assign as deleted on both. Do not add a destructor. Do not make `begin()` idempotent.

**Acceptance criteria:**

- [x] Both classes delete all four special members.
- [x] No destructor was added.
- [x] Firmware still builds. The objects stay function-local statics.

**Verification:**

- [x] Tests pass: `pio test -e native`
- [x] Build succeeds: `pio run -e esp32cam`
- [x] Manual check: `rg "~LatestFrameSlot|~TcpFrameSender" include src` is empty.

**Dependencies:** Task 7 (headers are calmer after the signature edits)

**Files likely touched:**

- `include/LatestFrameSlot.h`
- `include/TcpFrameSender.h`

**Estimated scope:** XS

## Task 9: Named settings init and named core ids

**Description:** `cameraSettings()` and `senderSettings()` initialize aggregates by position. Adjacent fields share types, so a reorder swaps the password, host, or timeouts. Switch to designated initializers if `pio run -e esp32cam` accepts them under the current `-std=gnu++11`. If the build rejects them, drop `constexpr` on the factory and assign each field by name.

Add `static_assert(FRAME_INTERVAL_MS > 0, ...)`. Do not require `1000 % TARGET_FPS == 0`. 3 fps may stay 333 ms.

Add `CAMERA_TASK_CORE` = 1 and `SENDER_TASK_CORE` = 0 next to the priorities. `setup` uses those names.

Replace the `SenderSettings.h` sentence that says two senders can point at different servers. One process has one `WiFi` radio. Settings describe one sender object.

**Acceptance criteria:**

- [x] A reordering of struct fields cannot silently swap two same-type values in the factories.
- [x] `FRAME_INTERVAL_MS > 0` is a compile-time check.
- [x] Core pins passed to `xTaskCreatePinnedToCore` are still 1 for camera and 0 for sender.
- [x] The two-server claim is gone from `SenderSettings.h`.

**Verification:**

- [x] Tests pass: `pio test -e native`
- [x] Build succeeds: `pio run -e esp32cam`
- [x] Manual check: factories name every field they set.

**Dependencies:** Task 1. Do this after Task 6 if both would touch `main.cpp`. This task touches `main.cpp` only for the core names.

**Files likely touched:**

- `include/AppConfig.h`
- `include/SenderSettings.h`
- `src/main.cpp`

**Estimated scope:** S

## Checkpoint: After Tasks 6–9

- [x] Native tests pass and were not edited to allow a new wire layout
- [x] Firmware builds
- [x] Sender header has no `esp_camera.h`
- [x] Slot `.cpp` does not call `esp_camera_fb_return`

## Task 10: Move the two loops out of main

**Description:** `cameraTask` and `senderTask` live in `main.cpp` next to boot and task-pin code. Move them verbatim into `src/RuntimeTasks.cpp` with a matching header. Pass the existing objects plus `STATUS_LOG_INTERVAL_MS` and `FRAME_INTERVAL_MS` through a context struct on the `void *parameter` that the tasks currently ignore. `RuntimeTasks.cpp` must not include `AppConfig.h`. `setup` in `main.cpp` still creates the tasks, still restarts on failure, and still passes cores 1 and 0.

Do not change loop conditions, delays, overrun resync, `ensureConnected` before `takeLatest`, or `release` after send. Do not add a class hierarchy.

**Acceptance criteria:**

- [x] `src/RuntimeTasks.cpp` does not include `AppConfig.h`.
- [x] `setup` no longer contains the two `for (;;)` loops.
- [x] Camera task still resets `lastWake` when `xTaskDelayUntil` returns `pdFALSE`.
- [x] Sender task still releases the frame even when `sendFrame` returns false, and still backs off only after that release (Task 5).

**Verification:**

- [x] Tests pass: `pio test -e native`
- [x] Build succeeds: `pio run -e esp32cam`
- [x] Manual check: `rg "for \\(\\;;\\)" src/main.cpp` is empty.

**Dependencies:** Tasks 5, 6, and 7

**Files likely touched:**

- `include/RuntimeTasks.h`
- `src/RuntimeTasks.cpp`
- `src/main.cpp`

**Estimated scope:** M

## Checkpoint: After Task 10

- [x] Firmware builds
- [x] Native tests pass
- [x] Pins are still camera core 1, sender core 0

## Task 11: Counters on the existing status lines

**Description:** Add three numbers to the status lines that already exist. No new logger, no new library.

- `stale_drops`: increment where a displaced frame is released (the releaser path from Task 7). Print it on the camera task's existing Info line.
- `last_send_ms`: store the `elapsed` value `sendFrame` already computes. Print it on the sender Info line.
- Stack high-water: `uxTaskGetStackHighWaterMark(nullptr)` on each of those two lines.

Do not change `TARGET_FPS`, `fb_count`, chunk size, or CPU frequency. Do not allocate a JPEG buffer. Do not treat `captured - sent` as a drop count.

**Acceptance criteria:**

- [x] The camera line includes `stale_drops` and a stack high-water number.
- [x] The sender line includes `last_send_ms` and a stack high-water number.
- [x] No second buffer is allocated.
- [x] Log level stays Info. Per-frame Debug lines stay Debug.

**Verification:**

- [x] Tests pass: `pio test -e native`
- [x] Build succeeds: `pio run -e esp32cam`
- [x] Manual check: `rg "malloc|new " src/LatestFrameSlot.cpp src/TcpFrameSender.cpp src/RuntimeTasks.cpp` shows no new allocation.

**Dependencies:** Task 7 and Task 10 (the camera line moves in Task 10)

**Files likely touched:**

- `src/LatestFrameSlot.cpp` or the camera task, for the counter
- `src/TcpFrameSender.cpp`
- `src/RuntimeTasks.cpp`

**Estimated scope:** S

## Task 12: Correct the README claims

**Description:** Update `README.md` so it matches the code after Tasks 5 and 7. Do not add a viewer design.

- Drop-latest runs only when `capture()` returns a buffer. If the sender holds one buffer and the slot holds the other (`fb_count` 2), or the slot holds the only buffer (`fb_count` 1), capture cannot obtain a frame to drop.
- A sequence gap means a send was attempted and did not complete, or a later frame was sent. It does not count slot drops. Slot drops never increment `sequence_`.
- Backoff covers Wi-Fi connect failure, TCP connect failure, and a failed send. The send-failure sleep happens after the driver buffer is released.

**Acceptance criteria:**

- [x] Those three sentences are present and the old overclaims are gone.
- [x] The byte layout section is unchanged: magic, field order, 20-byte prefix, payload length is JPEG only.
- [x] No new markdown file for a UI or a server.

**Verification:**

- [x] Tests pass: `pio test -e native`
- [x] Build succeeds: not required if only `README.md` changed. Run it if you are unsure.
- [x] Manual check: read the three sections against `FrameProtocol.h`, `LatestFrameSlot.cpp`, and `TcpFrameSender.cpp`.

**Dependencies:** Tasks 5 and 7

**Files likely touched:**

- `README.md`

**Estimated scope:** XS

## Checkpoint: Complete

- [x] Native tests pass
- [x] Firmware builds
- [x] `docs/review/DEEP-REVIEW.md` forbidden list was not implemented
- [x] Ready for a human to read the diff. Do not flash unless they ask.

## Not tasks

Do not create tasks for these. Reasons are in the review.

- Split `AppConfig.h` by topic.
- Split `TcpFrameSender` into Wi-Fi, TCP, backoff, and stats classes.
- Copy the JPEG out of the driver buffer.
- Change `CAMERA_FB_COUNT`.
- TLS or a length prefix in front of `JPGD`.
- NVS for the Wi-Fi password.
- Delete `serial_log::setLevel`.
- Merge the two camera init log lines.
- A frontend, an Ontoly graph, or a registered workflow.
