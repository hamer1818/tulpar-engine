// content/wind.hpp: gustiness=0 iken gurultu KATKISI sifirlanir (1.0*(n*2-1)
// carpani devre disi kalir) -- sonuc TANIM GEREGI direction*strength'e
// BIREBIR esit olmali, gurultunun kendi degerinden BAGIMSIZ.
#include "content/wind.hpp"
#include "core/math/vec.hpp"
#include "core/math/random.hpp" // Rng (PR #322: eksikti)
#include "tests/test.hpp"

using namespace tulpar::engine;
using namespace tulpar::engine::content;

ENGINE_TEST(wind_zero_gustiness_is_exactly_direction_times_strength) {
  WindField w;
  w.direction = {1, 0};
  w.strength = 3.0f;
  w.gustiness = 0.0f;
  Vec2 v = sample_wind(w, 12.3f, -4.5f, 7.0f); // konum/zaman ONEMSIZ, gustiness=0
  CHECK(nearly_equal(v.x, 3.0f, 1e-5f));
  CHECK(nearly_equal(v.y, 0.0f, 1e-5f));
}

ENGINE_TEST(wind_magnitude_stays_within_gust_bounds) {
  WindField w;
  w.direction = {0, 1};
  w.strength = 2.0f;
  w.gustiness = 0.4f; // gust carpani [0.6, 1.4) araliginda -> siddet [1.2, 2.8)
  Rng r(11);
  for (int i = 0; i < 200; i++) {
    float x = (r.next_float() - 0.5f) * 100.0f;
    float z = (r.next_float() - 0.5f) * 100.0f;
    float t = r.next_float() * 50.0f;
    Vec2 v = sample_wind(w, x, z, t);
    float mag = length(v);
    CHECK(mag >= 2.0f * 0.6f - 1e-4f && mag <= 2.0f * 1.4f + 1e-4f);
  }
}

ENGINE_TEST(wind_direction_is_preserved_regardless_of_gust) {
  // Yon (0,1) sabit: HER zaman v.x=0 olmali (gust sadece BUYUKLUGU degistirir).
  WindField w;
  w.direction = {0, 1};
  w.strength = 1.0f;
  w.gustiness = 0.8f;
  Vec2 v = sample_wind(w, 5.0f, 5.0f, 2.0f);
  CHECK(nearly_equal(v.x, 0.0f, 1e-5f));
}

// --- H5 (2026-12-04): ruzgarin tuketicisi -------------------------------------
// Kume: gecersiz ruzgar (sifir yon, siddet <= 0, NaN) girmez ve DUSMUS sayilmaz; tavani asan sayilir. Toplam, tek tek
// orneklerin toplamidir. Parcacik: esintisiz ruzgarda yatay hiz ruzgara yakinsar ve ASMAZ; ruzgarsiz ve BOS kumeli sistem
// ruzgar oncesiyle bit-tam ayni yorungeyi cizer (kontrol). Sahne: editorun SceneDesc kumesi ile oyunun blob kumesi ayni
// alani verir (bit-tam), SceneRuntime parcaciklari ruzgarla surukler (cihazsiz Renderer: CPU yolu).
#include <cmath>
#include <cstdio>
#include <cstring>

#include "content/particles.hpp"
#include "content/scene.hpp"
#include "content/scene_blob.hpp"
#include "content/scene_runtime.hpp"
#include "core/memory/arena.hpp"
#include "renderer/renderer.hpp"

namespace {
SystemArena &wind_arena() {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(64u << 20, "wind_test");
  return sys;
}
} // namespace

