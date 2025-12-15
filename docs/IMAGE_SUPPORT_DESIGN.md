# Image Support Design Specification

**Version:** 1.0
**Date:** 2025-12-15
**Status:** Draft

## 1. Executive Summary

This document specifies the design for adding EPUB image support to CrossPoint Reader. The design prioritizes memory efficiency on the ESP32-C3's ~380KB RAM constraint while leveraging existing streaming patterns used for HTML decompression.

### Key Design Decisions

1. **Streaming decoders** - Process images scanline-by-scanline, never loading full image into RAM
2. **Pre-rendered cache** - Convert images to 1-bit bitmap cache files on first load
3. **Two decoder paths** - PNG (scanline streaming) and JPEG (8x8 block streaming)
4. **Reuse existing infrastructure** - Leverage `ZipFile::readFileToStream()`, `GfxRenderer::drawImage()`, and page serialization patterns

---

## 2. Memory Budget Analysis

### Available Memory
- Total usable RAM: ~380KB
- Current usage during reading: ~200KB (estimated)
- Available for image decoding: ~100KB (conservative)

### Decoder Memory Requirements

| Component | PNG | JPEG | Notes |
|-----------|-----|------|-------|
| DEFLATE dictionary | 32KB | - | `TINFL_LZ_DICT_SIZE` |
| Input buffer | 1KB | 1KB | Streaming from ZIP |
| Scanline buffer | width * 2 bytes | - | Current + previous row for PNG filters |
| Block buffer | - | 1KB | 8x8 or 16x16 MCU decode |
| Huffman tables | - | 2KB | JPEG entropy decoding |
| Quantization tables | - | 256B | 2 tables * 64 * 2 bytes |
| **Total** | **~35KB + width*2** | **~5KB** | |

### Worst Case Analysis

For a 480px wide image (full screen width):
- PNG: 32KB + 1KB + 960B = ~34KB
- JPEG: ~5KB

Both fit comfortably within the 100KB budget.

### Performance Targets

| Operation | Target | Notes |
|-----------|--------|-------|
| Full-screen PNG decode (480x800) | < 3 seconds | First load, includes cache write |
| Full-screen JPEG decode (480x800) | < 2 seconds | First load, includes cache write |
| Cached image render | < 100ms | SD card read + framebuffer copy |

### Grayscale Conversion

All color images are converted to grayscale using ITU-R BT.601 luminance:

```
Y = 0.299 * R + 0.587 * G + 0.114 * B
```

For grayscale source images, the value is used directly. For palette-based images, the palette entry is first expanded to RGB.

---

## 3. Architecture Overview

```
┌─────────────────────────────────────────────────────────────────┐
│                     ChapterHtmlSlimParser                        │
│  (Detects <img> tags, extracts src attribute)                   │
└────────────────────────────┬────────────────────────────────────┘
                             │
                             ▼
┌─────────────────────────────────────────────────────────────────┐
│                      ImageBlock : Block                          │
│  - imageSrc: string                                              │
│  - cachedBitmapPath: string                                      │
│  - width, height: int                                            │
└────────────────────────────┬────────────────────────────────────┘
                             │
                             ▼
┌─────────────────────────────────────────────────────────────────┐
│                     ImageProcessor                               │
│  - Detects format (PNG/JPEG magic bytes)                        │
│  - Routes to appropriate decoder                                 │
│  - Manages cache file creation                                   │
└─────────────┬───────────────────────────────────┬───────────────┘
              │                                   │
              ▼                                   ▼
┌─────────────────────────┐         ┌─────────────────────────────┐
│    PngStreamDecoder     │         │    JpegStreamDecoder        │
│  - Scanline streaming   │         │  - 8x8 block streaming      │
│  - Filter reconstruction│         │  - Baseline sequential only │
│  - Floyd-Steinberg      │         │  - DCT decode               │
│    dithering            │         │  - Floyd-Steinberg dithering│
└─────────────────────────┘         └─────────────────────────────┘
              │                                   │
              └───────────────┬───────────────────┘
                              ▼
┌─────────────────────────────────────────────────────────────────┐
│                    Bitmap Cache File                             │
│  .crosspoint/epub_<hash>/<chapter>/img_<hash>.bin               │
│  Format: [width:2][height:2][1-bit packed bitmap data]          │
└─────────────────────────────────────────────────────────────────┘
                              │
                              ▼
┌─────────────────────────────────────────────────────────────────┐
│                     PageImage : PageElement                      │
│  - Renders from cache via GfxRenderer::drawImage()              │
└─────────────────────────────────────────────────────────────────┘
```

