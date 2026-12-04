// E13 (Tuzaklar 8fe): arazi / voksel / su / modelsiz cokgen oyunda VARLIGIN rengi + PBR'iyle ciziliyor mu. Eskiden blob
// bu varliklarin malzemesini tasimiyordu ve SceneRuntime tur basina sabit malzeme kullaniyordu (arazi gri 0,7); editor ise
// varligin rengiyle ciziyordu: malzeme karti oyunda etkisizdi. Ayni incelemede isima siddetinin oyunda sRGB renge
// carpildigi (editor dogrusal uzayda carpiyor) bulundu; o da burada olculur.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "content/scene.hpp"
#include "content/scene_blob.hpp"
#include "content/scene_runtime.hpp"
#include "core/memory/arena.hpp"
#include "renderer/renderer.hpp"
#include "rhi/device.hpp"
#include "rhi/offscreen.hpp"
#include "rhi/vk_api.hpp"
#include "tests/test.hpp"

using namespace tulpar::engine;
using namespace tulpar::engine::content;
using namespace tulpar::engine::test;

namespace {
SystemArena &arena() {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(96u << 20, "surface_material_test");
  return sys;
}
bool feq(float a, float b) { uint32_t x, y; std::memcpy(&x, &a, 4); std::memcpy(&y, &b, 4); return x == y; }
void *derle(const SceneDesc &d, size_t *n) {
  *n = scene_blob_compile(d, nullptr, 0);
  void *buf = arena().alloc(*n, kSceneBlobAlign);
  if (buf) scene_blob_compile(d, buf, *n);
  return buf;
}
void ozet_yenile(void *buf, size_t n) {
  auto *h = static_cast<SceneBlobHeader *>(buf);
  const size_t from = offsetof(SceneBlobHeader, header_size);
  const uint64_t hv = scene_blob_fnv1a(static_cast<uint8_t *>(buf) + from, n - from);
  h->hash_lo = (uint32_t)(hv & 0xFFFFFFFFu);
  h->hash_hi = (uint32_t)(hv >> 32);
}
SceneEntity arazi(Vec3 renk) {
  SceneEntity e{};
  std::snprintf(e.name, sizeof e.name, "arazi");
  e.components = kSceneTerrain;
  e.terrain_width = 32; e.terrain_height = 32; e.terrain_cell = 2.0f; e.terrain_amp = 0.0f; // duz
  e.terrain_freq = 0.03f; e.terrain_octaves = 1;
  e.tint = renk; e.metallic = 0.0f; e.roughness = 0.85f; e.reflectance = 0.5f;
  e.emissive = {0.2f, 0.1f, 0.0f}; e.emissive_strength = 2.0f;
  return e;
}
// 0 arazi, 1 voksel, 2 su, 3 modelsiz cokgen, 4 modelli cokgen, 5 ilkel model (isima siddeti 3).
void karisik(SceneDesc &d) {
  scene_desc_reset(d);
  CHECK(d.insert_entity(0, arazi({0.32f, 0.65f, 0.28f})));
  SceneEntity v{};
  std::snprintf(v.name, sizeof v.name, "voksel");
  v.components = kSceneVoxel; v.voxel_size_x = v.voxel_size_y = v.voxel_size_z = 4; v.voxel_cell = 0.5f;
  v.tint = {0.75f, 0.68f, 0.58f}; v.metallic = 0.05f; v.roughness = 0.8f;
  CHECK(d.insert_entity(1, v));
  SceneEntity w{};
  std::snprintf(w.name, sizeof w.name, "su");
  w.components = kSceneWater; w.wave_length = 8.0f; w.wave_amplitude = 0.4f;
  w.tint = {0.12f, 0.45f, 0.85f}; w.metallic = 0.1f; w.roughness = 0.15f; w.reflectance = 0.6f;
  CHECK(d.insert_entity(2, w));
  static const float kare[8] = {-1, -1, 1, -1, 1, 1, -1, 1};
  SceneEntity p{};
  std::snprintf(p.name, sizeof p.name, "cokgen");
  p.components = kScenePoly; p.poly_n = 4; p.poly_h = 1.0f;
  for (int i = 0; i < 8; i++) p.poly_pts[i] = kare[i];
  p.tint = {0.9f, 0.2f, 0.6f}; p.roughness = 0.4f;
  CHECK(d.insert_entity(3, p));
  SceneEntity pm = p;
  std::snprintf(pm.name, sizeof pm.name, "cokgen_modelli");
  pm.components = kScenePoly | kSceneModel; pm.asset = -1; pm.primitive = -1;
  CHECK(d.insert_entity(4, pm));
  SceneEntity m{};
  std::snprintf(m.name, sizeof m.name, "kup");
  m.components = kSceneModel; m.asset = -1; m.primitive = 1; m.tint = {1, 0, 0};
  m.emissive = {0.5f, 0.2f, 0.1f}; m.emissive_strength = 3.0f;
  CHECK(d.insert_entity(5, m));
}
} // namespace

