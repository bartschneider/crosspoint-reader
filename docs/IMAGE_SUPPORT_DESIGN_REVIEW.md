# Image Support Design Specification Review

**Review Date:** 2025-12-15
**Specification Version:** 1.0
**Review Mode:** Critique with Non-Breaking Analysis

---

## Expert Panel

| Expert | Domain | Focus |
|--------|--------|-------|
| **Martin Fowler** | Software Architecture & Design | Interface design, patterns, code structure |
| **Michael Nygard** | Production Systems & Reliability | Failure modes, memory safety, operational concerns |
| **Karl Wiegers** | Requirements Engineering | Requirement clarity, testability, completeness |
| **Lisa Crispin** | Agile Testing | Test strategy, edge cases, validation |

---

## Executive Summary

| Dimension | Score | Verdict |
|-----------|-------|---------|
| **Functionality** | 9/10 | Excellent - covers core use cases |
| **Viability** | 8/10 | Strong - memory analysis is thorough |
| **Non-Breaking** | 7/10 | Good - minor versioning concern identified |
| **Overall** | 8/10 | Ready for implementation with minor revisions |

**Recommendation:** Proceed with implementation after addressing the critical serialization versioning issue.

---

## 1. Functionality Analysis

### Martin Fowler - Architecture Assessment

**Strengths:**

1. **Clean Separation of Concerns**
   - `ImageProcessor` acts as a proper facade, hiding format detection complexity
   - Decoders are isolated and format-specific
   - `PageImage` extends the existing `PageElement` abstraction correctly

2. **Strategy Pattern Usage**
   - PNG and JPEG decoders follow a consistent interface (`feedData`, `getWidth`, `getHeight`)
   - Easy to add future formats (GIF, WebP) without modifying core logic

3. **Reuse of Existing Infrastructure**
   - Leveraging `ZipFile::readFileToStream()` avoids reimplementing streaming
   - Using `GfxRenderer::drawImage()` maintains rendering consistency
   - Cache directory structure follows established patterns

**Concerns:**

1. **ImageBlock vs Direct PageImage**
   > "The design introduces both `ImageBlock` and `PageImage`. Looking at `TextBlock` → `PageLine`, I see the pattern, but `ImageBlock` seems underutilized. Consider whether `ImageProcessor::processImage()` should return a `PageImage` directly, simplifying the pipeline."

   **Severity:** Minor (design simplification opportunity)

   **Recommendation:** The two-class approach mirrors text handling. Keep it for consistency, but document the rationale.

2. **Static Methods in ImageProcessor**
   > "All methods are static. This makes testing harder (no dependency injection). Consider making it instantiable with injected dependencies (Epub&, cache path)."

   **Severity:** Minor (testability concern)

3. **Callback Signature Inconsistency**
   ```cpp
   using PixelCallback = std::function<void(int y, int x, uint8_t gray)>;  // y, x order
   using ScanlinePixelCallback = std::function<void(int, int, uint8_t)>;   // undocumented
   ```
   > "Parameter ordering should be consistent and documented. (x, y) is more conventional."

   **Severity:** Minor (API consistency)

---

### Karl Wiegers - Requirements Completeness

**Requirement Clarity Assessment:**

| Requirement | Clarity | Testability | Verdict |
|-------------|---------|-------------|---------|
| Streaming decode PNG | High | High | PASS |
| Streaming decode JPEG | High | High | PASS |
| Memory budget <100KB | High | High | PASS |
| Cache to SD card | High | High | PASS |
| Floyd-Steinberg dithering | High | High | PASS |
| Image scaling | Medium | Medium | NEEDS WORK |
| Error handling | Medium | Low | NEEDS WORK |

**Issues Identified:**

1. **Scaling Acceptance Criteria**
   > "The scaling section says 'Limit to 80% of content height' but doesn't explain why 80%. Is this configurable? What happens if an EPUB has a full-page image that the author intended to be full-page?"

   **Recommendation:** Add rationale and consider a full-page mode for cover images.

2. **Error Handling Lacks Specificity**
   > "The error table says 'Skip image, log error' but doesn't define observable behavior for the user. Does a placeholder appear? Is there any visual indication of missing content?"

   **Recommendation:** Define user-visible behavior:
   - Option A: Show placeholder rectangle with "Image not available"
   - Option B: Collapse space entirely (current implicit behavior)
   - Document the choice explicitly.

