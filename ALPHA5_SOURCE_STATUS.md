# Alpha 5 source availability

This build uses the previously play-tested PAL and USA runtime binaries. The included source materials preserve the known PAL ReXGlue source revision, pinned dependencies, project code, native launcher, PAL language change, both temporal renderer implementations and verified Majistic v0.1.5 application source, along with local UI identification and privacy transformations.

The original USA runtime is derived from the public Majistic v0.1.5 release. Its SDK identifies itself as `0.10.1.253-dev.g33d0412`, but the exact SDK source revision and complete patch stack have not been located. The available source archive therefore does not represent complete corresponding source for the original USA runtime. The original SDK build and source/relink materials for its statically linked LGPL dependencies remain unresolved. See [THIRD_PARTY.md](THIRD_PARTY.md) and the included `Renderer/README.md` and source provenance documentation for the available build inputs.

The project retains GPLv3 and the upstream BSD/LGPL and other applicable terms. GPLv3 section 6 and the FFmpeg distribution guidance require corresponding source materials to be available for covered distributed binaries. The absence of exact USA SDK sources remains a release-review item.

References: [GNU GPLv3](https://www.gnu.org/licenses/gpl-3.0.html#section6), [FFmpeg licensing guidance](https://ffmpeg.org/legal.html), [Majistic v0.1.5](https://github.com/kelvynzucco/majistic-recomp/releases/tag/v0.1.5), [Majistic SDK baseline discussion](https://github.com/kelvynzucco/majistic-recomp/issues/18).
