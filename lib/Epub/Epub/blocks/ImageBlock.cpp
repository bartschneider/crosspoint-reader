#include "ImageBlock.h"

#include <Epub.h>
#include <GfxRenderer.h>
#include <HardwareSerial.h>

void ImageBlock::layout(GfxRenderer& renderer) {
  // Layout is handled during process() since we need EPUB access
  (void)renderer;
}

bool ImageBlock::process(Epub& epub, const std::string& chapterCachePath, GfxRenderer& renderer, int maxWidth,
                         int maxHeight) {
  if (imageSrc.empty()) {
    return false;
  }

  // TODO: Implement in Phase 2/3 with actual decoders
  // For now, log and skip
  Serial.printf("[%lu] [IMG] Image processing not yet implemented: %s\n", millis(), imageSrc.c_str());

  (void)epub;
  (void)chapterCachePath;
  (void)renderer;
  (void)maxWidth;
  (void)maxHeight;

  processed = false;
  return false;
}
