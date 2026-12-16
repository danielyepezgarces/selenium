# Selenium Browser

<p align="center">
  <img src="./logos/selenium_banner.png" alt="Selenium Browser" width="600">
</p>

**Selenium Browser** is a Chromium-based web browser (forked from [Thorium](https://github.com/Alex313031/thorium)) that tracks Chromium's upstream `main` (tip-of-tree) branch, optimized for Windows x64 with **AVX2**, **ThinLTO**, and **PGO**, featuring custom branding, extended media codec support, and a lightweight native auto-updater.

> [!NOTE]
> **Selenium Browser** is not affiliated with and should not be confused with [selenium.dev](https://www.selenium.dev/) (the browser automation framework).

---

## Recent Changes & Features

- **Lightweight Native Auto-Updater (Omaha-free):**
  - Automatic background update checks (45s after launch and every 4 hours) plus manual checks via `chrome://settings/help`.
  - Secure download with **SHA-256** verification (CNG `BCrypt`), PE header validation, and coordination mutex (`Local\SeleniumBrowserUpdaterMutex`).
  - **Atomic executable swap & instant relaunch:** renames `selenium.exe` / `new_selenium.exe` in-process with retries against transient Windows Defender locks, synchronizes parent process exit (`wait_for_parent`) to prevent `ProcessSingleton` collisions, and triggers the native **Update / Relaunch** toolbar chip.
- **Stability & Web Compatibility:**
  - Fixed parallel download crash (`DownloadFileImpl::AddInputStream` duplicate stream offsets).
  - Hardened `Sec-CH-UA` / `Sec-CH-UA-Full-Version-List` Client Hints (`"Google Chrome"` brand metadata even on first-visit / custom-UA / extension DNR requests) and suppressed Chrome Web Store & OneGoogleBar promo callouts so Google sites never display "Switch to Chrome" or "Install Chrome" banners.
  - Enabled compact pinned tabs (`merge-pinned-tabs`) by default.
  - Cleaned up incompatible Rust target-feature flags in `compiler_opt.gni` for clean M161+ builds.
- **Privacy, Codecs & Extensions:**
  - Built-in HEVC/H.265, AC-3/E-AC-3, and MPEG-2 codec support, with parallel downloading enabled by default.
  - Manifest V2 extension support, increased DNR limits, and a quick extension toggle menu.
  - Telemetry, Privacy Sandbox, and unwanted startup prompts disabled by default.

---

## Building & Publishing

1. **Apply overlays, logos, and branding:**
   ```powershell
   python S:\thorium\setup.py --avx2 --chromium-src S:\src\chromium\src --thorium-root S:\thorium
   python S:\thorium\apply_selenium_logos.py
   python S:\thorium\apply_selenium_branding.py
   ```

2. **Generate and compile (`chrome` and `mini_installer`):**
   ```powershell
   cd S:\src\chromium\src
   gn gen out\thorium
   autoninja -C out\thorium -j 8 -k 0 chrome mini_installer
   ```

3. **Sign and publish release (`server_release/`):**
   ```powershell
   python S:\thorium\publish_release.py
   ```

---

## Credits

Based on [Thorium](https://github.com/Alex313031/thorium) by [@Alex313031](https://github.com/Alex313031/) and the Chromium project.
See [PATCHES.md](./docs/PATCHES.md) and [`patch_scripts/series/series`](./patch_scripts/series/series) for patch details.
