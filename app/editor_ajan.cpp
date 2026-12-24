// L6 APP — Ajan sahne komutlarinin saf parcalari (editor_ajan.hpp, docs/YAPAY-ZEKA.md).
#include "app/editor_ajan.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace tulpar::engine::app {

// ---- JSON --------------------------------------------------------------------------------------
void JsonSatir::ch(char c) {
  if (n_ + 1 >= cap_) { tasti_ = true; return; }
  b_[n_++] = c;
  b_[n_] = 0;
}
JsonSatir &JsonSatir::ham(const char *s) { for (; *s; s++) ch(*s); return *this; }
JsonSatir &JsonSatir::metin(const char *s) {
  ch('"');
  for (; s && *s; s++) {
    const unsigned char c = (unsigned char)*s;
    if (c == '"' || c == '\\') { ch('\\'); ch((char)c); }
    else if (c == '\n') ham("\\n");
    else if (c == '\t') ham("\\t");
    else if (c < 0x20) { char k[8]; std::snprintf(k, sizeof k, "\\u%04x", c); ham(k); }
    else ch((char)c);
  }
  ch('"');
  return *this;
}
JsonSatir &JsonSatir::anahtar(const char *ad) {
  if (n_ && b_[n_ - 1] != '{' && b_[n_ - 1] != '[') ch(',');
  metin(ad);
  ch(':');
  return *this;
}
JsonSatir &JsonSatir::tam(int64_t v) { char k[24]; std::snprintf(k, sizeof k, "%lld", (long long)v); return ham(k); }
JsonSatir &JsonSatir::sayi(float v) {
  if (!std::isfinite(v)) return ham("null");
  char k[40];
  for (int p = 6; p <= 9; p++) { // en kisa bit-tam yazim (scene_write ile ayni)
    std::snprintf(k, sizeof k, "%.*g", p, (double)v);
    const float g = std::strtof(k, nullptr);
    if (!std::memcmp(&g, &v, sizeof g)) break;
  }
  return ham(k);
}
JsonSatir &JsonSatir::vec(Vec3 v) { ch('['); sayi(v.x); ch(','); sayi(v.y); ch(','); sayi(v.z); ch(']'); return *this; }

void ajan_bilesen_yaz(JsonSatir &j, uint32_t c) {
  struct Ad { uint32_t bit; const char *ad; };
  static constexpr Ad k[] = {
      {content::kSceneModel, "model"},       {content::kSceneAnim, "animasyon"},   {content::kSceneLight, "isik"},
      {content::kSceneBody, "govde"},        {content::kSceneCamera, "kamera"},    {content::kSceneAudio, "ses"},
      {content::kSceneScript, "betik"},      {content::kSceneCharacter, "karakter"}, {content::kSceneParticle, "partikul"},
      {content::kSceneNavAgent, "ajan"},     {content::kSceneJoint, "eklem"},      {content::kSceneTerrain, "arazi"},
      {content::kSceneSkybox, "gokyuzu"},    {content::kSceneRefProbe, "yansima"}, {content::kSceneReverb, "yanki"},
      {content::kSceneWater, "su"},          {content::kSceneWind, "ruzgar"},      {content::kSceneVoxel, "voksel"},
      {content::kSceneHealth, "can"},        {content::kSceneAbility, "yetenek"},  {content::kSceneInventory, "envanter"},
      {content::kScenePoly, "cokgen"},
  };
  // Yeni bir bilesen biti eklenip burasi unutulursa derleme durur (adsiz bilesen ajana hic gorunmezdi).
  constexpr auto hepsi = [] { uint32_t m = 0; for (const Ad &a : k) m |= a.bit; return m; };
  static_assert(hepsi() == content::kSceneComponentMask, "ajan_bilesen_yaz: adi olmayan bilesen biti var");
  bool ilk = true;
  j.ham("[");
  for (const Ad &a : k)
    if (c & a.bit) { if (!ilk) j.ham(","); j.metin(a.ad); ilk = false; }
  j.ham("]");
}

