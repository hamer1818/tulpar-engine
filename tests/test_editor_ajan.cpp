// Ajan sahne komutlarinin saf parcalari (app/editor_ajan.hpp, docs/YAPAY-ZEKA.md). Editore bagli yol
// (canli oturum + MCP) tools/ajan_kapi.py'de.
#include "tests/test.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "app/editor_ajan.hpp"
#include "core/memory/arena.hpp"

using namespace tulpar::engine;
using namespace tulpar::engine::app;

namespace {
constexpr size_t kCap = 256 * 1024;
char g_metin[kCap], g_yama[kCap];
content::SceneDesc g_d, g_gecici, g_yeni, g_once;   // SceneDesc yuzlerce KB
content::SceneEntity g_e;

const char *kSahne = "tulpar-sahne 1\n"
                     "kaynak \"a.gltf\"\n"
                     "nesne \"Kup\"\n  konum 1 2 3\n  model kaynak 0 1 1 1\n  ilkel 10\n  govde kutu 0.5 0.5 0.5 sabit\n  tetik\n"
                     "  ozellik_sayi \"can\" 5\nson\n"
                     "nesne \"Kup\"\nson\n"
                     "nesne \"Lamba\"\n  ebeveyn 0\n  isik 1 1 1 2 5 nokta\nson\n";

bool kur(const char *m, content::SceneDesc *d) {
  content::SceneError e{};
  const bool ok = content::scene_parse(m, std::strlen(m), d, &e);
  if (!ok) std::printf("    [bilgi] %s\n", e.msg);
  return ok;
}
// Kanonik metin karsilastirmasi: dosyaya giden HER sey (tablolar, dunya, varliklar).
bool ayni_sahne(const content::SceneDesc &a, const content::SceneDesc &b) {
  static char x[kCap], y[kCap];
  return content::scene_write(a, x, kCap) == content::scene_write(b, y, kCap) && !std::strcmp(x, y);
}
template <size_t N> bool yama(uint32_t i, const char *const (&s)[N], char *err, size_t cap, const char *ad = nullptr) {
  return ajan_varlik_yama(g_d, i, ad, s, (uint32_t)N, g_metin, g_yama, kCap, &g_gecici, &g_e, err, cap);
}
} // namespace

ENGINE_TEST(ajan_json_kacis_ve_tasma) {
  char b[128];
  JsonSatir j(b, sizeof b);
  j.ham("{").anahtar("ad").metin("a\"b\\c\n\x01").anahtar("n").tam(-3).anahtar("f").sayi(0.1f).anahtar("nan").sayi(std::nanf("")).ham("}");
  CHECK(!std::strcmp(j.str(), "{\"ad\":\"a\\\"b\\\\c\\n\\u0001\",\"n\":-3,\"f\":0.1,\"nan\":null}"));
  // Sigmayan satir YARIM yazilmaz: bos doner ve tasti() der.
  char k[8];
  JsonSatir t(k, sizeof k);
  t.ham("{").anahtar("uzun_anahtar").tam(1).ham("}");
  CHECK(t.tasti() && t.str()[0] == 0);
}

ENGINE_TEST(ajan_varlik_hedefi) {
  CHECK(kur(kSahne, &g_d));
  char e[256];
  CHECK(ajan_varlik_bul(g_d, "Lamba", e, sizeof e) == 2);
  CHECK(ajan_varlik_bul(g_d, "#1", e, sizeof e) == 1);
  CHECK(ajan_varlik_bul(g_d, "#3", e, sizeof e) == -1);
  // Ayni adli iki varlik: ilkini SESSIZCE secmez, indeksleri soyler.
  CHECK(ajan_varlik_bul(g_d, "Kup", e, sizeof e) == -1);
  CHECK(std::strstr(e, "#0") && std::strstr(e, "#1"));
  CHECK(ajan_varlik_bul(g_d, "lam", e, sizeof e) == -1);
  CHECK(std::strstr(e, "Lamba") != nullptr); // benzer ad onerisi
}

