// Arazi yontmasi (H3, Tuzaklar 8fa): sahne metni kayit indeksini tasir, `.yontma` yan dosyasi farklari
// bit-tam tasir (bozuk/kisa/fazla bayt REDDEDILIR), blob v15 farklari bit-tam gomer; yontmasiz derleme
// kontrol olarak nullptr verir. SceneRuntime blob'daki yontmayla CIZER (piksel farki; iki yontmasiz kare
// ayni — kontrol).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <unistd.h>

#include "content/scene.hpp"
#include "content/scene_blob.hpp"
#include "content/scene_runtime.hpp"
#include "content/terrain_sculpt.hpp"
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
  if (sys.capacity() == 0) sys.reserve(96u << 20, "terrain_sculpt_test");
  return sys;
}
void arazili(SceneDesc &d, int32_t yontma) {
  scene_desc_reset(d);
  SceneEntity e{};
  std::snprintf(e.name, sizeof e.name, "zemin");
  e.components = kSceneTerrain;
  e.terrain_width = 8; e.terrain_height = 6;
  e.terrain_sculpt = yontma;
  CHECK(d.insert_entity(0, e));
}
} // namespace

ENGINE_TEST(terrain_sculpt_index_roundtrips_in_scene_text) {
  static SceneDesc d, g;
  static char buf[64 * 1024];
  arazili(d, 3);
  scene_write(d, buf, sizeof buf);
  CHECK(std::strstr(buf, "  arazi_yontma 3\n") != nullptr);
  SceneError err{};
  CHECK(scene_parse(buf, std::strlen(buf), &g, &err));
  CHECK(g.entity_count == 1 && g.entities[0].terrain_sculpt == 3 && scene_entity_equal(d.entities[0], g.entities[0]));
  // KONTROL: yontmasiz arazi satir yazmaz.
  arazili(d, -1);
  scene_write(d, buf, sizeof buf);
  CHECK(std::strstr(buf, "arazi_yontma") == nullptr);
  // arazi satirindan once / sinir disi REDDEDILIR.
  const char *once = "tulpar-sahne 1\nnesne \"a\"\n  arazi_yontma 0\n  arazi 8 6 1 20 0.02 5 0\nson\n";
  CHECK(!scene_parse(once, std::strlen(once), &g, &err));
  const char *disi = "tulpar-sahne 1\nnesne \"a\"\n  arazi 8 6 1 20 0.02 5 0\n  arazi_yontma 999\nson\n";
  CHECK(!scene_parse(disi, std::strlen(disi), &g, &err));
}

ENGINE_TEST(terrain_sculpt_file_roundtrips_and_rejects_corruption) {
  static float a[8 * 6];
  for (uint32_t i = 0; i < 8 * 6; i++) a[i] = (float)i * 0.25f - 3.0f;
  a[5] = 1e-7f;
  const SculptRecord recs[2] = {SculptRecord{8, 6, a}, SculptRecord{}};
  char yol[512];
  tmp_template(yol, sizeof yol, "yontma");
  int fd = mkstemp(yol);
  CHECK(fd >= 0);
  if (fd < 0) return;
  close(fd);
  SceneError err{};
  CHECK(sculpt_file_save(yol, recs, 2, &err));
  SculptRecord got[4];
  uint32_t n = 0;
  const bool ok = sculpt_file_load(arena(), yol, got, 4, &n, &err);
  if (!ok) std::printf("    [bilgi] %s\n", err.msg);
  CHECK(ok && n == 2 && got[0].width == 8 && got[0].height == 6 && got[1].deltas == nullptr);
  if (ok) CHECK(std::memcmp(got[0].deltas, a, sizeof a) == 0);
  // Fazla bayt ve kisa dosya reddedilir (KONTROL: yukarida ayni dosya acildi).
  if (FILE *f = std::fopen(yol, "ab")) { std::fputc(0, f); std::fclose(f); }
  CHECK(!sculpt_file_load(arena(), yol, got, 4, &n, &err));
  CHECK(sculpt_file_save(yol, recs, 1, &err));
  if (FILE *f = std::fopen(yol, "r+b")) { CHECK(ftruncate(fileno(f), 40) == 0); std::fclose(f); }
  CHECK(!sculpt_file_load(arena(), yol, got, 4, &n, &err));
  unlink(yol);
  char p[64];
  CHECK(sculpt_path_for("a/b/dunya.sahne", p, sizeof p) && std::strcmp(p, "a/b/dunya.yontma") == 0);
  CHECK(sculpt_nonzero(a, 8 * 6) && !sculpt_nonzero(nullptr, 4));
}