// ---- hedef -------------------------------------------------------------------------------------
namespace {
char kucuk(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }
bool geciyor(const char *a, const char *b) {
  if (!*b) return true;
  for (; *a; a++) {
    const char *p = a, *q = b;
    while (*p && *q && kucuk(*p) == kucuk(*q)) { p++; q++; }
    if (!*q) return true;
  }
  return false;
}
} // namespace

bool ajan_iceriyor(const char *metin, const char *aranan) { return geciyor(metin, aranan); }

int32_t ajan_varlik_bul(const content::SceneDesc &d, const char *hedef, char *err, size_t cap) {
  int32_t ilk = -1;
  uint32_t n = 0;
  for (uint32_t i = 0; i < d.entity_count; i++)
    if (!std::strcmp(d.entities[i].name, hedef)) { if (ilk < 0) ilk = (int32_t)i; n++; }
  if (n == 1) return ilk;
  if (n > 1) {
    int w = std::snprintf(err, cap, "\"%s\" adli %u varlik var, indeksle sec:", hedef, n);
    for (uint32_t i = 0; i < d.entity_count && w > 0 && (size_t)w + 8 < cap; i++)
      if (!std::strcmp(d.entities[i].name, hedef)) w += std::snprintf(err + w, cap - (size_t)w, " #%u", i);
    return -1;
  }
  if (hedef[0] == '#' && hedef[1] >= '0' && hedef[1] <= '9') {
    char *son = nullptr;
    const unsigned long v = std::strtoul(hedef + 1, &son, 10);
    if (*son == 0 && v < d.entity_count) return (int32_t)v;
    std::snprintf(err, cap, "%s: boyle bir indeks yok (%u varlik)", hedef, d.entity_count);
    return -1;
  }
  int w = std::snprintf(err, cap, "\"%s\" adli varlik yok", hedef);
  uint32_t yakin = 0;
  for (uint32_t i = 0; i < d.entity_count && yakin < 5 && w > 0 && (size_t)w + 48 < cap; i++)
    if (*hedef && (geciyor(d.entities[i].name, hedef) || geciyor(hedef, d.entities[i].name)))
      w += std::snprintf(err + w, cap - (size_t)w, "%s\"%s\"", yakin++ ? ", " : "; benzer: ", d.entities[i].name);
  return -1;
}

// ---- varlik metni ------------------------------------------------------------------------------
namespace {
struct Satir { const char *s; size_t n; };

const char *satir_sonu(const char *p) { while (*p && *p != '\n') p++; return p; }
Satir kirp(const char *s, size_t n) {
  while (n && (*s == ' ' || *s == '\t')) { s++; n--; }
  while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r')) n--;
  return {s, n};
}
bool basliyor(const Satir &l, const char *k) {
  const size_t kn = std::strlen(k);
  return l.n >= kn && !std::memcmp(l.s, k, kn) && (l.n == kn || l.s[kn] == ' ' || l.s[kn] == '\t');
}
Satir jeton(const Satir &l, uint32_t sira) {
  size_t i = 0;
  for (uint32_t k = 0;; k++) {
    while (i < l.n && (l.s[i] == ' ' || l.s[i] == '\t')) i++;
    const size_t b = i;
    if (i < l.n && l.s[i] == '"') { i++; while (i < l.n && l.s[i] != '"') i++; if (i < l.n) i++; }
    else while (i < l.n && l.s[i] != ' ' && l.s[i] != '\t') i++;
    if (k == sira) return {l.s + b, i - b};
    if (i >= l.n) return {l.s + l.n, 0};
  }
}
Satir tirnaksiz(Satir t) {
  if (t.n >= 2 && t.s[0] == '"' && t.s[t.n - 1] == '"') return {t.s + 1, t.n - 2};
  return t;
}
bool ayni(const Satir &a, const Satir &b) { return a.n == b.n && !std::memcmp(a.s, b.s, a.n); }
// Iki satir ayni seyi mi anlatiyor. `ozellik_*` satirlari yinelenebilir: kimlikleri ozelligin ADI
// (tur degisebilir: ozellik_tam "can" -> ozellik_sayi "can"). Ayristiricinin kabul ettigi esadlar ayni sayilir.
bool ayni_anahtar(const Satir &a, const Satir &b) {
  auto oz = [](const Satir &l) { return l.n >= 7 && !std::memcmp(l.s, "ozellik", 7); };
  if (oz(a) || oz(b)) return oz(a) && oz(b) && ayni(tirnaksiz(jeton(a, 1)), tirnaksiz(jeton(b, 1)));
  auto kanonik = [](const Satir &l) -> Satir {
    if (basliyor(l, "pbr")) return {"malzeme", 7};
    if (basliyor(l, "sonda")) return {"yansima", 7};
    return jeton(l, 0);
  };
  return ayni(kanonik(a), kanonik(b));
}
} // namespace

