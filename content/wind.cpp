#include "content/wind.hpp"

#include <cmath>

#include "core/math/noise.hpp"

namespace tulpar::engine::content {

Vec2 sample_wind(const WindField &w, float world_x, float world_z, float t) {
  // Ruzgarin KENDI yonunde ilerleyen bir gurultu deseni orneklenir (dunya
  // konumu ruzgar yonu boyunca t*strength kadar KAYDIRILARAK) -- desenin
  // KENDISI ruzgarla birlikte "akar" (sabit noktada zamanla titreyen
  // gurultu yerine, esintinin tasindigi izlenimi verir).
  const float sample_x = world_x - w.direction.x * t * w.strength;
  const float sample_z = world_z - w.direction.y * t * w.strength;
  const float n = tulpar::engine::fbm_2d(sample_x * w.gust_frequency, sample_z * w.gust_frequency, w.seed, 3);
  const float gust = 1.0f + w.gustiness * (n * 2.0f - 1.0f); // n:[0,1) -> gust:[1-gustiness, 1+gustiness)
  const float mag = w.strength * gust;
  return {w.direction.x * mag, w.direction.y * mag};
}

bool WindSet::add(Vec2 d, float strength, float gustiness, float gust_frequency, uint32_t seed) {
  const float len = std::sqrt(d.x * d.x + d.y * d.y);
  if (!(len > 1e-6f) || !(strength > 0.0f) || !std::isfinite(strength) || !std::isfinite(gustiness) || !std::isfinite(gust_frequency))
    return false;
  if (n >= kWindSetMax) { dropped++; return false; }
  WindField &w = f[n++];
  w.direction = Vec2{d.x / len, d.y / len};
  w.strength = strength;
  w.gustiness = gustiness < 0.0f ? 0.0f : (gustiness > 1.0f ? 1.0f : gustiness);
  w.gust_frequency = gust_frequency;
  w.seed = seed;
  return true;
}

Vec2 sample_wind_set(const WindSet &w, float world_x, float world_z, float t) {
  Vec2 s{0.0f, 0.0f};
  for (uint32_t i = 0; i < w.n; i++) {
    const Vec2 v = sample_wind(w.f[i], world_x, world_z, t);
    s.x += v.x; s.y += v.y;
  }
  return s;
}

} // namespace tulpar::engine::content