3. **Missing Non-Functional Requirement**
   > "No performance target. How long should a 480x600 PNG take to decode? On first load, users will wait. What's acceptable?"

   **Recommendation:** Add target: "Full-screen PNG decode and cache: <3 seconds"

4. **Grayscale Conversion Not Specified**
   > "The design mentions `extractGrayscale(pixel)` but doesn't specify the formula. For RGB: is it luminance (0.299R + 0.587G + 0.114B) or simple average?"

   **Recommendation:** Specify: "Use ITU-R BT.601 luminance: Y = 0.299R + 0.587G + 0.114B"

---

## 2. Viability Analysis

### Michael Nygard - Production Reliability Assessment

**Memory Safety:**

**Excellent: Pre-allocation Check**
```cpp
if (freeHeap < required + 50000) {  // 50KB safety margin
```
> "This is good defensive programming. The 50KB margin is reasonable for ESP32-C3."

**Concern: Estimating Required Memory**
> "The spec mentions `estimateMemoryRequired(imageSrc)` but doesn't define it. For PNG, you need to read the IHDR chunk to know dimensions before allocation. This requires a two-pass approach or header-only parsing."

**Recommendation:** Add explicit requirement:
```cpp
// Phase 1: Read header only (first 33 bytes for PNG, variable for JPEG)
// Phase 2: Allocate based on dimensions
// Phase 3: Stream decode
```

**Failure Mode Analysis:**

| Failure | Spec Coverage | Assessment |
|---------|---------------|------------|
| Corrupt image header | Covered (skip) | Good |
| Truncated image data | Partial | Needs work |
| SD card full during cache write | Not covered | Gap |
| SD card removed during decode | Not covered | Gap |
| Stack overflow during recursion | N/A (no recursion) | Good |
| Heap fragmentation | Implicit | Needs monitoring |

**Gaps Identified:**

1. **SD Card Full Scenario**
   > "What happens if the SD card fills up while writing the bitmap cache? The `BitmapWriter::finish()` returns bool, but recovery isn't defined."

   **Recommendation:** Add to error handling table:
   | Error | Handling |
   |-------|----------|
   | SD card full | Delete partial cache file, skip image, continue |

2. **Truncated Image Stream**
   > "If a JPEG ends prematurely (common in corrupt files), the decoder must handle incomplete MCUs gracefully. Define behavior: fill remaining with gray (0x80)."

3. **Heap Fragmentation Monitoring**
   > "The spec relies on `ESP.getFreeHeap()` but fragmentation can cause allocation failures even with 'enough' free memory. Consider also checking `ESP.getMaxAllocHeap()`."

   **Recommendation:**
   ```cpp
   if (ESP.getMaxAllocHeap() < largestAllocation) {
     // Heap too fragmented
   }
   ```

**Operational Concerns:**

**Good: Logging Strategy**
```cpp
Serial.printf("[IMG] ...");
```
> "Consistent tag format matches existing codebase ([ERS], [SCT], etc.)."

**Missing: Cache Size Monitoring**
> "No mechanism to monitor or limit total cache size. A user with many image-heavy EPUBs could fill the SD card. Consider adding cache eviction or size limits."

---

### Memory Budget Validation

**PNG Worst Case (480px wide RGBA):**
| Component | Calculation | Size |
|-----------|-------------|------|
| DEFLATE dict | Fixed | 32,768 B |
| Input buffer | Fixed | 1,024 B |
| Scanline (current) | 480 * 4 | 1,920 B |
| Scanline (previous) | 480 * 4 | 1,920 B |
| Dithering errors | 480 * 2 * 2 | 1,920 B |
| BitmapWriter row | 480 / 8 | 60 B |
| tinfl_decompressor | struct | ~11,000 B |
| **Total** | | **~50 KB** |

**Assessment:** Specification says "~35KB" but actual is closer to **50KB** when including tinfl_decompressor struct and RGBA images. Still within 100KB budget but worth noting.

**JPEG Worst Case:**
| Component | Calculation | Size |
|-----------|-------------|------|
| Huffman tables | 4 tables | ~2,048 B |
| Quant tables | 2 * 64 * 2 | 256 B |
| MCU buffer | 64 * 6 * 2 | 768 B |
| Bit buffer | Fixed | 8 B |
| Input buffer | Fixed | 1,024 B |
| Dithering errors | 480 * 2 * 2 | 1,920 B |
| **Total** | | **~6 KB** |