ENGINE_TEST(ajan_varlik_yamasi) {
  CHECK(kur(kSahne, &g_d));
  char e[400];
  {
    const char *const s[] = {"konum 4 5 6", "ozellik_tam \"can\" 9", "-tetik", "malzeme 1 0.2 0.5 0 0 0 1"};
    CHECK(yama(0, s, e, sizeof e));
    CHECK(g_e.pos.x == 4 && g_e.pos.y == 5 && g_e.pos.z == 6);
    CHECK(!g_e.body_sensor && g_e.roughness == 0.2f);
    CHECK(g_e.prop_count == 1 && g_e.props[0].type == content::kScenePropTam && g_e.props[0].v[0] == 9.0f); // tur degisti, YINELENMEDI
    CHECK(g_e.asset == 0 && g_e.primitive == 10);           // dokunulmayan alanlar kalir
    CHECK(g_d.entities[0].pos.x == 1);                      // sahneye dokunulmaz
  }
  {
    // `ilkel` kaynaga tercih edilir: eski ilkel satiri kalsaydi model degismezdi.
    const char *const s[] = {"model kaynak 0 1 0 0"};
    CHECK(yama(0, s, e, sizeof e) && g_e.asset == 0 && g_e.primitive < 0);
    const char *const s2[] = {"model ilkel 11 1 0 0"};
    CHECK(yama(0, s2, e, sizeof e) && g_e.primitive == 11);
  }
  {
    const char *const s[] = {"ebeveyn \"Lamba\""};
    CHECK(yama(1, s, e, sizeof e) && g_e.parent == 2);
    const char *const d[] = {"ebeveyn \"Lamba\""};
    CHECK(!yama(0, d, e, sizeof e) && std::strstr(e, "dongu")); // Lamba zaten 0'in cocugu
    const char *const y[] = {"ebeveyn \"Yok\""};
    CHECK(!yama(1, y, e, sizeof e) && std::strstr(e, "Yok"));
  }
  // Reddedilenler: her biri sebebini HATALI SATIRLA soyler.
  { const char *const s[] = {"konum 1 x 3"}; CHECK(!yama(0, s, e, sizeof e) && std::strstr(e, "konum 1 x 3") && !std::strstr(e, "satir ")); }
  { const char *const s[] = {"uydurma 1"}; CHECK(!yama(0, s, e, sizeof e) && std::strstr(e, "bilinmeyen anahtar")); }
  { const char *const s[] = {"-isik"}; CHECK(!yama(0, s, e, sizeof e) && std::strstr(e, "-isik")); }
  { const char *const s[] = {"-nesne"}; CHECK(!yama(0, s, e, sizeof e)); }
  { const char *const s[] = {"konum 1 2 3\nson\nnesne \"kacak\""}; CHECK(!yama(0, s, e, sizeof e)); } // satir enjeksiyonu
  { const char *const s[] = {"son"}; CHECK(!yama(0, s, e, sizeof e)); }
  { const char *const s[] = {"nesne \"Kup\""}; CHECK(!yama(2, s, e, sizeof e) && std::strstr(e, "kullaniliyor")); }
  { const char *const s[] = {"nesne \"Yeni\""}; CHECK(yama(2, s, e, sizeof e) && !std::strcmp(g_e.name, "Yeni") && g_e.parent == 0); }
}

ENGINE_TEST(ajan_yeni_varlik) {
  CHECK(kur(kSahne, &g_d));
  char e[400];
  const char *const s[] = {"konum 0 1 0", "cokgen 1 4 0 0 4 0 4 4 0 4", "cokgen_delik 3 1 1 2 1 1 2", "cokgen_delik 3 3 3 3.5 3 3 3.5"};
  CHECK(yama(3, s, e, sizeof e, "Oda"));
  CHECK(!std::strcmp(g_e.name, "Oda") && (g_e.components & content::kScenePoly) && g_e.poly_hole_n == 6); // ayni cagrida iki delik
  CHECK(!yama(3, s, e, sizeof e, "Lamba"));                                    // ad dolu
  CHECK(!yama(3, s, e, sizeof e, "bir\"tirnak"));
  CHECK(!yama(3, s, e, sizeof e, "otuz_bir_bayti_asan_cok_uzun_bir_ad"));       // sessizce KIRPILMAZ
  CHECK(!yama(3, s, e, sizeof e, ""));
}

ENGINE_TEST(ajan_dunya_yamasi) {
  CHECK(kur(kSahne, &g_d));
  content::SceneWorld w;
  char e[300];
  const char *const s[] = {"isik-gunes 0.25", "sis acik 1 0.02 5 100 0.08 0 1 0 0 0.5"};
  CHECK(ajan_dunya_yama(g_d, s, 2, g_metin, kCap, &g_gecici, &w, e, sizeof e));
  CHECK(w.sun_diffuse == 0.25f && w.fog_enabled && w.fog_type == 1 && w.ambient.x == g_d.ambient.x);
  const char *const v[] = {"nesne \"kacak\""};
  CHECK(!ajan_dunya_yama(g_d, v, 1, g_metin, kCap, &g_gecici, &w, e, sizeof e));
  content::scene_write(g_d, g_metin, kCap);
  ajan_dunya_metni(g_metin);
  CHECK(std::strstr(g_metin, "isik-gunes") && !std::strstr(g_metin, "kaynak") && !std::strstr(g_metin, "nesne") && !std::strstr(g_metin, "tulpar-sahne"));
}