ENGINE_TEST(wind_set_sums_fields_and_rejects_invalid) {
  WindSet s;
  CHECK(s.add({3, 4}, 2.0f, 0.0f, 0.3f, 1));            // yon normalize: (0.6, 0.8)
  CHECK(!s.add({0, 0}, 5.0f, 0.0f, 0.3f, 1));           // sifir yon
  CHECK(!s.add({1, 0}, 0.0f, 0.0f, 0.3f, 1));           // siddet 0
  CHECK(!s.add({1, 0}, NAN, 0.0f, 0.3f, 1));            // sonlu degil
  CHECK(s.n == 1 && s.dropped == 0);
  CHECK(s.add({-1, 0}, 1.0f, 0.0f, 0.3f, 2));
  const Vec2 v = sample_wind_set(s, 4.0f, -9.0f, 3.0f);
  CHECK(nearly_equal(v.x, 0.6f * 2.0f - 1.0f, 1e-5f) && nearly_equal(v.y, 0.8f * 2.0f, 1e-5f));
  // Esintili: toplam = tek tek orneklerin toplami (bit-tam, ayni sira).
  WindSet g;
  CHECK(g.add({1, 0}, 3.0f, 0.7f, 0.5f, 9) && g.add({0, 1}, 1.0f, 0.3f, 1.5f, 4));
  const Vec2 a = sample_wind(g.f[0], 2.5f, 1.0f, 6.0f), b = sample_wind(g.f[1], 2.5f, 1.0f, 6.0f);
  const Vec2 t = sample_wind_set(g, 2.5f, 1.0f, 6.0f);
  CHECK(t.x == a.x + b.x && t.y == a.y + b.y);
  for (uint32_t i = g.n; i < kWindSetMax; i++) CHECK(g.add({1, 1}, 1.0f, 0.0f, 0.3f, i));
  CHECK(!g.add({1, 1}, 1.0f, 0.0f, 0.3f, 99) && g.n == kWindSetMax && g.dropped == 1);
  const WindSet bos;
  const Vec2 z = sample_wind_set(bos, 1, 1, 1);
  CHECK(z.x == 0.0f && z.y == 0.0f);
}

namespace {
// Tek parcacik, yercekimsiz, durgun dogar; `w` ile (nullptr = ruzgar yok) n adim.
Particle tek_parcacik(const WindSet *w, int n, float *max_vx) {
  ParticleSystem ps;
  CHECK(ps.init(wind_arena(), 4, Vec3{0, 0, 0}));
  ps.set_wind(w);
  ParticleEmitterConfig c;
  c.lifetime_min = c.lifetime_max = 100.0f;
  Rng r(5);
  CHECK(ps.emit(c, 1, r) == 1);
  *max_vx = 0.0f;
  for (int i = 0; i < n; i++) {
    ps.update(1.0f / 60.0f, &r);
    if (ps.particle(0).vel.x > *max_vx) *max_vx = ps.particle(0).vel.x;
  }
  return ps.particle(0);
}
} // namespace

ENGINE_TEST(particles_drift_with_wind_and_stay_identical_without) {
  WindSet w;
  CHECK(w.add({1, 0}, 3.0f, 0.0f, 0.3f, 0));
  float mx = 0;
  const Particle p = tek_parcacik(&w, 180, &mx); // 3 s
  std::printf("    [bilgi] 3 s sonra hiz x %.4f (ruzgar 3), konum x %.3f, en buyuk hiz %.4f\n", p.vel.x, p.pos.x, mx);
  CHECK(p.vel.x > 2.95f && p.vel.x <= 3.0f && mx <= 3.0f); // yakinsar, asmaz
  CHECK(p.pos.x > 4.0f && p.vel.z == 0.0f && p.pos.y == 0.0f);
  // KONTROL: ruzgarsiz ve bos kumeli sistem AYNI (bit-tam) ve parcacik yerinde.
  float m0 = 0, m1 = 0;
  const WindSet bos;
  const Particle q0 = tek_parcacik(nullptr, 180, &m0), q1 = tek_parcacik(&bos, 180, &m1);
  CHECK(std::memcmp(&q0, &q1, sizeof q0) == 0 && q0.pos.x == 0.0f && q0.vel.x == 0.0f);
}

