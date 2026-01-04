/**
 * TxtSection.h
 *
 * Manages pagination of plain text files for CrossPoint Reader.
 * Similar to Section class but handles plain text instead of HTML.
 */

#pragma once

#include <SdFat.h>

#include <functional>
#include <memory>
#include <string>

class Page;
class GfxRenderer;

class TxtSection {
  std::string txtFilePath;
  std::string cachePath;
  GfxRenderer& renderer;
  std::string sectionFilePath;
  FsFile file;

  void writeSectionFileHeader(int fontId, float lineCompression, bool extraParagraphSpacing, uint8_t paragraphAlignment,
                              uint16_t viewportWidth, uint16_t viewportHeight);
  uint32_t onPageComplete(std::unique_ptr<Page> page);

 public:
  uint16_t pageCount = 0;
  int currentPage = 0;

  explicit TxtSection(const std::string& txtFilePath, const std::string& cachePath, GfxRenderer& renderer)
      : txtFilePath(txtFilePath),
        cachePath(cachePath),
        renderer(renderer),
        sectionFilePath(cachePath + "/sections/0.bin") {}
  ~TxtSection() = default;

  bool loadSectionFile(int fontId, float lineCompression, bool extraParagraphSpacing, uint8_t paragraphAlignment,
                       uint16_t viewportWidth, uint16_t viewportHeight);
  bool clearCache() const;
  bool createSectionFile(int fontId, float lineCompression, bool extraParagraphSpacing, uint8_t paragraphAlignment,
                         uint16_t viewportWidth, uint16_t viewportHeight,
                         const std::function<void()>& progressSetupFn = nullptr,
                         const std::function<void(int)>& progressFn = nullptr);
  std::unique_ptr<Page> loadPageFromSectionFile();
};