---

## 4. Component Specifications

### 4.1 ImageBlock (lib/Epub/Epub/blocks/ImageBlock.h)

New block type representing an image within parsed content.

```cpp
#pragma once
#include "Block.h"
#include <string>

class Epub;

class ImageBlock : public Block {
  std::string imageSrc;           // Relative path within EPUB (e.g., "images/cover.jpg")
  std::string cachedBitmapPath;   // Absolute path to cached 1-bit bitmap
  int16_t displayWidth = 0;       // Scaled width for display
  int16_t displayHeight = 0;      // Scaled height for display
  int16_t originalWidth = 0;      // Original image dimensions
  int16_t originalHeight = 0;
  bool processed = false;

public:
  explicit ImageBlock(std::string src) : imageSrc(std::move(src)) {}

  BlockType getType() override { return IMAGE_BLOCK; }
  bool isEmpty() override { return imageSrc.empty(); }
  void layout(GfxRenderer& renderer) override;

  // Process image: decode and cache to SD
  bool process(Epub& epub, const std::string& chapterCachePath);

  const std::string& getCachedPath() const { return cachedBitmapPath; }
  int16_t getDisplayWidth() const { return displayWidth; }
  int16_t getDisplayHeight() const { return displayHeight; }
};
```

### 4.2 PageImage (lib/Epub/Epub/Page.h)

New page element for rendering cached images.

```cpp
enum PageElementTag : uint8_t {
  TAG_PageLine = 1,
  TAG_PageImage = 2,  // NEW
};

class PageImage final : public PageElement {
  std::string cachedBitmapPath;
  int16_t width;
  int16_t height;

public:
  PageImage(std::string path, int16_t w, int16_t h, int16_t xPos, int16_t yPos)
      : PageElement(xPos, yPos),
        cachedBitmapPath(std::move(path)),
        width(w),
        height(h) {}

  void render(GfxRenderer& renderer, int fontId) override;
  void serialize(std::ostream& os) override;
  static std::unique_ptr<PageImage> deserialize(std::istream& is);
};
```

### 4.3 ImageProcessor (lib/ImageDecoder/ImageProcessor.h)

Central coordinator for image format detection and processing.

```cpp
#pragma once
#include <Print.h>
#include <functional>
#include <string>

class Epub;

// Callback receives: scanline Y position, pixel X position, grayscale value (0-255)
using PixelCallback = std::function<void(int y, int x, uint8_t gray)>;

// Result of image dimension parsing
struct ImageInfo {
  uint16_t width;
  uint16_t height;
  bool valid;
};

class ImageProcessor {
public:
  enum class Format { UNKNOWN, PNG, JPEG };

  // Detect format from magic bytes (first 8 bytes)
  static Format detectFormat(const uint8_t* header);

  // Get image dimensions without full decode
  static ImageInfo getImageInfo(Epub& epub, const std::string& imageSrc);

  // Process image from EPUB to cached bitmap file
  // Returns path to cached file, or empty string on failure
  static std::string processImage(
    Epub& epub,
    const std::string& imageSrc,
    const std::string& cachePath,
    int maxWidth,   // Max display width (for scaling)
    int maxHeight   // Max display height
  );
};
```

### 4.4 PngStreamDecoder (lib/ImageDecoder/PngStreamDecoder.h)

Streaming PNG decoder using scanline-based processing.

```cpp
#pragma once
#include <cstdint>
#include <functional>

// Callback: (y, x, gray_value)
using ScanlinePixelCallback = std::function<void(int, int, uint8_t)>;

class PngStreamDecoder {
  // DEFLATE state (reuses miniz tinfl_decompressor)
  void* inflator = nullptr;

  // Scanline buffers (width * 2 for current + previous)
  uint8_t* scanlineBuffer = nullptr;
  uint8_t* currentScanline = nullptr;
  uint8_t* previousScanline = nullptr;

  // Image metadata
  uint32_t width = 0;
  uint32_t height = 0;
  uint8_t bitDepth = 0;
  uint8_t colorType = 0;
  uint8_t bytesPerPixel = 0;
  uint32_t scanlineBytes = 0;  // Raw bytes per scanline (before filter)

  // Streaming state
  uint32_t currentY = 0;
  uint32_t scanlineOffset = 0;  // Bytes accumulated for current scanline
  bool headerParsed = false;
  bool idatStarted = false;

  // Output callback
  ScanlinePixelCallback pixelCallback;

  // PNG filter reconstruction
  uint8_t paethPredictor(uint8_t a, uint8_t b, uint8_t c);
  void reconstructScanline(uint8_t filterType);
  void emitScanline();

public:
  PngStreamDecoder(ScanlinePixelCallback callback);
  ~PngStreamDecoder();

  // Feed compressed chunk data (called multiple times during streaming)
  bool feedData(const uint8_t* data, size_t length, bool isLastChunk);

  // Get dimensions (valid after header parsed)
  uint32_t getWidth() const { return width; }
  uint32_t getHeight() const { return height; }

  // Memory usage for this image
  size_t getMemoryUsage() const;
};
```