ENGINE_TEST(scene_blob_carries_terrain_sculpt_bit_exact) {
  static SceneDesc d;
  arazili(d, 0);
  static float a[8 * 6];
  for (uint32_t i = 0; i < 8 * 6; i++) a[i] = (float)(i % 7) - 2.5f;
  static SceneBlobExtras x;
  x = SceneBlobExtras{};
  x.terrain_sculpt[0] = a;
  const size_t need = scene_blob_compile_ex(d, &x, nullptr, 0);
  void *buf = arena().alloc(need, kSceneBlobAlign);
  CHECK(buf && scene_blob_compile_ex(d, &x, buf, need) == need);
  SceneBlobView v;
  SceneError err{};
  CHECK(scene_blob_open(buf, need, &v, &err));
  CHECK(v.h->terrain_count == 1 && v.terrain_sculpt(0) && std::memcmp(v.terrain_sculpt(0), a, sizeof a) == 0);
  // KONTROL: farksiz derleme yontma vermez, boyu da kucuk.
  const size_t plain = scene_blob_compile_ex(d, nullptr, nullptr, 0);
  void *pb = arena().alloc(plain, kSceneBlobAlign);
  SceneBlobView pv;
  CHECK(pb && scene_blob_compile_ex(d, nullptr, pb, plain) == plain && scene_blob_open(pb, plain, &pv, &err));
  CHECK(plain < need && pv.terrain_sculpt(0) == nullptr);
}

namespace {
rhi::VkApi g_api;
struct Rec { renderer::Renderer *r; };
void rec_main(VkCommandBuffer cb, void *u) { static_cast<Rec *>(u)->r->record(cb); }
void rec_shadow(VkCommandBuffer cb, void *u) { static_cast<Rec *>(u)->r->record_shadow(cb); }
uint32_t count_diff(const uint8_t *a, const uint8_t *b, uint32_t n_px) {
  uint32_t n = 0;
  for (uint32_t i = 0; i < n_px; i++) {
    const uint8_t *p = a + i * 4, *q = b + i * 4;
    if (std::abs(p[0] - q[0]) > 8 || std::abs(p[1] - q[1]) > 8 || std::abs(p[2] - q[2]) > 8) n++;
  }
  return n;
}
} // namespace