ENGINE_TEST(scene_blob_carries_surface_materials) {
  static SceneDesc d;
  karisik(d);
  size_t n = 0;
  void *buf = derle(d, &n);
  SceneBlobView v;
  SceneError err{};
  CHECK(buf && scene_blob_open(buf, n, &v, &err));
  if (!buf || !v.h) return;
  // Yuzey: arazi, voksel, su, modelsiz cokgen = 4. Modelli cokgen ve ilkel model SceneBlobDraw'da.
  CHECK(v.h->surface_count == 4);
  CHECK(v.surface_of(0) && v.surface_of(1) && v.surface_of(2) && v.surface_of(3));
  CHECK(!v.surface_of(4) && !v.surface_of(5)); // KONTROL: modelli varlik yuzey kaydi almaz
  CHECK(scene_blob_has_surface(d.entities[3]) && !scene_blob_has_surface(d.entities[4]) && !scene_blob_has_surface(d.entities[5]));
  bool ayni = true;
  for (uint32_t i = 0; i < 4; i++) {
    const SceneBlobSurface *s = v.surface_of(i);
    const SceneEntity &e = d.entities[i];
    ayni = ayni && s && feq(s->tint[0], e.tint.x) && feq(s->tint[1], e.tint.y) && feq(s->tint[2], e.tint.z) &&
           feq(s->metallic, e.metallic) && feq(s->roughness, e.roughness) && feq(s->reflectance, e.reflectance) &&
           feq(s->emissive[0], e.emissive.x) && feq(s->emissive_strength, e.emissive_strength) && s->reserved == 0;
  }
  CHECK(ayni);
  // KONTROL: dusmanca kayitlar REDDEDILIR (ozet yeniden hesaplanir: red alandan, ozetten degil).
  SceneBlobSurface *su = const_cast<SceneBlobSurface *>(v.surfaces);
  const SceneBlobSurface yedek = su[1];
  su[1].roughness = std::nanf("");
  ozet_yenile(buf, n);
  CHECK(!scene_blob_open(buf, n, &v, &err) && std::strstr(err.msg, "sonlu"));
  su[1] = yedek; su[1].entity = 0; // sira bozuk
  ozet_yenile(buf, n);
  CHECK(!scene_blob_open(buf, n, &v, &err) && std::strstr(err.msg, "sira"));
  su[1] = yedek; su[1].reserved = 7;
  ozet_yenile(buf, n);
  CHECK(!scene_blob_open(buf, n, &v, &err) && std::strstr(err.msg, "ayrilmis"));
  su[1] = yedek;
  ozet_yenile(buf, n);
  CHECK(scene_blob_open(buf, n, &v, &err)); // pozitif kontrol: geri yazilinca acilir
}

