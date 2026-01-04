/**
 * TxtSection.cpp
 *
 * Manages pagination of plain text files for CrossPoint Reader.
 */

#include "TxtSection.h"

#include <Epub/Page.h>
#include <Epub/ParsedText.h>
#include <GfxRenderer.h>
#include <SDCardManager.h>
#include <Serialization.h>

namespace {
constexpr uint8_t SECTION_FILE_VERSION = 1;
constexpr uint32_t HEADER_SIZE = sizeof(uint8_t) + sizeof(int) + sizeof(float) + sizeof(bool) + sizeof(uint8_t) +
                                 sizeof(uint16_t) + sizeof(uint16_t) + sizeof(uint16_t) + sizeof(uint32_t);
constexpr size_t READ_CHUNK_SIZE = 4096;
}  // namespace

uint32_t TxtSection::onPageComplete(std::unique_ptr<Page> page) {
  if (!file) {
    Serial.printf("[%lu] [TXS] File not open for writing page %d\n", millis(), pageCount);
    return 0;
  }

  const uint32_t position = file.position();
  if (!page->serialize(file)) {
    Serial.printf("[%lu] [TXS] Failed to serialize page %d\n", millis(), pageCount);
    return 0;
  }
  Serial.printf("[%lu] [TXS] Page %d processed\n", millis(), pageCount);

  pageCount++;
  return position;
}

void TxtSection::writeSectionFileHeader(const int fontId, const float lineCompression, const bool extraParagraphSpacing,
                                        const uint8_t paragraphAlignment, const uint16_t viewportWidth,
                                        const uint16_t viewportHeight) {
  if (!file) {
    Serial.printf("[%lu] [TXS] File not open for writing header\n", millis());
    return;
  }
  serialization::writePod(file, SECTION_FILE_VERSION);
  serialization::writePod(file, fontId);
  serialization::writePod(file, lineCompression);
  serialization::writePod(file, extraParagraphSpacing);
  serialization::writePod(file, paragraphAlignment);
  serialization::writePod(file, viewportWidth);
  serialization::writePod(file, viewportHeight);
  serialization::writePod(file, pageCount);
  serialization::writePod(file, static_cast<uint32_t>(0));  // Placeholder for LUT offset
}

bool TxtSection::loadSectionFile(const int fontId, const float lineCompression, const bool extraParagraphSpacing,
                                 const uint8_t paragraphAlignment, const uint16_t viewportWidth,
                                 const uint16_t viewportHeight) {
  if (!SdMan.openFileForRead("TXS", sectionFilePath, file)) {
    return false;
  }

  // Match parameters
  {
    uint8_t version;
    serialization::readPod(file, version);
    if (version != SECTION_FILE_VERSION) {
      file.close();
      Serial.printf("[%lu] [TXS] Deserialization failed: Unknown version %u\n", millis(), version);
      clearCache();
      return false;
    }

    int fileFontId;
    uint16_t fileViewportWidth, fileViewportHeight;
    float fileLineCompression;
    bool fileExtraParagraphSpacing;
    uint8_t fileParagraphAlignment;
    serialization::readPod(file, fileFontId);
    serialization::readPod(file, fileLineCompression);
    serialization::readPod(file, fileExtraParagraphSpacing);
    serialization::readPod(file, fileParagraphAlignment);
    serialization::readPod(file, fileViewportWidth);
    serialization::readPod(file, fileViewportHeight);

    if (fontId != fileFontId || lineCompression != fileLineCompression ||
        extraParagraphSpacing != fileExtraParagraphSpacing || paragraphAlignment != fileParagraphAlignment ||
        viewportWidth != fileViewportWidth || viewportHeight != fileViewportHeight) {
      file.close();
      Serial.printf("[%lu] [TXS] Deserialization failed: Parameters do not match\n", millis());
      clearCache();
      return false;
    }
  }

  serialization::readPod(file, pageCount);
  file.close();
  Serial.printf("[%lu] [TXS] Deserialization succeeded: %d pages\n", millis(), pageCount);
  return true;
}

bool TxtSection::clearCache() const {
  if (!SdMan.exists(sectionFilePath.c_str())) {
    Serial.printf("[%lu] [TXS] Cache does not exist, no action needed\n", millis());
    return true;
  }

  if (!SdMan.remove(sectionFilePath.c_str())) {
    Serial.printf("[%lu] [TXS] Failed to clear cache\n", millis());
    return false;
  }

  Serial.printf("[%lu] [TXS] Cache cleared successfully\n", millis());
  return true;
}

