#include "ImageProcessor.h"

#include <Epub.h>
#include <Esp.h>
#include <HardwareSerial.h>
#include <Print.h>
#include <SD.h>

#include <algorithm>
#include <functional>

#include "BitmapWriter.h"
#include "Dithering.h"
#include "JpegStreamDecoder.h"
#include "PngStreamDecoder.h"

// Adapter to feed data from Print interface to PngStreamDecoder
class PngStreamPrintAdapter : public Print {
  PngStreamDecoder& decoder;

 public:
  explicit PngStreamPrintAdapter(PngStreamDecoder& dec) : decoder(dec) {}

  size_t write(uint8_t byte) override {
    if (!decoder.feedData(&byte, 1)) {
      return 0;
    }
    return 1;
  }

  size_t write(const uint8_t* buffer, size_t size) override {
    if (!decoder.feedData(buffer, size)) {
      return 0;
    }
    return size;
  }
};

// Adapter to feed data from Print interface to JpegStreamDecoder
class JpegStreamPrintAdapter : public Print {
  JpegStreamDecoder& decoder;

 public:
  explicit JpegStreamPrintAdapter(JpegStreamDecoder& dec) : decoder(dec) {}

  size_t write(uint8_t byte) override {
    if (!decoder.feedData(&byte, 1)) {
      return 0;
    }
    return 1;
  }

  size_t write(const uint8_t* buffer, size_t size) override {
    if (!decoder.feedData(buffer, size)) {
      return 0;
    }
    return size;
  }
};

