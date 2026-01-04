/**
 * Txt.cpp
 *
 * Plain text file handler implementation
 */

#include "Txt.h"

#include <FsHelpers.h>
#include <SDCardManager.h>

bool Txt::load() {
  if (!SdMan.exists(filepath.c_str())) {
    Serial.printf("[%lu] [TXT] File does not exist: %s\n", millis(), filepath.c_str());
    return false;
  }

  // Get file size
  FsFile f;
  if (!SdMan.openFileForRead("TXT", filepath, f)) {
    Serial.printf("[%lu] [TXT] Failed to open file: %s\n", millis(), filepath.c_str());
    return false;
  }
  fileSize = f.size();
  f.close();

  // Extract title from filename (without path and extension)
  size_t lastSlash = filepath.find_last_of('/');
  size_t lastDot = filepath.find_last_of('.');
  if (lastSlash == std::string::npos) {
    lastSlash = 0;
  } else {
    lastSlash++;
  }
  if (lastDot == std::string::npos || lastDot < lastSlash) {
    lastDot = filepath.length();
  }
  title = filepath.substr(lastSlash, lastDot - lastSlash);

  Serial.printf("[%lu] [TXT] Loaded: %s (%lu bytes)\n", millis(), title.c_str(), fileSize);
  loaded = true;
  return true;
}

bool Txt::clearCache() const {
  const std::string progressPath = cachePath + "/progress.bin";
  const std::string sectionsDir = cachePath + "/sections";

  bool success = true;

  // Remove progress file
  if (SdMan.exists(progressPath.c_str())) {
    if (!SdMan.remove(progressPath.c_str())) {
      Serial.printf("[%lu] [TXT] Failed to remove progress file\n", millis());
      success = false;
    }
  }

  // Remove sections directory contents
  if (SdMan.exists(sectionsDir.c_str())) {
    FsFile dir;
    if (SdMan.openFileForRead("TXT", sectionsDir, dir) && dir.isDirectory()) {
      char name[64];
      for (FsFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
        entry.getName(name, sizeof(name));
        std::string entryPath = sectionsDir + "/" + name;
        entry.close();
        SdMan.remove(entryPath.c_str());
      }
      dir.close();
    }
    SdMan.rmdir(sectionsDir.c_str());
  }

  // Remove cache directory
  if (SdMan.exists(cachePath.c_str())) {
    SdMan.rmdir(cachePath.c_str());
  }

  return success;
}

void Txt::setupCacheDir() const {
  if (!SdMan.exists(cachePath.c_str())) {
    SdMan.mkdir(cachePath.c_str());
    Serial.printf("[%lu] [TXT] Created cache dir: %s\n", millis(), cachePath.c_str());
  }
}