bool TxtSection::createSectionFile(const int fontId, const float lineCompression, const bool extraParagraphSpacing,
                                   const uint8_t paragraphAlignment, const uint16_t viewportWidth,
                                   const uint16_t viewportHeight, const std::function<void()>& progressSetupFn,
                                   const std::function<void(int)>& progressFn) {
  // Create cache directories
  {
    const auto sectionsDir = cachePath + "/sections";
    SdMan.mkdir(sectionsDir.c_str());
  }

  // Open source TXT file
  FsFile srcFile;
  if (!SdMan.openFileForRead("TXS", txtFilePath, srcFile)) {
    Serial.printf("[%lu] [TXS] Failed to open source file: %s\n", millis(), txtFilePath.c_str());
    return false;
  }

  const size_t fileSize = srcFile.size();
  Serial.printf("[%lu] [TXS] Processing TXT file: %s (%lu bytes)\n", millis(), txtFilePath.c_str(), fileSize);

  // Show progress for larger files
  if (progressSetupFn && fileSize >= 10 * 1024) {
    progressSetupFn();
  }

  // Open output section file
  if (!SdMan.openFileForWrite("TXS", sectionFilePath, file)) {
    srcFile.close();
    return false;
  }
  writeSectionFileHeader(fontId, lineCompression, extraParagraphSpacing, paragraphAlignment, viewportWidth,
                         viewportHeight);
  std::vector<uint32_t> lut;

  // Calculate line height
  const int lineHeight = static_cast<int>(renderer.getLineHeight(fontId) * lineCompression);
  const int paragraphSpacing = extraParagraphSpacing ? lineHeight : 0;

  // Current page state
  std::unique_ptr<Page> currentPage(new Page());
  int16_t currentPageNextY = 0;

  // Lambda to add a line to the current page
  auto addLineToPage = [&](std::shared_ptr<TextBlock> line) {
    // Check if line fits on current page
    if (currentPageNextY + lineHeight > viewportHeight && !currentPage->elements.empty()) {
      // Complete current page
      lut.emplace_back(onPageComplete(std::move(currentPage)));
      currentPage = std::unique_ptr<Page>(new Page());
      currentPageNextY = 0;
    }

    currentPage->elements.push_back(std::make_shared<PageLine>(std::move(line), 0, currentPageNextY));
    currentPageNextY += lineHeight;
  };

  // Read and process text in chunks
  char buffer[READ_CHUNK_SIZE + 1];
  std::string currentWord;
  std::unique_ptr<ParsedText> currentParagraph;
  size_t bytesRead = 0;
  bool wasNewline = false;
  int lastProgress = 0;

  // Determine text style based on alignment setting
  TextBlock::Style textStyle;
  switch (paragraphAlignment) {
    case 1:
      textStyle = TextBlock::LEFT_ALIGN;
      break;
    case 2:
      textStyle = TextBlock::CENTER_ALIGN;
      break;
    case 3:
      textStyle = TextBlock::RIGHT_ALIGN;
      break;
    default:
      textStyle = TextBlock::JUSTIFIED;
      break;
  }

  auto flushParagraph = [&]() {
    if (currentParagraph && !currentParagraph->isEmpty()) {
      currentParagraph->layoutAndExtractLines(renderer, fontId, viewportWidth, addLineToPage, true);
      // Add paragraph spacing
      if (paragraphSpacing > 0 && currentPageNextY + paragraphSpacing <= viewportHeight) {
        currentPageNextY += paragraphSpacing;
      }
    }
    currentParagraph.reset();
  };

  auto flushWord = [&]() {
    if (!currentWord.empty()) {
      if (!currentParagraph) {
        currentParagraph = std::unique_ptr<ParsedText>(new ParsedText(textStyle, extraParagraphSpacing));
      }
      currentParagraph->addWord(std::move(currentWord), EpdFontFamily::REGULAR);
      currentWord.clear();
    }
  };

  while (true) {
    int chunkSize = srcFile.read(buffer, READ_CHUNK_SIZE);
    if (chunkSize <= 0) break;

    buffer[chunkSize] = '\0';
    bytesRead += chunkSize;

    for (int i = 0; i < chunkSize; i++) {
      char c = buffer[i];

      if (c == '\r') {
        // Ignore carriage returns
        continue;
      }

      if (c == '\n') {
        flushWord();
        if (wasNewline) {
          // Double newline = paragraph break
          flushParagraph();
        }
        wasNewline = true;
      } else if (c == ' ' || c == '\t') {
        flushWord();
        wasNewline = false;
      } else {
        // Handle UTF-8 multi-byte sequences
        currentWord += c;
        wasNewline = false;
      }
    }

    // Update progress
    if (progressFn && fileSize > 0) {
      int progress = static_cast<int>(bytesRead * 100 / fileSize);
      if (progress > lastProgress) {
        progressFn(progress);
        lastProgress = progress;
      }
    }
  }

  // Flush remaining content
  flushWord();
  flushParagraph();

  // Complete final page if it has content
  if (!currentPage->elements.empty()) {
    lut.emplace_back(onPageComplete(std::move(currentPage)));
  }

  srcFile.close();

  // Write LUT
  const uint32_t lutOffset = file.position();
  bool hasFailedLutRecords = false;
  for (const uint32_t& pos : lut) {
    if (pos == 0) {
      hasFailedLutRecords = true;
      break;
    }
    serialization::writePod(file, pos);
  }

  if (hasFailedLutRecords) {
    Serial.printf("[%lu] [TXS] Failed to write LUT due to invalid page positions\n", millis());
    file.close();
    SdMan.remove(sectionFilePath.c_str());
    return false;
  }

  // Go back and write page count and LUT offset
  file.seek(HEADER_SIZE - sizeof(uint32_t) - sizeof(pageCount));
  serialization::writePod(file, pageCount);
  serialization::writePod(file, lutOffset);
  file.close();

  Serial.printf("[%lu] [TXS] Created section file with %d pages\n", millis(), pageCount);
  return true;
}

std::unique_ptr<Page> TxtSection::loadPageFromSectionFile() {
  if (!SdMan.openFileForRead("TXS", sectionFilePath, file)) {
    return nullptr;
  }

  file.seek(HEADER_SIZE - sizeof(uint32_t));
  uint32_t lutOffset;
  serialization::readPod(file, lutOffset);
  file.seek(lutOffset + sizeof(uint32_t) * currentPage);
  uint32_t pagePos;
  serialization::readPod(file, pagePos);
  file.seek(pagePos);

  auto page = Page::deserialize(file);
  file.close();
  return page;
}
