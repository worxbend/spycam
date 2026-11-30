# Deep review: spycam ESP32-CAM TCP JPEG client

Reviewed tree: `main` at `518a969` (`docs: describe the source layout and where configuration is decided`).
Review date: 2026-11-29.
This file is the evidence record. Implementers follow `tasks/todo.md`. Decisions live in `tasks/plan.md`.

No firmware file was edited by this review. Native tests were run by one reviewer: `pio test -e native`, 9/9 passed. `pio run -e esp32cam` was not run. Nothing was flashed.

## What the initial review already finished

Do not redo these. They are on `main`.

| Commit | What it already did |
| --- | --- |
| `ea41b9b` | `CameraManager` and `TcpFrameSender` take settings structs. They do not include `AppConfig.h`. |
| `dff9f0b` | `ByteSink` sits under framing. Host tests see send order. |
| `84a37be` | A failed `sendFrame` does not sleep while the caller holds a camera buffer. |
| `dab1d6d` | `WIFI_SLEEP_ENABLED` is passed to `WiFi.setSleep`. |
| `b5ffc41` | After a capture overrun, `lastWake` is reset. The loop does not free-run to catch up. |
| `518a969` | README names `main.cpp` as the only reader of `AppConfig.h`. |

`rg` of `AppConfig.h` confirms the only includer is `src/main.cpp`.

## Skill applicability

| Skill | Verdict |
| --- | --- |
| `code-review`, `code-review-and-quality`, `clean-code-guard`, `code-complete`, `code-perfection`, `refactoring-guru` | Apply. Findings below use them. |
| `embedded-device-protocols` | Applies. Board is AI-Thinker ESP32-CAM (`platformio.ini` `board = esp32cam`). Pins in `include/CameraPins.h` match that board. |
| `security-and-hardening` | Applies to the Wi-Fi secret, the cleartext socket, and logging. |
| `security-best-practices` | Does not apply. Its checklists are Python, JavaScript/TypeScript, and Go. This tree is C++. |
| `performance-engineering`, `performance-optimization` | Apply as a constraint: no speed change without a counter. There is no load-test harness and no measured timing in this tree. |
| `architecture`, `strategic-ddd` (used as the boundary language) | Apply at firmware scale. One binary, one team. |
| `architecture-review` (Ontoly) | Does not apply. `ontoly` is not on `PATH`. No `.ontoly/` graph. Do not invent node ids. |
| `frontend-ui-engineering`, `frontend-design`, `frontend-dev-guidelines` | Do not apply. No `package.json`, HTML, CSS, or React. Do not add a viewer. |
| `create-workflow` / workflow authoring | Constraint only. Do not register a Rhai workflow. |
| `cpp-obs-plugin-development` | Does not apply. This is not an OBS plugin. |
| C and C++ | No separate C/C++ skill is installed beyond `embedded-device-protocols`, `code-complete`, and `code-perfection`. Socket facts below were read from the installed Arduino-ESP32 2.0.16 `WiFiClient.cpp`, not from memory. |

## Context map

One firmware. Tactical DDD (aggregates, repositories, domain events, a bus) does not fit. The bounded contexts already exist as types.

| Context | Kind | Types | Depends on |
| --- | --- | --- | --- |
| JPGD wire protocol | Core | `frame_protocol` in `FrameProtocol.h`, `FrameWriter.h`, `ByteSink.h` | C headers only |
| Latest-frame handoff | Core | `LatestFrameSlot` | FreeRTOS, and today `esp_camera_fb_return` (this is the leak) |
| Capture | Supporting | `CameraManager`, `camera::Settings`, `camera_pins` | `esp_camera` |
| Pipeline pacing | Supporting | `cameraTask`, `senderTask` in `main.cpp` | the three objects above |
| Link | Generic | `TcpFrameSender`, `sender::Settings` | Arduino `WiFi` / `WiFiClient`, `frame_protocol`, and today `camera_fb_t` (the second leak) |
| Serial log | Generic | `serial_log` | Arduino `Serial` |
| Composition | Not a context | `app_config`, `setup` | Reads tunables, builds the two settings structs |

Dependency direction to keep:

- Protocol includes nothing else in this repo.
- Capture does not include the slot, the sender, or the protocol.
- The slot must not include `CameraManager`. A function pointer is enough.
- The sender must not include `esp_camera.h` after Task 6.
- `AppConfig.h` stays the only tunable catalog. `main.cpp` stays the only reader.

