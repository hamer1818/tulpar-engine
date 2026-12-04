// G3: betikten parcacik (SceneRuntime::burst / set_emit_rate). Gorunus sahnedeki yayicidan gelir: patlatilan
// parcacigin rengi blob'unki, konumu varligin yeri ya da verilen nokta. Yogunluk 0 kaydedilen yayici kendiliginden
// HIC yaymaz (kontrol), hiz ezmesi yaydirir, <0 sahnedekine dondurur. Havuz dolunca az dogar ve SAYILIR. Ayni
// patlatma dizisi bit-tam ayni parcaciklari verir (sahnenin kalici ureteci). Cihazsiz Renderer: CPU yolu.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "content/particles.hpp"
#include "content/scene.hpp"
#include "content/scene_blob.hpp"
#include "content/scene_runtime.hpp"
#include "core/memory/arena.hpp"
#include "renderer/renderer.hpp"
#include "tests/test.hpp"

using namespace tulpar::engine;
using namespace tulpar::engine::content;

namespace {
SystemArena &ps_arena() {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(64u << 20, "particle_script_test");
  return sys;
}
// 0: "kivilcim" (yogunluk 0, kirmizi, (5,1,0)); 1: "kutu" (parcaciksiz).
bool sahne_kur(SceneBlobView *v) {
  static SceneDesc d;
  scene_desc_reset(d);
  SceneEntity e{};
  std::snprintf(e.name, sizeof e.name, "kivilcim");
  e.components = kSceneParticle;
  e.pos = Vec3{5.0f, 1.0f, 0.0f};
  e.particle_spawn_rate = 0.0f;
  e.particle_lifetime_min = e.particle_lifetime_max = 0.5f;
  e.particle_velocity = Vec3{0, 0, 0};
  e.particle_jitter = Vec3{0.3f, 0.3f, 0.3f}; // hepsi <= 0.5: nokta yayici (scene_particle_emitter bicim sezgisi)
  e.particle_gravity = 0.0f;
  e.particle_color_start = e.particle_color_end = Vec3{1.0f, 0.0f, 0.0f};
  if (!d.insert_entity(0, e)) return false;
  SceneEntity k{};
  std::snprintf(k.name, sizeof k.name, "kutu");
  k.components = kSceneModel;
  k.primitive = 1; // kup ilkeli (cizim kaydi kaynak / ilkel / cokgen ister)
  if (!d.insert_entity(1, k)) return false;
  const size_t need = scene_blob_compile_ex(d, nullptr, nullptr, 0);
  void *buf = ps_arena().alloc(need, kSceneBlobAlign);
  SceneError err{};
  const bool ok = buf && scene_blob_compile_ex(d, nullptr, buf, need) == need && scene_blob_open(buf, need, v, &err);
  if (!ok) std::printf("    [bilgi] sahne kurulamadi (need %zu): %s\n", need, err.msg);
  return ok;
}
} // namespace