**PNG Filter Types:**

| Filter | Formula | Memory Requirement |
|--------|---------|-------------------|
| None (0) | Raw(x) | Current scanline only |
| Sub (1) | Raw(x) + Recon(x-bpp) | Current scanline only |
| Up (2) | Raw(x) + Prior(x) | Current + previous scanline |
| Average (3) | Raw(x) + floor((Recon(x-bpp) + Prior(x))/2) | Current + previous scanline |
| Paeth (4) | Raw(x) + PaethPredictor(a,b,c) | Current + previous scanline |

### 4.5 JpegStreamDecoder (lib/ImageDecoder/JpegStreamDecoder.h)

Streaming JPEG decoder for baseline sequential images.

```cpp
#pragma once
#include <cstdint>
#include <functional>

using BlockPixelCallback = std::function<void(int, int, uint8_t)>;

class JpegStreamDecoder {
  // Huffman tables (DC and AC for Y, Cb, Cr)
  struct HuffmanTable {
    uint8_t bits[16];
    uint8_t values[256];
    // Derived lookup tables
    uint16_t code[256];
    uint8_t size[256];
  };
  HuffmanTable huffDC[2];  // 0=luminance, 1=chrominance
  HuffmanTable huffAC[2];

  // Quantization tables
  uint16_t quantTables[2][64];  // 0=luminance, 1=chrominance

  // Image metadata
  uint16_t width = 0;
  uint16_t height = 0;
  uint8_t components = 0;
  uint8_t samplingH = 0;  // Horizontal sampling factor
  uint8_t samplingV = 0;  // Vertical sampling factor

  // MCU (Minimum Coded Unit) buffer - 8x8 or 16x16
  int16_t mcuBuffer[64 * 6];  // Max 6 blocks per MCU (4Y + Cb + Cr for 4:2:0)

  // DC prediction values
  int16_t dcPred[3] = {0, 0, 0};

  // Bit reader state
  uint32_t bitBuffer = 0;
  uint8_t bitsInBuffer = 0;

  // Current MCU position
  uint16_t mcuX = 0;
  uint16_t mcuY = 0;

  // Output
  BlockPixelCallback pixelCallback;

  // IDCT and color conversion
  void idct8x8(int16_t* block);
  uint8_t clamp(int value);
  void yccToGray(int16_t y);  // We only need grayscale output

  // Huffman decoding
  int16_t decodeHuffman(HuffmanTable& table);
  void decodeMCU();

public:
  JpegStreamDecoder(BlockPixelCallback callback);
  ~JpegStreamDecoder();

  // Feed raw JPEG data (after EPUB extraction)
  bool feedData(const uint8_t* data, size_t length, bool isLastChunk);

  uint16_t getWidth() const { return width; }
  uint16_t getHeight() const { return height; }
  size_t getMemoryUsage() const;
};
```

### 4.6 Dithering (lib/ImageDecoder/Dithering.h)

Floyd-Steinberg dithering for grayscale to 1-bit conversion.

```cpp
#pragma once
#include <cstdint>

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

  // Process one pixel, returns 0 (black) or 1 (white)
  // Must be called left-to-right, top-to-bottom
  uint8_t processPixel(int x, int y, uint8_t grayValue);

  // Call when moving to next scanline
  void advanceScanline();

  // Memory usage
  size_t getMemoryUsage() const { return width * 4; }  // 2 scanlines * 2 bytes
};
```

**Floyd-Steinberg Error Distribution:**

```
       X    7/16 →
  3/16   5/16   1/16
    ↓      ↓      ↓
```

### 4.7 BitmapWriter (lib/ImageDecoder/BitmapWriter.h)

Writes 1-bit packed bitmap to SD card.