**Assessment:** Accurate. JPEG is very memory-efficient.

---

## 3. Non-Breaking Analysis

### Critical Issue: Serialization Versioning

**Current Code (Page.cpp:6):**
```cpp
constexpr uint8_t PAGE_FILE_VERSION = 3;
```

**Current Deserialization (Page.cpp:64-69):**
```cpp
if (tag == TAG_PageLine) {
  auto pl = PageLine::deserialize(is);
  page->elements.push_back(std::move(pl));
} else {
  Serial.printf("[%lu] [PGE] Deserialization failed: Unknown tag %u\n", millis(), tag);
  return nullptr;  // <-- BREAKS ON UNKNOWN TAG
}
```

**Issue:**
> "If a user updates firmware with image support, caches pages with images, then downgrades firmware, the old firmware will encounter `TAG_PageImage` (value 2) and **fail deserialization entirely**, losing the page."

**Severity:** HIGH - Breaks backward compatibility

**Recommendation (Choose One):**

**Option A: Bump PAGE_FILE_VERSION (Recommended)**
```cpp
constexpr uint8_t PAGE_FILE_VERSION = 4;  // Increment for image support
```
- Old firmware correctly rejects new cache files
- Cache regenerates automatically
- Users see slight delay, no data loss

**Option B: Graceful Unknown Tag Handling**
```cpp
} else {
  // Skip unknown element for forward compatibility
  // Requires length-prefixed elements
  uint32_t skipLen;
  serialization::readPod(is, skipLen);
  is.seekg(skipLen, std::ios::cur);
  Serial.printf("[%lu] [PGE] Skipped unknown element tag %u\n", millis(), tag);
}
```
- Enables graceful degradation
- More complex, requires format change

**Verdict:** Use Option A. It's simpler and matches existing `SECTION_FILE_VERSION` pattern.

---

### Backward Compatibility Matrix

| Scenario | Impact | Mitigation |
|----------|--------|------------|
| New firmware, old cache | Cache regenerated | Bump PAGE_FILE_VERSION |
| Old firmware, new cache | Deserialization fails | Bump PAGE_FILE_VERSION ensures old FW rejects |
| Mixed EPUB (text + images) | Works | Fallback to text-only if image fails |
| Text-only EPUB | Works | No changes to existing flow |
| Very old cache (v1, v2) | Already rejected | Existing version checks work |

---

### Code Modification Risk Assessment

