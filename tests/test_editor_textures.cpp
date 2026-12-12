// Editor malzeme doku secicisinin cekirdegi (H4, Tuzaklar 8fb): proje goruntulerini tarama (sahne dizini + dokular/,
// sirali, PNG/JPG disi yok), yuvaya doku baglama (tablo + varlik, gunluge; ayni doku ikinci kez eklenmez; tablo dolunca
// soylenir) ve deneme dokusunu projeye PNG yazma (var olan dosyaya DOKUNULMAZ).
#include <cstdio>
#include <cstring>

#include "app/editor_ui.hpp"
#include "content/image.hpp"
#include "content/scene.hpp"
#include "core/memory/arena.hpp"
#include "tests/test.hpp"

using namespace tulpar::engine;
using namespace tulpar::engine::app;
using namespace tulpar::engine::content;
using namespace tulpar::engine::test;

namespace {
SystemArena &arena() {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(8u << 20, "editor_textures_test");
  return sys;
}
bool yaz(const char *dir, const char *ad, const char *icerik) {
  char p[1200];
  std::snprintf(p, sizeof p, "%s/%s", dir, ad);
  std::FILE *f = std::fopen(p, "wb");
  if (!f) return false;
  std::fputs(icerik, f);
  return std::fclose(f) == 0;
}
} // namespace

ENGINE_TEST(editor_scan_images_lists_project_textures_sorted) {
  char dir[512];
  CHECK(tmp_mkdir(dir, sizeof dir, "doku_tara"));
  CHECK(yaz(dir, "zemin.PNG", "x") && yaz(dir, "agac.jpg", "x") && yaz(dir, "model.gltf", "x") && yaz(dir, "not.txt", "x"));
  CHECK(yaz(dir, ".gizli.png", "x"));
  static char out[8][kScenePathLen];
  // dokular/ henuz yok: yalniz sahne dizini.
  CHECK(editor_scan_images(dir, out, 8) == 2 && !std::strcmp(out[0], "agac.jpg") && !std::strcmp(out[1], "zemin.PNG"));
  // Deneme dokusu dokular/'i yaratir; tarama onu ONEKLE ve sahne blogundan SONRA verir.
  static uint8_t px[4 * 4 * 4];
  for (uint32_t i = 0; i < sizeof px; i++) px[i] = (uint8_t)(i * 7);
  char err[256];
  CHECK(editor_write_sample_texture(dir, "dokular/dama.png", px, 4, 4, err, sizeof err));
  CHECK(editor_scan_images(dir, out, 8) == 3 && !std::strcmp(out[2], "dokular/dama.png"));
  // Yazilan PNG gercekten okunur ve pikseller ayni (oyun bu dosyayi yukleyecek).
  char p[1200];
  std::snprintf(p, sizeof p, "%s/dokular/dama.png", dir);
  ImageRgba img;
  char ie[160];
  const bool okundu = image_load_file(p, &img, ie, sizeof ie);
  CHECK(okundu && img.w == 4 && img.h == 4);
  if (okundu) { CHECK(std::memcmp(img.px, px, sizeof px) == 0); image_free(img); }
  // Var olan dosyanin ustune YAZILMAZ (kullanici duzenlemis olabilir): icerik ayni kalir.
  std::snprintf(p, sizeof p, "%s/dokular/benim.png", dir);
  CHECK(yaz(dir, "dokular/benim.png", "KULLANICI"));
  CHECK(editor_write_sample_texture(dir, "dokular/benim.png", px, 4, 4, err, sizeof err));
  char oku[16] = {0};
  if (std::FILE *f = std::fopen(p, "rb")) { std::fread(oku, 1, sizeof oku - 1, f); std::fclose(f); }
  CHECK(!std::strcmp(oku, "KULLANICI"));
  // Kapasite: alfabetik ILK cap kayit tutulur (readdir sirasina bagli degil).
  CHECK(editor_scan_images(dir, out, 1) == 1 && !std::strcmp(out[0], "agac.jpg"));
}

ENGINE_TEST(editor_set_entity_texture_adds_once_and_undoes) {
  static SceneDesc d;
  scene_desc_reset(d);
  SceneEntity e{};
  std::snprintf(e.name, sizeof e.name, "kup");
  e.components = kSceneModel;
  e.primitive = 10;
  CHECK(d.insert_entity(0, e));
  CHECK(d.insert_entity(1, e));
  SceneHistory h;
  CHECK(h.init(arena(), 32));
  // Yeni doku: tablo + varlik = 2 islem.
  CHECK(editor_set_entity_texture(d, h, 0, kMatTexAlbedo, "dokular/dama.png") == 2);
  CHECK(d.texture_count == 1 && d.entities[0].mat_tex[kMatTexAlbedo] == 0);
  // Ayni doku baska varliga: tablo degismez, 1 islem. Ayni secim tekrar: 0 islem.
  CHECK(editor_set_entity_texture(d, h, 1, kMatTexNormal, "dokular/dama.png") == 1 && d.texture_count == 1);
  CHECK(editor_set_entity_texture(d, h, 1, kMatTexNormal, "dokular/dama.png") == 0);
  // Bosaltma: yalniz varlik.
  CHECK(editor_set_entity_texture(d, h, 1, kMatTexNormal, nullptr) == 1 && d.entities[1].mat_tex[kMatTexNormal] == -1);
  // Geri al zinciri: bosaltma, 2. varlik, 1. varlik, tablo satiri.
  CHECK(h.undo(d) && d.entities[1].mat_tex[kMatTexNormal] == 0);
  CHECK(h.undo(d) && h.undo(d) && h.undo(d) && d.texture_count == 0 && d.entities[0].mat_tex[kMatTexAlbedo] == -1);
  // Tablo dolu: soylenir, varlik degismez.
  for (uint32_t i = 0; i < kSceneMaxTextures; i++) {
    char ad[32];
    std::snprintf(ad, sizeof ad, "d%u.png", i);
    d.add_texture(ad);
  }
  bool dolu = false;
  CHECK(editor_set_entity_texture(d, h, 0, kMatTexOrm, "fazla.png", &dolu) == 0 && dolu && d.entities[0].mat_tex[kMatTexOrm] == -1);
  // KONTROL: tablodaki bir doku dolu tabloda da baglanir (dolu = yalniz YENI satir).
  CHECK(editor_set_entity_texture(d, h, 0, kMatTexOrm, "d3.png", &dolu) == 1 && !dolu && d.entities[0].mat_tex[kMatTexOrm] == 3);
  // Gecersiz yuva / varlik: islem yok.
  CHECK(editor_set_entity_texture(d, h, 0, kMatTexSlots, "d3.png") == 0 && editor_set_entity_texture(d, h, 9, 0, "d3.png") == 0);
}
