# Main_MiSTer Main Binary and Wiki Repo

This repo serves as the home for the MiSTer Main binaries and the Wiki.

For the purposes of getting google to crawl the wiki, here's a link to the (not for humans) [crawlable wiki](https://github-wiki-see.page/m/MiSTer-devel/Wiki_MiSTer/wiki)

If you're a human looking for the wiki, that's [here](https://github.com/MiSTer-devel/Wiki_MiSTer/wiki)

To compile this application, read more about that [here](https://mister-devel.github.io/MkDocs_MiSTer/developer/mistercompile/#general-prerequisites-for-arm-cross-compiling)

This version has been modified to add support for MiSTer Floppy, SCP and IPF support - see https://mister.robsmithdev.co.uk

---

## 2026-06-18 Updates

### 1. WSL2/Linux x86 Compatibility & Virtual Handshake Mocking
- **WSL Compilation & Execution (`make WSL=1`)**: Fixed core hardware memory accessing errors (Unable to open `/dev/mem` falling back to virtual mock memory) and allowed interactive execution inside WSL SDL2 window environment.
- **Handshake and Rendering Mocks**: Mocked hardware SPI handshake loops and correctly initialized OSD flags (`osd_is_visible = 1`) on boot under WSL.
- **Dynamic 3x4 Pixel Scaling**: Configured a dynamic 3x4 scaling stretch for the OSD pixel buffer overlay rendering to display menu text correctly inside the host graphic interface.
- **Key Event Forwarding**: Redirected keyboard events correctly to the OSD menu queue when keyboard inputs were intercepted by the SDL2 window wrapper under WSL.

### 2. Dynamic 8x8 Hangul Vowels/Consonants Combination Font Engine
- **Galmuri7 Porting**: Integrated the retro 8x8 Korean dot font (Galmuri7) database, including 19 onset consonants (6 variants), 21 nucleus vowels (2 variants), and 27 coda final consonants.
- **Dynamic 8-Bit Index Mapping**: Syllables are parsed from UTF-8 strings and dynamically mapped to unused extended ASCII slots `151` ~ `255` in the `charfont` table, maintaining string byte alignment and `strlen` layouts.
- **Caching Mechanism**: Dynamically updates the font ROM on-the-fly and automatically resets the slots when the menu is cleared (`OsdClear`) to prevent slot leaks.
- **OSD Translations**: Implemented an automated dictionary for prefix translations (e.g., `No files!` -> `파일 없음!`, `System Settings` -> `시스템 설정`).
- **WSL Terminal Printing**: Integrated dynamic UTF-8 reverse mapping to correctly print Korean characters within the mock terminal logging interface.
- **Signed Character Indexing Bugfix**: Fixed memory out-of-bounds crashes caused by sign-extension when querying `charfont` with character codes greater than 127.

---

## 2026-10-07 Updates

### 1. Launcher Performance & Korean Font Engine 2.0 (Zero Input Lag)
- **Elimination of Keyboard Input Lag**:
  - GDB profiling identified that `ScrollLongName` in `menu.cpp` invoked `translate_and_map` on every UI coroutine tick (tens of thousands of times per second), exhausting 100% of a Cortex-A9 CPU core and starving Linux `input_poll(0)` / `evdev` keyboard events.
  - Re-architected `ScrollText` to trigger Hangul translation strictly within timer expiration intervals (`CheckTimer`).
- **Zero-Allocation C-String Processing**:
  - Completely replaced `std::string` allocations and dynamic memory churn in `korean.cpp` with zero-allocation stack and static buffer processing.
  - Implemented an instant **Fast Path**: purely ASCII strings without dictionary prefix matches bypass all parsing and return the raw pointer in 0ns.
- **Pre-rendered Permanent Font Slots (Slots 151 ~ 248)**:
  - Extracted all 98 unique Korean syllables from the translation dictionary and pre-rendered them into permanent font ROM slots during startup.
  - Font bitmap generation during OSD browsing is now 0 calls.
  - `reset_korean_map()` now preserves permanent dictionary slots across `OsdClear()` calls, completely eliminating font rebuilding overhead when navigating menus.
- **Pre-compiled Single-Byte Translation Sequences**:
  - Dictionary translations (e.g. `System Settings` -> `시스템 설정`) are pre-compiled into mapped single-byte slot sequences during initialization, turning runtime translations into a single `memcpy` (a few nanoseconds).
- **11,172 Syllable O(1) Direct Lookup Table (LUT)**:
  - Replaced the 105-iteration linear slot search with a direct 1-clock `unicode_to_slot_lut[11172]` table for dynamic file names.
- **Menu Static Buffer Fix**:
  - Resolved an issue where repeated row rendering in `menu.cpp` using a shared static buffer caused duplicate first-row OSD displays when opening the core menu via F12.

### 2. ZMXDRIVE Hybrid Cartridge Slot Bridge Optimizations
- **Direct Low-Latency SPI Strobe Primitives**:
  - Implemented `fpga_spi_write16_fast` and `fpga_spi_read16_fast` directly over Cyclone V HPS GPO/GPI registers.
  - Eliminated redundant AXI read bus stalls on writes, cutting Z80 CPU WAIT release round-trip latency in half.
- **Expanded Adaptive Spin-Burst Polling**:
  - Increased consecutive burst transactions per poll from 64 to 256, maximizing sequential disk sector throughput without coroutine switching overhead.
- **10x Hardware Safety Timeout Extension (4.65ms -> 46.5ms)**:
  - Extended the timeout threshold in `zmx_bridge.sv` from 100,000 cycles to 1,000,000 cycles (~46.5ms at 21.48MHz), completely preventing premature `0xFF` (`RST 38h`) error returns and intermittent core resets during heavy host OS activity.
