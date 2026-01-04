/**
 * Txt.h
 *
 * Plain text file handler for CrossPoint Reader
 * Provides EPUB-like interface for TXT file handling
 */

#pragma once

#include <memory>
#include <string>

/**
 * TXT File Handler
 *
 * Handles plain text file loading and provides metadata.
 * Interface is designed to be similar to Epub/Xtc classes for easy integration.
 */
class Txt {
  std::string filepath;
  std::string cachePath;
  std::string title;
  size_t fileSize;
  bool loaded;

 public:
  explicit Txt(std::string filepath, const std::string& cacheDir)
      : filepath(std::move(filepath)), fileSize(0), loaded(false) {
    // Create cache key based on filepath (same as Epub/Xtc)
    cachePath = cacheDir + "/txt_" + std::to_string(std::hash<std::string>{}(this->filepath));
  }
  ~Txt() = default;

  /**
   * Load TXT file metadata
   * @return true on success
   */
  bool load();

  /**
   * Clear cached data
   * @return true on success
   */
  bool clearCache() const;

  /**
   * Setup cache directory
   */
  void setupCacheDir() const;

  // Path accessors
  const std::string& getCachePath() const { return cachePath; }
  const std::string& getPath() const { return filepath; }

  // Metadata
  const std::string& getTitle() const { return title; }
  size_t getFileSize() const { return fileSize; }

  // Check if file is loaded
  bool isLoaded() const { return loaded; }
};