// PNG magic bytes: 89 50 4E 47 0D 0A 1A 0A
static const uint8_t PNG_MAGIC[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

// JPEG magic bytes: FF D8 FF
static const uint8_t JPEG_MAGIC[] = {0xFF, 0xD8, 0xFF};

ImageProcessor::Format ImageProcessor::detectFormat(const uint8_t* header, size_t headerLen) {
  if (headerLen >= 8 && memcmp(header, PNG_MAGIC, 8) == 0) {
    return Format::PNG;
  }
  if (headerLen >= 3 && memcmp(header, JPEG_MAGIC, 3) == 0) {
    return Format::JPEG;
  }
  return Format::UNKNOWN;
}

ImageInfo ImageProcessor::getImageInfo(Epub& epub, const std::string& imageSrc) {
  ImageInfo info;

  // Read first 64 bytes to get header info
  size_t size = 0;
  uint8_t* headerData = epub.readItemContentsToBytes(imageSrc, &size, false);
  if (!headerData || size < 24) {
    Serial.printf("[%lu] [IMP] Failed to read image header: %s\n", millis(), imageSrc.c_str());
    if (headerData) free(headerData);
    return info;
  }

  Format format = detectFormat(headerData, size);

  if (format == Format::PNG && size >= 24) {
    // PNG IHDR chunk starts at byte 8, width at offset 16, height at offset 20
    // Width and height are 4 bytes each, big-endian
    info.width = (headerData[16] << 24) | (headerData[17] << 16) | (headerData[18] << 8) | headerData[19];
    info.height = (headerData[20] << 24) | (headerData[21] << 16) | (headerData[22] << 8) | headerData[23];
    info.valid = true;
  } else if (format == Format::JPEG) {
    // JPEG dimensions are in SOF (Start of Frame) marker
    // We need to scan through markers to find SOF0 (FF C0) or SOF2 (FF C2)
    size_t pos = 2;  // Skip SOI marker (FF D8)
    while (pos + 4 < size) {
      // Find next marker
      if (headerData[pos] != 0xFF) {
        pos++;
        continue;
      }

      uint8_t marker = headerData[pos + 1];

      // Skip padding FF bytes
      if (marker == 0xFF) {
        pos++;
        continue;
      }

      // SOF markers: C0 (baseline), C1 (extended), C2 (progressive)
      if ((marker >= 0xC0 && marker <= 0xC2) || marker == 0xC9) {
        // SOF marker found
        // Format: FF Cx, 2-byte length, 1-byte precision, 2-byte height, 2-byte width
        if (pos + 9 < size) {
          info.height = (headerData[pos + 5] << 8) | headerData[pos + 6];
          info.width = (headerData[pos + 7] << 8) | headerData[pos + 8];
          info.valid = true;
        }
        break;
      }

      // Skip this marker segment
      if (pos + 4 < size) {
        uint16_t segmentLen = (headerData[pos + 2] << 8) | headerData[pos + 3];
        pos += 2 + segmentLen;
      } else {
        break;
      }
    }

    if (!info.valid) {
      Serial.printf("[%lu] [IMP] Could not find JPEG SOF marker in first %u bytes\n", millis(), size);
    }
  }

  free(headerData);
  return info;
}

ScaledDimensions ImageProcessor::calculateScaling(uint16_t origWidth, uint16_t origHeight, uint16_t maxWidth,
                                                   uint16_t maxHeight) {
  float scaleW = (origWidth > maxWidth) ? static_cast<float>(maxWidth) / origWidth : 1.0f;
  float scaleH = (origHeight > maxHeight) ? static_cast<float>(maxHeight) / origHeight : 1.0f;
  float scale = std::min(scaleW, scaleH);

  // Don't upscale
  if (scale > 1.0f) {
    scale = 1.0f;
  }

  return {static_cast<uint16_t>(origWidth * scale), static_cast<uint16_t>(origHeight * scale), scale};
}

size_t ImageProcessor::estimateMemoryRequired(uint16_t width, uint16_t height, Format format) {
  size_t required = 0;

  if (format == Format::PNG) {
    // DEFLATE dictionary: 32KB
    required += 32768;
    // Input buffer: 1KB
    required += 1024;
    // Two scanlines (RGBA worst case): width * 4 * 2
    required += static_cast<size_t>(width) * 4 * 2;
    // tinfl_decompressor struct: ~11KB
    required += 11000;
    // Dithering error buffers: width * 2 * 2
    required += static_cast<size_t>(width) * 4;
    // BitmapWriter row buffer: (width + 7) / 8
    required += (width + 7) / 8;
    // Row buffer for scaling (width bytes)
    required += width;
  } else if (format == Format::JPEG) {
    // JPEG input buffer (file size, estimate based on image size)
    // Typical JPEG compression: ~1/10th of uncompressed size
    required += static_cast<size_t>(width) * height / 10;
    // Grayscale buffer for scaled output
    required += static_cast<size_t>(width) * height;
    // picojpeg internal buffers: ~2KB
    required += 2048;
    // MCU buffer: ~1KB
    required += 1024;
    // Input buffer: 1KB
    required += 1024;
    // Dithering error buffers: width * 2 * 2
    required += static_cast<size_t>(width) * 4;
    // BitmapWriter row buffer
    required += (width + 7) / 8;
  }

  return required;
}

bool ImageProcessor::hasEnoughMemory(uint16_t width, uint16_t height, Format format) {
  size_t required = estimateMemoryRequired(width, height, format);
  size_t freeHeap = ESP.getFreeHeap();
  constexpr size_t SAFETY_MARGIN = 50000;  // 50KB safety margin

  if (freeHeap < required + SAFETY_MARGIN) {
    Serial.printf("[%lu] [IMP] Insufficient memory: need %u + %u margin, have %u\n", millis(), required, SAFETY_MARGIN,
                  freeHeap);
    return false;
  }
  return true;
}

// Helper structure for pixel accumulation during decoding with scaling
struct PixelAccumulator {
  FloydSteinbergDitherer* ditherer;
  BitmapWriter* writer;
  uint16_t srcWidth;
  uint16_t srcHeight;
  uint16_t dstWidth;
  uint16_t dstHeight;
  float scale;
  int lastOutputY;

  // Row buffer for nearest-neighbor or area-averaged scaling
  uint8_t* rowBuffer;  // One row of grayscale values for current source Y

  PixelAccumulator(FloydSteinbergDitherer* d, BitmapWriter* w, uint16_t sw, uint16_t sh, uint16_t dw, uint16_t dh,
                   float s)
      : ditherer(d),
        writer(w),
        srcWidth(sw),
        srcHeight(sh),
        dstWidth(dw),
        dstHeight(dh),
        scale(s),
        lastOutputY(-1),
        rowBuffer(nullptr) {
    rowBuffer = static_cast<uint8_t*>(malloc(srcWidth));
    if (rowBuffer) {
      memset(rowBuffer, 0, srcWidth);
    }
  }

  ~PixelAccumulator() {
    if (rowBuffer) {
      free(rowBuffer);
    }
  }

  void onPixel(int y, int x, uint8_t gray) {
    if (!rowBuffer) return;

    // Store pixel in row buffer
    if (x < srcWidth) {
      rowBuffer[x] = gray;
    }

    // When we complete a row, check if this source Y maps to a new output Y
    if (x == static_cast<int>(srcWidth) - 1) {
      // Calculate which output row this source row maps to
      int outputY = static_cast<int>(y * scale);

      // Only output if this is a new output row
      if (outputY != lastOutputY && outputY < dstHeight) {
        lastOutputY = outputY;

        // Output scaled row using nearest-neighbor sampling
        for (uint16_t outX = 0; outX < dstWidth; outX++) {
          // Map output X to source X
          int srcX = static_cast<int>(outX / scale);
          if (srcX >= srcWidth) srcX = srcWidth - 1;

          uint8_t grayValue = rowBuffer[srcX];
          uint8_t ditherResult = ditherer->processPixel(outX, outputY, grayValue);
          writer->writePixel(ditherResult);
        }
      }
    }
  }
};

std::string ImageProcessor::processImage(Epub& epub, const std::string& imageSrc, const std::string& cachePath,
                                          int maxWidth, int maxHeight) {
  Serial.printf("[%lu] [IMP] Processing image: %s\n", millis(), imageSrc.c_str());

  // Get image info
  ImageInfo info = getImageInfo(epub, imageSrc);
  if (!info.valid) {
    Serial.printf("[%lu] [IMP] Could not get image info\n", millis());
    return "";
  }

  Serial.printf("[%lu] [IMP] Image dimensions: %ux%u\n", millis(), info.width, info.height);

  // Read header to detect format
  size_t headerSize = 0;
  uint8_t* headerData = epub.readItemContentsToBytes(imageSrc, &headerSize, false);
  if (!headerData || headerSize < 8) {
    if (headerData) free(headerData);
    return "";
  }

  Format format = detectFormat(headerData, headerSize);
  free(headerData);

  if (format == Format::UNKNOWN) {
    Serial.printf("[%lu] [IMP] Unknown image format\n", millis());
    return "";
  }

  // Check memory availability
  if (!hasEnoughMemory(info.width, info.height, format)) {
    return "";
  }

  // Calculate scaled dimensions
  ScaledDimensions scaled = calculateScaling(info.width, info.height, static_cast<uint16_t>(maxWidth),
                                              static_cast<uint16_t>(maxHeight));

  Serial.printf("[%lu] [IMP] Scaled dimensions: %ux%u (scale: %.2f)\n", millis(), scaled.width, scaled.height,
                scaled.scale);

  // Generate cache filename based on image source hash
  std::hash<std::string> hasher;
  size_t hash = hasher(imageSrc);
  std::string cachedPath = cachePath + "/img_" + std::to_string(hash) + ".bin";
  std::string sdCachedPath = "/sd" + cachedPath;

  // Check if cached version already exists
  if (SD.exists(cachedPath.c_str())) {
    Serial.printf("[%lu] [IMP] Using cached image: %s\n", millis(), cachedPath.c_str());
    return sdCachedPath;
  }

  if (format == Format::PNG) {
    // Create output components
    FloydSteinbergDitherer ditherer(scaled.width);
    if (!ditherer.isValid()) {
      Serial.printf("[%lu] [IMP] Failed to create ditherer\n", millis());
      return "";
    }

    BitmapWriter writer(sdCachedPath, scaled.width, scaled.height);
    if (!writer.isValid()) {
      Serial.printf("[%lu] [IMP] Failed to create bitmap writer\n", millis());
      return "";
    }

    // Create pixel accumulator for scaling
    PixelAccumulator accumulator(&ditherer, &writer, info.width, info.height, scaled.width, scaled.height,
                                  scaled.scale);
    if (!accumulator.rowBuffer) {
      Serial.printf("[%lu] [IMP] Failed to allocate row buffer\n", millis());
      return "";
    }

    // Create PNG decoder with callback
    PngStreamDecoder decoder([&accumulator](int y, int x, uint8_t gray) { accumulator.onPixel(y, x, gray); });

    // Create stream adapter and process
    PngStreamPrintAdapter adapter(decoder);

    Serial.printf("[%lu] [IMP] Starting PNG decode stream\n", millis());

    if (!epub.readItemContentsToStream(imageSrc, adapter, 1024)) {
      Serial.printf("[%lu] [IMP] Failed to stream image data\n", millis());
      return "";
    }

    if (decoder.hasError()) {
      Serial.printf("[%lu] [IMP] PNG decode error\n", millis());
      return "";
    }

    if (!writer.finish()) {
      Serial.printf("[%lu] [IMP] Failed to finish bitmap write\n", millis());
      return "";
    }

    Serial.printf("[%lu] [IMP] PNG decode complete: %s\n", millis(), sdCachedPath.c_str());
    return sdCachedPath;
  } else if (format == Format::JPEG) {
    // JPEG outputs pixels in MCU order (not scanline order)
    // We need to buffer grayscale values, then dither/write in scanline order

    // Allocate grayscale buffer for the scaled image
    size_t bufferSize = static_cast<size_t>(scaled.width) * scaled.height;
    auto* grayBuffer = static_cast<uint8_t*>(calloc(bufferSize, 1));
    if (!grayBuffer) {
      Serial.printf("[%lu] [IMP] Failed to allocate grayscale buffer (%u bytes)\n", millis(), bufferSize);
      return "";
    }

    // Create JPEG decoder that collects pixels into the buffer
    // Note: We receive original (y, x) coordinates and need to scale them
    JpegStreamDecoder decoder([grayBuffer, &scaled](int y, int x, uint8_t gray) {
      // Scale coordinates
      int scaledX = static_cast<int>(x * scaled.scale);
      int scaledY = static_cast<int>(y * scaled.scale);

      if (scaledX >= 0 && scaledX < scaled.width && scaledY >= 0 && scaledY < scaled.height) {
        // For downscaling, we take the first pixel that maps to each output location
        size_t idx = static_cast<size_t>(scaledY) * scaled.width + scaledX;
        // Simple nearest-neighbor: just overwrite (last pixel wins for upscaling)
        grayBuffer[idx] = gray;
      }
    });

    // Stream JPEG data to decoder
    JpegStreamPrintAdapter adapter(decoder);

    Serial.printf("[%lu] [IMP] Starting JPEG buffer stream\n", millis());

    if (!epub.readItemContentsToStream(imageSrc, adapter, 1024)) {
      Serial.printf("[%lu] [IMP] Failed to stream JPEG data\n", millis());
      free(grayBuffer);
      return "";
    }

    // Trigger decoding
    if (!decoder.decode()) {
      Serial.printf("[%lu] [IMP] JPEG decode failed\n", millis());
      free(grayBuffer);
      return "";
    }

    // Now create ditherer and writer for second pass
    FloydSteinbergDitherer ditherer(scaled.width);
    if (!ditherer.isValid()) {
      Serial.printf("[%lu] [IMP] Failed to create ditherer for JPEG\n", millis());
      free(grayBuffer);
      return "";
    }

    BitmapWriter writer(sdCachedPath, scaled.width, scaled.height);
    if (!writer.isValid()) {
      Serial.printf("[%lu] [IMP] Failed to create bitmap writer for JPEG\n", millis());
      free(grayBuffer);
      return "";
    }

    // Dither and write in scanline order
    for (uint16_t y = 0; y < scaled.height; y++) {
      for (uint16_t x = 0; x < scaled.width; x++) {
        size_t idx = static_cast<size_t>(y) * scaled.width + x;
        uint8_t gray = grayBuffer[idx];
        uint8_t ditherResult = ditherer.processPixel(x, y, gray);
        writer.writePixel(ditherResult);
      }
    }

    free(grayBuffer);

    if (!writer.finish()) {
      Serial.printf("[%lu] [IMP] Failed to finish JPEG bitmap write\n", millis());
      return "";
    }

    Serial.printf("[%lu] [IMP] JPEG decode complete: %s\n", millis(), sdCachedPath.c_str());
    return sdCachedPath;
  }

  return "";
}