ENGINE_TEST(scene_runtime_draws_surfaces_with_entity_material) {
  static rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  rhi::Device dev;
  rhi::DeviceConfig dc;
  if (!dev.init(arena(), api, dc)) { skip("Vulkan cihazi yok"); return; }
  const uint32_t W = 160, H = 120;
  rhi::OffscreenConfig oc;
  oc.srgb = true; oc.width = W; oc.height = H;
  oc.clear[0] = oc.clear[1] = oc.clear[2] = 0;
  rhi::OffscreenResult ores;
  rhi::OffscreenTarget *off = rhi::offscreen_create(dev, arena(), oc, &ores);
  if (!off) { CHECK(false); dev.shutdown(); return; }
  static renderer::Renderer ren;
  renderer::RendererConfig rc;
  rc.frames_in_flight = 1;
  rc.shadow_size = 0;
  if (!ren.init(dev, arena(), rhi::offscreen_render_pass(off), rc)) { CHECK(false); rhi::offscreen_destroy(off); dev.shutdown(); return; }
  ren.set_render_size(W, H);
  struct Rec { renderer::Renderer *r; } rr{&ren};
  auto rec_main = [](VkCommandBuffer cb, void *u) { static_cast<Rec *>(u)->r->record(cb); };
  auto rec_shadow = [](VkCommandBuffer cb, void *u) { static_cast<Rec *>(u)->r->record_shadow(cb); };
  static SceneRuntime rt;
  // 1) Malzeme DEGERLERI (karisik sahne): yuzeyler varligin PBR'iyle, isima rengi + siddet AYRI (editor kurali).
  {
    static SceneDesc d;
    karisik(d);
    size_t n = 0;
    void *buf = derle(d, &n);
    SceneBlobView v;
    SceneError err{};
    CHECK(buf && scene_blob_open(buf, n, &v, &err) && rt.init(arena(), ren, v, "."));
    const renderer::PbrParams ta = ren.material_pbr(rt.entity_material(0));
    const renderer::PbrParams su = ren.material_pbr(rt.entity_material(2));
    const renderer::PbrParams ku = ren.material_pbr(rt.entity_material(5));
    std::printf("    [bilgi] arazi puruz %.2f isima (%.2f %.2f) x%.1f; su metal %.2f puruz %.2f; kup isima (%.2f %.2f %.2f) x%.1f\n",
                ta.roughness, ta.emissive.x, ta.emissive.y, ta.emissive_strength, su.metallic, su.roughness, ku.emissive.x,
                ku.emissive.y, ku.emissive.z, ku.emissive_strength);
    CHECK(rt.entity_material(0).valid() && rt.entity_material(1).valid() && rt.entity_material(2).valid() && rt.entity_material(3).valid());
    CHECK(feq(ta.roughness, 0.85f) && feq(ta.emissive.x, 0.2f) && feq(ta.emissive_strength, 2.0f));
    CHECK(feq(su.metallic, 0.1f) && feq(su.roughness, 0.15f) && feq(su.reflectance, 0.6f));
    CHECK(feq(ren.material_pbr(rt.entity_material(3)).roughness, 0.4f));
    // Isima: renk sRGB'de AYNEN, siddet ayri (eskiden renk*3, siddet 1 idi).
    CHECK(feq(ku.emissive.x, 0.5f) && feq(ku.emissive.y, 0.2f) && feq(ku.emissive_strength, 3.0f));
  }
  // 2) PIKSEL: duz arazi yesil ve kirmizi boyanir; ustten bakan kamera. Oyun rengi tasiyorsa iki kare farkli ve
  //    baskin kanal boyanin kanali. KONTROL: gizlenen arazi cizilmez (bos kareyle ayni).
  auto kare = [&](Vec3 renk, bool gizle, uint8_t *dst) {
    static SceneDesc d;
    scene_desc_reset(d);
    SceneEntity e = arazi(renk);
    e.emissive = {0, 0, 0};
    d.insert_entity(0, e);
    size_t n = 0;
    void *buf = derle(d, &n);
    static SceneBlobView v;
    SceneError err{};
    if (!buf || !scene_blob_open(buf, n, &v, &err) || !rt.init(arena(), ren, v, ".")) return false;
    rt.apply_world(ren);
    rt.set_hidden(0, gizle, nullptr);
    ren.set_camera(Mat4::look_at({0, 40, 0.01f}, {0, 0, 0}, {0, 1, 0}), Mat4::perspective(0.8f, (float)W / (float)H, 0.1f, 200.0f));
    ren.begin_frame(0);
    ren.clear_point_lights();
    rt.draw(ren, {0, 40, 0.01f}, 0.0f, nullptr);
    if (!rhi::offscreen_render_custom(off, oc, rec_main, &rr, &ores, rec_shadow)) return false;
    std::memcpy(dst, ores.pixels, (size_t)W * H * 4);
    return true;
  };
  static uint8_t yesil[W * H * 4], kirmizi[W * H * 4], gizli[W * H * 4];
  const bool ok = kare({0.1f, 0.8f, 0.1f}, false, yesil) && kare({0.8f, 0.1f, 0.1f}, false, kirmizi) &&
                  kare({0.1f, 0.8f, 0.1f}, true, gizli);
  CHECK(ok);
  uint32_t dolu = 0, gizli_dolu = 0;
  double gr = 0, gg = 0, kr = 0, kg = 0;
  for (uint32_t i = 0; i < W * H; i++) {
    const uint8_t *a = yesil + i * 4, *b = kirmizi + i * 4, *c = gizli + i * 4;
    if (c[0] | c[1] | c[2]) gizli_dolu++;
    if (!(a[0] | a[1] | a[2])) continue;
    dolu++;
    gr += a[0]; gg += a[1]; kr += b[0]; kg += b[1];
  }
  if (dolu) { gr /= dolu; gg /= dolu; kr /= dolu; kg /= dolu; }
  std::printf("    [bilgi] arazi %u piksel: yesil boya (R %.0f, G %.0f), kirmizi boya (R %.0f, G %.0f); gizliyken dolu %u\n", dolu, gr, gg,
              kr, kg, gizli_dolu);
  const bool sanal = test::gpu_is_virtual(dev.caps().device_name);
  dev.api().vkDeviceWaitIdle(dev.handle());
  ren.shutdown();
  rhi::offscreen_destroy(off);
  dev.shutdown();
  if (!ok) return;
  if (sanal) { skip("sanal GPU (CI macOS): piksel kapisi gercek cihazda"); return; }
  CHECK(dolu > W * H / 8);              // arazi gercekten ekranda: olcum bos degil
  CHECK(gg > gr * 2.0 && kr > kg * 2.0); // baskin kanal boyanin kanali (sabit gri olsaydi iki kare ayni)
  CHECK(gizli_dolu == 0);                // gizlenen arazi cizilmez
}