bool ajan_varlik_blogu(const char *metin, uint32_t i, const char **bas, size_t *uzunluk) {
  uint32_t k = 0;
  for (const char *p = metin; *p;) {
    const char *e = satir_sonu(p);
    if (!std::strncmp(p, "nesne ", 6) && k++ == i) {
      const char *q = p;
      while (*q) {
        const char *qe = satir_sonu(q);
        const bool son = qe - q == 3 && !std::strncmp(q, "son", 3);
        q = *qe ? qe + 1 : qe;
        if (son) { *bas = p; *uzunluk = (size_t)(q - p); return true; }
      }
      return false;
    }
    p = *e ? e + 1 : e;
  }
  return false;
}

bool ajan_varlik_yama(const content::SceneDesc &d, uint32_t i, const char *yeni_ad, const char *const *satir, uint32_t n,
                      char *metin, char *yama, size_t cap, content::SceneDesc *gecici, content::SceneEntity *out, char *err,
                      size_t err_cap) {
  constexpr uint32_t kSatirMax = 96;
  if (content::scene_write(d, metin, cap) >= cap) { std::snprintf(err, err_cap, "sahne metni tampona sigmadi"); return false; }
  const bool yeni = i >= d.entity_count;
  const char *blok = metin + std::strlen(metin);
  size_t blok_n = 0;
  char taze[content::kSceneNameLen + 24];
  char ebeveyn[24];
  Satir l[kSatirMax];
  uint32_t ln = 0;
  if (yeni) {
    if (!yeni_ad || !*yeni_ad) { std::snprintf(err, err_cap, "yeni varligin adi bos"); return false; }
    if (std::strlen(yeni_ad) >= content::kSceneNameLen || std::strpbrk(yeni_ad, "\"\n\r")) {
      std::snprintf(err, err_cap, "varlik adi en cok %u bayt olmali, tirnak ve satir sonu iceremez", content::kSceneNameLen - 1);
      return false;
    }
    l[ln++] = {taze, (size_t)std::snprintf(taze, sizeof taze, "nesne \"%s\"", yeni_ad)};
  } else {
    if (!ajan_varlik_blogu(metin, i, &blok, &blok_n)) { std::snprintf(err, err_cap, "varlik #%u metinde bulunamadi", i); return false; }
    for (const char *p = blok; p < blok + blok_n;) {
      const char *e = satir_sonu(p);
      const Satir s = kirp(p, (size_t)(e - p));
      if (s.n && !basliyor(s, "son")) {
        if (ln >= kSatirMax) { std::snprintf(err, err_cap, "varlik cok fazla satir iceriyor"); return false; }
        l[ln++] = s;
      }
      p = *e ? e + 1 : e;
    }
  }
  auto cikar = [&](uint32_t k) { for (uint32_t m = k + 1; m < ln; m++) l[m - 1] = l[m]; ln--; };
  for (uint32_t k = 0; k < n; k++) {
    if (std::strpbrk(satir[k], "\n\r")) { std::snprintf(err, err_cap, "bir arguman TEK satirdir; her satiri ayri ver"); return false; }
    Satir s = kirp(satir[k], std::strlen(satir[k]));
    const bool sil = s.n > 1 && s.s[0] == '-';
    if (sil) s = kirp(s.s + 1, s.n - 1);
    if (!s.n || basliyor(s, "son")) { std::snprintf(err, err_cap, "bos satir ya da 'son' verilemez"); return false; }
    if (sil && basliyor(s, "nesne")) { std::snprintf(err, err_cap, "varlik satirla silinmez: varlik_sil kullan"); return false; }
    // `ebeveyn "Ad"` / `ebeveyn #3`: dosya bicimi indeks ister, cagiran adi bilir.
    if (!sil && basliyor(s, "ebeveyn")) {
      const Satir h = jeton(s, 1);
      if (h.n && (h.s[0] < '0' || h.s[0] > '9')) {
        char ad[content::kSceneNameLen + 8];
        const Satir c = tirnaksiz(h);
        std::snprintf(ad, sizeof ad, "%.*s", (int)c.n, c.s);
        const int32_t p = ajan_varlik_bul(d, ad, err, err_cap);
        if (p < 0) return false;
        s = {ebeveyn, (size_t)std::snprintf(ebeveyn, sizeof ebeveyn, "ebeveyn %d", p)};
      }
    }
    // Ayni anahtar bu cagride daha once geldiyse (cokgen_delik) YINELENIR; ilk gelis eskileri siler.
    bool once = false;
    for (uint32_t m = 0; m < k; m++) { const Satir o = kirp(satir[m], std::strlen(satir[m])); if (o.n && o.s[0] != '-' && ayni_anahtar(o, s)) once = true; }
    uint32_t yer = ln;
    if (once) { for (uint32_t m = 0; m < ln; m++) if (ayni_anahtar(l[m], s)) yer = m + 1; }
    else {
      bool vardi = false;
      for (uint32_t m = 0; m < ln;) {
        if (!ayni_anahtar(l[m], s)) { m++; continue; }
        if (!vardi) { yer = m; vardi = true; }
        cikar(m);
      }
      if (sil && !vardi) { std::snprintf(err, err_cap, "silinecek satir yok: -%.*s", (int)s.n, s.s); return false; }
    }
    if (sil) continue;
    // `ilkel` mesh kaynaga TERCIH edilir (scene.hpp): `model ilkel N` ayni alani ikinci kez yazar, `model kaynak N`
    // ise eski ilkel satiri kaldikca hicbir sey degistirmezdi. Ikisinde de eski `ilkel` satiri dusurulur.
    if (basliyor(s, "model") && (ayni(jeton(s, 1), Satir{"ilkel", 5}) || (jeton(s, 2).n && jeton(s, 2).s[0] != '-' && ayni(jeton(s, 1), Satir{"kaynak", 6}))))
      for (uint32_t m = 0; m < ln;) { if (basliyor(l[m], "ilkel")) { cikar(m); if (m < yer) yer--; } else m++; }
    if (ln >= kSatirMax) { std::snprintf(err, err_cap, "varlik cok fazla satir iceriyor"); return false; }
    for (uint32_t m = ln; m > yer; m--) l[m] = l[m - 1];
    l[yer] = s;
    ln++;
  }
  // Yeni metin: on + blok + arka.
  size_t w = 0;
  bool tasti = false;
  auto ekle = [&](const char *s, size_t k) { if (w + k + 1 > cap) { tasti = true; return; } std::memcpy(yama + w, s, k); w += k; };
  ekle(metin, (size_t)(blok - metin));
  uint32_t blok_satiri = 1;
  for (const char *p = metin; p < blok; p++) if (*p == '\n') blok_satiri++;
  for (uint32_t k = 0; k < ln; k++) { if (k) ekle("  ", 2); ekle(l[k].s, l[k].n); ekle("\n", 1); }
  ekle("son\n", 4);
  ekle(blok + blok_n, std::strlen(blok + blok_n));
  if (tasti) { std::snprintf(err, err_cap, "sahne metni tampona sigmadi"); return false; }
  yama[w] = 0;
  content::SceneError se{};
  if (!content::scene_parse(yama, w, gecici, &se)) {
    // Ayristiricinin "satir N:" oneki gecici metnin satiridir; cagirana kendi satiri gosterilir.
    const char *ileti = se.msg;
    if (!std::strncmp(ileti, "satir ", 6)) if (const char *q = std::strstr(ileti, ": ")) ileti = q + 2;
    if (se.line >= blok_satiri && se.line < blok_satiri + ln) {
      const Satir &h = l[se.line - blok_satiri];
      std::snprintf(err, err_cap, "`%.*s`: %s", (int)h.n, h.s, ileti);
    } else std::snprintf(err, err_cap, "%s", ileti);
    return false;
  }
  const uint32_t yer = yeni ? d.entity_count : i;
  if (yer >= gecici->entity_count) { std::snprintf(err, err_cap, "varlik kurulamadi"); return false; }
  *out = gecici->entities[yer];
  // Ad degistiyse benzersiz kalsin: ayni adli iki nesnede betigin sahne_bul'u ve bu komutlar belirsiz olur.
  if (yeni || std::strcmp(out->name, d.entities[i].name) != 0)
    for (uint32_t k = 0; k < d.entity_count; k++)
      if (k != i && !std::strcmp(d.entities[k].name, out->name)) { std::snprintf(err, err_cap, "\"%s\" adi kullaniliyor (#%u)", out->name, k); return false; }
  return true;
}

