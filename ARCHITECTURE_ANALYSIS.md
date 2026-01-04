# CrossPoint Reader Architecture Analysis

**Analyzed By:** Claude Code (arch-review)
**Date:** 2026-01-04
**Codebase Version:** As of latest commit
**Target:** `/Users/bartosz/gt/crosspoint-reader/mayor/rig/`

---

## Executive Summary

CrossPoint Reader is an embedded C++ firmware for the Xteink X4 e-paper display reader, built using PlatformIO targeting the ESP32-C3 microcontroller. The architecture demonstrates **good embedded systems design** with appropriate patterns for constrained hardware (380KB RAM). The codebase uses an Activity-based UI pattern and aggressive caching to handle memory constraints.

**Overall Architecture Quality: 3.5/5**

The lower score compared to MISATO reflects:
1. No automated tests (critical gap)
2. Some tight coupling in the activity system
3. Limited abstraction in some areas

---

## 1. Component Inventory

### 1.1 Core Application Components

| Component | Location | Responsibility |
|-----------|----------|----------------|
| **main.cpp** | `src/main.cpp` | Application entry, font initialization, activity orchestration |
| **CrossPointSettings** | `src/CrossPointSettings.h/cpp` | User preferences (font, layout, orientation) - Singleton |
| **CrossPointState** | `src/CrossPointState.h/cpp` | Runtime state (current book) - Singleton |
| **WifiCredentialStore** | `src/WifiCredentialStore.h/cpp` | WiFi credential storage |

### 1.2 Activity System (UI Layer)

| Component | Location | Responsibility |
|-----------|----------|----------------|
| **Activity** | `src/activities/Activity.h` | Abstract base for all UI screens |
| **ActivityWithSubactivity** | `src/activities/ActivityWithSubactivity.h` | Composite pattern for nested activities |
| **HomeActivity** | `src/activities/home/HomeActivity.h` | Main menu screen |
| **ReaderActivity** | `src/activities/reader/ReaderActivity.h` | File format router |
| **EpubReaderActivity** | `src/activities/reader/EpubReaderActivity.h` | EPUB reading interface |
| **XtcReaderActivity** | `src/activities/reader/XtcReaderActivity.h` | XTC format reading interface |
| **FileSelectionActivity** | `src/activities/reader/FileSelectionActivity.h` | File browser |
| **SettingsActivity** | `src/activities/settings/SettingsActivity.h` | Settings menu |
| **BootActivity** | `src/activities/boot_sleep/BootActivity.h` | Boot screen |
| **SleepActivity** | `src/activities/boot_sleep/SleepActivity.h` | Sleep screen |
| **Chapter Selection Activities** | `src/activities/reader/*ChapterSelectionActivity.h` | Chapter navigation |
| **Utility Activities** | `src/activities/util/` | Keyboard, messages |
| **Network Activities** | `src/activities/network/` | WiFi, web server UI |

### 1.3 Open-X4 SDK (Hardware Abstraction Layer)

| Component | Location | Responsibility |
|-----------|----------|----------------|
| **EInkDisplay** | `open-x4-sdk/libs/display/EInkDisplay/` | E-paper display driver |
| **InputManager** | `open-x4-sdk/libs/hardware/InputManager/` | Button input handling |
| **SDCardManager** | `open-x4-sdk/libs/hardware/SDCardManager/` | SD card access |
| **BatteryMonitor** | `open-x4-sdk/libs/hardware/BatteryMonitor/` | Battery level monitoring |

### 1.4 Libraries

