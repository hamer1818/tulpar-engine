// Arazi yontmasi SURUMLERI (E12, 2026-12-04). Eskiden firca darbeleri yuvayi yerinde degistiriyordu: gecmise yalniz
// ilk darbe giriyor, sonrakiler geri alinamiyordu. Burada editorun kullandigi cekirdek olculur: her surum yeni yuva
// ve kaynagin kopyasi; geri al eski yuvaya doner ve eski yuvanin degerleri DEGISMEMISTIR; olu yuva (sahne ve gecmis
// disinda) yeniden kullanilir; yer kalmayinca -1 ve gecmis kirpilarak (drop_oldest) yer acilir.
#include <cstdio>
#include <cstring>

#include "app/editor_sculpt.hpp"
#include "app/editor_ui.hpp"
#include "content/scene.hpp"
#include "core/memory/arena.hpp"
#include "tests/test.hpp"

using namespace tulpar::engine;
using namespace tulpar::engine::app;
using namespace tulpar::engine::content;

namespace {
SystemArena &arena() {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(8u << 20, "editor_sculpt_test");
  return sys;
}
// Darbe: yeni surum + varliga bagla (editorun get_or_create_terrain_deltas'inin cekirdegi) + yuvaya deger yaz.
int32_t darbe(SculptPool &p, Arena &a, SceneDesc &d, SceneHistory &h, uint32_t ent, float deger) {
  if (h.redo_count()) h.drop_oldest(); // editor de boyle: yeni islem yinele kuyrugunu zaten silecek
  const int32_t yeni = sculpt_new_version(p, a, d, h, d.entities[ent].terrain_sculpt, 8, 8);
  if (yeni < 0) return -1;
  SceneEntity after = d.entities[ent];
  after.terrain_sculpt = yeni;
  if (!h.set_entity(d, ent, after)) return -1;
  p.layers[yeni].deltas[0] += deger; // darbe: kopyanin ustune
  return yeni;
}
float ilk(const SculptPool &p, const SceneDesc &d, uint32_t ent) {
  const int32_t s = d.entities[ent].terrain_sculpt;
  return s >= 0 ? p.layers[s].deltas[0] : 0.0f;
}
} // namespace