// Renk .sahne'ye yaziliyor mu: yazici rengi yalniz `model` satirinda tasiyordu, yani editorde yesile boyanan arazi
// kaydet-ac'ta sessizce beyaza donuyordu ve oyun (v18'den beri rengi cizen) beyaz arazi goruyordu. Blob testi
// SceneDesc'ten derledigi icin bunu GORMUYORDU; bu test metin yolunu olcer.
ENGINE_TEST(scene_file_keeps_surface_color) {
  static SceneDesc d, geri;
  karisik(d);
  static char buf[1 << 16];
  SceneError err{};
  const size_t n = scene_write(d, buf, sizeof buf);
  CHECK(n > 0 && scene_parse(buf, n, &geri, &err));
  if (n == 0 || geri.entity_count != d.entity_count) { std::printf("    [bilgi] ayristirma: %s\n", err.msg); return; }
  bool ayni = true;
  for (uint32_t i = 0; i < d.entity_count; i++) {
    const Vec3 a = d.entities[i].tint, b = geri.entities[i].tint;
    ayni = ayni && feq(a.x, b.x) && feq(a.y, b.y) && feq(a.z, b.z) && scene_entity_equal(d.entities[i], geri.entities[i]);
  }
  CHECK(ayni);
  // Satir yalniz modelsiz yuzeyde: 4 yuzey (arazi, voksel, su, modelsiz cokgen) = 4 `renk` satiri.
  uint32_t satir = 0;
  for (const char *p = buf; (p = std::strstr(p, "\n  renk ")) != nullptr; p++) satir++;
  CHECK(satir == 4);
  // KONTROL: beyaz (varsayilan) arazi satir yazmaz — eski sahnelerin baytlari degismez.
  d.entities[0].tint = {1, 1, 1};
  const size_t n2 = scene_write(d, buf, sizeof buf);
  satir = 0;
  for (const char *p = buf; (p = std::strstr(p, "\n  renk ")) != nullptr; p++) satir++;
  CHECK(n2 > 0 && satir == 3);
  // KONTROL: esitlik rengi olcer (yoksa yukaridaki "ayni" hicbir sey soylemezdi).
  SceneEntity fark = geri.entities[0];
  fark.tint.x = 0.5f;
  CHECK(!scene_entity_equal(geri.entities[0], fark));
  // Red: model varligi `renk` tasiyamaz (iki renk kaynagi), yuzeysiz varlik da.
  static const char kModelli[] = "tulpar-sahne 1\nnesne \"k\"\n  model kaynak -1 1 0 0\n  renk 0 1 0\nson\n";
  CHECK(!scene_parse(kModelli, sizeof kModelli - 1, &geri, &err) && std::strstr(err.msg, "renk"));
  static const char kBos[] = "tulpar-sahne 1\nnesne \"b\"\n  renk 0 1 0\nson\n";
  CHECK(!scene_parse(kBos, sizeof kBos - 1, &geri, &err) && std::strstr(err.msg, "renk"));
  static const char kIki[] = "tulpar-sahne 1\nnesne \"a\"\n  arazi 8 8 1 0 0.03 1 0\n  renk 0 1 0\n  renk 0 1 0\nson\n";
  CHECK(!scene_parse(kIki, sizeof kIki - 1, &geri, &err) && std::strstr(err.msg, "bir kez"));
  // Pozitif kontrol: ayni satir arazide kabul edilir ve renk gelir.
  static const char kArazi[] = "tulpar-sahne 1\nnesne \"a\"\n  arazi 8 8 1 0 0.03 1 0\n  renk 0 1 0\nson\n";
  CHECK(scene_parse(kArazi, sizeof kArazi - 1, &geri, &err) && geri.entity_count == 1 && geri.entities[0].tint.y == 1.0f &&
        geri.entities[0].tint.x == 0.0f);
}