| Component | Location | Responsibility |
|-----------|----------|----------------|
| **Epub** | `lib/Epub/` | EPUB parsing and page layout |
| **Xtc** | `lib/Xtc/` | XTC format parsing |
| **GfxRenderer** | `lib/GfxRenderer/` | Graphics rendering abstraction |
| **EpdFont** | `lib/EpdFont/` | E-paper optimized fonts |
| **ZipFile** | `lib/ZipFile/` | ZIP extraction (for EPUB) |
| **miniz** | `lib/miniz/` | ZIP compression library |
| **expat** | `lib/expat/` | XML parsing library |
| **Serialization** | `lib/Serialization/` | Binary serialization utilities |
| **Utf8** | `lib/Utf8/` | UTF-8 text handling |
| **JpegToBmpConverter** | `lib/JpegToBmpConverter/` | JPEG image conversion |
| **picojpeg** | `lib/picojpeg/` | Lightweight JPEG decoder |
| **FsHelpers** | `lib/FsHelpers/` | Filesystem utilities |

### 1.5 Network Components

| Component | Location | Responsibility |
|-----------|----------|----------------|
| **CrossPointWebServer** | `src/network/CrossPointWebServer.h/cpp` | HTTP file upload server |
| **OtaUpdater** | `src/network/OtaUpdater.h/cpp` | Over-the-air firmware updates |

### 1.6 Rendering Components

| Component | Location | Responsibility |
|-----------|----------|----------------|
| **Bitmap** | `lib/GfxRenderer/Bitmap.h/cpp` | Bitmap image handling |
| **Page** | `lib/Epub/Epub/Page.h/cpp` | Rendered page representation |
| **TextBlock** | `lib/Epub/Epub/blocks/TextBlock.h/cpp` | Text layout block |

### 1.7 Component Boundaries

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                              APPLICATION LAYER                               │
│  ┌──────────────────────────────────────────────────────────────────────┐  │
│  │ main.cpp                                                              │  │
│  │ ├─ Activity Orchestration (enterNewActivity, exitActivity)           │  │
│  │ ├─ Font Registration (fontMap)                                        │  │
│  │ ├─ Navigation Callbacks (onGoHome, onGoToReader, etc.)               │  │
│  │ └─ Power Management (enterDeepSleep, verifyWakeupLongPress)          │  │
│  └──────────────────────────────────────────────────────────────────────┘  │
└─────────────────────────────────────────────────────────────────────────────┘
                                         │
┌─────────────────────────────────────────┼───────────────────────────────────┐
│                                UI LAYER │ (Activity System)                  │
│  ┌──────────────────────────────────────┴────────────────────────────────┐ │
│  │ Activity (abstract base)                                               │ │
│  │ ├─ onEnter(), onExit(), loop()                                        │ │
│  │ ├─ skipLoopDelay(), preventAutoSleep()                                │ │
│  │                                                                        │ │
│  │ ActivityWithSubactivity (composite)                                    │ │
│  │ ├─ Manages nested activity lifecycle                                  │ │
│  │                                                                        │ │
│  │ Concrete Activities:                                                   │ │
│  │ ├─ HomeActivity          ─┐                                           │ │
│  │ ├─ ReaderActivity        ─┤                                           │ │
│  │ ├─ EpubReaderActivity    ─┼─ Inherit from Activity                    │ │
│  │ ├─ SettingsActivity      ─┤                                           │ │
│  │ ├─ FileSelectionActivity ─┤                                           │ │
│  │ └─ NetworkActivities     ─┘                                           │ │
│  └───────────────────────────────────────────────────────────────────────┘ │
└─────────────────────────────────────────────────────────────────────────────┘
                                         │
┌─────────────────────────────────────────┼───────────────────────────────────┐
│                            DOMAIN LAYER │                                    │
│  ┌─────────────────────────┐   ┌────────┴────────┐   ┌──────────────────┐  │
│  │ Epub Library            │   │ Xtc Library      │   │ CrossPointSettings│ │
│  │ ├─ Epub (book model)    │   │ ├─ XtcParser     │   │ (Singleton)       │ │
│  │ ├─ Page, Section        │   │ └─ XtcTypes      │   │                   │ │
│  │ ├─ TextBlock            │   │                  │   │ CrossPointState   │ │
│  │ ├─ Parsers/             │   │                  │   │ (Singleton)       │ │
│  │ │  ├─ ContainerParser   │   │                  │   │                   │ │
│  │ │  ├─ ContentOpfParser  │   │                  │   │                   │ │
│  │ │  ├─ TocNcxParser      │   │                  │   │                   │ │
│  │ │  ├─ TocNavParser      │   │                  │   │                   │ │
│  │ │  └─ ChapterHtmlSlim   │   │                  │   │                   │ │
│  │ └─ BookMetadataCache    │   │                  │   │                   │ │
│  └─────────────────────────┘   └──────────────────┘   └──────────────────┘  │
└─────────────────────────────────────────────────────────────────────────────┘
                                         │