ENGINE_TEST(scene_wind_editor_and_game_see_the_same_field) {
  static SceneDesc d;
  scene_desc_reset(d);
  SceneEntity e{};
  std::snprintf(e.name, sizeof e.name, "esinti");
  e.components = kSceneWind;
  e.wind_direction = Vec2{1.0f, 1.0f};
  e.wind_strength = 4.0f; e.wind_gustiness = 0.6f; e.wind_gust_freq = 0.8f; e.wind_seed = 17;
  CHECK(d.insert_entity(0, e));
  SceneEntity olu = e; // siddet 0: etkisiz (sayilir)
  std::snprintf(olu.name, sizeof olu.name, "durgun");
  olu.wind_strength = 0.0f;
  CHECK(d.insert_entity(1, olu));
  SceneEntity duman{}; // ruzgarda surulenecek yayici (yercekimi 0 olsun diye ozel yercekimi)
  std::snprintf(duman.name, sizeof duman.name, "duman");
  duman.components = kSceneParticle;
  duman.particle_spawn_rate = 30.0f;
  duman.particle_lifetime_min = duman.particle_lifetime_max = 4.0f;
  CHECK(d.insert_entity(2, duman));
  WindSet ed;
  CHECK(scene_wind_set_of(d, &ed) == 1);
  const size_t need = scene_blob_compile_ex(d, nullptr, nullptr, 0);
  void *buf = wind_arena().alloc(need, kSceneBlobAlign);
  SceneBlobView v;
  SceneError err{};
  CHECK(buf && scene_blob_compile_ex(d, nullptr, buf, need) == need && scene_blob_open(buf, need, &v, &err));
  WindSet oyun;
  CHECK(scene_wind_set_of(v, &oyun) == 1);
  for (int k = 0; k < 16; k++) {
    const float x = (float)k * 3.7f - 20.0f, z = (float)k * -1.3f + 5.0f, t = (float)k * 0.41f;
    const Vec2 a = sample_wind_set(ed, x, z, t), b = sample_wind_set(oyun, x, z, t);
    CHECK(a.x == b.x && a.y == b.y);
  }
  // SceneRuntime (cihazsiz Renderer = CPU yolu): ruzgar sayaclari + sorgu + parcaciklarin ortalama x'i ruzgar yonunde.
  static renderer::Renderer ren; // init edilmemis: GPU kaynagi kurulmaz (scene_runtime.cpp CIHAZ VAR MI)
  static SceneRuntime rt;
  CHECK(rt.init(wind_arena(), ren, v, "."));
  CHECK(rt.stats().winds == 1 && rt.stats().winds_ignored == 1);
  Vec2 w0;
  CHECK(rt.wind_at(0.0f, 0.0f, &w0) && w0.x > 0.0f && w0.y > 0.0f);
  for (int i = 0; i < 120; i++) rt.update(1.0f / 60.0f, nullptr);
  const ParticleSystem &ps = rt.particles();
  double sx = 0, sz = 0;
  for (uint32_t i = 0; i < ps.alive_count(); i++) { sx += ps.particle(i).pos.x; sz += ps.particle(i).pos.z; }
  const uint32_t n = ps.alive_count();
  std::printf("    [bilgi] %u parcacik, ortalama (x %.3f, z %.3f), ruzgar (%.3f, %.3f)\n", n, n ? sx / n : 0.0, n ? sz / n : 0.0, w0.x, w0.y);
  CHECK(n > 10 && sx / n > 0.5 && sz / n > 0.5);
  // KONTROL: ruzgari kaldirilmis ayni sahnede ortalama yatay kayma yok denecek kadar kucuk (yayici simetrik).
  d.entities[0].components &= ~kSceneWind;
  d.entities[1].components &= ~kSceneWind;
  const size_t n2 = scene_blob_compile_ex(d, nullptr, nullptr, 0);
  void *b2 = wind_arena().alloc(n2, kSceneBlobAlign);
  SceneBlobView v2;
  CHECK(b2 && scene_blob_compile_ex(d, nullptr, b2, n2) == n2 && scene_blob_open(b2, n2, &v2, &err));
  CHECK(rt.init(wind_arena(), ren, v2, "."));
  Vec2 w1;
  CHECK(!rt.wind_at(0.0f, 0.0f, &w1) && w1.x == 0.0f && w1.y == 0.0f && rt.stats().winds == 0);
  for (int i = 0; i < 120; i++) rt.update(1.0f / 60.0f, nullptr);
  double cx = 0, cz = 0;
  const uint32_t m = rt.particles().alive_count();
  for (uint32_t i = 0; i < m; i++) { cx += rt.particles().particle(i).pos.x; cz += rt.particles().particle(i).pos.z; }
  std::printf("    [bilgi] ruzgarsiz: %u parcacik, ortalama (x %.3f, z %.3f)\n", m, m ? cx / m : 0.0, m ? cz / m : 0.0);
  CHECK(m > 10 && std::fabs(cx / m) < 0.3 && std::fabs(cz / m) < 0.3);
}