| File | Change Type | Risk | Breaking? |
|------|-------------|------|-----------|
| `Block.h` | No change needed | None | No |
| `Page.h` | Add PageImage, TAG_PageImage | Low | No (additive) |
| `Page.cpp` | Add deserialize case, bump version | Low | No (version bump handles) |
| `ChapterHtmlSlimParser.h` | Add method, epub reference | Low | No (header-only) |
| `ChapterHtmlSlimParser.cpp` | Handle `<img>` tag | Low | No (additive handler) |
| `Section.cpp` | Pass epub to parser | Low | No (function signature) |
| `platformio.ini` | Add library | None | No |
| **New files** | All ImageDecoder/* | None | No (new code) |

**Assessment:** All changes are additive or versioned. No breaking changes to existing functionality.

---

## 4. Testing Strategy Review

### Lisa Crispin - Test Coverage Analysis

**Unit Test Coverage:**

| Component | Proposed Tests | Assessment |
|-----------|----------------|------------|
| PNG filter reconstruction | Yes | Good |
| JPEG IDCT | Yes | Good |
| Floyd-Steinberg dithering | Yes | Good |
| Bitmap packing | Yes | Good |

**Missing Unit Tests:**

1. **PNG Chunk Parsing**
   > "Need tests for malformed IHDR, missing IEND, out-of-order chunks."

2. **JPEG Marker Parsing**
   > "Need tests for missing SOF, truncated DHT, RST markers."

3. **Grayscale Conversion**
   > "Need tests for edge cases: pure black, pure white, gray midtones, different color profiles."

**Integration Test Gaps:**

1. **Concurrency Not Tested**
   > "Looking at `EpubReaderScreen.cpp`, there's a `renderingMutex`. If image processing is slow, could it block the display task? Need a test for concurrent page load during image decode."

2. **Cache Consistency**
   > "What if the image source file in the EPUB changes but the hash doesn't? (Unlikely but possible with crafted EPUBs.) Consider adding a size check to cache validation."

**Edge Cases to Add:**

| Edge Case | Expected Behavior |
|-----------|------------------|
| 1x1 pixel image | Decode successfully |
| Image wider than screen | Scale down |
| Interlaced PNG | Reject or handle (spec doesn't say) |
| CMYK JPEG | Reject or convert (spec doesn't say) |
| 16-bit PNG | Downscale to 8-bit |
| Animated PNG (APNG) | Decode first frame only |
| JPEG with EXIF orientation | Apply rotation? (spec doesn't say) |

**Recommendations:**

1. Add explicit handling for interlaced PNG (Adam7):
   > "Either support it (complex) or explicitly reject and log. Don't leave undefined."

2. Add explicit handling for EXIF orientation:
   > "Most EPUB images won't have it, but camera photos do. Recommendation: Ignore orientation for V1, document limitation."

---

## 5. Expert Consensus Findings

### Critical Issues (Must Fix)

| # | Issue | Owner | Recommendation |
|---|-------|-------|----------------|
| 1 | Cache version compatibility | Arch | Bump `PAGE_FILE_VERSION` to 4 |

### Major Issues (Should Fix)

| # | Issue | Owner | Recommendation |
|---|-------|-------|----------------|
| 2 | Interlaced PNG handling undefined | Design | Add: "Interlaced PNG not supported, decode first pass only or reject" |
| 3 | SD card full not handled | Design | Add error case and recovery |
| 4 | Memory estimate function undefined | Design | Define header-only parsing phase |
| 5 | User-visible error behavior undefined | UX | Define placeholder or collapse behavior |

### Minor Issues (Nice to Fix)

| # | Issue | Owner | Recommendation |
|---|-------|-------|----------------|
| 6 | Callback parameter order inconsistent | API | Standardize on (x, y, gray) |
| 7 | Performance target missing | Req | Add "<3 sec for full-screen PNG" |
| 8 | Grayscale formula not specified | Req | Specify BT.601 luminance |
| 9 | ImageProcessor uses static methods | Test | Consider instance for DI |
| 10 | Max cache size not limited | Ops | Consider eviction policy for V2 |

---

## 6. Verdict

### Functionality: APPROVED

The design correctly addresses the core use case of rendering JPG and PNG images from EPUB files on the memory-constrained ESP32-C3. The streaming architecture, caching strategy, and integration with existing infrastructure are well-conceived.

### Viability: APPROVED WITH NOTES

Memory budget analysis is thorough. The actual worst-case for PNG is ~50KB (not 35KB as stated), but still within the 100KB budget. JPEG analysis is accurate. The design is viable for the target hardware.

### Non-Breaking: APPROVED AFTER FIX

**One critical change required:** Increment `PAGE_FILE_VERSION` from 3 to 4 when adding image support. This ensures:
- Old cache files are correctly regenerated
- Firmware downgrades don't cause deserialization crashes
- Cache format evolution remains manageable

### Overall: READY FOR IMPLEMENTATION

The specification is well-structured, thorough, and demonstrates deep understanding of the existing codebase. After addressing the critical versioning issue and documenting the recommended edge case behaviors, proceed with Phase 1 implementation.

---

## 7. Appendix: Updated Error Handling Table

| Error | Detection | User-Visible Behavior | Logging |
|-------|-----------|----------------------|---------|
| Unsupported format | Magic bytes check | Skip image silently | `[IMG] Unsupported format` |
| Corrupt PNG/JPEG | Decode failure | Skip image silently | `[IMG] Decode failed: <reason>` |
| Out of memory | Heap check | Skip image silently | `[IMG] Insufficient memory` |
| SD card full | Write failure | Skip image, delete partial | `[IMG] SD card full` |
| Cache read failure | File open/read error | Re-process image | `[IMG] Cache miss, reprocessing` |
| Truncated image | Incomplete decode | Fill remaining with gray | `[IMG] Truncated, partial decode` |
| Interlaced PNG | IHDR interlace byte | Skip image | `[IMG] Interlaced PNG not supported` |

---

## 8. Sign-Off

| Expert | Verdict | Signature |
|--------|---------|-----------|
| Martin Fowler | Approved | Architecture is clean and extensible |
| Michael Nygard | Approved with notes | Address memory estimate and SD full |
| Karl Wiegers | Approved with notes | Add performance targets and grayscale spec |
| Lisa Crispin | Approved with notes | Add edge case tests and interlace handling |

**Panel Recommendation:** Proceed to implementation with tracked issues.
