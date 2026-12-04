// Malzeme dokulari (H4, Tuzaklar 8fb): sahne metni `doku "yol"` tablosunu ve varligin `malzeme_doku` satirini
// gidis-donus tasir (tanimsiz indeks / aralik disi / yineleme REDDEDILIR), gecmis dokuyu geri alir, prefab indeksleri
// esler, blob v16 bit-tam tasir (dusmanca kayit reddedilir) ve SceneRuntime dokuyu dosyadan yukleyip CIZER: dokulu kup
// dokusuz kupten farkli, iki dokusuz kare ayni (kontrol), dosyasi olmayan doku dokusuz kareyle BIT-TAM ayni (sayilir).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <stb_image_write.h>

#include "content/prefab.hpp"
#include "content/primitives.hpp"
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
  if (sys.capacity() == 0) sys.reserve(96u << 20, "material_textures_test");
  return sys;
}
// Iki doku + iki kup: biri dokulu (renk 0, ORM 1), digeri dokusuz.
void sahne(SceneDesc &d) {
  scene_desc_reset(d);
  CHECK(d.add_texture("dokular/tas.png") == 0);
  CHECK(d.add_texture("orm.jpg") == 1);
  SceneEntity e{};
  std::snprintf(e.name, sizeof e.name, "dokulu");
  e.components = kSceneModel;
  e.primitive = (int32_t)kPrimitiveCube;
  e.mat_tex[kMatTexAlbedo] = 0;
  e.mat_tex[kMatTexOrm] = 1;
  e.mat_normal_scale = 0.5f;
  e.mat_occlusion = 0.75f;
  CHECK(d.insert_entity(0, e));
  SceneEntity f{};
  std::snprintf(f.name, sizeof f.name, "duz");
  f.components = kSceneModel;
  f.primitive = (int32_t)kPrimitiveCube;
  CHECK(d.insert_entity(1, f));
}
bool parse_text(const char *s, SceneDesc *out) {
  SceneError err{};
  return scene_parse(s, std::strlen(s), out, &err);
}
// buf'taki ilk `a`yi `b` ile degistirir (reddetme senaryolari gecerli metinden turetilir).
bool degistir(char *buf, size_t cap, const char *a, const char *b) {
  char *p = std::strstr(buf, a);
  if (!p) return false;
  const size_t la = std::strlen(a), lb = std::strlen(b), kalan = std::strlen(p + la);
  if ((size_t)(p - buf) + lb + kalan + 1 > cap) return false;
  std::memmove(p + lb, p + la, kalan + 1);
  std::memcpy(p, b, lb);
  return true;
}
} // namespace

ENGINE_TEST(scene_material_textures_roundtrip_in_text) {
  static SceneDesc d, g;
  static char buf[64 * 1024], bozuk[64 * 1024];
  sahne(d);
  scene_write(d, buf, sizeof buf);
  CHECK(std::strstr(buf, "doku \"dokular/tas.png\"\ndoku \"orm.jpg\"\n") != nullptr);
  CHECK(std::strstr(buf, "  malzeme_doku 0 -1 1 -1 0.5 0.75\n") != nullptr);
  CHECK(parse_text(buf, &g));
  CHECK(g.texture_count == 2 && !std::strcmp(g.textures[1], "orm.jpg"));
  CHECK(g.entity_count == 2 && scene_entity_equal(d.entities[0], g.entities[0]) && scene_entity_equal(d.entities[1], g.entities[1]));
  // KONTROL: dokusuz varlik satir yazmaz (tek malzeme_doku satiri var), esitlik yuvayi gercekten karsilastirir.
  const char *ilk = std::strstr(buf, "malzeme_doku");
  CHECK(ilk && std::strstr(ilk + 1, "malzeme_doku") == nullptr);
  SceneEntity x = g.entities[0];
  x.mat_tex[kMatTexOrm] = -1;
  CHECK(!scene_entity_equal(d.entities[0], x));
  // Reddedilenler: tablo disi indeks, -2, aralik disi AO / olcek, yinelenen / bos doku, eksik jeton, iki satir.
  struct Bozma { const char *a, *b; } const bozmalar[] = {
      {"malzeme_doku 0 -1 1", "malzeme_doku 2 -1 1"},
      {"malzeme_doku 0 -1 1", "malzeme_doku -2 -1 1"},
      {" 0.5 0.75\n", " 0.5 1.5\n"},
      {" 0.5 0.75\n", " 99 0.75\n"},
      {"doku \"orm.jpg\"", "doku \"dokular/tas.png\""},
      {"doku \"orm.jpg\"", "doku \"\""},
      {" 0.5 0.75\n", " 0.5\n"},
      {"  malzeme_doku 0 -1 1 -1 0.5 0.75\n", "  malzeme_doku 0 -1 1 -1 0.5 0.75\n  malzeme_doku 0 -1 1 -1 0.5 0.75\n"},
  };
  for (const Bozma &bz : bozmalar) {
    std::memcpy(bozuk, buf, sizeof bozuk);
    const bool degisti = degistir(bozuk, sizeof bozuk, bz.a, bz.b);
    CHECK(degisti);
    const bool ok = degisti && parse_text(bozuk, &g);
    if (ok) std::printf("    [hata] kabul edildi: %s -> %s\n", bz.a, bz.b);
    CHECK(!ok);
  }
  // Doku tablosu varliktan SONRA gelirse indeks tanimsizdir (satir sirasi sozlesmedir).
  std::memcpy(bozuk, buf, sizeof bozuk);
  CHECK(degistir(bozuk, sizeof bozuk, "doku \"dokular/tas.png\"\ndoku \"orm.jpg\"\n", ""));
  std::strcat(bozuk, "doku \"dokular/tas.png\"\ndoku \"orm.jpg\"\n");
  CHECK(!parse_text(bozuk, &g));
}