```cpp
#pragma once
#include <cstdint>
#include <string>

class BitmapWriter {
  FILE* file = nullptr;
  uint16_t width = 0;
  uint16_t height = 0;
  uint16_t bytesPerRow = 0;

  // Row buffer for accumulating bits
  uint8_t* rowBuffer = nullptr;
  uint16_t currentX = 0;
  uint16_t currentY = 0;

public:
  BitmapWriter(const std::string& path, uint16_t w, uint16_t h);
  ~BitmapWriter();

  // Write single pixel (0=black, 1=white)
  // Must be called left-to-right, top-to-bottom
  void writePixel(uint8_t value);

  // Flush and close
  bool finish();

  // File format:
  // [2 bytes: width] [2 bytes: height] [packed 1-bit data, MSB first, row-aligned]
};
```

---

## 5. Integration Points

### 5.0 Cache Version Compatibility (CRITICAL)

**Requirement:** Increment `PAGE_FILE_VERSION` to maintain backward compatibility.

```cpp
// In Page.cpp
constexpr uint8_t PAGE_FILE_VERSION = 4;  // Was 3, bump for image support
```

**Rationale:**
- Old firmware (v3) will correctly reject new cache files (v4)
- Cache regenerates automatically on version mismatch
- Prevents deserialization crashes if user downgrades firmware
- Matches existing `SECTION_FILE_VERSION` pattern

### 5.1 ChapterHtmlSlimParser Modifications

Update to detect and process `<img>` tags:

```cpp
// In ChapterHtmlSlimParser.cpp - startElement()

if (matches(name, IMAGE_TAGS, NUM_IMAGE_TAGS)) {
  // Extract src attribute
  const char* src = nullptr;
  for (int i = 0; atts[i]; i += 2) {
    if (strcmp(atts[i], "src") == 0) {
      src = atts[i + 1];
      break;
    }
  }

  if (src) {
    // Flush any pending text
    if (currentTextBlock && !currentTextBlock->isEmpty()) {
      makePages();
    }

    // Create image block
    processImageBlock(src);
  }

  self->depth += 1;
  return;
}

// New method
void ChapterHtmlSlimParser::processImageBlock(const char* src) {
  // Resolve relative path
  std::string imagePath = resolveImagePath(src);

  // Process image (decode + cache)
  std::string cachedPath = ImageProcessor::processImage(
    *epub, imagePath, chapterCachePath,
    GfxRenderer::getScreenWidth() - marginLeft - marginRight,
    GfxRenderer::getScreenHeight() - marginTop - marginBottom
  );

  if (!cachedPath.empty()) {
    // Get cached dimensions
    ImageInfo info = readCachedImageInfo(cachedPath);

    // Add to current page
    addImageToPage(cachedPath, info.width, info.height);
  }
}
```

### 5.2 Page Serialization Updates

```cpp
// Page.cpp - serialize()

void PageImage::serialize(std::ostream& os) {
  serialization::writePod(os, TAG_PageImage);
  serialization::writePod(os, xPos);
  serialization::writePod(os, yPos);
  serialization::writePod(os, width);
  serialization::writePod(os, height);
  serialization::writeString(os, cachedBitmapPath);
}

std::unique_ptr<PageImage> PageImage::deserialize(std::istream& is) {
  int16_t x, y, w, h;
  std::string path;
  serialization::readPod(is, x);
  serialization::readPod(is, y);
  serialization::readPod(is, w);
  serialization::readPod(is, h);
  serialization::readString(is, path);
  return std::make_unique<PageImage>(std::move(path), w, h, x, y);
}

// Page::deserialize() - update switch
case TAG_PageImage:
  page->elements.push_back(PageImage::deserialize(is));
  break;
```

### 5.3 PageImage Rendering

```cpp
// Page.cpp

void PageImage::render(GfxRenderer& renderer, int fontId) {
  (void)fontId;  // Images don't use fonts

  // Read cached bitmap
  FILE* f = fopen(cachedBitmapPath.c_str(), "rb");
  if (!f) {
    Serial.printf("[IMG] Failed to open cached image: %s\n", cachedBitmapPath.c_str());
    return;
  }

  // Skip header (we already know dimensions)
  fseek(f, 4, SEEK_SET);

  // Calculate buffer size
  uint16_t bytesPerRow = (width + 7) / 8;
  size_t dataSize = bytesPerRow * height;

  // Allocate and read bitmap data
  uint8_t* bitmap = (uint8_t*)malloc(dataSize);
  if (!bitmap) {
    fclose(f);
    return;
  }

  fread(bitmap, 1, dataSize, f);
  fclose(f);

  // Render using existing drawImage
  renderer.drawImage(bitmap, xPos, yPos, width, height);

  free(bitmap);
}
```

