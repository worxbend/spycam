# Implementation plan: boundaries and two timing bugs

## Overview

`spycam` at `518a969` is a small ESP32-CAM firmware. It captures JPEG and sends the latest frame as JPGD over raw TCP. The initial review already injected settings, added `ByteSink`, and stopped `sendFrame` from sleeping while a buffer is held.

This plan is the next slice. It fixes two timing bugs, pulls the driver type out of the link and the handoff, and moves the two tasks out of `setup`'s file. It does not add a UI, TLS, a second JPEG buffer, or a folder-per-layer tree.

Evidence: `docs/review/DEEP-REVIEW.md`. Tasks: `tasks/todo.md`.

Agents implement one task, run that task's checks, and stop. They do not start the next task in the same edit.

## Architecture decisions

- Contexts stay the types that exist: wire protocol, latest-frame slot, capture, link, log, composition root. No aggregates, repositories, domain events, or bus.
- `AppConfig.h` stays the only tunable catalog. `main.cpp` stays the only file that includes it.
- `TcpFrameSender` stays one class. Wi-Fi, TCP, backoff, and counters are phases of one radio. Do not extract `WifiLink` / `TcpSocket` / `BackoffPolicy`.
- `FrameProtocol.h`, `FrameWriter.h`, and `ByteSink.h` stay as they are. The JPGD layout is frozen. A test edit that changes expected bytes means the change is wrong.
- Driver buffers are still not copied. `sendFrame` will take `const uint8_t *` and `size_t`, but the caller still passes `frame->buf` and releases the `camera_fb_t` after `sendFrame` returns.
- The slot releases a displaced or rejected buffer through a function pointer, called before it signals `frameReady_`. It does not call `esp_camera_fb_return` itself, and it does not return the pointer to the caller.
- Behavior changes are only Task 4 (Nagle after connect) and Task 5 (backoff after a failed send, and no backoff reset on TCP connect success). Every other task must keep observable behavior.
- Native tests compile headers only (`test_build_src = false`). A characterization test includes a header with no `Arduino.h`, no `WiFi.h`, and no `esp_camera.h`.
- Do not flash. Do not add a dependency. Do not pin `espressif32` in this plan.

## Task list

### Phase 1: Proof and pure seams

- [x] Task 1: Re-run the native tests and build the firmware. No source edit.
- [x] Task 2: Move backoff arithmetic into a tested header. Same delays.
- [x] Task 3: Move rotation mapping into a tested header. Same `set_vflip` / `set_hmirror` calls.

### Checkpoint: Seams

- [x] `pio test -e native` passes, including the new tests
- [x] `pio run -e esp32cam` still builds
- [x] No change to sleep durations or sensor calls

### Phase 2: Timing bugs (behavior changes, one each)

- [x] Task 4: Apply `setNoDelay(true)` after TCP connect succeeds. Remove the dead calls from `begin()`.
- [x] Task 5: Back off after a failed send, only once the frame is released. Stop resetting backoff on a successful TCP connect.

### Checkpoint: Timing

- [x] Native tests still pass
- [x] Firmware still builds
- [x] `sendFrame` still does not call `vTaskDelay` or `waitBackoff`

### Phase 3: Boundaries (no behavior change)

- [x] Task 6: `sendFrame(const uint8_t *payload, size_t len)`. Drop `esp_camera.h` from the sender header.
- [x] Task 7: Slot takes a releaser. Release happens before `xSemaphoreGive(frameReady_)`.
- [x] Task 8: Delete copy and move on the slot and the sender.
- [x] Task 9: Named settings init, `FRAME_INTERVAL_MS > 0`, named core ids, one-radio comment.

### Checkpoint: Boundaries

- [x] Native tests still pass
- [x] Firmware still builds
- [x] `rg esp_camera` in `include/TcpFrameSender.h` and `src/LatestFrameSlot.cpp` is empty
- [x] JPGD tests were not edited

### Phase 4: One file split

- [x] Task 10: Move `cameraTask` and `senderTask` into `src/RuntimeTasks.cpp`. That file does not include `AppConfig.h`.

### Checkpoint: Split

- [x] Firmware builds
- [x] Native tests pass
- [x] `setup` still pins camera to core 1 and sender to core 0

