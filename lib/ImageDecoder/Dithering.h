#pragma once
#include <cstdint>
#include <cstdlib>

/**
 * Floyd-Steinberg dithering for grayscale to 1-bit conversion.
 *
 * Error distribution pattern:
 *        X    7/16 ->
 *   3/16   5/16   1/16
 *     |      |      |
 *     v      v      v
 *
 * Must be called left-to-right, top-to-bottom for correct error diffusion.
 */
class FloydSteinbergDitherer {
  // Error diffusion buffer: 2 scanlines worth of error values
  int16_t* errorBuffer = nullptr;
  int16_t* currentErrors = nullptr;
  int16_t* nextErrors = nullptr;
  uint16_t width = 0;
  uint16_t currentY = 0;

 public:
  explicit FloydSteinbergDitherer(uint16_t imageWidth);
  ~FloydSteinbergDitherer();

  // Prevent copying
  FloydSteinbergDitherer(const FloydSteinbergDitherer&) = delete;
  FloydSteinbergDitherer& operator=(const FloydSteinbergDitherer&) = delete;

  // Check if ditherer is valid
  bool isValid() const { return errorBuffer != nullptr; }

  // Process one pixel, returns 0 (black) or 1 (white)
  // Must be called left-to-right, top-to-bottom
  uint8_t processPixel(int x, int y, uint8_t grayValue);

  // Call when moving to next scanline (called automatically by processPixel when x wraps)
  void advanceScanline();

  // Reset for a new image
  void reset();

  // Memory usage in bytes
  size_t getMemoryUsage() const { return static_cast<size_t>(width) * 4; }

  uint16_t getWidth() const { return width; }
};