// Oyun tarafi: SceneRuntime araziyi blob'daki farklarla kurar (v15). Duz arazi (genlik 0) + ortada 4 m'lik
// tepe; yontmali kare yontmasiz kareden belirgin farkli, iki yontmasiz kare ayni (kontrol: farki gurultu
// uretmiyor). Bu satir olmadan (make_terrain_mesh'e nullptr) fark 0 cikar — olculdu 2026-12-04.
ENGINE_TEST(scene_runtime_draws_terrain_sculpt_offscreen) {
  if (!rhi::vk_api_load(g_api)) { skip("Vulkan loader yok"); return; }
  rhi::Device dev;
  rhi::DeviceConfig dc;
  if (!dev.init(arena(), g_api, dc)) { skip("Vulkan cihazi yok"); return; }
  const uint32_t W = 256, H = 160;
  rhi::OffscreenConfig oc;
  oc.srgb = true; oc.width = W; oc.height = H;
  rhi::OffscreenResult ores;
  rhi::OffscreenTarget *off = rhi::offscreen_create(dev, arena(), oc, &ores);
  if (!off) { CHECK(false); dev.shutdown(); return; }
  renderer::Renderer ren;
  renderer::RendererConfig rc;
  rc.frames_in_flight = 1;
  rc.shadow_size = 0;
  if (!ren.init(dev, arena(), rhi::offscreen_render_pass(off), rc)) { CHECK(false); rhi::offscreen_destroy(off); dev.shutdown(); return; }
  ren.set_render_size(W, H);

  static SceneDesc d;
  scene_desc_reset(d);
  SceneEntity e{};
  std::snprintf(e.name, sizeof e.name, "zemin");
  e.components = kSceneTerrain;
  e.terrain_width = 32; e.terrain_height = 32; e.terrain_cell = 0.5f; e.terrain_amp = 0.0f;
  e.terrain_sculpt = 0;
  CHECK(d.insert_entity(0, e));
  static float tepe[32 * 32];
  for (uint32_t z = 0; z < 32; z++)
    for (uint32_t x = 0; x < 32; x++) {
      const float dx = (float)x - 15.5f, dz = (float)z - 15.5f;
      tepe[z * 32 + x] = 4.0f * std::exp(-(dx * dx + dz * dz) / 40.0f);
    }
  static SceneBlobExtras xs, x0;
  xs = SceneBlobExtras{}; x0 = SceneBlobExtras{};
  xs.terrain_sculpt[0] = tepe;

  static uint8_t px[3][W * H * 4];
  const Vec3 hedef{7.75f, 0.0f, 7.75f}, goz{7.75f, 9.0f, -6.0f};
  Rec rr{&ren};
  static SceneRuntime rt;
  bool ok_all = true;
  for (int k = 0; k < 3; k++) { // 0: yontmali, 1 ve 2: yontmasiz (kontrol)
    const SceneBlobExtras *x = k == 0 ? &xs : &x0;
    const size_t need = scene_blob_compile_ex(d, x, nullptr, 0);
    void *buf = arena().alloc(need, kSceneBlobAlign);
    SceneBlobView v;
    SceneError err{};
    const bool ok = buf && scene_blob_compile_ex(d, x, buf, need) == need && scene_blob_open(buf, need, &v, &err) &&
                    rt.init(arena(), ren, v, ".");
    CHECK(ok);
    if (!ok) { ok_all = false; break; }
    CHECK((v.terrain_sculpt(0) != nullptr) == (k == 0));
    rt.apply_world(ren);
    ren.set_camera(Mat4::look_at(goz, hedef, {0, 1, 0}), Mat4::perspective(0.9f, (float)W / (float)H, 0.1f, 200.0f));
    ren.begin_frame(0);
    ren.clear_point_lights();
    rt.draw(ren, goz, 0.0f, nullptr);
    const bool f = rhi::offscreen_render_custom(off, oc, rec_main, &rr, &ores, rec_shadow);
    CHECK(f);
    if (!f) { ok_all = false; break; }
    std::memcpy(px[k], ores.pixels, sizeof px[k]);
  }
  if (ok_all) {
    const uint32_t fark = count_diff(px[0], px[1], W * H), kontrol = count_diff(px[1], px[2], W * H);
    std::printf("    [bilgi] yontmali-yontmasiz %u piksel, yontmasiz-yontmasiz %u (%ux%u)\n", fark, kontrol, W, H);
    CHECK(kontrol == 0);
    if (test::gpu_is_virtual(dev.caps().device_name))
      skip("sanal GPU (Apple Paravirtual, CI macOS): yontma piksel farki gercek cihazda olculur");
    else
      CHECK(fark > 1000);
  }
  dev.api().vkDeviceWaitIdle(dev.handle());
  ren.shutdown();
  rhi::offscreen_destroy(off);
  dev.shutdown();
}