┌─────────────────────────────────────────┼───────────────────────────────────┐
│                         RENDERING LAYER │                                    │
│  ┌──────────────────────────────────────┴────────────────────────────────┐ │
│  │ GfxRenderer                                                            │ │
│  │ ├─ drawText(), drawRect(), drawLine(), drawImage()                    │ │
│  │ ├─ displayBuffer(), clearScreen(), invertScreen()                     │ │
│  │ ├─ Orientation handling (Portrait, Landscape, etc.)                   │ │
│  │ ├─ RenderMode (BW, GRAYSCALE_LSB, GRAYSCALE_MSB)                      │ │
│  │ └─ Font registration and rendering                                    │ │
│  └───────────────────────────────────────────────────────────────────────┘ │
│  ┌───────────────────────────┐   ┌───────────────────────────────────────┐ │
│  │ EpdFont                    │   │ Bitmap                                │ │
│  │ ├─ EpdFontData             │   │ ├─ BMP parsing                        │ │
│  │ └─ EpdFontFamily           │   │ └─ Pixel manipulation                 │ │
│  └───────────────────────────┘   └───────────────────────────────────────┘ │
└─────────────────────────────────────────────────────────────────────────────┘
                                         │
┌─────────────────────────────────────────┼───────────────────────────────────┐
│                        HARDWARE LAYER   │ (Open-X4 SDK)                      │
│  ┌───────────────────────┐   ┌──────────┴─────────┐   ┌─────────────────┐  │
│  │ EInkDisplay           │   │ InputManager        │   │ SDCardManager   │  │
│  │ ├─ SPI communication  │   │ ├─ ADC button read  │   │ ├─ File I/O     │  │
│  │ ├─ Framebuffer mgmt   │   │ ├─ Debouncing       │   │ └─ Caching      │  │
│  │ ├─ Refresh modes      │   │ └─ Event tracking   │   │                 │  │
│  │ └─ Grayscale support  │   │                     │   │ BatteryMonitor  │  │
│  └───────────────────────┘   │ MappedInputManager  │   │ ├─ ADC reading  │  │
│                              │ (Adapter pattern)   │   │ └─ Level calc   │  │
│                              └─────────────────────┘   └─────────────────┘  │
└─────────────────────────────────────────────────────────────────────────────┘
                                         │
                                         ▼
┌─────────────────────────────────────────────────────────────────────────────┐
│                           ESP32-C3 Hardware                                  │
│  SPI Bus │ GPIO │ ADC │ WiFi │ Flash │ PSRAM (if available)                │
└─────────────────────────────────────────────────────────────────────────────┘
```

---

## 2. Design Patterns

### 2.1 Patterns Identified

| Pattern | Location | Implementation Quality |
|---------|----------|----------------------|
| **Template Method** | `Activity::loop()` | Good |
| **Singleton** | `CrossPointSettings`, `CrossPointState` | Acceptable (embedded context) |
| **Composite** | `ActivityWithSubactivity` | Good |
| **Adapter** | `MappedInputManager` | Excellent |
| **Strategy** | `TextBlock::Style` | Basic |
| **Flyweight** | `EpdFont` (shared font data) | Good |
| **Builder** | `ChapterHtmlSlimParser` | Implicit |
| **Cache** | `BookMetadataCache`, SD card caching | Good |
| **State Machine** | Activity transitions | Implicit |

### 2.2 Pattern Details

#### 2.2.1 Template Method Pattern

**Location:** `src/activities/Activity.h`

```cpp
class Activity {
 public:
  virtual void onEnter() { /* default logging */ }
  virtual void onExit() { /* default logging */ }
  virtual void loop() {}  // Hook method - subclasses override
  virtual bool skipLoopDelay() { return false; }
  virtual bool preventAutoSleep() { return false; }
};
```

**Evaluation:** Good. Clean separation of lifecycle hooks and main loop.

#### 2.2.2 Adapter Pattern

**Location:** `src/MappedInputManager.h`

```cpp
class MappedInputManager {
  InputManager& inputManager;  // Adaptee

