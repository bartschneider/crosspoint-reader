#pragma once
#include <cstdint>
#include <string>

class Epub;

// Result of image dimension parsing
struct ImageInfo {
  uint16_t width = 0;
  uint16_t height = 0;
  bool valid = false;
};

// Result of image scaling calculation
struct ScaledDimensions {
  uint16_t width;
  uint16_t height;
  float scale;
};

class ImageProcessor {
 public:
  enum class Format { UNKNOWN, PNG, JPEG };

  // Detect format from magic bytes (first 8 bytes minimum)
  static Format detectFormat(const uint8_t* header, size_t headerLen);

  // Get image dimensions without full decode
  // Reads only the header portion of the image
  static ImageInfo getImageInfo(Epub& epub, const std::string& imageSrc);

  // Calculate scaled dimensions to fit within maxWidth x maxHeight
  // Preserves aspect ratio, never upscales
  static ScaledDimensions calculateScaling(uint16_t origWidth, uint16_t origHeight, uint16_t maxWidth,
                                           uint16_t maxHeight);

  // Process image from EPUB to cached bitmap file
  // Returns path to cached file, or empty string on failure
  //
  // Parameters:
  //   epub - the EPUB file containing the image
  //   imageSrc - relative path to image within EPUB (e.g., "images/cover.jpg")
  //   cachePath - base cache directory for this chapter
  //   maxWidth - maximum display width (for scaling)
  //   maxHeight - maximum display height
  //
  // The cached file will be named img_<hash>.bin in cachePath
  static std::string processImage(Epub& epub, const std::string& imageSrc, const std::string& cachePath, int maxWidth,
                                   int maxHeight);

  // Check if there's enough memory to process an image of given dimensions
  static bool hasEnoughMemory(uint16_t width, uint16_t height, Format format);

  // Estimate memory required for decoding
  static size_t estimateMemoryRequired(uint16_t width, uint16_t height, Format format);
};
