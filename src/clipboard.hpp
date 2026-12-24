/** @fileoverview Multi-format Wayland image clipboard server (ext-data-control-v1). */
#pragma once

#include <QByteArray>

#include <array>
#include <chrono>
#include <string>
#include <vector>

/** Exit code returned by `--serve-clipboard` when no Wayland display or
 *  `ext-data-control-v1` manager is available, signalling callers to fall back
 *  to `wl-copy`. */
inline constexpr int kClipboardProtocolUnavailableExitCode = 75;

/** MIME types advertised for copied screenshots, in preference order. */
inline constexpr std::array<const char *, 2> kClipboardImageMimeTypes = {
    "image/png",
    "image/bmp",
};

/** MIME types advertised after the image ones when a copy carries text. */
inline constexpr std::array<const char *, 3> kClipboardTextMimeTypes = {
    "text/plain;charset=utf-8",
    "text/plain",
    "UTF8_STRING",
};

/** Encodes a PNG payload as a standard BMP (`image/bmp`).
 *  Returns an empty array if `png` cannot be decoded or encoded. */
[[nodiscard]] QByteArray encodePngAsBmp(const QByteArray &png);

/** Manages lazy BMP conversion and non-blocking pipe transfers for a single
 *  Wayland image selection offering `image/png`, `image/bmp`, and, when there
 *  is any, UTF-8 text. */
class ClipboardTransferQueue {
public:
  struct ActiveTransfer {
    int fd = -1;
    const QByteArray *payload = nullptr;
    qsizetype offset = 0;
    std::chrono::steady_clock::time_point lastProgress{};
  };

  explicit ClipboardTransferQueue(QByteArray png, QByteArray text = {});
  ~ClipboardTransferQueue();

  ClipboardTransferQueue(const ClipboardTransferQueue &) = delete;
  ClipboardTransferQueue &operator=(const ClipboardTransferQueue &) = delete;

  /** Queues a `send(mime_type, fd)` request from the Wayland callback without
   *  converting images or performing pipe I/O yet (safe before `fork()`).
   *  Takes ownership of `fd`. */
  void enqueue(std::string mimeType, int fd);

  /** Resolves queued requests (encoding BMP lazily on the first `image/bmp`
   *  request) and attempts an immediate non-blocking write on each. */
  void startPending(std::chrono::steady_clock::time_point now);

  /** Advances a single active transfer after `poll()` reports `revents`,
   *  closing and removing it on completion or error. */
  void advance(int fd, short revents,
               std::chrono::steady_clock::time_point now);

  /** Closes and removes any active transfer with no progress for at least
   *  `stallTimeout`. */
  void pruneStalled(std::chrono::steady_clock::time_point now,
                    std::chrono::milliseconds stallTimeout);

  /** Closes all queued and active transfer descriptors immediately. */
  void closeAll();

  [[nodiscard]] bool hasPending() const { return !pending_.empty(); }
  [[nodiscard]] bool hasActive() const { return !active_.empty(); }
  [[nodiscard]] bool hasBmpEncoded() const { return bmpEncoded_; }
  [[nodiscard]] int bmpEncodeCount() const { return bmpEncodeCount_; }
  [[nodiscard]] bool hasText() const { return !text_.isEmpty(); }
  [[nodiscard]] const std::vector<ActiveTransfer> &active() const {
    return active_;
  }

private:
  struct PendingRequest {
    std::string mimeType;
    int fd = -1;
  };

  enum class WriteStatus {
    Done,
    WouldBlock,
    Failed,
  };

  const QByteArray *payloadForMime(const std::string &mimeType);
  static WriteStatus writeChunk(ActiveTransfer &transfer,
                                std::chrono::steady_clock::time_point now);

  QByteArray png_;
  QByteArray text_;
  QByteArray bmp_;
  bool bmpEncoded_ = false;
  int bmpEncodeCount_ = 0;
  std::vector<PendingRequest> pending_;
  std::vector<ActiveTransfer> active_;
};

/** Serves PNG bytes read from standard input as `image/png` and lazily encoded
 *  `image/bmp` via `ext-data-control-v1`, forking into the background once the
 *  compositor acknowledges the selection. The first `textBytes` bytes of the
 *  input are UTF-8 text offered next to the image; they come through the pipe
 *  because the arguments of a long-lived process are readable by everyone.
 *  Must be called early in `main()` before `QApplication` is constructed. */
[[nodiscard]] int runWaylandClipboardServer(qsizetype textBytes = 0);
