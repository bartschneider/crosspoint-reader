#include "PngStreamDecoder.h"

#include <HardwareSerial.h>
#include <miniz.h>

#include <cstring>

// PNG signature: 89 50 4E 47 0D 0A 1A 0A
static const uint8_t PNG_SIGNATURE[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

// Chunk type constants (big-endian)
static constexpr uint32_t CHUNK_IHDR = 0x49484452;  // "IHDR"
static constexpr uint32_t CHUNK_PLTE = 0x504C5445;  // "PLTE"
static constexpr uint32_t CHUNK_IDAT = 0x49444154;  // "IDAT"
static constexpr uint32_t CHUNK_IEND = 0x49454E44;  // "IEND"

// DEFLATE output buffer size (32KB dictionary)
static constexpr size_t DEFLATE_OUT_BUF_SIZE = 32768;

PngStreamDecoder::PngStreamDecoder(PngPixelCallback callback) : pixelCallback(std::move(callback)) {}

PngStreamDecoder::~PngStreamDecoder() { cleanup(); }

void PngStreamDecoder::cleanup() {
  if (inflator) {
    tinfl_decompressor_free(static_cast<tinfl_decompressor*>(inflator));
    inflator = nullptr;
  }
  if (deflateOutBuffer) {
    free(deflateOutBuffer);
    deflateOutBuffer = nullptr;
  }
  if (scanlineBuffer) {
    free(scanlineBuffer);
    scanlineBuffer = nullptr;
    currentScanline = nullptr;
    previousScanline = nullptr;
  }
}

bool PngStreamDecoder::initDeflate() {
  // Allocate decompressor
  inflator = tinfl_decompressor_alloc();
  if (!inflator) {
    Serial.printf("[%lu] [PNG] Failed to allocate decompressor\n", millis());
    return false;
  }
  tinfl_init(static_cast<tinfl_decompressor*>(inflator));

  // Allocate output buffer (32KB dictionary)
  deflateOutBuffer = static_cast<uint8_t*>(malloc(DEFLATE_OUT_BUF_SIZE));
  if (!deflateOutBuffer) {
    Serial.printf("[%lu] [PNG] Failed to allocate deflate buffer\n", millis());
    return false;
  }
  deflateOutCursor = 0;

  return true;
}

bool PngStreamDecoder::allocateScanlineBuffers() {
  // Two scanlines: current + previous, each is bytesPerScanline bytes
  const size_t bufSize = static_cast<size_t>(bytesPerScanline) * 2;
  scanlineBuffer = static_cast<uint8_t*>(calloc(bufSize, 1));
  if (!scanlineBuffer) {
    Serial.printf("[%lu] [PNG] Failed to allocate scanline buffers (%u bytes)\n", millis(), bufSize);
    return false;
  }

  currentScanline = scanlineBuffer;
  previousScanline = scanlineBuffer + bytesPerScanline;
  scanlineOffset = 0;

  return true;
}

size_t PngStreamDecoder::getMemoryUsage() const {
  size_t usage = 0;

  // Decompressor struct (~11KB)
  if (inflator) {
    usage += sizeof(tinfl_decompressor);
  }

  // Deflate output buffer (32KB)
  if (deflateOutBuffer) {
    usage += DEFLATE_OUT_BUF_SIZE;
  }

  // Scanline buffers
  if (scanlineBuffer) {
    usage += static_cast<size_t>(bytesPerScanline) * 2;
  }

  return usage;
}

bool PngStreamDecoder::feedData(const uint8_t* data, size_t length) {
  size_t offset = 0;

  while (offset < length && state != State::DONE && state != State::ERROR) {
    switch (state) {
      case State::READING_SIGNATURE:
        if (!processSignatureByte(data[offset])) {
          state = State::ERROR;
          return false;
        }
        offset++;
        break;

      case State::READING_CHUNK_HEADER:
        if (!processChunkHeaderByte(data[offset])) {
          state = State::ERROR;
          return false;
        }
        offset++;
        break;

      case State::READING_CHUNK_DATA:
      case State::PROCESSING_IDAT: {
        size_t consumed = 0;
        if (!processChunkData(data + offset, length - offset, &consumed)) {
          state = State::ERROR;
          return false;
        }
        offset += consumed;
        break;
      }

      case State::READING_CHUNK_CRC:
        // Skip CRC bytes (4 bytes)
        chunkBytesRead++;
        offset++;
        if (chunkBytesRead >= 4) {
          state = State::READING_CHUNK_HEADER;
          chunkHeaderOffset = 0;
        }
        break;

      case State::DONE:
      case State::ERROR:
        return state != State::ERROR;
    }
  }

  return true;
}

bool PngStreamDecoder::processSignatureByte(uint8_t byte) {
  if (byte != PNG_SIGNATURE[signatureOffset]) {
    Serial.printf("[%lu] [PNG] Invalid signature byte at offset %d: 0x%02X\n", millis(), signatureOffset, byte);
    return false;
  }

  signatureOffset++;
  if (signatureOffset >= 8) {
    state = State::READING_CHUNK_HEADER;
    chunkHeaderOffset = 0;
  }

  return true;
}

bool PngStreamDecoder::processChunkHeaderByte(uint8_t byte) {
  chunkHeaderBuffer[chunkHeaderOffset++] = byte;

  if (chunkHeaderOffset >= 8) {
    // Parse chunk length (big-endian)
    currentChunkLength = (static_cast<uint32_t>(chunkHeaderBuffer[0]) << 24) |
                         (static_cast<uint32_t>(chunkHeaderBuffer[1]) << 16) |
                         (static_cast<uint32_t>(chunkHeaderBuffer[2]) << 8) |
                         static_cast<uint32_t>(chunkHeaderBuffer[3]);

    // Parse chunk type (big-endian)
    currentChunkType = (static_cast<uint32_t>(chunkHeaderBuffer[4]) << 24) |
                       (static_cast<uint32_t>(chunkHeaderBuffer[5]) << 16) |
                       (static_cast<uint32_t>(chunkHeaderBuffer[6]) << 8) |
                       static_cast<uint32_t>(chunkHeaderBuffer[7]);

    chunkBytesRead = 0;

    if (currentChunkType == CHUNK_IDAT) {
      state = State::PROCESSING_IDAT;
    } else if (currentChunkLength > 0) {
      state = State::READING_CHUNK_DATA;
    } else {
      // Empty chunk, go to CRC
      state = State::READING_CHUNK_CRC;
      chunkBytesRead = 0;
    }

    // Check for IEND
    if (currentChunkType == CHUNK_IEND) {
      state = State::DONE;
    }
  }

  return true;
}

bool PngStreamDecoder::processChunkData(const uint8_t* data, size_t length, size_t* consumed) {
  *consumed = 0;
  size_t bytesConsumed = 0;

  // Handle specific chunk types
  if (currentChunkType == CHUNK_IHDR) {
    if (!processIHDR(data, length, &bytesConsumed)) {
      return false;
    }
    *consumed = bytesConsumed;
    return true;
  } else if (currentChunkType == CHUNK_PLTE) {
    if (!processPLTE(data, length, &bytesConsumed)) {
      return false;
    }
    *consumed = bytesConsumed;
    return true;
  } else if (currentChunkType == CHUNK_IDAT) {
    if (!processIDAT(data, length, &bytesConsumed)) {
      return false;
    }
    *consumed = bytesConsumed;
    return true;
  }

  // Skip unknown chunks
  size_t remaining = currentChunkLength - chunkBytesRead;
  size_t toSkip = (length < remaining) ? length : remaining;
  chunkBytesRead += toSkip;
  *consumed = toSkip;

  if (chunkBytesRead >= currentChunkLength) {
    state = State::READING_CHUNK_CRC;
    chunkBytesRead = 0;
  }

  return true;
}

bool PngStreamDecoder::processIHDR(const uint8_t* data, size_t length, size_t* consumed) {
  // IHDR is 13 bytes, accumulate in header buffer
  size_t remaining = currentChunkLength - chunkBytesRead;
  size_t toCopy = (length < remaining) ? length : remaining;
  *consumed = toCopy;

  // Copy to temporary buffer (reuse chunkHeaderBuffer extended logic)
  static uint8_t ihdrBuffer[13];

  for (size_t i = 0; i < toCopy; i++) {
    if (chunkBytesRead + i < 13) {
      ihdrBuffer[chunkBytesRead + i] = data[i];
    }
  }

  chunkBytesRead += toCopy;

  if (chunkBytesRead >= currentChunkLength) {
    // Parse IHDR
    width = (static_cast<uint32_t>(ihdrBuffer[0]) << 24) | (static_cast<uint32_t>(ihdrBuffer[1]) << 16) |
            (static_cast<uint32_t>(ihdrBuffer[2]) << 8) | static_cast<uint32_t>(ihdrBuffer[3]);

    height = (static_cast<uint32_t>(ihdrBuffer[4]) << 24) | (static_cast<uint32_t>(ihdrBuffer[5]) << 16) |
             (static_cast<uint32_t>(ihdrBuffer[6]) << 8) | static_cast<uint32_t>(ihdrBuffer[7]);

    bitDepth = ihdrBuffer[8];
    colorType = static_cast<ColorType>(ihdrBuffer[9]);
    compressionMethod = ihdrBuffer[10];
    filterMethod = ihdrBuffer[11];
    interlaceMethod = ihdrBuffer[12];

    Serial.printf("[%lu] [PNG] IHDR: %ux%u, depth=%u, color=%u, interlace=%u\n", millis(), width, height, bitDepth,
                  static_cast<uint8_t>(colorType), interlaceMethod);

    // Check for interlaced PNG (not supported)
    if (interlaceMethod != 0) {
      Serial.printf("[%lu] [PNG] Interlaced PNG not supported\n", millis());
      return false;
    }

    // Calculate bytes per pixel and scanline
    switch (colorType) {
      case ColorType::GRAYSCALE:
        bytesPerPixel = (bitDepth + 7) / 8;
        break;
      case ColorType::RGB:
        bytesPerPixel = 3 * ((bitDepth + 7) / 8);
        break;
      case ColorType::INDEXED:
        bytesPerPixel = 1;  // Always 1 byte per pixel for indexed
        break;
      case ColorType::GRAYSCALE_ALPHA:
        bytesPerPixel = 2 * ((bitDepth + 7) / 8);
        break;
      case ColorType::RGBA:
        bytesPerPixel = 4 * ((bitDepth + 7) / 8);
        break;
      default:
        Serial.printf("[%lu] [PNG] Unknown color type: %u\n", millis(), static_cast<uint8_t>(colorType));
        return false;
    }

    // Calculate scanline size (filter byte + pixel data)
    if (bitDepth < 8) {
      // Sub-byte pixels: calculate bits per scanline
      uint32_t bitsPerPixel = bitDepth;
      uint32_t bitsPerScanline = width * bitsPerPixel;
      bytesPerScanline = 1 + (bitsPerScanline + 7) / 8;  // +1 for filter byte
    } else {
      bytesPerScanline = 1 + width * bytesPerPixel;  // +1 for filter byte
    }

    Serial.printf("[%lu] [PNG] bytesPerPixel=%u, bytesPerScanline=%u\n", millis(), bytesPerPixel, bytesPerScanline);

    // Initialize DEFLATE
    if (!initDeflate()) {
      return false;
    }

    // Allocate scanline buffers
    if (!allocateScanlineBuffers()) {
      return false;
    }

    state = State::READING_CHUNK_CRC;
    chunkBytesRead = 0;
  }

  return true;
}

bool PngStreamDecoder::processPLTE(const uint8_t* data, size_t length, size_t* consumed) {
  size_t remaining = currentChunkLength - chunkBytesRead;
  size_t toCopy = (length < remaining) ? length : remaining;
  *consumed = toCopy;

  // Copy palette data
  for (size_t i = 0; i < toCopy && chunkBytesRead + i < 256 * 3; i++) {
    palette[chunkBytesRead + i] = data[i];
  }

  chunkBytesRead += toCopy;
  paletteEntries = chunkBytesRead / 3;

  if (chunkBytesRead >= currentChunkLength) {
    Serial.printf("[%lu] [PNG] PLTE: %d entries\n", millis(), paletteEntries);
    state = State::READING_CHUNK_CRC;
    chunkBytesRead = 0;
  }

  return true;
}

bool PngStreamDecoder::processIDAT(const uint8_t* data, size_t length, size_t* consumed) {
  size_t remaining = currentChunkLength - chunkBytesRead;
  size_t available = (length < remaining) ? length : remaining;
  *consumed = available;

  if (!processDeflatedData(data, available)) {
    return false;
  }

  chunkBytesRead += available;

  if (chunkBytesRead >= currentChunkLength) {
    state = State::READING_CHUNK_CRC;
    chunkBytesRead = 0;
  }

  return true;
}

bool PngStreamDecoder::processDeflatedData(const uint8_t* data, size_t length) {
  auto* decomp = static_cast<tinfl_decompressor*>(inflator);
  size_t inPos = 0;

  while (inPos < length) {
    size_t inSize = length - inPos;
    size_t outSize = DEFLATE_OUT_BUF_SIZE - deflateOutCursor;

    // Determine flags
    uint32_t flags = TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_HAS_MORE_INPUT;

    tinfl_status status =
        tinfl_decompress(decomp, data + inPos, &inSize, deflateOutBuffer, deflateOutBuffer + deflateOutCursor, &outSize,
                         flags);

    inPos += inSize;
    deflateOutCursor += outSize;

    // Process decompressed data into scanlines
    size_t outPos = 0;
    while (outPos < deflateOutCursor) {
      // How many bytes needed for current scanline?
      size_t needed = bytesPerScanline - scanlineOffset;
      size_t available = deflateOutCursor - outPos;
      size_t toCopy = (available < needed) ? available : needed;

      memcpy(currentScanline + scanlineOffset, deflateOutBuffer + outPos, toCopy);
      scanlineOffset += toCopy;
      outPos += toCopy;

      if (scanlineOffset >= bytesPerScanline) {
        // Complete scanline - process it
        reconstructScanline();
        emitScanline();

        // Swap scanline buffers
        uint8_t* temp = previousScanline;
        previousScanline = currentScanline;
        currentScanline = temp;

        scanlineOffset = 0;
        currentY++;

        if (currentY >= height) {
          state = State::DONE;
          return true;
        }
      }
    }

    // Reset output cursor for next decompress
    deflateOutCursor = 0;

    if (status == TINFL_STATUS_DONE) {
      return true;
    } else if (status < TINFL_STATUS_DONE) {
      Serial.printf("[%lu] [PNG] DEFLATE error: %d\n", millis(), status);
      return false;
    }
  }

  return true;
}

uint8_t PngStreamDecoder::paethPredictor(uint8_t a, uint8_t b, uint8_t c) {
  int p = static_cast<int>(a) + static_cast<int>(b) - static_cast<int>(c);
  int pa = abs(p - static_cast<int>(a));
  int pb = abs(p - static_cast<int>(b));
  int pc = abs(p - static_cast<int>(c));

  if (pa <= pb && pa <= pc) return a;
  if (pb <= pc) return b;
  return c;
}

void PngStreamDecoder::reconstructScanline() {
  uint8_t filterType = currentScanline[0];
  uint8_t* raw = currentScanline + 1;      // Skip filter byte
  uint8_t* prior = previousScanline + 1;  // Skip filter byte

  // For sub-byte pixels, bytesPerPixel may not be accurate for filter purposes
  // PNG spec says to use ceil(bpp/8) for filter calculations, minimum 1
  uint8_t filterBpp = (bitDepth < 8) ? 1 : bytesPerPixel;
  uint32_t scanlineDataLen = bytesPerScanline - 1;

  switch (filterType) {
    case 0:  // None
      break;

    case 1:  // Sub: Raw(x) + Raw(x - bpp)
      for (uint32_t i = filterBpp; i < scanlineDataLen; i++) {
        raw[i] = raw[i] + raw[i - filterBpp];
      }
      break;

    case 2:  // Up: Raw(x) + Prior(x)
      for (uint32_t i = 0; i < scanlineDataLen; i++) {
        raw[i] = raw[i] + prior[i];
      }
      break;

    case 3:  // Average: Raw(x) + floor((Raw(x-bpp) + Prior(x)) / 2)
      for (uint32_t i = 0; i < scanlineDataLen; i++) {
        uint8_t a = (i >= filterBpp) ? raw[i - filterBpp] : 0;
        uint8_t b = prior[i];
        raw[i] = raw[i] + ((a + b) >> 1);
      }
      break;

    case 4:  // Paeth
      for (uint32_t i = 0; i < scanlineDataLen; i++) {
        uint8_t a = (i >= filterBpp) ? raw[i - filterBpp] : 0;
        uint8_t b = prior[i];
        uint8_t c = (i >= filterBpp) ? prior[i - filterBpp] : 0;
        raw[i] = raw[i] + paethPredictor(a, b, c);
      }
      break;

    default:
      Serial.printf("[%lu] [PNG] Unknown filter type: %u\n", millis(), filterType);
      break;
  }
}

uint8_t PngStreamDecoder::toGrayscale(int x) {
  uint8_t* raw = currentScanline + 1;  // Skip filter byte

  switch (colorType) {
    case ColorType::GRAYSCALE: {
      if (bitDepth == 16) {
        // 16-bit: take high byte
        return raw[x * 2];
      } else if (bitDepth == 8) {
        return raw[x];
      } else {
        // Sub-byte: extract from packed data
        int pixelsPerByte = 8 / bitDepth;
        int byteIndex = x / pixelsPerByte;
        int bitOffset = (pixelsPerByte - 1 - (x % pixelsPerByte)) * bitDepth;
        uint8_t mask = (1 << bitDepth) - 1;
        uint8_t value = (raw[byteIndex] >> bitOffset) & mask;
        // Scale to 0-255
        return (value * 255) / ((1 << bitDepth) - 1);
      }
    }

    case ColorType::RGB: {
      uint8_t r, g, b;
      if (bitDepth == 16) {
        r = raw[x * 6];
        g = raw[x * 6 + 2];
        b = raw[x * 6 + 4];
      } else {
        r = raw[x * 3];
        g = raw[x * 3 + 1];
        b = raw[x * 3 + 2];
      }
      // ITU-R BT.601 formula: Y = 0.299*R + 0.587*G + 0.114*B
      return static_cast<uint8_t>((r * 77 + g * 150 + b * 29) >> 8);
    }

    case ColorType::INDEXED: {
      int pixelsPerByte = 8 / bitDepth;
      int byteIndex = x / pixelsPerByte;
      int bitOffset = (pixelsPerByte - 1 - (x % pixelsPerByte)) * bitDepth;
      uint8_t mask = (1 << bitDepth) - 1;
      uint8_t index = (raw[byteIndex] >> bitOffset) & mask;

      if (index < paletteEntries) {
        uint8_t r = palette[index * 3];
        uint8_t g = palette[index * 3 + 1];
        uint8_t b = palette[index * 3 + 2];
        return static_cast<uint8_t>((r * 77 + g * 150 + b * 29) >> 8);
      }
      return 0;
    }

    case ColorType::GRAYSCALE_ALPHA: {
      if (bitDepth == 16) {
        return raw[x * 4];  // Just grayscale, ignore alpha
      } else {
        return raw[x * 2];
      }
    }

    case ColorType::RGBA: {
      uint8_t r, g, b;
      if (bitDepth == 16) {
        r = raw[x * 8];
        g = raw[x * 8 + 2];
        b = raw[x * 8 + 4];
      } else {
        r = raw[x * 4];
        g = raw[x * 4 + 1];
        b = raw[x * 4 + 2];
      }
      return static_cast<uint8_t>((r * 77 + g * 150 + b * 29) >> 8);
    }

    default:
      return 0;
  }
}

void PngStreamDecoder::emitScanline() {
  for (uint32_t x = 0; x < width; x++) {
    uint8_t gray = toGrayscale(x);
    pixelCallback(currentY, x, gray);
  }
}
