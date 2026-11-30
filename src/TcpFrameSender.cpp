#include "TcpFrameSender.h"

#include "FrameWriter.h"
#include "ReconnectBackoff.h"
#include "SerialLog.h"

namespace {
constexpr size_t kSendChunkSize = 4096;
}

TcpFrameSender::TcpFrameSender(const sender::Settings &settings)
    : settings_(settings),
      sequence_(0),
      backoffMs_(settings.reconnectBackoffMinMs),
      sentFrames_(0),
      failedSends_(0),
      lastStatusAt_(0),
      lastSendMs_(0)
{
}

void TcpFrameSender::begin()
{
  serial_log::info("Initializing WiFi/TCP sender");
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(settings_.wifiSleepEnabled);
  WiFi.persistent(false);
  lastStatusAt_ = millis();
}

bool TcpFrameSender::ensureConnected()
{
  if (!ensureWifiConnected()) {
    return false;
  }
  return ensureTcpConnected();
}

TcpFrameSender::SendResult TcpFrameSender::sendFrame(const uint8_t *payload, size_t len)
{
  if (payload == nullptr || len == 0) {
    return SendResult::Skipped;
  }

  // Never sleep in a reconnect backoff here. The caller is holding a camera
  // frame buffer. backoffAfterFailedSend() runs only after that buffer is released.
  if (WiFi.status() != WL_CONNECTED || !client_.connected()) {
    disconnect();
    return SendResult::Skipped;
  }

  frame_protocol::FrameMetadata meta;
  meta.sequence = sequence_++;
  meta.payloadLen = static_cast<uint32_t>(len);
  meta.timestampMs = millis();
  meta.cameraId = settings_.cameraId;

  ClientSink sink(*this);
  const uint32_t startedAt = millis();
  const bool sent = frame_protocol::writeFrame(sink, meta, payload);
  lastSendMs_ = millis() - startedAt;

  if (!sent) {
    ++failedSends_;
    serial_log::warn("TCP send failed; connection will be reopened");
    disconnect();
    return SendResult::Failed;
  }

  ++sentFrames_;
  resetBackoff();
  serial_log::debug("Sent frame camera=%lu seq=%lu bytes=%u elapsed=%lums",
                    static_cast<unsigned long>(settings_.cameraId),
                    static_cast<unsigned long>(sequence_ - 1),
                    static_cast<unsigned>(len),
                    static_cast<unsigned long>(lastSendMs_));

  const uint32_t now = millis();
  if (now - lastStatusAt_ >= settings_.statusLogIntervalMs) {
    serial_log::info(
        "Sender task: sent=%lu failed_sends=%lu last_seq=%lu wifi_rssi=%ld last_send_ms=%lu stack_hwm=%lu",
        static_cast<unsigned long>(sentFrames_),
        static_cast<unsigned long>(failedSends_),
        static_cast<unsigned long>(sequence_ - 1),
        static_cast<long>(WiFi.RSSI()),
        static_cast<unsigned long>(lastSendMs_),
        static_cast<unsigned long>(uxTaskGetStackHighWaterMark(nullptr)));
    lastStatusAt_ = now;
  }

  if (lastSendMs_ > settings_.frameIntervalMs) {
    serial_log::warn("Sender is slower than capture interval (%lums > %lums); stale frames will be dropped",
                     static_cast<unsigned long>(lastSendMs_),
                     static_cast<unsigned long>(settings_.frameIntervalMs));
  }

  return SendResult::Sent;
}

void TcpFrameSender::backoffAfterFailedSend()
{
  waitBackoff();
}

void TcpFrameSender::disconnect()
{
  if (client_.connected()) {
    client_.stop();
  }
}

bool TcpFrameSender::ensureWifiConnected()
{
  if (WiFi.status() == WL_CONNECTED) {
    return true;
  }

  disconnect();
  serial_log::info("Connecting WiFi");
  WiFi.disconnect(false);
  WiFi.begin(settings_.wifiSsid, settings_.wifiPassword);

  const uint32_t startedAt = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startedAt < settings_.wifiConnectTimeoutMs) {
    vTaskDelay(pdMS_TO_TICKS(250));
  }

  if (WiFi.status() != WL_CONNECTED) {
    serial_log::warn("WiFi connect timed out");
    waitBackoff();
    return false;
  }

  serial_log::info("WiFi connected: ip=%s mac=%s rssi=%ld",
                   WiFi.localIP().toString().c_str(),
                   WiFi.macAddress().c_str(),
                   static_cast<long>(WiFi.RSSI()));
  resetBackoff();
  return true;
}

bool TcpFrameSender::ensureTcpConnected()
{
  if (client_.connected()) {
    return true;
  }

  client_.stop();
  serial_log::info("Connecting TCP %s:%u", settings_.host, settings_.port);
  const bool connected = client_.connect(settings_.host, settings_.port, settings_.tcpConnectTimeoutMs);
  if (!connected) {
    serial_log::warn("TCP connect failed");
    waitBackoff();
    return false;
  }

  // begin() runs before a socket exists, so Nagle can only be cleared here.
  // connect() also overwrites the client's timeout with tcpConnectTimeoutMs.
  // sendAll keeps its own millis budget and does not call setTimeout.
  client_.setNoDelay(true);
  serial_log::info("TCP connected");
  return true;
}

bool TcpFrameSender::sendAll(const uint8_t *data, size_t len)
{
  size_t sent = 0;
  const uint32_t startedAt = millis();

  while (sent < len) {
    if (!client_.connected()) {
      return false;
    }

    if (millis() - startedAt > settings_.sendTimeoutMs) {
      serial_log::warn("TCP send timed out");
      return false;
    }

    const size_t remaining = len - sent;
    const size_t chunkLen = remaining > kSendChunkSize ? kSendChunkSize : remaining;
    const size_t written = client_.write(data + sent, chunkLen);
    if (written == 0) {
      vTaskDelay(pdMS_TO_TICKS(5));
      continue;
    }

    sent += written;
  }

  return true;
}

void TcpFrameSender::waitBackoff()
{
  const reconnect_backoff::Step step = reconnect_backoff::step(backoffMs_, settings_.reconnectBackoffMaxMs);
  backoffMs_ = step.nextMs;
  serial_log::info("Reconnect backoff %lums", static_cast<unsigned long>(step.delayMs));
  vTaskDelay(pdMS_TO_TICKS(step.delayMs));
}

void TcpFrameSender::resetBackoff()
{
  backoffMs_ = reconnect_backoff::reset(settings_.reconnectBackoffMinMs);
}
