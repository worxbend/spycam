#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>

#include "ByteSink.h"
#include "SenderSettings.h"

class TcpFrameSender {
public:
  // Skipped: nothing was written and the caller must not back off here
  // (empty payload, or the link is already down and ensureConnected owns the wait).
  // Failed: a write was attempted and the caller must back off after releasing
  // the driver buffer. Sent: the frame was written.
  enum class SendResult : uint8_t { Skipped, Failed, Sent };

  explicit TcpFrameSender(const sender::Settings &settings);
  TcpFrameSender(const TcpFrameSender &) = delete;
  TcpFrameSender &operator=(const TcpFrameSender &) = delete;
  TcpFrameSender(TcpFrameSender &&) = delete;
  TcpFrameSender &operator=(TcpFrameSender &&) = delete;

  void begin();
  bool ensureConnected();
  SendResult sendFrame(const uint8_t *payload, size_t len);
  // Sleeps the current reconnect backoff. Call only after the driver buffer
  // for this attempt has been released.
  void backoffAfterFailedSend();
  void disconnect();

private:
  // Adapts this sender's socket to the transport-agnostic framing code in
  // FrameWriter.h. Framing decides what bytes go out; this decides where.
  class ClientSink final : public frame_protocol::ByteSink {
  public:
    explicit ClientSink(TcpFrameSender &owner) : owner_(owner) {}
    bool write(const uint8_t *data, size_t len) override { return owner_.sendAll(data, len); }

  private:
    TcpFrameSender &owner_;
  };

  bool ensureWifiConnected();
  bool ensureTcpConnected();
  bool sendAll(const uint8_t *data, size_t len);
  void waitBackoff();
  void resetBackoff();

  sender::Settings settings_;
  WiFiClient client_;
  uint32_t sequence_;
  uint32_t backoffMs_;
  uint32_t sentFrames_;
  uint32_t failedSends_;
  uint32_t lastStatusAt_;
  uint32_t lastSendMs_;
};