ENGINE_TEST(scene_history_undoes_texture_only_when_unreferenced) {
  static SceneDesc d;
  sahne(d);
  d.texture_count = 0; // tablo bos, varliklarin yuvalari da bos
  for (uint32_t i = 0; i < d.entity_count; i++)
    for (uint32_t s = 0; s < kMatTexSlots; s++) d.entities[i].mat_tex[s] = -1;
  SceneHistory h;
  CHECK(h.init(arena(), 16));
  int32_t idx = -9;
  CHECK(h.add_texture(d, "a.png", &idx) && idx == 0 && d.texture_count == 1);
  CHECK(!h.add_texture(d, "a.png", &idx) && idx == 0 && d.texture_count == 1); // var olan: islem yok, indeks doner
  SceneEntity e = d.entities[0];
  e.mat_tex[kMatTexAlbedo] = 0;
  CHECK(h.set_entity(d, 0, e));
  CHECK(h.undo(d) && d.entities[0].mat_tex[kMatTexAlbedo] == -1);
  CHECK(h.undo(d) && d.texture_count == 0);
  CHECK(h.redo(d) && d.texture_count == 1 && !std::strcmp(d.textures[0], "a.png"));
  CHECK(h.redo(d) && d.entities[0].mat_tex[kMatTexAlbedo] == 0);
  // KONTROL: dokuya gunluk DISINDAN baska bir varlik da baglandiysa geri alma reddeder (kopuk indeks birakmaz).
  SceneHistory h2;
  CHECK(h2.init(arena(), 4));
  CHECK(h2.add_texture(d, "b.png", &idx) && idx == 1);
  d.entities[1].mat_tex[kMatTexNormal] = 1;
  CHECK(!h2.undo(d) && d.texture_count == 2);
  d.entities[1].mat_tex[kMatTexNormal] = -1;
  CHECK(h2.undo(d) && d.texture_count == 1);
}

ENGINE_TEST(prefab_maps_material_texture_indices) {
  static SceneDesc src, pf, dst;
  sahne(src);
  // Kaynak sahnede yalniz ORM dokusunu kullanan bir varlik: prefab'a YALNIZ o doku tasinir, indeks 0'a esler.
  SceneEntity e = src.entities[1];
  e.mat_tex[kMatTexEmissive] = 1;
  src.entities[1] = e;
  CHECK(prefab_extract(src, 1, &pf) == 1);
  CHECK(pf.texture_count == 1 && !std::strcmp(pf.textures[0], "orm.jpg") && pf.entities[0].mat_tex[kMatTexEmissive] == 0);
  // Hedef sahnede orm.jpg zaten 3. satirda: yeni satir eklenmez, indeks 2'ye esler.
  scene_desc_reset(dst);
  dst.add_texture("x.png");
  dst.add_texture("y.png");
  dst.add_texture("orm.jpg");
  SceneHistory h;
  CHECK(h.init(arena(), 16));
  uint32_t first = 0, ops = 0;
  CHECK(prefab_instantiate(dst, h, pf, Vec3{0, 0, 0}, &first, &ops) == 1);
  CHECK(dst.texture_count == 3 && dst.entities[first].mat_tex[kMatTexEmissive] == 2 && ops == 1);
  // KONTROL: hedefte yoksa eklenir (gunluge: 1 doku + 1 varlik).
  scene_desc_reset(dst);
  SceneHistory h2;
  CHECK(h2.init(arena(), 16));
  CHECK(prefab_instantiate(dst, h2, pf, Vec3{0, 0, 0}, &first, &ops) == 1);
  CHECK(dst.texture_count == 1 && dst.entities[first].mat_tex[kMatTexEmissive] == 0 && ops == 2);
}