// ---- dunya -------------------------------------------------------------------------------------
size_t ajan_dunya_metni(char *metin) {
  // Ust duzey dunya satirlari: basligin ardindan ilk kaynak/doku/nesne satirina kadar.
  char *p = metin;
  while (*p && *p != '\n') p++;
  if (*p) p++;
  char *bas = p;
  while (*p && std::strncmp(p, "kaynak ", 7) != 0 && std::strncmp(p, "doku ", 5) != 0 && std::strncmp(p, "nesne ", 6) != 0) {
    while (*p && *p != '\n') p++;
    if (*p) p++;
  }
  const size_t n = (size_t)(p - bas);
  std::memmove(metin, bas, n);
  metin[n] = 0;
  return n;
}

bool ajan_dunya_yama(const content::SceneDesc &d, const char *const *satir, uint32_t n, char *metin, size_t cap,
                     content::SceneDesc *gecici, content::SceneWorld *out, char *err, size_t err_cap) {
  // Ust duzey satirlar yinelenebilir (sonuncusu gecerli): yeniler sona eklenir, eski metne dokunulmaz.
  size_t w = content::scene_write(d, metin, cap);
  for (uint32_t k = 0; k < n; k++) {
    const Satir s = kirp(satir[k], std::strlen(satir[k]));
    if (!s.n || std::strpbrk(satir[k], "\n\r")) { std::snprintf(err, err_cap, "bir arguman TEK, dolu satirdir"); return false; }
    static const char *const kDunya[] = {"isik-yon", "isik-ortam", "isik-gunes", "golge", "kamera", "huzme", "zaman", "sis"};
    bool dunya = false;
    for (const char *a : kDunya) dunya = dunya || basliyor(s, a);
    if (!dunya) {
      std::snprintf(err, err_cap, "`%.*s`: dunya satiri degil (isik-yon isik-ortam isik-gunes golge kamera huzme zaman sis)", (int)s.n, s.s);
      return false;
    }
    if (w + s.n + 2 > cap) { std::snprintf(err, err_cap, "sahne metni tampona sigmadi"); return false; }
    std::memcpy(metin + w, s.s, s.n);
    w += s.n;
    metin[w++] = '\n';
    metin[w] = 0;
  }
  content::SceneError se{};
  if (!content::scene_parse(metin, w, gecici, &se)) {
    const char *ileti = std::strstr(se.msg, ": ");
    std::snprintf(err, err_cap, "%s", ileti ? ileti + 2 : se.msg);
    return false;
  }
  *out = gecici->world();
  return true;
}

