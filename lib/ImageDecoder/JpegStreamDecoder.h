#pragma once
#include <cstdint>
#include <cstdlib>
#include <functional>

/**
 * Streaming JPEG decoder using picojpeg library.
 *
 * Memory usage: Input buffer (JPEG size) + MCU decode buffers (~2KB)
 *
 * Supports:
 *   - Baseline sequential JPEG (most common)
 *   - Grayscale and YCbCr color spaces
 *   - Various subsampling modes (4:4:4, 4:2:2, 4:2:0)
 *
 * Does NOT support:
 *   - Progressive JPEG
 *   - Arithmetic coding
 */

// Callback: (y, x, gray_value 0-255)
using JpegPixelCallback = std::function<void(int, int, uint8_t)>;

class JpegStreamDecoder {
 public:
  enum class State { BUFFERING, DECODING, DONE, ERROR };

 private:
  // Input buffer (grows as data is fed)
  uint8_t* inputBuffer = nullptr;
  size_t inputCapacity = 0;
  size_t inputSize = 0;
  size_t readCursor = 0;  // Current read position for picojpeg callback

  // Image dimensions (valid after decode starts)
  uint16_t width = 0;
  uint16_t height = 0;

  // State
  State state = State::BUFFERING;

  // Output callback
  JpegPixelCallback pixelCallback;

  // Picojpeg callback (called by picojpeg to request data)
  static unsigned char jpegReadCallback(unsigned char* pBuf, unsigned char buf_size, unsigned char* pBytes_actually_read,
                                        void* pCallback_data);

  // Decode the buffered JPEG data
  bool decodeBufferedData();

  // Cleanup
  void cleanup();

 public:
  explicit JpegStreamDecoder(JpegPixelCallback callback);
  ~JpegStreamDecoder();

  // Prevent copying
  JpegStreamDecoder(const JpegStreamDecoder&) = delete;
  JpegStreamDecoder& operator=(const JpegStreamDecoder&) = delete;

  // Feed raw JPEG data (called multiple times during streaming)
  // Returns true if buffering should continue, false on error
  bool feedData(const uint8_t* data, size_t length);

  // Trigger decoding after all data has been fed
  // Returns true on success
  bool decode();

  // Check if decoding is complete
  bool isDone() const { return state == State::DONE; }

  // Check if an error occurred
  bool hasError() const { return state == State::ERROR; }

  // Get dimensions (valid after decode() called)
  uint16_t getWidth() const { return width; }
  uint16_t getHeight() const { return height; }

  // Get current state
  State getState() const { return state; }

  // Memory usage estimate
  size_t getMemoryUsage() const;
};