ENGINE_TEST(editor_sculpt_versions_undo_and_reuse) {
  static SceneDesc d;
  scene_desc_reset(d);
  SceneEntity t{};
  std::snprintf(t.name, sizeof t.name, "arazi");
  t.components = kSceneTerrain;
  t.terrain_width = t.terrain_height = 8;
  CHECK(d.insert_entity(0, t));
  SceneHistory h;
  CHECK(h.init(arena(), 4)); // kucuk gecmis: kirpma da olculsun
  // TAM 4 surum sigan arena. Ayirma bedeli olculur (ENGINE_MEM_CANARY acikken ayirma basina ek bayt var).
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(1u << 20, "editor_sculpt_kucuk");
  Arena olcu;
  CHECK(sys.carve(olcu, 8192, "sculpt_olcu", OverflowPolicy::ReturnNull));
  olcu.alloc_array<float>(64);
  const size_t ilk_bedel = olcu.used();
  olcu.alloc_array<float>(64);
  const size_t adim = olcu.used() - ilk_bedel;
  Arena a;
  CHECK(sys.carve(a, ilk_bedel + 3 * adim + adim / 2, "sculpt_kucuk", OverflowPolicy::ReturnNull));
  std::printf("    [bilgi] 8x8 yontma surumu arenada %zu B (ilk %zu B)\n", adim, ilk_bedel);
  static SculptPool p;
  p.reset();
  // Uc darbe: 1, 2, 3 -> toplam 6. Her biri ayri yuva.
  const int32_t s1 = darbe(p, a, d, h, 0, 1.0f), s2 = darbe(p, a, d, h, 0, 2.0f), s3 = darbe(p, a, d, h, 0, 3.0f);
  CHECK(s1 == 0 && s2 == 1 && s3 == 2 && ilk(p, d, 0) == 6.0f);
  // Geri al: 3, 1, 0 — ESKI yuvalarin degerleri degismemis (yerinde yazilsaydi hepsi 6 olurdu).
  CHECK(h.undo(d) && ilk(p, d, 0) == 3.0f);
  CHECK(h.undo(d) && ilk(p, d, 0) == 1.0f);
  CHECK(h.undo(d) && d.entities[0].terrain_sculpt == -1 && ilk(p, d, 0) == 0.0f);
  // Yinele: geri gelir.
  CHECK(h.redo(d) && h.redo(d) && ilk(p, d, 0) == 3.0f);
  // Yeni darbe yinele kuyrugunu (s3) siler: s3 OLU, ama arenada hala yer var -> yeni tampon (s3 degil).
  const int32_t s4 = darbe(p, a, d, h, 0, 10.0f);
  CHECK(s4 == 3 && ilk(p, d, 0) == 13.0f && p.allocated == 4 && p.reused == 0);
  CHECK(!sculpt_slot_live(d, h, s3) && sculpt_slot_live(d, h, s1) && sculpt_slot_live(d, h, s4));
  // Arena dolu: olu s3 yeniden kullanilir (sahnede de gecmiste de yok).
  const int32_t s5 = darbe(p, a, d, h, 0, 100.0f);
  CHECK(s5 == s3 && p.reused == 1 && ilk(p, d, 0) == 113.0f);
  // Gecmis 4 islem (s1, s2, s4, s5) ve 4 yuvanin hepsi canli: yer YOK -> -1 (sessiz bozma yok).
  CHECK(h.count() == 4 && sculpt_new_version(p, a, d, h, d.entities[0].terrain_sculpt, 8, 8) == -1);
  // Gecmisi kirp: en eski islem (-1 -> s1) duser ama s1 hala ikinci islemin (s1 -> s2) 'before'u: canli, yer yok.
  // Bir kirpma daha (s1 -> s2 duser): s1 olur ve yeniden kullanilir.
  CHECK(h.drop_oldest() && sculpt_new_version(p, a, d, h, d.entities[0].terrain_sculpt, 8, 8) == -1);
  CHECK(h.drop_oldest());
  const int32_t s6 = darbe(p, a, d, h, 0, 1000.0f);
  CHECK(s6 == s1 && ilk(p, d, 0) == 1113.0f && p.reused == 2);
  // Kalan gecmis hala dogru geri alir: 113, 13.
  CHECK(h.undo(d) && ilk(p, d, 0) == 113.0f && h.undo(d) && ilk(p, d, 0) == 13.0f);
  // KONTROL: boyu farkli kaynak kopyalanmaz (sifir) ve kucuk izgara reddedilir.
  CHECK(sculpt_new_version(p, a, d, h, 0, 1, 8) == -1);
}

ENGINE_TEST(editor_history_drop_oldest_keeps_order) {
  static SceneDesc d;
  scene_desc_reset(d);
  SceneEntity e{};
  std::snprintf(e.name, sizeof e.name, "k");
  CHECK(d.insert_entity(0, e));
  SceneHistory h;
  CHECK(h.init(arena(), 8));
  OpGroups g;
  for (int i = 1; i <= 4; i++) {
    SceneEntity x = d.entities[0];
    x.pos.x = (float)i;
    CHECK(h.set_entity(d, 0, x));
    g.push(1);
  }
  // Yinele kuyrugu varsa ONCE o gider (bir sonraki islem onu zaten silerdi).
  CHECK(h.undo(d) && g.undo_size() == 1 && d.entities[0].pos.x == 3.0f);
  CHECK(h.drop_oldest() && h.count() == 3 && h.undo_count() == 3);
  g.drop_oldest_op();
  CHECK(g.count() == 3 && g.cursor() == 3);
  // Sonra en eski: kalan 2 islem 3 -> 2 -> 1 geri alir, 0'a inemez (o islem dustu).
  CHECK(h.drop_oldest() && h.count() == 2);
  g.drop_oldest_op();
  CHECK(g.count() == 2 && g.cursor() == 2);
  CHECK(h.undo(d) && d.entities[0].pos.x == 2.0f && h.undo(d) && d.entities[0].pos.x == 1.0f && !h.undo(d));
  // KONTROL: hepsi geri alinmis ve yinele kuyrugu dolu: drop yinele'yi siler, sonra dusecek bir sey yok.
  CHECK(h.drop_oldest() && h.count() == 0 && !h.drop_oldest());
}