ENGINE_TEST(scene_blob_carries_material_textures_bit_exact) {
  static SceneDesc d;
  sahne(d);
  const size_t need = scene_blob_compile_ex(d, nullptr, nullptr, 0);
  uint8_t *buf = static_cast<uint8_t *>(arena().alloc(need, kSceneBlobAlign));
  CHECK(buf && scene_blob_compile_ex(d, nullptr, buf, need) == need);
  if (!buf) return;
  SceneBlobView v;
  SceneError err{};
  CHECK(scene_blob_open(buf, need, &v, &err));
  CHECK(v.h->texture_count == 2 && !std::strcmp(v.texture_path(0), "dokular/tas.png") && !std::strcmp(v.texture_path(1), "orm.jpg"));
  CHECK(v.h->material_count == 1);
  const SceneBlobMaterial *m = v.material_of(0);
  CHECK(m && m->tex[0] == 0 && m->tex[1] == -1 && m->tex[2] == 1 && m->tex[3] == -1 && m->normal_scale == 0.5f && m->occlusion == 0.75f);
  CHECK(v.material_of(1) == nullptr); // KONTROL: dokusuz varligin kaydi yok
  // Dusmanca blob: her bozma ayri kopyada reddedilir (ozet alani asagida yeniden hesaplanmaz; open ozeti once denetliyorsa
  // bozma yine reddedilir — burada olculen REDDIN kendisi, mesaj degil).
  uint8_t *kopya = static_cast<uint8_t *>(arena().alloc(need, kSceneBlobAlign));
  CHECK(kopya);
  if (!kopya) return;
  const size_t moff = v.h->material_offset;
  auto bozuk_reddedilir = [&](void (*boz)(SceneBlobMaterial &)) {
    std::memcpy(kopya, buf, need);
    boz(*reinterpret_cast<SceneBlobMaterial *>(kopya + moff));
    SceneBlobView bv;
    SceneError be{};
    return !scene_blob_open(kopya, need, &bv, &be);
  };
  CHECK(bozuk_reddedilir([](SceneBlobMaterial &x) { x.tex[0] = 2; }));
  CHECK(bozuk_reddedilir([](SceneBlobMaterial &x) { x.tex[1] = -2; }));
  CHECK(bozuk_reddedilir([](SceneBlobMaterial &x) { x.entity = 99; }));
  CHECK(bozuk_reddedilir([](SceneBlobMaterial &x) { x.occlusion = 2.0f; }));
  CHECK(bozuk_reddedilir([](SceneBlobMaterial &x) { x.reserved = 1; }));
  // KONTROL: degistirmeden kopya acilir (yukaridaki redler kopyalamadan degil, bozmadan).
  CHECK(!bozuk_reddedilir([](SceneBlobMaterial &) {}));
  // Dokusuz sahne: tablo yok, isaretciler bos.
  static SceneDesc p;
  sahne(p);
  p.texture_count = 0;
  for (uint32_t s = 0; s < kMatTexSlots; s++) p.entities[0].mat_tex[s] = -1;
  const size_t pn = scene_blob_compile_ex(p, nullptr, nullptr, 0);
  void *pb = arena().alloc(pn, kSceneBlobAlign);
  SceneBlobView pv;
  CHECK(pb && scene_blob_compile_ex(p, nullptr, pb, pn) == pn && scene_blob_open(pb, pn, &pv, &err));
  CHECK(pv.h->texture_count == 0 && pv.h->material_count == 0 && pv.textures == nullptr && pv.materials == nullptr && pn < need);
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

// Oyun tarafi: SceneRuntime dokuyu SAHNE DIZININE gore dosyadan yukler ve kupun malzemesine baglar. Dort kare:
// 0 dokulu (kirmizi-mavi dama PNG), 1 ve 2 dokusuz (kontrol: ayni), 3 dosyasi olmayan doku (dokusuz kareyle BIT-TAM ayni,
// textures_failed 1). Ikinci dokulu yukleme onbellekten gelir (textures_reused 1, yeni doku yok).
ENGINE_TEST(scene_runtime_draws_material_texture_offscreen) {
  if (!rhi::vk_api_load(g_api)) { skip("Vulkan loader yok"); return; }
  rhi::Device dev;
  rhi::DeviceConfig dc;
  if (!dev.init(arena(), g_api, dc)) { skip("Vulkan cihazi yok"); return; }
  const uint32_t W = 192, H = 128;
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

  char dir[512];
  CHECK(tmp_mkdir(dir, sizeof dir, "malzeme_doku"));
  char png[600];
  std::snprintf(png, sizeof png, "%s/dama.png", dir);
  static uint8_t dama[16 * 16 * 4];
  for (uint32_t y = 0; y < 16; y++)
    for (uint32_t x = 0; x < 16; x++) {
      uint8_t *q = dama + (y * 16 + x) * 4;
      const bool k = ((x / 4) + (y / 4)) & 1u;
      q[0] = k ? 230 : 20; q[1] = 20; q[2] = k ? 20 : 230; q[3] = 255;
    }
  // stb'nin stdio yazicisi derlenmiyor (content/vendored_impl.c): fonksiyon yazicisiyla dosyaya.
  std::FILE *pf = std::fopen(png, "wb");
  CHECK(pf != nullptr);
  if (pf) {
    CHECK(stbi_write_png_to_func([](void *c, void *data, int n) { std::fwrite(data, 1, (size_t)n, static_cast<std::FILE *>(c)); }, pf,
                                 16, 16, 4, dama, 16 * 4) != 0);
    std::fclose(pf);
  }

  static SceneDesc d;
  scene_desc_reset(d);
  SceneEntity e{};
  std::snprintf(e.name, sizeof e.name, "kup");
  e.components = kSceneModel;
  e.primitive = (int32_t)kPrimitiveCube;
  e.scale = Vec3{3, 3, 3};
  CHECK(d.insert_entity(0, e));

  static uint8_t px[4][W * H * 4];
  const Vec3 hedef{0, 0, 0}, goz{4.0f, 3.5f, -5.0f};
  Rec rr{&ren};
  static SceneRuntime rt;
  bool ok_all = true;
  SceneRuntimeStats st[5];
  for (int k = 0; k < 5; k++) { // 0 dokulu, 1-2 dokusuz, 3 dosyasi yok, 4 dokulu (onbellek)
    d.texture_count = 0;
    d.entities[0].mat_tex[kMatTexAlbedo] = -1;
    if (k == 0 || k == 4) d.entities[0].mat_tex[kMatTexAlbedo] = d.add_texture("dama.png");
    if (k == 3) d.entities[0].mat_tex[kMatTexAlbedo] = d.add_texture("olmayan.png");
    const size_t need = scene_blob_compile_ex(d, nullptr, nullptr, 0);
    void *buf = arena().alloc(need, kSceneBlobAlign);
    SceneBlobView v;
    SceneError err{};
    const bool ok = buf && scene_blob_compile_ex(d, nullptr, buf, need) == need && scene_blob_open(buf, need, &v, &err) &&
                    rt.init(arena(), ren, v, dir);
    CHECK(ok);
    if (!ok) { ok_all = false; break; }
    st[k] = rt.stats();
    if (k == 4) break; // yalniz sayaclar
    rt.apply_world(ren);
    ren.set_camera(Mat4::look_at(goz, hedef, {0, 1, 0}), Mat4::perspective(0.9f, (float)W / (float)H, 0.1f, 100.0f));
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
    const bool yok_ayni = std::memcmp(px[3], px[1], sizeof px[1]) == 0;
    std::printf("    [bilgi] dokulu-dokusuz %u piksel, dokusuz-dokusuz %u, dosyasiz=dokusuz %s (%ux%u); "
                "sayac yuklenen %u/%u/%u, yeniden %u, kurulamayan %u\n",
                fark, kontrol, yok_ayni ? "evet" : "HAYIR", W, H, st[0].textures_loaded, st[1].textures_loaded, st[4].textures_loaded,
                st[4].textures_reused, st[3].textures_failed);
    CHECK(kontrol == 0 && yok_ayni);
    CHECK(st[0].textures_loaded == 1 && st[0].textures_failed == 0 && st[1].textures_loaded == 0);
    CHECK(st[3].textures_failed == 1 && std::strstr(st[3].texture_error, "olmayan.png") != nullptr);
    CHECK(st[4].textures_loaded == 0 && st[4].textures_reused == 1);
    if (test::gpu_is_virtual(dev.caps().device_name))
      skip("sanal GPU (Apple Paravirtual, CI macOS): doku piksel farki gercek cihazda olculur");
    else
      CHECK(fark > 500);
  }
  dev.api().vkDeviceWaitIdle(dev.handle());
  ren.shutdown();
  rhi::offscreen_destroy(off);
  dev.shutdown();
}
