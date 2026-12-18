# Majin Recompile v0.1.0-alpha.5

This community alpha brings the North American USA revision and the European PAL revision together in one Windows x64 launcher.

## Highlights

- PAL and USA disc import with automatic edition detection. The supported revisions are PAL Media ID `67BD87EF`, version `0.0.0.3`, and USA Media ID `76FDB642`, version `0.0.0.2`.
- Experimental AMD FSR 3.1 and Intel XeSS-SR temporal upscaling at 1080p and 1440p output, available for both editions. Upscaling selects 720p internal resolution and RTV Compatibility.
- Press F11 to access in-game settings, including switching between FSR, XeSS and Off during compatible gameplay without restarting.
- Optional 60 FPS mode retained in both editions. Windowed mode displays an FPS counter in the title bar.
- Nine launcher and F11 interface languages, with separate game-language selection. PAL offers eight game languages, including fully voiced Portuguese (Portugal). USA offers English, Spanish and French.
- Improved tutorial panel composition, with the USA tutorial fix validated with FSR, XeSS and upscaling disabled.
- Existing SDL gamepad support, keyboard/mouse controls and optional local performance diagnostics.

## Getting started

1. Extract the complete Windows x64 ZIP into a writable folder on an SSD.
2. Open **Majin FK Launcher.exe** and choose **Import ISO** to supply your own supported Xbox 360 disc image. Use **Browse** if you already have extracted game data.
3. Choose your settings and press **Play**. Start with Original frame rate if your hardware struggles to sustain the experimental 60 FPS mode.

For existing saves, copy the appropriate `private/runtime/user` (PAL) or `private/runtime/usa/user` (USA) folder from the old installation into the new one. Keep a backup. The two editions use separate save and cache locations. Cross-edition save compatibility is unverified.

Both editions and their upscalers were tested by the owner on Intel Arc B580. Performance depends on scene, hardware and driver. Some menus and cutscenes temporarily use the regular presentation path, and occasional shader-compilation stutter remains possible. Full campaign and broader AMD/NVIDIA validation remain pending. Linux/Vulkan and DLC support remain future work.