Words that already mean two things. Do not "unify" them.

| Word | Meaning A | Meaning B |
| --- | --- | --- |
| latest | `CAMERA_GRAB_LATEST`: the driver queue holds the last `fb_count` frames (`CameraManager.cpp` sets the mode). | The slot stores one unsent `camera_fb_t *` and returns the previous one. |
| frame | `camera_fb_t` from the driver. | One JPGD message on the TCP stream (`FrameWriter.h`). |
| timestamp | Wire field is `millis()` at header build (`TcpFrameSender.cpp` around the `meta.timestampMs = millis()` line). README states it is not wall-clock and not the driver timestamp. | `camera_fb_t.timestamp` is the driver's time. This firmware never reads it. |
| dropped | README says the sequence number helps detect dropped frames. | `sequence_++` runs only after the link check inside `sendFrame`, including when the write then fails. A slot drop never touches `sequence_`. A gap means "a send was attempted", not "the slot dropped a frame", and not "the peer ACKed". |

`camera id` is one meaning, copied through `app_config::CAMERA_ID` → `sender::Settings::cameraId` → `FrameMetadata::cameraId`. That copy is translation, not a collision.

## Wire contract that splits must not change

From `README.md` and `include/FrameProtocol.h`. Native tests already pin this. A refactor that forces a test edit has changed the wire. Stop.

- Magic `0x4A504744` (`JPGD`), big-endian, `MAGIC_JPGD`.
- Header is 16 bytes: magic, sequence, payload length, timestamp. Then 4-byte camera id. Then JPEG. `PREFIX_SIZE` is 20.
- Payload length counts JPEG bytes only. It does not include the camera id.
- `writeFrame` writes the 20-byte prefix in one `ByteSink::write`, then the payload. Partial sink failure returns false and does not write the payload.
- Camera id is on every frame. It is not a handshake.
- Next frame starts immediately with another 20-byte prefix. No HTTP, websocket, JSON, or delimiter.

## Ownership trace (today)

1. `CameraManager::capture` → `esp_camera_fb_get` (`src/CameraManager.cpp`). NULL means no buffer.
2. `cameraTask` calls `latestFrame.put(frame)` and does not release that pointer (`src/main.cpp`).
3. `put` swaps `frame_` under `mutex_`. The previous pointer, if any, is returned to the driver with `esp_camera_fb_return` outside the mutex, then `frameReady_` is given (`src/LatestFrameSlot.cpp`).
4. `senderTask` calls `takeLatest`, which clears `frame_` under the mutex and returns that pointer. The sender task is then the only owner.
5. `sendFrame` reads `frame->buf` / `frame->len`. It does not return the buffer. On failure it `disconnect()`s the TCP client.
6. `senderTask` always calls `cameraManager.release`, success or failure (`src/main.cpp`).

While the sender holds one buffer and the slot holds one, `fb_count == 2` means the pool is empty. The next `capture()` cannot obtain a buffer, so `put` cannot drop the slot frame. With `fb_count == 1` (no PSRAM), the slot alone occupies the only buffer, including across reconnect waits. The README sentence that a slow sender returns stale frames to the driver is false in that state.

`esp_camera.h` in the installed SDK says `CAMERA_GRAB_LATEST` keeps the last `fb_count` frames, except when one buffer is used. It does not say the driver reclaims a buffer the application has not returned.

One reviewer reported that esp32-camera 2.0.15 `cam_take` waits on `FB_GET_TIMEOUT` (about 4 seconds) and then returns NULL. That `.c` file was not in the PlatformIO package tree searched for this write-up (`find` over `~/.platformio` found no `esp_camera.c`). Treat "about 4 seconds, then NULL" as a reviewer report, not as a number re-read here. The structural fact does not need it: with no free buffer, `put` does not run, so the drop does not run. `cameraTask` then logs `Camera capture failed` and delays 250 ms.

## Findings

Severity uses the `code-review` scale. "Required" means an implementer task. "Rejected" means a reviewer asked for it and this review decided not to do it.

### Major — send failure skips backoff

`src/TcpFrameSender.cpp` `sendFrame`: on a failed write it increments `failedSends_`, calls `disconnect()`, returns false. It does not call `waitBackoff`.