 public:
  enum class Button { Back, Confirm, Left, Right, Up, Down, Power, PageBack, PageForward };

  bool wasPressed(Button button) const;  // Adapts to hardware buttons
  Labels mapLabels(...) const;  // Layout-aware button labels
};
```

**Evaluation:** Excellent. Provides layout-aware input abstraction.

#### 2.2.3 Singleton Pattern

**Location:** `src/CrossPointSettings.h`

```cpp
class CrossPointSettings {
  static CrossPointSettings instance;
 public:
  static CrossPointSettings& getInstance();
  // Configuration methods...
};
```

**Evaluation:** Acceptable for embedded. Singletons are practical in constrained environments where dependency injection overhead isn't justified.

#### 2.2.4 Composite Pattern

**Location:** `src/activities/ActivityWithSubactivity.h`

```cpp
class ActivityWithSubactivity : public Activity {
  Activity* subActivity;
 public:
  void loop() override {
    if (subActivity) subActivity->loop();
    else /* own logic */;
  }
};
```

**Evaluation:** Good. Enables nested activity management.

#### 2.2.5 Caching Strategy

**Location:** `lib/Epub/Epub.h` and SD card `.crosspoint/` directory

```cpp
class Epub {
  void setupCacheDir();
  std::string getCachePath();
  // Chapters cached to .crosspoint/epub_<hash>/sections/
};
```

**Evaluation:** Good. Essential for 380KB RAM constraint. Aggressive SD card caching for parsed content.

### 2.3 Anti-Patterns Noted

| Anti-Pattern | Location | Severity | Description |
|--------------|----------|----------|-------------|
| **Global State** | `main.cpp` global variables | Medium | `einkDisplay`, `renderer`, `currentActivity` as globals |
| **God Object** | `main.cpp` | Medium | ~300 lines with all font setup and callbacks |
| **No Tests** | `test/` directory empty | High | Zero automated tests |
| **Magic Numbers** | Various | Low | ADC ranges, pin numbers without constants |
| **Tight Coupling** | Activity navigation | Medium | Activities directly call global navigation functions |

---

## 3. Interconnections

### 3.1 Dependency Map

```
main.cpp
├── Activity System (via global currentActivity)
│   ├── GfxRenderer (via reference)
│   ├── MappedInputManager (via reference)
│   └── Navigation callbacks (via function pointers/lambdas)
├── Hardware Layer
│   ├── EInkDisplay (global einkDisplay)
│   ├── InputManager (global inputManager)
│   ├── SDCardManager (singleton)
│   └── BatteryMonitor (singleton)
└── Configuration
    ├── CrossPointSettings::getInstance()
    └── CrossPointState::getInstance()

Epub Library
├── ZipFile (for EPUB extraction)
├── expat (XML parsing)
├── GfxRenderer (for page layout)
├── EpdFont (for text measurement)
└── Serialization (for cache persistence)

