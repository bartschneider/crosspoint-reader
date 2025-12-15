#include "JpegStreamDecoder.h"

#include <HardwareSerial.h>
#include <picojpeg.h>

#include <cstring>

JpegStreamDecoder::JpegStreamDecoder(JpegPixelCallback callback) : pixelCallback(std::move(callback)) {}

JpegStreamDecoder::~JpegStreamDecoder() { cleanup(); }

void JpegStreamDecoder::cleanup() {
  if (inputBuffer) {
    free(inputBuffer);
    inputBuffer = nullptr;
  }
  inputCapacity = 0;
  inputSize = 0;
  readCursor = 0;
}

size_t JpegStreamDecoder::getMemoryUsage() const {
  size_t usage = 0;

  // Input buffer
  usage += inputCapacity;

  // Picojpeg internal buffers (approximate)
  // MCU buffers: up to 4 blocks of 64 bytes each, times 3 components = 768 bytes
  // Plus Huffman tables, quantization tables, etc.
  usage += 2048;

  return usage;
}

bool JpegStreamDecoder::feedData(const uint8_t* data, size_t length) {
  if (state != State::BUFFERING) {
    return false;
  }

  // Ensure capacity
  if (inputSize + length > inputCapacity) {
    size_t newCapacity = inputCapacity == 0 ? 4096 : inputCapacity;
    while (newCapacity < inputSize + length) {
      newCapacity *= 2;
    }

    auto* newBuffer = static_cast<uint8_t*>(realloc(inputBuffer, newCapacity));
    if (!newBuffer) {
      Serial.printf("[%lu] [JPG] Failed to allocate input buffer (%u bytes)\n", millis(), newCapacity);
      state = State::ERROR;
      return false;
    }

    inputBuffer = newBuffer;
    inputCapacity = newCapacity;
  }

  // Copy data
  memcpy(inputBuffer + inputSize, data, length);
  inputSize += length;

  return true;
}

unsigned char JpegStreamDecoder::jpegReadCallback(unsigned char* pBuf, unsigned char buf_size,
                                                   unsigned char* pBytes_actually_read, void* pCallback_data) {
  auto* self = static_cast<JpegStreamDecoder*>(pCallback_data);

  if (!self || !self->inputBuffer) {
    *pBytes_actually_read = 0;
    return PJPG_STREAM_READ_ERROR;
  }

  // Calculate available bytes
  size_t available = self->inputSize - self->readCursor;
  size_t toRead = (available < buf_size) ? available : buf_size;

  if (toRead > 0) {
    memcpy(pBuf, self->inputBuffer + self->readCursor, toRead);
    self->readCursor += toRead;
  }

  *pBytes_actually_read = static_cast<unsigned char>(toRead);
  return 0;  // Success
}

bool JpegStreamDecoder::decode() {
  if (state != State::BUFFERING) {
    return state == State::DONE;
  }

  state = State::DECODING;
  readCursor = 0;

  if (!decodeBufferedData()) {
    state = State::ERROR;
    return false;
  }

  state = State::DONE;
  return true;
}

bool JpegStreamDecoder::decodeBufferedData() {
  Serial.printf("[%lu] [JPG] Decoding %u bytes of JPEG data\n", millis(), inputSize);

  // Initialize picojpeg
  pjpeg_image_info_t imageInfo;
  unsigned char status = pjpeg_decode_init(&imageInfo, jpegReadCallback, this, 0);

  if (status != 0) {
    Serial.printf("[%lu] [JPG] JPEG decode init failed with error: %d\n", millis(), status);
    return false;
  }

  width = static_cast<uint16_t>(imageInfo.m_width);
  height = static_cast<uint16_t>(imageInfo.m_height);

  Serial.printf("[%lu] [JPG] JPEG: %ux%u, components=%d, MCU=%dx%d, MCUs=%dx%d\n", millis(), width, height,
                imageInfo.m_comps, imageInfo.m_MCUWidth, imageInfo.m_MCUHeight, imageInfo.m_MCUSPerRow,
                imageInfo.m_MCUSPerCol);

  const int mcuWidth = imageInfo.m_MCUWidth;
  const int mcuHeight = imageInfo.m_MCUHeight;
  const bool isGrayscale = (imageInfo.m_scanType == PJPG_GRAYSCALE);

  // Decode MCUs row by row
  for (int mcuY = 0; mcuY < imageInfo.m_MCUSPerCol; mcuY++) {
    for (int mcuX = 0; mcuX < imageInfo.m_MCUSPerRow; mcuX++) {
      status = pjpeg_decode_mcu();

      if (status != 0) {
        if (status == PJPG_NO_MORE_BLOCKS) {
          // End of image
          Serial.printf("[%lu] [JPG] End of blocks at MCU (%d, %d)\n", millis(), mcuX, mcuY);
          return true;
        }
        Serial.printf("[%lu] [JPG] MCU decode error at (%d, %d): %d\n", millis(), mcuX, mcuY, status);
        return false;
      }

      // Process pixels in this MCU
      int baseX = mcuX * mcuWidth;
      int baseY = mcuY * mcuHeight;

      // Iterate over blocks within the MCU
      // For different scan types, blocks are organized differently
      for (int blockY = 0; blockY < mcuHeight; blockY += 8) {
        for (int blockX = 0; blockX < mcuWidth; blockX += 8) {
          // Calculate block index based on scan type
          int blockIdx = 0;
          if (imageInfo.m_scanType == PJPG_YH2V2) {
            // 2x2 blocks: (0,0)=0, (1,0)=1, (0,1)=2, (1,1)=3
            blockIdx = (blockY / 8) * 2 + (blockX / 8);
          } else if (imageInfo.m_scanType == PJPG_YH2V1) {
            // 2x1 blocks: (0,0)=0, (1,0)=1
            blockIdx = blockX / 8;
          } else if (imageInfo.m_scanType == PJPG_YH1V2) {
            // 1x2 blocks: (0,0)=0, (0,1)=1
            blockIdx = blockY / 8;
          }
          // PJPG_GRAYSCALE and PJPG_YH1V1: single block, blockIdx=0

          int blockOffset = blockIdx * 64;

          // Process 8x8 pixels in this block
          for (int py = 0; py < 8; py++) {
            for (int px = 0; px < 8; px++) {
              int pixelX = baseX + blockX + px;
              int pixelY = baseY + blockY + py;

              // Skip pixels outside image bounds
              if (pixelX >= width || pixelY >= height) {
                continue;
              }

              int pixelOffset = blockOffset + py * 8 + px;
              uint8_t gray;

              if (isGrayscale) {
                gray = imageInfo.m_pMCUBufR[pixelOffset];
              } else {
                // RGB to grayscale: Y = 0.299*R + 0.587*G + 0.114*B
                uint8_t r = imageInfo.m_pMCUBufR[pixelOffset];
                uint8_t g = imageInfo.m_pMCUBufG[pixelOffset];
                uint8_t b = imageInfo.m_pMCUBufB[pixelOffset];
                gray = static_cast<uint8_t>((r * 77 + g * 150 + b * 29) >> 8);
              }

              pixelCallback(pixelY, pixelX, gray);
            }
          }
        }
      }
    }
  }

  Serial.printf("[%lu] [JPG] JPEG decode complete\n", millis());
  return true;
}