// Fark uygulanir, TEK grup geri alinca sahne bayt bayt eski haline doner; yinele yeni hali getirir.
ENGINE_TEST(ajan_sahne_farki_geri_alinir) {
  SystemArena a;
  CHECK(a.reserve(8u << 20, "test_ajan"));
  content::SceneHistory h;
  CHECK(h.init(a, 64));
  CHECK(kur(kSahne, &g_d));
  g_once = g_d;
  // Kaynak sirasi FARKLI (b.gltf one gecti), ebeveynli varlik silindi, biri degisti, iki yeni geldi (biri otekinin cocugu).
  CHECK(kur("tulpar-sahne 1\nisik-gunes 0.1\nkaynak \"b.gltf\"\nkaynak \"a.gltf\"\n"
            "nesne \"Kup\"\n  konum 9 2 3\n  model kaynak 1 1 1 1\nson\n"
            "nesne \"Kup\"\nson\n"
            "nesne \"Direk\"\n  model kaynak 0 1 1 1\n  ebeveyn 3\nson\n"
            "nesne \"Kok\"\nson\n",
            &g_yeni));
  AjanFark f;
  char e[300];
  CHECK(ajan_sahne_uygula(g_d, h, 64, g_yeni, &f, e, sizeof e));
  std::printf("    [bilgi] fark: islem %u, +%u -%u ~%u, kaynak %u, dunya %d\n", f.islem, f.eklenen, f.silinen, f.degisen, f.yeni_kaynak, f.dunya ? 1 : 0);
  CHECK(f.islem == h.undo_count());
  CHECK(f.eklenen == 1 && f.silinen == 0 && f.degisen == 2 && f.yeni_kaynak == 1 && f.dunya);
  CHECK(g_d.entity_count == 4 && g_d.sun_diffuse == 0.1f);
  CHECK(!std::strcmp(g_d.assets[g_d.entities[0].asset], "a.gltf") && !std::strcmp(g_d.assets[g_d.entities[2].asset], "b.gltf")); // indeks cevrildi
  CHECK(g_d.entities[2].parent == 3);
  static content::SceneDesc son;
  son = g_d;
  for (uint32_t i = 0; i < f.islem; i++) CHECK(h.undo(g_d));
  CHECK(ayni_sahne(g_d, g_once));
  for (uint32_t i = 0; i < f.islem; i++) CHECK(h.redo(g_d));
  CHECK(ayni_sahne(g_d, son));
  // Ebeveyn SILINIRKEN cocuk kalir: cocuk yeni metindeki yerine (koke) oturur, ve yine geri alinir.
  h.clear();
  CHECK(kur("tulpar-sahne 1\nkaynak \"a.gltf\"\nnesne \"A\"\n  ebeveyn 1\nson\nnesne \"B\"\nson\n", &g_d));
  g_once = g_d;
  CHECK(kur("tulpar-sahne 1\nkaynak \"a.gltf\"\nnesne \"A\"\nson\n", &g_yeni));
  CHECK(ajan_sahne_uygula(g_d, h, 64, g_yeni, &f, e, sizeof e) && f.silinen == 1);
  CHECK(g_d.entity_count == 1 && g_d.entities[0].parent < 0);
  for (uint32_t i = 0; i < f.islem; i++) CHECK(h.undo(g_d));
  CHECK(ayni_sahne(g_d, g_once));
  // Kapasiteyi asan fark HIC uygulanmaz.
  h.clear();
  CHECK(kur(kSahne, &g_yeni));
  CHECK(!ajan_sahne_uygula(g_d, h, 1, g_yeni, &f, e, sizeof e));
  CHECK(h.undo_count() == 0 && ayni_sahne(g_d, g_once));
  // Ayni sahne: islem yok.
  g_yeni = g_d;
  CHECK(ajan_sahne_uygula(g_d, h, 64, g_yeni, &f, e, sizeof e) && f.islem == 0);
}