Activities
├── Activity (base class)
├── GfxRenderer& (constructor injected)
├── MappedInputManager& (constructor injected)
└── Global navigation functions (tight coupling)
```

### 3.2 Communication Patterns

| Pattern | Source | Target | Mechanism |
|---------|--------|--------|-----------|
| Activity→Renderer | Activities | GfxRenderer | Reference (good) |
| Activity→Input | Activities | MappedInputManager | Reference (good) |
| Activity→Navigation | Activities | main.cpp | Global functions (tight) |
| Activity→Settings | Activities | CrossPointSettings | Singleton (acceptable) |
| Epub→Cache | Epub library | SD Card | File I/O via FsHelpers |

### 3.3 Coupling Analysis

| Relationship | Coupling Type | Assessment |
|--------------|---------------|------------|
| Activity↔GfxRenderer | Loose (reference injection) | Good |
| Activity↔MappedInputManager | Loose (reference injection) | Good |
| Activity↔Navigation | Tight (global functions) | Needs improvement |
| Epub↔expat | Tight (direct dependency) | Acceptable (third-party) |
| Settings/State Singletons | Global coupling | Acceptable for embedded |

---

## 4. Test Coverage Analysis

### 4.1 Test Inventory

| Category | Count | Files |
|----------|-------|-------|
| **Unit Tests** | 0 | None |
| **Integration Tests** | 0 | None |
| **E2E Tests** | 0 | None |
| **Total** | 0 | None |

**Critical Gap:** The `test/` directory contains only a README placeholder.

### 4.2 Coverage by Component

| Component | Test Files | Coverage |
|-----------|------------|----------|
| Epub parsing | None | 0% |
| Page layout | None | 0% |
| Activity lifecycle | None | 0% |
| Settings persistence | None | 0% |
| Serialization | None | 0% |
| Input handling | None | 0% |

### 4.3 Testing Gaps

| Gap | Severity | Recommendation |
|-----|----------|----------------|
| **No tests at all** | Critical | Add PlatformIO native tests |
| EPUB parsing | High | Unit test parser edge cases |
| Serialization | High | Test binary format compatibility |
| Page layout | Medium | Test text wrapping edge cases |
| Settings persistence | Medium | Test save/load roundtrip |
| Activity transitions | Low | Integration test state machine |

### 4.4 Recommended Testing Strategy

```
test/
├── native/                    # PlatformIO native platform tests
│   ├── test_epub_parser/      # EPUB parsing without hardware
│   ├── test_serialization/    # Binary format tests
│   ├── test_text_layout/      # Page layout algorithms
│   └── test_utf8/             # UTF-8 handling
├── embedded/                  # On-device tests
│   └── test_display/          # Hardware integration
└── fixtures/
    ├── sample.epub
    └── malformed.epub