---

## 6. Processing Pipeline

### 6.1 First Load (Cache Miss)

```
1. ChapterHtmlSlimParser encounters <img src="images/ch1_fig1.png">

2. ImageProcessor::processImage() called:
   a. Open EPUB ZIP, locate "images/ch1_fig1.png"
   b. Read first 8 bytes to detect format (PNG/JPEG)
   c. Create appropriate streaming decoder
   d. Create FloydSteinbergDitherer
   e. Create BitmapWriter for cache file

3. Streaming decode loop:
   For each chunk from ZipFile::readFileToStream():
     decoder.feedData(chunk, length, isLast)
       → For each scanline/block decoded:
           → For each pixel:
               gray = extractGrayscale(pixel)
               bit = ditherer.processPixel(x, y, gray)
               bitmapWriter.writePixel(bit)

4. BitmapWriter::finish() - flush and close cache file

5. Return cache file path to ChapterHtmlSlimParser

6. Add PageImage element to current page
```

### 6.2 Subsequent Loads (Cache Hit)

```
1. Section::loadPageFromSD() deserializes page
2. PageImage reconstructed with cached bitmap path
3. PageImage::render() reads cached bitmap, calls drawImage()
```

---

## 7. Image Scaling Strategy

### Maximum Display Size
- Screen: 480x800 (portrait orientation)
- Content area: 460x770 (with margins)

### Scaling Rules

1. **Fit to width**: If image width > content width, scale to fit
2. **Max height**: Limit to 80% of content height to allow surrounding text
3. **Aspect ratio**: Always preserve
4. **No upscaling**: Never scale up small images

```cpp
struct ScaledDimensions {
  uint16_t width;
  uint16_t height;
  float scale;
};

ScaledDimensions calculateScaling(
  uint16_t origWidth, uint16_t origHeight,
  uint16_t maxWidth, uint16_t maxHeight
) {
  float scaleW = (origWidth > maxWidth) ? (float)maxWidth / origWidth : 1.0f;
  float scaleH = (origHeight > maxHeight) ? (float)maxHeight / origHeight : 1.0f;
  float scale = std::min(scaleW, scaleH);

  // Don't upscale
  if (scale > 1.0f) scale = 1.0f;

  return {
    (uint16_t)(origWidth * scale),
    (uint16_t)(origHeight * scale),
    scale
  };
}
```

### Scaling Implementation

Scaling is applied during decode by skipping source pixels:

```cpp
// In decoder pixel callback
void onPixel(int srcY, int srcX, uint8_t gray) {
  // Simple nearest-neighbor downscaling
  int dstX = srcX * scale;
  int dstY = srcY * scale;

  // Only emit if this is a "sampled" pixel
  if (srcX == (int)(dstX / scale) && srcY == (int)(dstY / scale)) {
    ditherer.processPixel(dstX, dstY, gray);
  }
}
```

---

## 8. Error Handling

### Graceful Degradation

| Error | Handling | User-Visible Behavior |
|-------|----------|----------------------|
| Unsupported format | Skip image, continue parsing | Image space collapsed |
| Corrupt PNG/JPEG | Skip image, log error | Image space collapsed |
| Out of memory | Skip image, log warning | Image space collapsed |
| Cache write failure (SD full) | Delete partial cache, skip image | Image space collapsed |
| Cache read failure | Re-process image | Slight delay |
| Truncated image data | Fill remaining with gray (0x80) | Partial image shown |
| Interlaced PNG | Skip image, log warning | Image space collapsed |

**Note:** Interlaced PNG (Adam7) is not supported in V1 due to complexity. The decoder will detect the interlace byte in IHDR and skip the image.

### Memory Protection

```cpp
bool ImageProcessor::processImage(...) {
  // Check available heap before allocation
  size_t freeHeap = ESP.getFreeHeap();
  size_t required = estimateMemoryRequired(imageSrc);

  if (freeHeap < required + 50000) {  // 50KB safety margin
    Serial.printf("[IMG] Insufficient memory for image: need %d, have %d\n",
                  required, freeHeap);
    return false;
  }

  // ... proceed with decode
}
```

---

## 9. Cache Format

### Directory Structure