// ---- butun sahne -------------------------------------------------------------------------------
bool ajan_sahne_uygula(content::SceneDesc &d, content::SceneHistory &h, uint32_t kapasite, content::SceneDesc &yeni, AjanFark *out,
                       char *err, size_t err_cap) {
  *out = AjanFark{};
  AjanFark f;
  int32_t kaynak[content::kSceneMaxAssets], doku[content::kSceneMaxTextures];
  // Hedef indeksler ONCE hesaplanir (tabloya dokunmadan): sigmazsa hicbir sey degismemis olur.
  for (uint32_t i = 0; i < yeni.asset_count; i++) {
    kaynak[i] = -1;
    for (uint32_t k = 0; k < d.asset_count; k++) if (!std::strcmp(d.assets[k], yeni.assets[i])) kaynak[i] = (int32_t)k;
    if (kaynak[i] < 0) kaynak[i] = (int32_t)(d.asset_count + f.yeni_kaynak++);
  }
  for (uint32_t i = 0; i < yeni.texture_count; i++) {
    doku[i] = -1;
    for (uint32_t k = 0; k < d.texture_count; k++) if (!std::strcmp(d.textures[k], yeni.textures[i])) doku[i] = (int32_t)k;
    if (doku[i] < 0) doku[i] = (int32_t)(d.texture_count + f.yeni_doku++);
  }
  if (d.asset_count + f.yeni_kaynak > content::kSceneMaxAssets || d.texture_count + f.yeni_doku > content::kSceneMaxTextures) {
    std::snprintf(err, err_cap, "kaynak/doku tablosu dolar (%u/%u kaynak, %u/%u doku; tablo oturumda yalniz buyur: kaydet ve yeniden ac)",
                  d.asset_count + f.yeni_kaynak, content::kSceneMaxAssets, d.texture_count + f.yeni_doku, content::kSceneMaxTextures);
    return false;
  }
  for (uint32_t i = 0; i < yeni.entity_count; i++) {
    content::SceneEntity &e = yeni.entities[i];
    if (e.asset >= 0) e.asset = kaynak[e.asset];
    for (int32_t &t : e.mat_tex) if (t >= 0) t = doku[t];
  }
  const uint32_t ortak = d.entity_count < yeni.entity_count ? d.entity_count : yeni.entity_count;
  for (uint32_t i = 0; i < ortak; i++) if (!content::scene_entity_equal(d.entities[i], yeni.entities[i])) f.degisen++;
  f.eklenen = yeni.entity_count - ortak;
  f.silinen = d.entity_count - ortak;
  f.dunya = !content::scene_world_equal(d.world(), yeni.world());
  f.islem = f.degisen + f.eklenen + f.silinen + f.yeni_kaynak + f.yeni_doku + (f.dunya ? 1u : 0u);
  if (f.islem > kapasite) {
    std::snprintf(err, err_cap, "%u islem gerekiyor, geri al gunlugu %u tutar; degisikligi bolerek uygula", f.islem, kapasite);
    return false;
  }
  for (uint32_t i = 0; i < yeni.asset_count; i++) { int32_t k; h.add_asset(d, yeni.assets[i], &k); }
  for (uint32_t i = 0; i < yeni.texture_count; i++) { int32_t k; h.add_texture(d, yeni.textures[i], &k); }
  if (f.dunya) h.set_world(d, yeni.world());
  // SILME once ve sondan: remove_entity kalan cocuklari buyukbabaya baglar; hemen ardindan gelen Set/karsilastirma
  // onlari yeni metnin ebeveynine oturtur. (Set once gelseydi silme, yeni yazilan ebeveynleri bozardi.)
  uint32_t n = 0;
  for (uint32_t i = d.entity_count; i > ortak; i--) n += h.remove_entity(d, i - 1);
  for (uint32_t i = 0; i < ortak; i++) n += h.set_entity(d, i, yeni.entities[i]);
  for (uint32_t i = ortak; i < yeni.entity_count; i++) n += h.add_entity(d, yeni.entities[i]);
  // Silme bir cocugun ebeveynini degistirdiyse Set sayisi onceden hesaplanandan sapabilir: gruba GERCEK sayi girer.
  f.islem = n + f.yeni_kaynak + f.yeni_doku + (f.dunya ? 1u : 0u);
  *out = f;
  return true;
}

} // namespace tulpar::engine::app