```

---

## 5. SOLID Analysis

### 5.1 Single Responsibility Principle (SRP)

**Score: 3/5**

| Component | Assessment |
|-----------|------------|
| `Activity` | Good - single responsibility: UI screen lifecycle |
| `Epub` | Good - EPUB book model |
| `GfxRenderer` | Good - graphics abstraction |
| `main.cpp` | **Violation**: Font setup + activity orchestration + callbacks + power management |
| `CrossPointSettings` | Good - configuration management |
| `ChapterHtmlSlimParser` | Medium - parsing + layout combined |

**Justification:** Most components follow SRP. The main.cpp file is overloaded with responsibilities.

### 5.2 Open/Closed Principle (OCP)

**Score: 3.5/5**

| Component | Assessment |
|-----------|------------|
| `Activity` | Good - extend via inheritance |
| `TextBlock::Style` | Good - new styles via enum |
| `EInkDisplay::RefreshMode` | Good - extensible |
| Parsers | Medium - new format requires new parser class |

**Justification:** The activity system is well-designed for extension. Adding new book formats requires new parser classes but doesn't modify existing ones.

### 5.3 Liskov Substitution Principle (LSP)

**Score: 4/5**

| Component | Assessment |
|-----------|------------|
| `Activity` subclasses | Good - all substitutable |
| `ActivityWithSubactivity` | Good - extends behavior correctly |
| Format readers | Good - `EpubReaderActivity`, `XtcReaderActivity` share interface |

**Justification:** No violations found. Activities are properly substitutable.

### 5.4 Interface Segregation Principle (ISP)

**Score: 2.5/5**

| Component | Assessment |
|-----------|------------|
| `Activity` | Medium - 5 virtual methods, some activities don't need all |
| `GfxRenderer` | **Violation**: 30+ methods in single class |
| `Epub` | Medium - large interface |
| No explicit interfaces/protocols | **Gap** |

**Justification:** C++ codebase lacks explicit interfaces (abstract classes). Some classes have large APIs that could be split.

### 5.5 Dependency Inversion Principle (DIP)

**Score: 2.5/5**

| Component | Assessment |
|-----------|------------|
| Activities → GfxRenderer | Good - injected via constructor |
| Activities → MappedInputManager | Good - injected via constructor |
| Activities → Navigation | **Violation** - global function dependencies |
| Singletons | Medium - acceptable for embedded but reduces testability |

**Justification:** Constructor injection for renderer/input is good. Navigation via global functions violates DIP and makes testing difficult.

### 5.6 SOLID Summary

| Principle | Score | Notes |
|-----------|-------|-------|
| SRP | 3/5 | main.cpp overloaded |
| OCP | 3.5/5 | Good extension points |
| LSP | 4/5 | No violations |
| ISP | 2.5/5 | Large interfaces, no explicit protocols |
| DIP | 2.5/5 | Global navigation dependencies |
| **Overall** | **3.1/5** | Moderate SOLID adherence |

---

## 6. OOP Analysis

### 6.1 Encapsulation

**Score: 3.5/5**

| Aspect | Assessment |
|--------|------------|
| Private fields | Good - most fields protected/private |
| Getters/setters | Good - `CrossPointSettings` uses accessors |
| Global variables | **Issue** - main.cpp exposes too much globally |
| Hardware access | Encapsulated via SDK classes |

### 6.2 Inheritance

**Score: 3.5/5**

| Aspect | Assessment |
|--------|------------|
| Depth | Shallow (max 3 levels) - Good |
| Width | Moderate - 10+ activity types |
| Virtual methods | Appropriate use in Activity |
| Multiple inheritance | Not used - Good |

**Hierarchy:**
```
Activity
├── HomeActivity
├── BootActivity
├── SleepActivity
├── SettingsActivity
├── ActivityWithSubactivity
│   ├── ReaderActivity
│   │   ├─ EpubReaderActivity
│   │   └─ XtcReaderActivity
│   └── FileSelectionActivity
└── Network/Util Activities
```

### 6.3 Polymorphism

**Score: 3/5**

| Aspect | Assessment |
|--------|------------|
| Virtual dispatch | Used for Activity methods |
| Runtime polymorphism | Activity switching via base pointer |
| Template polymorphism | Limited use |
| No explicit interfaces | Reduces flexibility |

### 6.4 Abstraction

**Score: 3/5**

| Aspect | Assessment |
|--------|------------|
| Activity abstraction | Good - clean lifecycle |
| Hardware abstraction | Good - via SDK |
| Missing abstractions | Book format interface, parser interface |

### 6.5 OOP Summary

| Principle | Score | Notes |
|-----------|-------|-------|
| Encapsulation | 3.5/5 | Good except globals |
| Inheritance | 3.5/5 | Clean hierarchy |
| Polymorphism | 3/5 | Limited interface use |
| Abstraction | 3/5 | Some missing abstractions |
| **Overall** | **3.3/5** | Decent OOP fundamentals |

---

## 7. Recommendations

### 7.1 Critical Priority (Testing Gap)

#### 7.1.1 Add Automated Tests

**Current State:** Zero tests.

**Recommendation:** Add PlatformIO native tests for non-hardware code.

```ini
; platformio.ini addition
[env:native]
platform = native
test_framework = unity
build_flags = -std=c++17
```

```cpp
// test/native/test_serialization/test_main.cpp
#include <unity.h>
#include "Serialization.h"

void test_writePod_readPod_roundtrip() {
    // Test binary serialization
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_writePod_readPod_roundtrip);
    return UNITY_END();
}
```

**Impact:** Critical
**Effort:** High
**Risk:** Low

### 7.2 High Priority (Architecture)

#### 7.2.1 Extract Navigation from main.cpp

**Current State:** Global functions like `onGoHome()`, `onGoToReader()` in main.cpp.

**Recommendation:** Create a `NavigationController` class.

```cpp
class NavigationController {
 public:
  using EnterActivityFn = std::function<void(std::unique_ptr<Activity>)>;
  using ExitActivityFn = std::function<void()>;

