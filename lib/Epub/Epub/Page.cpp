#include "Page.h"

#include <GfxRenderer.h>
#include <HardwareSerial.h>
#include <Serialization.h>

constexpr uint8_t PAGE_FILE_VERSION = 4;  // Bumped from 3 for image support

void PageLine::render(GfxRenderer& renderer, const int fontId) { block->render(renderer, fontId, xPos, yPos); }

void PageLine::serialize(std::ostream& os) {
  serialization::writePod(os, xPos);
  serialization::writePod(os, yPos);

  // serialize TextBlock pointed to by PageLine
  block->serialize(os);
}

std::unique_ptr<PageLine> PageLine::deserialize(std::istream& is) {
  int16_t xPos;
  int16_t yPos;
  serialization::readPod(is, xPos);
  serialization::readPod(is, yPos);

  auto tb = TextBlock::deserialize(is);
  return std::unique_ptr<PageLine>(new PageLine(std::move(tb), xPos, yPos));
}

void PageImage::render(GfxRenderer& renderer, const int fontId) {
  (void)fontId;  // Images don't use fonts

  // Read cached bitmap from SD card
  FILE* f = fopen(cachedBitmapPath.c_str(), "rb");
  if (!f) {
    Serial.printf("[%lu] [IMG] Failed to open cached image: %s\n", millis(), cachedBitmapPath.c_str());
    return;
  }

  // Skip header (4 bytes: width + height, we already have them)
  fseek(f, 4, SEEK_SET);

  // Calculate buffer size
  const uint16_t bytesPerRow = (width + 7) / 8;
  const size_t dataSize = static_cast<size_t>(bytesPerRow) * height;

  // Allocate and read bitmap data
  auto* bitmap = static_cast<uint8_t*>(malloc(dataSize));
  if (!bitmap) {
    Serial.printf("[%lu] [IMG] Failed to allocate %u bytes for image\n", millis(), dataSize);
    fclose(f);
    return;
  }

  const size_t bytesRead = fread(bitmap, 1, dataSize, f);
  fclose(f);

  if (bytesRead != dataSize) {
    Serial.printf("[%lu] [IMG] Read %u bytes, expected %u\n", millis(), bytesRead, dataSize);
    free(bitmap);
    return;
  }

  // Render using existing drawImage
  renderer.drawImage(bitmap, xPos, yPos, width, height);

  free(bitmap);
}

void PageImage::serialize(std::ostream& os) {
  serialization::writePod(os, xPos);
  serialization::writePod(os, yPos);
  serialization::writePod(os, width);
  serialization::writePod(os, height);
  serialization::writeString(os, cachedBitmapPath);
}

std::unique_ptr<PageImage> PageImage::deserialize(std::istream& is) {
  int16_t xPos, yPos, w, h;
  std::string path;

  serialization::readPod(is, xPos);
  serialization::readPod(is, yPos);
  serialization::readPod(is, w);
  serialization::readPod(is, h);
  serialization::readString(is, path);

  return std::unique_ptr<PageImage>(new PageImage(std::move(path), w, h, xPos, yPos));
}

void Page::render(GfxRenderer& renderer, const int fontId) const {
  for (auto& element : elements) {
    element->render(renderer, fontId);
  }
}

void Page::serialize(std::ostream& os) const {
  serialization::writePod(os, PAGE_FILE_VERSION);

  const uint32_t count = elements.size();
  serialization::writePod(os, count);

  for (const auto& el : elements) {
    // Write element tag and serialize
    serialization::writePod(os, static_cast<uint8_t>(el->getTag()));
    el->serialize(os);
  }
}

std::unique_ptr<Page> Page::deserialize(std::istream& is) {
  uint8_t version;
  serialization::readPod(is, version);
  if (version != PAGE_FILE_VERSION) {
    Serial.printf("[%lu] [PGE] Deserialization failed: Unknown version %u\n", millis(), version);
    return nullptr;
  }

  auto page = std::unique_ptr<Page>(new Page());

  uint32_t count;
  serialization::readPod(is, count);

  for (uint32_t i = 0; i < count; i++) {
    uint8_t tag;
    serialization::readPod(is, tag);

    if (tag == TAG_PageLine) {
      auto pl = PageLine::deserialize(is);
      page->elements.push_back(std::move(pl));
    } else if (tag == TAG_PageImage) {
      auto pi = PageImage::deserialize(is);
      page->elements.push_back(std::move(pi));
    } else {
      Serial.printf("[%lu] [PGE] Deserialization failed: Unknown tag %u\n", millis(), tag);
      return nullptr;
    }
  }

  return page;
}