Thanks to Kelvyn Zucco and [Majistic Recomp v0.1.5](https://github.com/kelvynzucco/majistic-recomp/releases/tag/v0.1.5), ReXGlue, ReIGlue, Xenia, and their contributors. Majin Recompile is developed by GM-0856 with extensive OpenAI Codex assistance and community feedback.

The launcher requires your own legally acquired game data. See the project license, third-party notices and source availability information in the source archive.

---

# Majin Recompile v0.1.0-alpha.4

Under **Rendering path**, choose **RTV Compatibility (test)** if Default loses the image. Default and ROV Compatibility remain available. Each path has a separate shader cache and shares the same save location within the installation.

On Intel Arc B580, forced RTV lost the image after loading in two runs. Both runs with the two SDK draw-extent settings enabled displayed the title. A follow-up on the same GPU with a Sony TV ran for about 10 minutes over two sessions, loaded Wana Mu’bi Fortress, showed gameplay and combat during spot checks, and exited normally. At native 720p in the optional 60 FPS mode, the observed in-game portion of the second run averaged 59.3 FPS, with a 17.9 ms 95th-percentile frame interval. This includes idle time and movement. Menu-edge stretching and occasional frame-time spikes remain.

The native binaries match Alpha.3. This Windows package requires the supported European/PAL disc revision. This update has yet to be tested on the GTX 1650, RTX 5060 Ti and RX 580 configurations reported by players. If the image disappears, compare Default and RTV Compatibility in the same scene, then export a ZIP from **Diagnostics & Privacy**. Hardware details are optional.

Thanks to [Majistic Recomp](https://github.com/kelvynzucco/majistic-recomp/blob/v0.1.5/patches/rexglue-0.10.0/d3d12-gpu-and-ui-optimizations.patch) for identifying the draw-extent settings.

---

# Majin Recompile v0.1.0-alpha.3

Public source publication: the independent repository at GM-0856/majin-recompile
contains a fresh audited snapshot and only the current Alpha.3 downloads. The
private development history and previous downloads are not transferred. Native
executables and current artwork are unchanged; repository links, documentation
and package/source-snapshot metadata are refreshed. See PUBLICATION.md.


October 25, 2026 â€” launcher artwork refresh. The current background is the
owner-supplied scenery-only ruins image, replacing the previous replacement
background with characters. The logo and M icon are retained.

Game/GPU/audio and native launcher binaries are byte-identical to Alpha.2.
Original remains default and 60 FPS stays opt-in/experimental. Existing controller,
keyboard, performance, graphics and security limitations still apply. Matching
Windows/source ZIPs and SHA-256 files identify this visual revision.

The source companion retains the Alpha.2 exclusion of optional prebuilt test/
example tools. Repository visibility and historical-artwork review are unchanged.

---

# Majin Recompile v0.1.0-alpha.2

Windows x64 / Direct3D 12 experimental community Alpha, prepared October 25,
2026. This is an unofficial project. **Original remains the default; 60 FPS
is an opt-in test mode, not a universal or full-campaign stability guarantee.**

**Tested input: European/PAL Xbox 360**, Title ID `4E4D0816`, Media ID
`67BD87EF`, version `0.0.0.3`, supported `default.xex` SHA-256
`660CAE389F0A45100739F935472437D282B2568FCFC2C60FC5A9B2B7B48CE1EC`.
**American/USA and Japanese editions have not been tested.**

## Changes since alpha.1

- Optional **60 FPS (test)** mode with a 60 guest-swap/s cap, 120 Hz guest vblank
  and a correction to the title screen's frame-counted idle timer. Engine/audio
  clocks and prerecorded movies are preserved. VSync On/Off remain selectable;
  the cap stays active either way in the 60 mode. See [FPS_60.md](FPS_60.md).
- **Shift running**, with E interaction, Tab map and Enter pause retained.
  Shift combinations preserve movement/jump/attack/commands. Original Xbox
  prompts remain in-game; keyboard glyphs and remapping are future work.
- Local frame CSV/frametime summaries, bounded texture-warning statistics and
  a **Diagnostics / privacy** panel. Extra hardware details require opt-in.
- Decorated window mode with minimize/maximize/close, monitor-work-area fitting
  and a guest FPS counter in the title bar only in windowed mode.
- Audited ISO/XEX extraction bounds, argument handling, DLL lookup policies and
  removal of the automatic original-code dump from project startup.
- Replacement launcher background, logo and M icon. The README now includes
  the project logo, controller status and controller/keyboard tables.

The default controller path is SDL3, with an optional SDK XInput backend.
An **8BitDo Ultimate 2 Wireless** was owner-tested. PS4/PS5 gamepad families
exist in SDL, but they **have not been play-tested in this project**. See
[CONTROLLERS.md](CONTROLLERS.md) for precise status and mapping references.

## Measured scope

| Configuration | Observed result |
| --- | --- |
| Arc B580, Default, 1x/720p, 60 mode, VSync On | About 7 minutes, 57.96 FPS overall including loading/pauses; one-second FPS median 59.99. Save completion and normal exit confirmed. |
| Arc B580, Default, 2x/1440p selected, 60 mode, VSync On | About 14 minutes; 49.37 FPS overall, periods near 60 and lower portions around 40â€“50. No recorded fatal error; **not constant 60 FPS at 1440p**. |
| Ryzen 5 5500U, ROV, native scale, Original, VSync Off | Previous/candidate comparison both around 19 FPS in slow portions. An earlier enabled-60 run also did not sustain 60. |

The comparison did not show a large new slowdown in Original, but is not a
controlled CPU/GPU benchmark or proof of absolute equivalence. Metrics count
guest swap intervals rather than GPU execution or unique displayed frames.
Private observer and standalone helper tests are distinguished from owner
production play-tests in the build evidence and [PLAYTEST_VALIDATION.md](PLAYTEST_VALIDATION.md).

## Install and update

1. Extract **Majin-Recompile-v0.1.0-alpha.2-Windows-x64.zip** completely to a
   short, writable local SSD folder, such as `C:\Games\Majin`.
2. Open **Majin FK Launcher.exe**; no manual terminal command is needed.
3. Import your own supported uncompressed ISO, or Browse to extracted data.
4. Start with native 720p / Original / Default. Use ROV when needed for image
   compatibility. Select **60 FPS (test)** to try the timing option.
5. Back up `private/runtime/user` before replacing another installation. This
   portable Alpha has no automatic migration or installer/uninstaller.

If required, install the Microsoft Visual C++ x64 runtime. Your own ISO, game
data, DLC, saves, settings and shader caches are **not** bundled. A private USB
test kit is not a redistributable download. The replacement visual assets are
documented separately from the GPL code license.

## Known issues and remaining validation

- Menu-edge stretching, noisy rain/particles and shader stutters remain.
- Default can lose the image on some integrated GPUs; ROV can help but costs
  performance. ROV is a compatibility option, not a low-end speed preset.
- Some notebook cutscenes showed A/V/legend drift and perceived input latency.
  Full cinematic timing and full-campaign compatibility remain unverified.
- 2x/1440p is experimental: draw scaling can report an unscaled 1280x720
  resolve/swap source. It is not proof of native 1440p through every stage.
- Internal 1080p is unsupported; 4K, all controller models/actions, Linux/Vulkan
  and DLC import remain unvalidated or unimplemented.
- Earlier cache startup crashes and deep paths remain documented; short paths
  are a precaution, not a proven universal fix.
- No multi-hour whole-game AddressSanitizer run or hostile-input sandbox
  guarantee is claimed. See [SECURITY_AUDIT.md](SECURITY_AUDIT.md).

## Diagnostics, source and attribution

After closing the game, **Collect Diagnostics.cmd** creates a local ZIP in
`reports`. It excludes ISO/game data/saves/cache contents and does not upload.
The active GPU is in runtime logs; extra hardware details are opt-in. Review
the export before sharing it.

The matching **Sources.zip** includes project source, the corresponding patched
SDK and pinned dependencies; GitHub's automatic source archives contain the
project only. `SHA256SUMS.txt` records supplied asset hashes. Executables are
unsigned. Project code is **GPL-3.0-only**, with upstream notices preserved.

Development involved extensive **ChatGPT / OpenAI Codex** assistance, guided
and play-tested by the project owner. See [AI_USAGE.md](AI_USAGE.md),
[COPYRIGHT.md](COPYRIGHT.md) and [THIRD_PARTY.md](THIRD_PARTY.md).

## Repository/publication status

This update is being prepared in the existing private repository. The previous
Alpha and historical commits contain the old launcher artwork. Current Alpha.2
inputs use the replacements; this does not remove historical copies. Review
the audit's publication section before changing repository visibility. Preparing
this version is not a claim that the old history received legal clearance.