  void goHome();
  void goToReader(const std::string& bookPath);
  void goToSettings();
  // ...
};
```

**Impact:** High
**Effort:** Medium
**Risk:** Medium

#### 7.2.2 Define Abstract Interfaces

**Current State:** No explicit interfaces for parsers, readers.

**Recommendation:**

```cpp
class IBookParser {
 public:
  virtual ~IBookParser() = default;
  virtual bool parse(const std::string& path) = 0;
  virtual std::string getTitle() const = 0;
  virtual std::string getAuthor() const = 0;
  virtual size_t getChapterCount() const = 0;
};

class EpubParser : public IBookParser { /* ... */ };
class XtcParser : public IBookParser { /* ... */ };
```

**Impact:** Medium
**Effort:** Medium
**Risk:** Low

### 7.3 Medium Priority (Maintainability)

#### 7.3.1 Refactor main.cpp

**Current State:** ~300 lines with font setup, callbacks, and orchestration.

**Recommendation:**
```
src/
├── main.cpp              # Minimal entry point
├── FontRegistry.cpp      # Font initialization
├── NavigationController.cpp
└── PowerManager.cpp
```

**Impact:** Medium
**Effort:** Low
**Risk:** Low

#### 7.3.2 Split GfxRenderer

**Current State:** 30+ methods in single class.

**Recommendation:**
```cpp
class TextRenderer { /* text-specific methods */ };
class ShapeRenderer { /* rect, line, etc. */ };
class ImageRenderer { /* bitmap, image loading */ };
class GfxRenderer : public TextRenderer, ShapeRenderer, ImageRenderer { /* facade */ };
```

Or use composition instead of inheritance.

**Impact:** Medium
**Effort:** Medium
**Risk:** Low

### 7.4 Low Priority (Polish)

#### 7.4.1 Add Hardware Constants Header

**Current State:** Magic numbers in InputManager.

**Recommendation:**
```cpp
// hardware_config.h
namespace HardwareConfig {
  constexpr int BUTTON_ADC_PIN_1 = 4;
  constexpr int POWER_BUTTON_PIN = 9;
  // ...
}
```

**Impact:** Low
**Effort:** Low
**Risk:** None

#### 7.4.2 Document Cache Format

**Current State:** Binary cache format undocumented.

**Recommendation:** Add version header to cache files, document format in `docs/file-formats.md`.

**Impact:** Low
**Effort:** Low
**Risk:** None

### 7.5 Recommended Refactoring Approach

1. **Phase 1 (Foundation):**
   - Add PlatformIO native test framework
   - Write tests for Serialization, Utf8, basic Epub parsing
   - Extract NavigationController from main.cpp

2. **Phase 2 (Architecture):**
   - Define IBookParser interface
   - Refactor main.cpp into focused modules
   - Add CI pipeline with tests

3. **Phase 3 (Quality):**
   - Add hardware constants header
   - Split GfxRenderer if needed
   - Improve documentation

---

## 8. Conclusion

CrossPoint Reader demonstrates **solid embedded systems architecture** appropriate for ESP32-C3 constraints. The Activity-based UI pattern is well-implemented, and hardware abstraction via the Open-X4 SDK is clean.

**Strengths:**
- Clean Activity lifecycle pattern
- Excellent MappedInputManager adapter
- Appropriate caching strategy for RAM constraints
- Good hardware abstraction layer
- Modular library organization

**Critical Areas for Improvement:**
- **Zero automated tests** - highest priority
- Global state in main.cpp
- Missing explicit interfaces for parsers
- Tight coupling in navigation

**Overall Assessment:** The architecture is functional and appropriate for an embedded project, but the complete lack of tests is a significant technical debt. The recommendations focus on testability improvements and reducing coupling.

---

*Analysis completed by arch-review worker*
*CrossPoint Reader Firmware*