`senderTask` then loops to `ensureConnected()`. If Wi-Fi is up, `ensureTcpConnected` connects immediately. On success it calls `resetBackoff()` (`TcpFrameSender.cpp` end of `ensureTcpConnected`).

Trigger: the peer accepts TCP and then stalls or resets the write.
Impact: retries have no growing delay. README line that says the sender reconnects with exponential backoff is false for this path. Connect refusal still backs off, but a successful connect clears the counter, so the next send failure starts from the minimum again.
Fix: Task 5. Sleep only after `cameraManager.release`. Do not sleep inside `sendFrame`. The comment there is the rule.
This is a behavior change. Do not mix it into a move.

### Major — socket options in `begin()` do not stick

`TcpFrameSender::begin` calls `client_.setNoDelay(true)` and `client_.setTimeout(settings_.sendTimeoutMs / 1000)` before any `connect`.

Read from installed Arduino-ESP32 2.0.16 `WiFiClient.cpp` (this machine's PlatformIO package, not a guess):

- `WiFiClient::fd()` returns -1 when `clientSocketHandle` is null.
- `setNoDelay` calls `setsockopt` on that fd. It fails. `connect()` does not set `TCP_NODELAY` (the setsockopt in `connect` is commented out). Nagle stays on.
- `setTimeout(uint32_t seconds)` stores `_timeout = seconds * 1000` and applies `SO_SNDTIMEO` only when `fd() >= 0`. Before connect, the store happens and the setsockopt does not.
- `connect(host, port, timeout_ms)` assigns `_timeout = timeout_ms` first. The call site passes `tcpConnectTimeoutMs` (8000). That overwrites the 10000 ms stored by `begin`. `connect` then sets `SO_SNDTIMEO` from that connect timeout.

`platformio.ini` does not pin `espressif32`. Arduino-ESP32 3.x changed `setTimeout` to milliseconds on `Stream`. Dividing by 1000 is correct for 2.0.16 seconds and wrong for 3.x milliseconds. Do not "fix" the division without knowing the core.

`WiFiClient::write` (same file) loops `WIFI_CLIENT_MAX_WRITE_RETRY` (10) times. Each `select` waits `WIFI_CLIENT_SELECT_TIMEOUT_US` (1000000). Any `send()` that returns `> 0` sets `retry` back to 10. `sendAll` checks `millis()` only between `write()` calls. A peer that accepts no bytes makes one `write()` last about 10 seconds. A peer that trickles one byte per select keeps resetting the retry count, so one `write()` has no cap from `SEND_TIMEOUT_MS`.

Impact: `setNoDelay(true)` in `begin` is a no-op. `SEND_TIMEOUT_MS` is not the socket send timeout. The silent-peer case is roughly one extra `write()` past the `millis` check. The trickle case can hold a driver buffer with no cap, which keeps the pool-exhaustion finding stuck.
Fix in this plan: Task 4, call `setNoDelay(true)` after `connect` succeeds. Do not call `setTimeout` in `begin`. Do not rewrite `WiFiClient::write` in this plan (open question).

### Major — drop-latest cannot run when the pool is full

Cited above in the ownership trace. `CAMERA_FB_COUNT` is 2 with PSRAM and 1 without (`AppConfig.h`). `sendFrame` holds the driver buffer for the whole send (`main.cpp` releases only after `sendFrame` returns).

This is the real boundary bug. It is not a reason to split `TcpFrameSender` into five classes.

Rejected as an unconditional fix: copy the JPEG into a second buffer, then `release`, then send the copy. That is the clean ownership move, and it is also a memory change. This repo does not record a JPEG size for VGA quality 14. The no-PSRAM path has one QVGA buffer in internal RAM, plus the Wi-Fi stack, plus both task stacks. A second buffer there can fail the allocation. Performance skill: no copy until a counter shows the stall. See open questions.

Also rejected as the fix: raising `fb_count` to 3. That only covers the PSRAM path, spends RAM, and was not measured.

### Minor — resource owners are copyable

`LatestFrameSlot` and `TcpFrameSender` do not delete copy or move. `WiFiClient`'s copy shares the socket `shared_ptr` (Arduino-ESP32 header). A copied sender would share the socket and split `sequence_` and `backoffMs_`. A copied slot would alias semaphore handles and `frame_`.

Nothing copies them today. They are function-scope statics in `main.cpp`'s anonymous namespace. `setup` calls `begin()` once.
Fix: Task 8, `= delete` copy and move. Do not add a destructor in that task. The objects live for the process. `ESP.restart` does not run destructors. A destructor that deletes a semaphore while the other task runs is a new race.

`begin()` on the slot is not idempotent. A second call leaks the first semaphores and orphans `frame_`. Not the boot path. Do not "fix" it unless a caller starts calling `begin` twice.

### Minor — Wi-Fi password is in the image; serial logs IP and MAC

`include/credentials.h` is gitignored. It is not in history. If the file exists, `AppConfig.h` stores the macros in `constexpr const char *` and then `#undef`s them. Those pointers address string literals in `.rodata`. A flash dump recovers the password. Logs do not print the SSID or the password. On connect, Info logs `WiFi.localIP()` and `WiFi.macAddress()`. `setup` logs host, port, and camera id.

Impact: secret in the firmware image; UART shows the LAN address. The repo itself is clean.
Not in this plan: NVS provisioning, TLS. Both change how the device boots or what bytes go on the wire. TLS in front of `JPGD` would desync every current receiver, because receivers expect magic at byte 0.

### Minor — positional aggregate init, and a zero frame period if FPS is huge

`cameraSettings()` and `senderSettings()` initialize by position (`AppConfig.h`). Adjacent fields share types (`const char *` password and host, several `uint32_t` timeouts, `framesize_t` pair, `int` quality and `fbCount`). A reorder compiles and swaps values.

`FRAME_INTERVAL_MS` is `1000 / TARGET_FPS`. The existing `static_assert` only rejects `TARGET_FPS == 0`. A value above 1000 becomes 0. `xTaskDelayUntil` with a 0 period spins. Current `TARGET_FPS` is 4, so the running firmware is fine. 3 fps truncates to 333 ms. Do not require exact division. Do add `static_assert(FRAME_INTERVAL_MS > 0)`.

### Minor — task cores are literals

`xTaskCreatePinnedToCore` uses `1` and `0` in `setup`. Stack and priority already live in `AppConfig.h`. The throttling guide points at that file and does not mention affinity.
Fix: name the two integers next to the priorities. Values stay 1 and 0.

### Minor — comment claims two senders, one radio

`include/SenderSettings.h` says two senders can point at different servers. `begin` and `ensureWifiConnected` call process-global `WiFi`. A second object would stomp the association. Fix the comment. Do not add a type.

### Hypothesis — `write()` returns 0 after it already sent bytes

In `WiFiClient::write`, `select() < 0` returns 0 and drops `totalBytesSent`. `sendAll` treats 0 as "sent nothing" and retries the same offset. That duplicates bytes if `select` fails after a successful `send` in the same `write()` (EINTR is the plausible case). A normal short count (`0 < n < len`) is accumulated and is fine. `ByteSink` still treats a failed `sendAll` as failure, and `sendFrame` then `disconnect()`s. Not demonstrated on a device. No task. Do not retry a non-zero partial from inside a rewritten `write`.

## Smell catalog

Smells with a present cost. Technique names are the Refactoring.Guru moves. One move per task.

| Id | Smell | Where | Cost now | Technique | Stop |
| --- | --- | --- | --- | --- | --- |
| B1 | Feature envy | `sendFrame` uses only `frame->buf` and `frame->len`, but the header includes `esp_camera.h` | Driver type in the link context. The slot and the sender both know `camera_fb_t`. | Change the signature to pointer + length | `TcpFrameSender.h` has no `esp_camera.h`. Null or zero length still returns false before `sequence_++`. Caller still releases after `sendFrame`. |
| B2 | Inappropriate intimacy | `LatestFrameSlot.cpp` calls `esp_camera_fb_return` | Two owners of "how a buffer goes home": the slot and `CameraManager::release`. The slot cannot be host-tested. | Move the free behind a function pointer the composition root installs | No `esp_camera_fb_return` in the slot. Rejected and displaced buffers are released before `xSemaphoreGive(frameReady_)`. Uninitialized slot still does not signal. |
| B3 | Divergent change | `cameraTask`, `senderTask`, and `setup` in one file | Low today (145 lines, one translation unit). Real once a pacing edit can break pin or restart code. | Move the two functions out, verbatim | `setup` still creates both tasks. The new file does not include `AppConfig.h`. Core pins, priorities, overrun resync, and release-after-send stay. |
| B4 | Magic number | core ids `1` and `0` | Affinity is invisible in the tunable catalog | Name the constants | Values still 1 and 0 |
| B5 | Primitive obsession / positional clump | settings factories | Field reorder silently swaps secrets and timeouts | Named initialization | Same values at runtime |
| B6 | Speculative comment | two-server sentence | Next reader builds a second sender | Edit the comment | No new type |

### Checked, and not a smell. Do not open these.

- `FrameWriter.h`, `FrameProtocol.h`, `ByteSink.h`. One codec, one write transaction, one port. Tests match. Header-only is correct. Do not merge the two protocol headers. Do not add a second sink method.
- `CameraPins.h`. One board pinout.
- `CameraManager` (header ~20 lines, cpp ~85). `begin` is one init sequence. Do not split pins, PSRAM, and rotation into types. Do extract the four-line rotation mapping into a pure function so a host test can pin it (Task 3). That is a test seam, not a new class.
- `camera::Settings` and `sender::Settings`. Parameter objects. Not anemic models to "enrich".
- `ClientSink`. The adapter `ByteSink` exists for. One production sink, one test sink.
- `readU32Be` copied in two tests. Twice is not three. Leave it.
- The two status lines. Different counters. Not one function.
- The two camera init logs (`CameraManager.cpp` before and after `esp_camera_init`). The first must stay before init so a failed init still prints the mode. Do not merge them.
- `serial_log::setLevel` has no caller. Dead, harmless. Do not spend a task on it.
- `millis() - start` and the tick subtraction in `takeLatest` are the wrap-safe form. Do not rewrite them.
- `sequence_++` before a failed write. Keep it. Changing it to "increment only on success" changes the wire.
- `backoffMs_ * 2` cannot wrap while the max is 30000. Do not touch the arithmetic except to move it behind the tested function.
- Slot handoff: swap under the mutex, free outside it, binary semaphore latches "a frame is waiting", `takeLatest` loops if it observes a null. Do not rewrite that protocol while moving the free.
- `loop()` only delays. Work is in the two tasks. Required Arduino entry.
- `monitor_speed` 115200 matches `SERIAL_BAUD`.
- `test_build_src = false` is correct. Native tests must not compile `src/*.cpp`. New tests include a header that does not include `Arduino.h`, `WiFi.h`, or `esp_camera.h`.
- `just check` runs native tests, then `pio run`. A green native test does not compile `TcpFrameSender.cpp`. Firmware tasks still need `pio run -e esp32cam`.

### Rejected splits (reviewers asked; do not implement)

| Request | Why it loses |
| --- | --- |
| Split `AppConfig.h` into camera, network, and task headers | One reason to change: tune this board. The throttling guide is one document. A second reader does not exist. Splitting relocates the catalog. |
| Split `TcpFrameSender` into `WifiLink`, `TcpSocket`, `BackoffPolicy`, `SendStats` | One radio, one object, one job: get one JPEG onto a reconnecting socket. Those are phases. A second transport does not exist. Extracting them adds types with one caller. |
| `domain/` `application/` `infrastructure/` trees | Same files, longer paths. PlatformIO already compiles `src/` and `include/`. |
| DI container, logger interface, clock port, semaphore port | One production logger, one clock (`millis`), one OS. A port for a second implementation that does not exist fails YAGNI. The pure functions in Tasks 2 and 3 are the seams that pay for themselves because native tests can call them. |
| Shared settings type between `camera::` and `sender::` | Different contexts. |
| `Frame` entity or `std::vector` buffer | Copies a JPEG. Open question, not a smell fix. |
| Move `waitBackoff` into `sendFrame` | Violates the no-sleep-while-holding-a-buffer rule. |
| Pass the displaced `camera_fb_t *` back to `cameraTask` and `release` after `put` returns | `put` signals before the caller runs. The sender can take the new buffer while the old one is still checked out. With `fb_count == 2` that empties the pool one frame early. Release inside `put`, before the give, via the function pointer. |

## Hot path, bounds, and missing counters

Steady state: `cameraTask` → `put` → `senderTask` → `sendFrame` → `writeFrame` → `sendAll`. Reconnect waits sit in `ensureConnected`, not in `sendFrame`. No number below was measured on a board. They are constants in the source.

| Bound | Where | Value now |
| --- | --- | --- |
| Capture period | `FRAME_INTERVAL_MS` | `1000 / 4` = 250 ms |
| Send budget in `sendAll` | `SEND_TIMEOUT_MS` | 10000 ms, checked between `write()` calls, and each `writeFrame` calls the sink twice, so two windows |
| One `WiFiClient::write` with no progress | Arduino-ESP32 2.0.16 | about 10 × 1 s, and any progress resets the 10 |
| Wi-Fi connect poll | `WIFI_CONNECT_TIMEOUT_MS` | 15000 ms |
| TCP connect argument | `TCP_CONNECT_TIMEOUT_MS` | 8000 ms |
| Backoff | min / max | 500 ms, doubles, cap 30000 ms |
| Slot wait | `takeLatest` | 1000 ms |
| Chunk | `kSendChunkSize` | 4096 |
| Buffers | `CAMERA_FB_COUNT` / no-PSRAM | 2 / 1 |
| Stacks | camera / sender | 6144 / 8192 bytes |
| CPU | `board_build.f_cpu` | 160 MHz |
| Log body | `SerialLog.cpp` | 192 bytes, truncated |

Unmeasured: real capture period, send duration, stale-drop count, reconnect time, free heap, free PSRAM, stack high-water. RSSI is already on the sender line. Send elapsed is computed and logged at Debug, and warned if it exceeds the capture period. Stale drop is a Debug string with no counter. The sender status line runs only after a successful send, so an outage silences it.

Do not treat `captured - sent` as drops. The counters are on different tasks. A frame still in the slot, and a failed send, are not slot drops.

## What a future viewer would use

Not designed here. If one is built later, it is a different program. It reads the JPGD contract above from a TCP server that accepts this client. This repo does not contain that server.

## Reviewer disagreements, resolved

Five read-only reviewers ran. Where they conflict, the resolution is:

1. Structure reviewer: stop after the bytes signature and the releaser. Clean-code reviewer: also split `AppConfig.h`, split `TcpFrameSender`, and move tasks. Resolution: do the two boundaries and the task move. Do not split the config catalog or the sender class. The task move is the file split that removes three reasons from `main.cpp` without a new architecture.
2. Protocol reviewer: copy the JPEG out before send, as the ownership fix. Performance reviewer: do not copy until a measurement exists. Resolution: do not copy in this plan. Record the pool stall. Add counters. Leave the copy as an open question.
3. Clean-code reviewer: `put` returns the displaced pointer to the camera task. Structure reviewer: that release happens after the semaphore give if the caller does it. Resolution: function pointer called inside `put` before the give.
4. Protocol reviewer: rewrite `sendAll` as a non-blocking loop with a hard `millis` cap. Resolution: too large for this pass, and it is a behavior change tangled with the library's `write`. Task 4 only repairs `setNoDelay`. The hard cap is an open question.
5. Frontend and workflow reviewer: do not add a UI, a graph, or a Rhai workflow. Accepted.

## Verification limits

- Native tests do not compile `src/`.
- Firmware image was not built in the parent session. One reviewer reported `pio test -e native` 9/9. Re-run it. Do not trust this sentence as the implementer's proof.
- No flash, no UART capture, no heap sample.
- `espressif32` is unpinned, so a future PlatformIO resolve can change `setTimeout`'s unit.
- The 4-second `FB_GET_TIMEOUT` figure was not re-read from driver `.c` in this write-up.

## Open questions (human, not an agent guess)

1. Copy a JPEG out of the driver buffer before send? Default in this plan: no. Needs a measured size and a PSRAM rule. No-PSRAM must keep a path that does not allocate a second frame.
2. Pin the PlatformIO `espressif32` version before any `setTimeout` change that assumes milliseconds? Default: stay on the installed 2.0.16 behavior (`setTimeout` takes seconds). Do not divide a millisecond budget by 1000 on a 3.x core.
3. Move the Wi-Fi password to NVS so the image does not contain it? Default: no. Keep `credentials.h` gitignored.
4. Replace `WiFiClient::write` so `SEND_TIMEOUT_MS` is a hard cap inside one chunk, including the trickle case? Default: no, until a capture shows a send that ignores the budget.
