#pragma once
#include <cstdint>
#include <cstdlib>
#include <functional>

/**
 * Streaming PNG decoder using scanline-based processing.
 *
 * Memory usage: ~35KB + width*2 bytes for worst case RGBA image
 *   - 32KB DEFLATE dictionary
 *   - 1KB input buffer (managed externally)
 *   - width*4*2 bytes for current+previous scanline (RGBA)
 *   - ~11KB for tinfl_decompressor struct
 *
 * Supports:
 *   - Grayscale (1, 2, 4, 8, 16 bit)
 *   - RGB (8, 16 bit)
 *   - Indexed color (palette, 1, 2, 4, 8 bit)
 *   - Grayscale + Alpha (8, 16 bit)
 *   - RGBA (8, 16 bit)
 *
 * Does NOT support:
 *   - Interlaced PNG (Adam7) - will be detected and rejected
 */

// Callback: (y, x, gray_value 0-255)
using PngPixelCallback = std::function<void(int, int, uint8_t)>;

class PngStreamDecoder {
 public:
  enum class State {
    READING_SIGNATURE,
    READING_CHUNK_HEADER,
    READING_CHUNK_DATA,
    READING_CHUNK_CRC,
    PROCESSING_IDAT,
    DONE,
    ERROR
  };

  enum class ColorType : uint8_t {
    GRAYSCALE = 0,
    RGB = 2,
    INDEXED = 3,
    GRAYSCALE_ALPHA = 4,
    RGBA = 6
  };

 private:
  // State machine
  State state = State::READING_SIGNATURE;
  int signatureOffset = 0;

  // Chunk reading
  uint32_t currentChunkLength = 0;
  uint32_t currentChunkType = 0;
  uint32_t chunkBytesRead = 0;
  uint8_t chunkHeaderBuffer[8];
  int chunkHeaderOffset = 0;

  // IHDR data
  uint32_t width = 0;
  uint32_t height = 0;
  uint8_t bitDepth = 0;
  ColorType colorType = ColorType::GRAYSCALE;
  uint8_t compressionMethod = 0;
  uint8_t filterMethod = 0;
  uint8_t interlaceMethod = 0;

  // Derived values
  uint8_t bytesPerPixel = 0;
  uint32_t bytesPerScanline = 0;  // Including filter byte

  // PLTE palette (for indexed color)
  uint8_t palette[256 * 3];
  int paletteEntries = 0;

  // DEFLATE decompressor
  void* inflator = nullptr;
  uint8_t* deflateOutBuffer = nullptr;  // 32KB dictionary
  size_t deflateOutCursor = 0;

  // Scanline buffers
  uint8_t* scanlineBuffer = nullptr;   // Two scanlines: current + previous
  uint8_t* currentScanline = nullptr;  // Points into scanlineBuffer
  uint8_t* previousScanline = nullptr;
  uint32_t scanlineOffset = 0;  // Bytes accumulated in current scanline
  uint32_t currentY = 0;

  // Output callback
  PngPixelCallback pixelCallback;

  // Internal methods
  bool processSignatureByte(uint8_t byte);
  bool processChunkHeaderByte(uint8_t byte);
  bool processChunkData(const uint8_t* data, size_t length, size_t* consumed);
  bool processIHDR(const uint8_t* data, size_t length, size_t* consumed);
  bool processPLTE(const uint8_t* data, size_t length, size_t* consumed);
  bool processIDAT(const uint8_t* data, size_t length, size_t* consumed);
  bool processDeflatedData(const uint8_t* data, size_t length);

  // PNG filter reconstruction
  uint8_t paethPredictor(uint8_t a, uint8_t b, uint8_t c);
  void reconstructScanline();
  void emitScanline();
  uint8_t toGrayscale(int x);  // Convert pixel at x to grayscale

  // Initialization
  bool initDeflate();
  bool allocateScanlineBuffers();
  void cleanup();

 public:
  explicit PngStreamDecoder(PngPixelCallback callback);
  ~PngStreamDecoder();

  // Prevent copying
  PngStreamDecoder(const PngStreamDecoder&) = delete;
  PngStreamDecoder& operator=(const PngStreamDecoder&) = delete;

  // Feed raw PNG data (called multiple times during streaming)
  // Returns true if processing should continue, false on error
  bool feedData(const uint8_t* data, size_t length);

  // Check if decoding is complete
  bool isDone() const { return state == State::DONE; }

  // Check if an error occurred
  bool hasError() const { return state == State::ERROR; }

  // Get dimensions (valid after IHDR parsed)
  uint32_t getWidth() const { return width; }
  uint32_t getHeight() const { return height; }

  // Memory usage estimate
  size_t getMemoryUsage() const;

  // Get current state for debugging
  State getState() const { return state; }
};
