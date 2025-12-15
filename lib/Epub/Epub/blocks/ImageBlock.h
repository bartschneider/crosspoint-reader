#pragma once
#include "Block.h"

#include <cstdint>
#include <string>

class Epub;
class GfxRenderer;

class ImageBlock : public Block {
  std::string imageSrc;          // Relative path within EPUB (e.g., "images/cover.jpg")
  std::string cachedBitmapPath;  // Path to cached 1-bit bitmap on SD
  int16_t displayWidth = 0;      // Scaled width for display
  int16_t displayHeight = 0;     // Scaled height for display
  int16_t originalWidth = 0;     // Original image dimensions
  int16_t originalHeight = 0;
  bool processed = false;

 public:
  explicit ImageBlock(std::string src) : imageSrc(std::move(src)) {}

  BlockType getType() override { return IMAGE_BLOCK; }
  bool isEmpty() override { return imageSrc.empty(); }
  void layout(GfxRenderer& renderer) override;

  // Process image: decode and cache to SD card
  // Returns true if successful, false if image should be skipped
  bool process(Epub& epub, const std::string& chapterCachePath, GfxRenderer& renderer, int maxWidth, int maxHeight);

  const std::string& getImageSrc() const { return imageSrc; }
  const std::string& getCachedPath() const { return cachedBitmapPath; }
  int16_t getDisplayWidth() const { return displayWidth; }
  int16_t getDisplayHeight() const { return displayHeight; }
  bool isProcessed() const { return processed; }
};
