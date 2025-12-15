#include "Dithering.h"

#include <HardwareSerial.h>

#include <cstring>

FloydSteinbergDitherer::FloydSteinbergDitherer(uint16_t imageWidth) : width(imageWidth) {
  // Allocate 2 scanlines of error values (int16_t each)
  // Add 2 extra elements for boundary handling (one on each side)
  const size_t bufferSize = static_cast<size_t>(width + 2) * 2 * sizeof(int16_t);
  errorBuffer = static_cast<int16_t*>(malloc(bufferSize));

  if (!errorBuffer) {
    Serial.printf("[%lu] [DTH] Failed to allocate error buffer (%u bytes)\n", millis(), bufferSize);
    return;
  }

  memset(errorBuffer, 0, bufferSize);

  // Set up pointers with +1 offset for boundary handling
  currentErrors = errorBuffer + 1;
  nextErrors = errorBuffer + width + 2 + 1;
  currentY = 0;
}

FloydSteinbergDitherer::~FloydSteinbergDitherer() {
  if (errorBuffer) {
    free(errorBuffer);
    errorBuffer = nullptr;
  }
}

void FloydSteinbergDitherer::reset() {
  if (errorBuffer) {
    const size_t bufferSize = static_cast<size_t>(width + 2) * 2 * sizeof(int16_t);
    memset(errorBuffer, 0, bufferSize);
  }
  currentErrors = errorBuffer + 1;
  nextErrors = errorBuffer + width + 2 + 1;
  currentY = 0;
}

void FloydSteinbergDitherer::advanceScanline() {
  // Swap current and next error buffers
  int16_t* temp = currentErrors;
  currentErrors = nextErrors;
  nextErrors = temp;

  // Clear the new "next" buffer
  memset(nextErrors - 1, 0, (width + 2) * sizeof(int16_t));

  currentY++;
}

uint8_t FloydSteinbergDitherer::processPixel(int x, int y, uint8_t grayValue) {
  if (!errorBuffer || x < 0 || x >= width) {
    // Out of bounds, just threshold
    return grayValue >= 128 ? 1 : 0;
  }

  // Check if we need to advance scanline
  if (y > currentY) {
    advanceScanline();
  }

  // Add accumulated error to input value
  int16_t correctedValue = static_cast<int16_t>(grayValue) + currentErrors[x];

  // Threshold: 0-127 -> black (0), 128-255 -> white (1)
  uint8_t outputValue;
  int16_t quantizedValue;
  if (correctedValue < 128) {
    outputValue = 0;   // Black
    quantizedValue = 0;
  } else {
    outputValue = 1;   // White
    quantizedValue = 255;
  }

  // Calculate quantization error
  int16_t error = correctedValue - quantizedValue;

  // Distribute error to neighboring pixels (Floyd-Steinberg pattern)
  // Right: 7/16
  if (x + 1 < width) {
    currentErrors[x + 1] += (error * 7) / 16;
  }

  // Bottom-left: 3/16
  if (x > 0) {
    nextErrors[x - 1] += (error * 3) / 16;
  }

  // Bottom: 5/16
  nextErrors[x] += (error * 5) / 16;

  // Bottom-right: 1/16
  if (x + 1 < width) {
    nextErrors[x + 1] += (error * 1) / 16;
  }

  return outputValue;
}