ENGINE_TEST(scene_particles_burst_and_rate_from_script) {
  static SceneBlobView v;
  CHECK(sahne_kur(&v));
  static renderer::Renderer ren; // init edilmemis: GPU kaynagi kurulmaz
  static SceneRuntime rt;
  CHECK(rt.init(ps_arena(), ren, v, "."));
  CHECK(rt.emitter_of(0) == 0 && rt.emitter_of(1) == -1 && rt.emitter_of(99) == -1);
  // KONTROL: yogunluk 0 -> 2 saniyede tek parcacik dogmaz.
  for (int i = 0; i < 120; i++) rt.update(1.0f / 60.0f, nullptr);
  CHECK(rt.particles().alive_count() == 0 && rt.emit_rate(0) == 0.0f);
  // Patlatma: varligin yerinde, sahnedeki renkte, tam sayi.
  CHECK(rt.burst(0, 40, nullptr, nullptr) == 40 && rt.particles().alive_count() == 40);
  bool yerinde = true, kirmizi = true;
  for (uint32_t i = 0; i < 40; i++) {
    const Particle &p = rt.particles().particle(i);
    yerinde = yerinde && std::fabs(p.pos.x - 5.0f) < 0.01f && std::fabs(p.pos.y - 1.0f) < 0.01f;
    const Vec3 c = rt.particles().color(i);
    kirmizi = kirmizi && c.x > 0.99f && c.y < 0.01f && c.z < 0.01f;
  }
  CHECK(yerinde && kirmizi);
  // _at: verilen noktada.
  const Vec3 at{-3.0f, 2.0f, 4.0f};
  CHECK(rt.burst(0, 10, &at, nullptr) == 10);
  bool orada = true;
  for (uint32_t i = 40; i < 50; i++) orada = orada && std::fabs(rt.particles().particle(i).pos.x + 3.0f) < 0.01f &&
                                             std::fabs(rt.particles().particle(i).pos.z - 4.0f) < 0.01f;
  CHECK(orada && rt.stats().particles_burst == 50 && rt.stats().particles_burst_dropped == 0);
  // KONTROL: parcaciksiz varlik ve 0 sayi hic dogurmaz.
  CHECK(rt.burst(1, 10, nullptr, nullptr) == 0 && rt.burst(0, 0, nullptr, nullptr) == 0 && rt.particles().alive_count() == 50);
  // Omur 0.5 s: patlayanlar soner.
  for (int i = 0; i < 60; i++) rt.update(1.0f / 60.0f, nullptr);
  CHECK(rt.particles().alive_count() == 0);
  // Hiz ezmesi: 120/s -> 0.25 s'de ~30 canli; <0 -> sahnedeki 0'a doner, canlilar soner.
  CHECK(rt.set_emit_rate(0, 120.0f) && rt.emit_rate(0) == 120.0f);
  for (int i = 0; i < 15; i++) rt.update(1.0f / 60.0f, nullptr);
  const uint32_t ezme = rt.particles().alive_count();
  CHECK(ezme >= 20 && ezme <= 40);
  CHECK(rt.set_emit_rate(0, -5.0f) && rt.emit_rate(0) == 0.0f);
  for (int i = 0; i < 60; i++) rt.update(1.0f / 60.0f, nullptr);
  CHECK(rt.particles().alive_count() == 0);
  // KONTROL: NaN ve parcaciksiz varlik reddedilir.
  CHECK(!rt.set_emit_rate(0, std::nanf("")) && !rt.set_emit_rate(1, 10.0f) && rt.emit_rate(0) == 0.0f);
  // Havuz dolu: istenen kadar DOGMAZ ve sayilir.
  const uint32_t cap = rt.particles().capacity();
  CHECK(rt.burst(0, cap - 5, nullptr, nullptr) == cap - 5);
  CHECK(rt.burst(0, 20, nullptr, nullptr) == 5 && rt.stats().particles_burst_dropped == 15);
  std::printf("    [bilgi] patlatma 50 (renk/konum sahneden), hiz ezmesi 0.25 s'de %u canli, havuz %u: 15 dusuruldu\n", ezme, cap);
  // Sahne yeniden yuklenince ezme ve sayaclar kalkar.
  CHECK(rt.set_emit_rate(0, 50.0f));
  CHECK(rt.init(ps_arena(), ren, v, "."));
  CHECK(rt.emit_rate(0) == 0.0f && rt.stats().particles_burst == 0 && rt.particles().alive_count() == 0);
}

ENGINE_TEST(scene_particles_burst_is_deterministic) {
  static SceneBlobView v;
  CHECK(sahne_kur(&v));
  static renderer::Renderer ren;
  static SceneRuntime a, b;
  CHECK(a.init(ps_arena(), ren, v, ".") && b.init(ps_arena(), ren, v, "."));
  const Vec3 at{1.0f, 2.0f, 3.0f};
  for (int k = 0; k < 2; k++) {
    SceneRuntime &rt = k ? b : a;
    rt.burst(0, 30, nullptr, nullptr);
    for (int i = 0; i < 10; i++) rt.update(1.0f / 60.0f, nullptr);
    rt.burst(0, 25, &at, nullptr);
    for (int i = 0; i < 5; i++) rt.update(1.0f / 60.0f, nullptr);
  }
  CHECK(a.particles().alive_count() == 55 && b.particles().alive_count() == 55);
  bool ayni = true;
  for (uint32_t i = 0; i < 55; i++) ayni = ayni && !std::memcmp(&a.particles().particle(i).pos, &b.particles().particle(i).pos, sizeof(Vec3));
  CHECK(ayni);
  // KONTROL: farkli dizi (ikinci patlatma baska noktada) farkli konum verir — karsilastirma bir sey olcuyor.
  CHECK(b.init(ps_arena(), ren, v, "."));
  b.burst(0, 30, nullptr, nullptr);
  for (int i = 0; i < 10; i++) b.update(1.0f / 60.0f, nullptr);
  const Vec3 baska{9.0f, 2.0f, 3.0f};
  b.burst(0, 25, &baska, nullptr);
  for (int i = 0; i < 5; i++) b.update(1.0f / 60.0f, nullptr);
  bool fark = false;
  for (uint32_t i = 0; i < 55; i++) fark = fark || std::memcmp(&a.particles().particle(i).pos, &b.particles().particle(i).pos, sizeof(Vec3));
  CHECK(fark);
}
