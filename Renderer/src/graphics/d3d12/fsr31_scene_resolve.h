#pragma once

#include <array>
#include <cstdint>

namespace rex::graphics::d3d12 {

struct FsrResolveMarker {
  uint32_t after_draw;
  uint32_t reads;
  uint32_t first_read;
  uint32_t last_read;
};

// PAL can resolve the completed HUD, use it in overlay draws and resolve again.
// The number of draws and reads varies, but they finish by the time the
// overlay is resolved. Both events can follow the same draw. The second
// entry still holds the color before the HUD.
constexpr bool MatchesPalHudOverlay(const std::array<FsrResolveMarker, 6>& tail) {
  const auto& [anchor, scene, hud, overlay, late, final] = tail;
  return anchor.reads == 1 && anchor.first_read == scene.after_draw &&
         anchor.last_read == scene.after_draw && scene.after_draw - anchor.after_draw == 4 &&
         scene.reads == 0 && hud.after_draw - scene.after_draw == 24 &&
         hud.reads >= 2 && hud.first_read - hud.after_draw == 1 &&
         hud.last_read > hud.first_read && hud.last_read <= overlay.after_draw &&
         overlay.reads == 0 && late.reads == 0 && final.reads == 0 &&
         late.after_draw > overlay.after_draw && final.after_draw - late.after_draw == 1;
}

// The USA scene pass still precedes the 28 HUD draws. The final copy can move
// as presentation adds draws, but it must still follow the last draw.
constexpr bool MatchesUsaHudPresentation(const std::array<FsrResolveMarker, 5>& tail,
                                         uint32_t last_draw) {
  const auto& [anchor, scene, hud, late, final] = tail;
  return anchor.reads == 1 && anchor.first_read == scene.after_draw &&
         anchor.last_read == scene.after_draw && scene.after_draw - anchor.after_draw == 4 &&
         scene.reads == 0 && hud.reads == 0 && late.reads == 0 && final.reads == 0 &&
         hud.after_draw - scene.after_draw == 28 && late.after_draw > hud.after_draw &&
         final.after_draw > late.after_draw && final.after_draw == last_draw;
}

}  // namespace rex::graphics::d3d12
