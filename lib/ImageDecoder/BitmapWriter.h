#pragma once
#include <cstdint>
#include <cstdio>
#include <string>

/**
 * Writes 1-bit packed bitmap to SD card.
 *
 * File format:
 *   [2 bytes: width (uint16_t, little-endian)]
 *   [2 bytes: height (uint16_t, little-endian)]
 *   [N bytes: packed 1-bit data, MSB first, row-aligned]
 *
 * N = ((width + 7) / 8) * height
 */
class BitmapWriter {
  FILE* file = nullptr;
  uint16_t width = 0;
  uint16_t height = 0;
  uint16_t bytesPerRow = 0;

  // Row buffer for accumulating bits
  uint8_t* rowBuffer = nullptr;
  uint16_t currentX = 0;
  uint16_t currentY = 0;
  uint8_t currentByte = 0;
  uint8_t bitIndex = 0;  // 0-7, MSB first

  void flushByte();
  void flushRow();

 public:
  BitmapWriter(const std::string& path, uint16_t w, uint16_t h);
  ~BitmapWriter();

  // Prevent copying
  BitmapWriter(const BitmapWriter&) = delete;
  BitmapWriter& operator=(const BitmapWriter&) = delete;

  // Check if writer is valid (file opened successfully)
  bool isValid() const { return file != nullptr; }

  // Write single pixel (0=black, 1=white)
  // Must be called left-to-right, top-to-bottom
  void writePixel(uint8_t value);

  // Flush remaining data and close file
  // Returns true on success
  bool finish();

  // Get dimensions
  uint16_t getWidth() const { return width; }
  uint16_t getHeight() const { return height; }
};