### Phase 5: Observe, do not tune

- [x] Task 11: Add `stale_drops`, `last_send_ms`, and stack high-water to the existing status lines.
- [x] Task 12: Correct the README sentences that overclaim drop-latest, sequence gaps, and backoff.

### Checkpoint: Done

- [x] Native tests pass
- [x] Firmware builds
- [x] No JPEG copy, no `fb_count` edit, no TLS, no new directory layout

## Dependency graph

```text
Task 1 baseline
    |
    +-- Task 2 backoff function -- Task 5 send-failure backoff
    |
    +-- Task 3 rotation function
    |
    +-- Task 4 socket options after connect
    |
    +-- Task 6 sendFrame bytes --+
    |                            +-- Task 10 move tasks
    +-- Task 7 releaser ---------+
    |
    +-- Task 8 delete copy
    +-- Task 9 named init and core ids
    |
    +-- Task 11 counters (after Task 7, so the drop site is the releaser path)
    +-- Task 12 README (after Tasks 5 and 7, so the text matches the code)
```

Tasks 2, 3, 4, 6, 7, 8, and 9 touch different primary files. Do not run them in parallel anyway: each one should be a separate edit that builds. Task 6 and Task 7 both edit `src/main.cpp`. Task 10 edits it again. One agent owns `main.cpp` through those tasks.

## Target shape after Task 10

```text
include/AppConfig.h            unchanged role: the tunable catalog
include/ReconnectBackoff.h     new, pure, host-tested
include/CameraRotation.h       new, pure, host-tested
include/TcpFrameSender.h       no esp_camera.h
include/LatestFrameSlot.h      releaser function pointer, no driver free
src/main.cpp                   setup and composition only
src/RuntimeTasks.cpp           cameraTask and senderTask
src/TcpFrameSender.cpp         same class, thinner signature
src/LatestFrameSlot.cpp        no esp_camera_fb_return
```

No other new files. No new directories under `src/` or `include/`.

## Risks and mitigations

| Risk | Impact | Mitigation |
| --- | --- | --- |
| Releaser runs after the semaphore give | Extra buffer stays checked out and `fb_get` fails | Task 7 requires the call before `xSemaphoreGive(frameReady_)` |
| Backoff sleep inside `sendFrame` | Holds a driver buffer during the delay | Task 5 sleeps only after `release` |
| `setTimeout` unit changes on a future core | Send budget becomes 10 ms or 10000 s | Task 4 does not call `setTimeout`. It only sets `TCP_NODELAY` after connect. Leave the `millis` budget in `sendAll` as the send cap |
| Named init rejected by `-std=gnu++11` | Build break | Task 9 falls back to field assignment and drops `constexpr` on that factory |
| Agent splits `AppConfig.h` or the sender class | More types, same behavior, harder review | Forbidden list below. Stop if a task needs a new class |
| JPEG copy added "to fix the stall" | Alloc failure on the no-PSRAM path | Forbidden until the open question is answered. Counters first |

## Forbidden in every task

- A React, MUI, or other UI. A Docusaurus site. An Ontoly graph. A Rhai workflow.
- TLS, a preamble before `JPGD`, or a change to magic, endianness, prefix size, or the meaning of payload length.
- Copying the JPEG. Changing `CAMERA_FB_COUNT`. Raising `TARGET_FPS`. Changing CPU frequency.
- Splitting `AppConfig.h`. Splitting `TcpFrameSender` into collaborator classes. `domain/` / `application/` / `infrastructure/` directories.
- A logger interface, a clock port, or a DI container.
- Incrementing `sequence_` only on success.
- `vTaskDelay` or `waitBackoff` inside `sendFrame`.
- Flashing the board. Editing `include/credentials.h`.

## Open questions

Recorded in `docs/review/DEEP-REVIEW.md`. Defaults: no JPEG copy, no platform pin, no NVS, no rewrite of `WiFiClient::write`. An agent does not pick a different default.

## Definition of done

A task is done when its acceptance boxes are true and both of these hold:

- `pio test -e native` exits 0
- If the task touches `src/` or a header that firmware includes, `pio run -e esp32cam` exits 0

Native tests do not compile `src/`. A green test run is not a firmware build.
