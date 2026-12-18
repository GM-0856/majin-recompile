# Disc image import

The launcher accepts an extracted game folder (Browse) or a single uncompressed Xbox 360 disc image (Import ISO). Images are inspected before import. No mounting, administrator access or external extractor is required.

The launcher identifies two disc revisions under Xbox 360 Title ID `4E4D0816`.

| Edition | Media ID | Version | Executable SHA-256 |
| --- | --- | --- | --- |
| Europe / PAL | `67BD87EF` | `0.0.0.3` | `660CAE389F0A45100739F935472437D282B2568FCFC2C60FC5A9B2B7B48CE1EC` |
| North America / USA | `76FDB642` | `0.0.0.2` | `291F89E26C83B48E0211AFDCB577A6AEBF4D2479DAC50055AD48C86856BA4C2C` |

Alpha 5 includes the validated PAL and USA runtimes in the same package. Modified executables, PS3 images, compressed archives, split images, DLC containers and other revisions are outside the scope of this importer.

The identity dialog shows the executable region permission mask, not a guaranteed retail edition or language list. A region-free/multi-region executable must not be labeled as a unique European, American or Japanese release. Each additional executable revision needs independent recompile compatibility work and testing. No source/provenance claim is made from a filename or metadata. Use your own disc dump; game files are not distributed by this project.

For local runtime integration, the launcher expects the USA build under `prototype-usa/out/build/win-amd64-release` or `win-amd64-debug`. Its `edition-runtime.json` requires `Schema` equal to `1`, `Edition` equal to `USA`, `DiscSha256` equal to the USA executable hash above, and a `Binaries` object mapping runtime filenames to their SHA-256 hashes. The Release files are `majin.exe`, `rexruntime.dll` and `rexgpu-xenos.dll`. Debug uses `majin.exe`, `rexruntimed.dll`, `rexgpu-xenosd.dll` and `TracyClientd.dll`. The manifest checks file integrity. Original and experimental 60 FPS modes are available for both editions.

## Import behavior

- Validates filesystem bounds, directory structure and Windows-safe output paths; rejects duplicate paths and malformed/truncated file extents.
- Checks executable identity/hash and presence of the main asset directories before extraction. This is not full original-disc integrity certification.
- Checks free space (payload plus 256 MB reserve).
- Copies into a new `private/imports/incomplete-<id>` directory, validates the extracted game, then renames it and saves the selected path. The original ISO is read-only. Existing installations are never overwritten.
- PAL saves remain in `private/runtime/user`. USA uses `private/runtime/usa/user` and separate caches and metadata. Cross-edition save compatibility remains unverified. Import does not start the game.
- On failure, previous configuration remains selected; incomplete files are retained for inspection/manual removal. No automatic resume or cancel is implemented yet. Keep the launcher open during import.
- Reimporting creates another copy; existing installations are not deduplicated.

## Validation

`scripts/test-disc-import.ps1 -IsoPath <path>` imports into an isolated validation root and compares every existing local game file by SHA256. It uses the existing local data as reference and does not change active settings/saves. The test needs approximately 2.4 GB extra disk space. Both supported revisions have been imported and play-tested by the owner.

## Format references

Original implementation using the project's earlier read-only `compare_iso.py` reader as a starting point. XDVDFS layout/partition detection cross-checked against the [Xenia disc reader](https://github.com/xenia-project/xenia/blob/master/src/xenia/vfs/devices/disc_image_device.cc). XEX execution/security field offsets and region masks checked against the pinned ReXGlue 0.10.0 `include/rex/system/util/xex2_info.h`. No third-party extractor is bundled.

September 15, 2026 local validation: imported the available PAL-compatible image (11,314 files, 2,355,921,156 bytes) into an isolated test root. All 11,312 files in the existing game folder matched SHA256; the image additionally contains system-update files. Invalid-image/path tests and synthetic region-mask checks passed. Launcher layout rendered and inspected. These tests do not certify American/Japanese disc compatibility or complete-disc authenticity. The reader currently rejects single files larger than 2 GB and names outside printable ASCII.

October 22, 2026: European ISO import and the clean-candidate notebook ROV session are recorded in PLAYTEST_VALIDATION.md. Latest notebook save write completed; restart/load was not repeated by owner choice before the public pre-release.