```
.crosspoint/
├── epub_<hash>/
│   ├── 0/                    # Chapter 0
│   │   ├── section.bin
│   │   ├── page_0.bin
│   │   ├── page_1.bin
│   │   └── img_<hash>.bin    # Cached image bitmaps
│   ├── 1/
│   │   └── ...
```

### Image Cache File Format

```
Offset  Size  Description
------  ----  -----------
0       2     Width (uint16_t, little-endian)
2       2     Height (uint16_t, little-endian)
4       N     Packed 1-bit bitmap data
              - Row-aligned (each row starts on byte boundary)
              - MSB first within each byte
              - 0 = black, 1 = white

N = ((width + 7) / 8) * height
```

### Cache Invalidation

Images are re-cached when:
1. EPUB file is modified (hash changes)
2. User clears cache manually
3. Section file version changes (`SECTION_FILE_VERSION`)

---

## 10. File Structure

### New Files

```
lib/
├── ImageDecoder/
│   ├── ImageProcessor.h
│   ├── ImageProcessor.cpp
│   ├── PngStreamDecoder.h
│   ├── PngStreamDecoder.cpp
│   ├── JpegStreamDecoder.h
│   ├── JpegStreamDecoder.cpp
│   ├── Dithering.h
│   ├── Dithering.cpp
│   ├── BitmapWriter.h
│   └── BitmapWriter.cpp
└── Epub/
    └── Epub/
        └── blocks/
            ├── ImageBlock.h      # NEW
            └── ImageBlock.cpp    # NEW
```

### Modified Files

| File | Changes |
|------|---------|
| `lib/Epub/Epub/blocks/Block.h` | Already has `IMAGE_BLOCK` enum |
| `lib/Epub/Epub/Page.h` | Add `PageImage` class, `TAG_PageImage` |
| `lib/Epub/Epub/Page.cpp` | Add `PageImage` serialize/deserialize/render |
| `lib/Epub/Epub/parsers/ChapterHtmlSlimParser.h` | Add `processImageBlock()`, epub reference |
| `lib/Epub/Epub/parsers/ChapterHtmlSlimParser.cpp` | Handle `<img>` tags |
| `lib/Epub/Epub/Section.cpp` | Pass epub to parser |
| `platformio.ini` | Add ImageDecoder library |

---

## 11. Implementation Phases

### Phase 1: Foundation (Estimated complexity: Medium)
1. Create `ImageBlock` and `PageImage` classes
2. Implement `BitmapWriter`
3. Update page serialization
4. Basic `<img>` tag detection in parser

### Phase 2: PNG Decoder (Estimated complexity: High)
1. Implement `PngStreamDecoder`
2. Integrate with `ZipFile` streaming
3. Implement Floyd-Steinberg dithering
4. End-to-end PNG support

### Phase 3: JPEG Decoder (Estimated complexity: High)
1. Implement `JpegStreamDecoder`
2. Huffman table parsing
3. IDCT implementation
4. End-to-end JPEG support

### Phase 4: Polish (Estimated complexity: Low)
1. Image scaling
2. Error handling improvements
3. Memory optimization
4. Testing with various EPUB files

---

## 12. Testing Strategy

### Unit Tests
- PNG filter reconstruction
- JPEG IDCT
- Floyd-Steinberg dithering
- Bitmap packing

### Integration Tests
- Full PNG decode pipeline
- Full JPEG decode pipeline
- Cache hit/miss scenarios
- Page serialization with images

### Manual Tests
- Various EPUB files with images
- Large images (full page)
- Small inline images
- Mixed text and images
- Memory usage monitoring

---

## 13. Future Considerations

### Out of Scope for V1
- Progressive JPEG support
- Animated GIF/PNG
- SVG rendering
- Image zooming
- Color e-ink support

### Potential Optimizations
- SIMD-optimized IDCT (if ESP32-C3 supports)
- Pre-compute Huffman lookup tables
- Streaming directly to framebuffer (skip cache for small images)
- Lazy image loading (decode on render, not on parse)

---

## 14. References

- [PNG Specification](http://www.libpng.org/pub/png/spec/1.2/PNG-Contents.html)
- [JPEG Standard (ITU-T T.81)](https://www.w3.org/Graphics/JPEG/itu-t81.pdf)
- [Floyd-Steinberg Dithering](https://en.wikipedia.org/wiki/Floyd%E2%80%93Steinberg_dithering)
- [miniz library](https://github.com/richgel999/miniz)
- Existing CrossPoint `ZipFile` streaming implementation
