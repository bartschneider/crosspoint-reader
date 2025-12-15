#include "BitmapWriter.h"

#include <HardwareSerial.h>

#include <cstdlib>
#include <cstring>

BitmapWriter::BitmapWriter(const std::string& path, uint16_t w, uint16_t h)
    : width(w), height(h), bytesPerRow((w + 7) / 8) {
  file = fopen(path.c_str(), "wb");
  if (!file) {
    Serial.printf("[%lu] [BMW] Failed to open file for writing: %s\n", millis(), path.c_str());
    return;
  }

  // Write header
  fwrite(&width, sizeof(uint16_t), 1, file);
  fwrite(&height, sizeof(uint16_t), 1, file);

  // Allocate row buffer
  rowBuffer = static_cast<uint8_t*>(malloc(bytesPerRow));
  if (!rowBuffer) {
    Serial.printf("[%lu] [BMW] Failed to allocate row buffer (%u bytes)\n", millis(), bytesPerRow);
    fclose(file);
    file = nullptr;
    return;
  }
  memset(rowBuffer, 0xFF, bytesPerRow);  // Default to white

  currentX = 0;
  currentY = 0;
  currentByte = 0;
  bitIndex = 0;
}

BitmapWriter::~BitmapWriter() {
  if (file) {
    // Flush any remaining data
    finish();
  }
  if (rowBuffer) {
    free(rowBuffer);
    rowBuffer = nullptr;
  }
}

void BitmapWriter::flushByte() {
  if (bitIndex > 0) {
    // We have partial byte data
    const uint16_t byteIndex = currentX / 8;
    if (byteIndex < bytesPerRow) {
      rowBuffer[byteIndex] = currentByte;
    }
    currentByte = 0;
    bitIndex = 0;
  }
}

void BitmapWriter::flushRow() {
  // Flush any remaining bits in current byte
  if (bitIndex > 0) {
    const uint16_t byteIndex = currentX / 8;
    if (byteIndex < bytesPerRow) {
      rowBuffer[byteIndex] = currentByte;
    }
  }

  // Write row to file
  fwrite(rowBuffer, 1, bytesPerRow, file);

  // Reset for next row
  memset(rowBuffer, 0xFF, bytesPerRow);  // Default to white
  currentByte = 0;
  bitIndex = 0;
}

void BitmapWriter::writePixel(uint8_t value) {
  if (!file || !rowBuffer) {
    return;
  }

  // Pack bit into current byte (MSB first)
  // 0 = black (bit set), 1 = white (bit clear) for e-ink
  // But our format: 0 = black, 1 = white matches framebuffer
  if (value) {
    // White pixel - set bit (1)
    currentByte |= (1 << (7 - bitIndex));
  }
  // Black pixel - leave bit as 0 (already cleared)

  bitIndex++;
  currentX++;

  if (bitIndex == 8) {
    // Byte complete, store in row buffer
    const uint16_t byteIndex = (currentX - 1) / 8;
    if (byteIndex < bytesPerRow) {
      rowBuffer[byteIndex] = currentByte;
    }
    currentByte = 0;
    bitIndex = 0;
  }

  if (currentX >= width) {
    // Row complete
    flushRow();
    currentX = 0;
    currentY++;
  }
}

bool BitmapWriter::finish() {
  if (!file) {
    return false;
  }

  // Flush any remaining partial row
  if (currentX > 0 || bitIndex > 0) {
    flushRow();
  }

  fclose(file);
  file = nullptr;

  if (rowBuffer) {
    free(rowBuffer);
    rowBuffer = nullptr;
  }

  return true;
}
