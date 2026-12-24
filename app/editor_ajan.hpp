// L6 APP — Ajan sahne komutlarinin SAF parcalari (docs/YAPAY-ZEKA.md, app/editor_surucu.hpp).
//
// NEDEN: arayuz surucusu editoru yalniz PIKSEL ve ETIKETLE suruyordu. Bir yapay zeka "kapi nesnesini 2 metre
// saga al" icin satiri bulup tiklamak, Donusum kartindaki dogru kutuyu secip yazmak zorundaydi; 3B gorunumdeki
// nesneler oge olmadigi icin ekran goruntusunden piksel tahmin ediyordu. Bu dosya sahneyi ADIYLA okuyup yazar.
//
// SOZDIZIMI YENI DEGIL: bir varligin alanlari `.sahne` SATIRLARIDIR (`konum 1 2 3`, `govde kutu .5 .5 .5 dinamik`).
// Degisiklik yazicinin metnine uygulanir ve content::scene_parse'tan gecer; yani butun alanlar kendiliginden
// kapsanir, gecersiz deger ayristiricinin kendi iletisiyle reddedilir ve ikinci bir alan tablosu tutulmaz.
//
// ImGui YOK, ayirma YOK: tamponlari cagiran verir (testler dogrudan cagirir: tests/test_editor_ajan.cpp).
#pragma once
#include <cstddef>
#include <cstdint>

#include "content/scene.hpp"

namespace tulpar::engine::app {

// --- JSON satiri ------------------------------------------------------------------------------
// Tek satirlik JSON uretici. Sigmazsa `tasti` true olur ve metin() bos doner (yarim JSON hic yazilmaz).
class JsonSatir {
public:
  JsonSatir(char *b, size_t cap) : b_(b), cap_(cap) { if (cap_) b_[0] = 0; }
  JsonSatir &ham(const char *s);                 // oldugu gibi ({ } [ ] , true ...)
  JsonSatir &metin(const char *s);               // tirnakli + kacisli
  JsonSatir &anahtar(const char *ad);            // gerekirse virgul, "ad":
  JsonSatir &tam(int64_t v);
  JsonSatir &sayi(float v);                      // sonlu degilse null (JSON'da NaN yok)
  JsonSatir &evet(bool v) { return ham(v ? "true" : "false"); }
  JsonSatir &vec(Vec3 v);               // [x,y,z]
  bool tasti() const { return tasti_; }
  const char *str() const { return tasti_ ? "" : b_; }

private:
  void ch(char c);
  char *b_;
  size_t cap_, n_ = 0;
  bool tasti_ = false;
};

// Bilesen bitlerinin `.sahne` anahtarlari: ["model","govde"].
void ajan_bilesen_yaz(JsonSatir &j, uint32_t components);

// Liste suzgeci: aranan metnin icinde geciyor mu (ASCII harf buyuklugu onemsiz; bos aranan hep gecer).
bool ajan_iceriyor(const char *metin, const char *aranan);

// --- Varlik hedefi ----------------------------------------------------------------------------
// "ad" (tam ayni) ya da "#12" (indeks). Donus: indeks; -1 = yok ya da belirsiz (err dolu: ayni adli varliklarin
// indeksleri ya da en yakin adlar yazilir).
int32_t ajan_varlik_bul(const content::SceneDesc &d, const char *hedef, char *err, size_t err_cap);

// --- Varlik metni ve yamasi -------------------------------------------------------------------
// `metin` = scene_write ciktisi. i. varligin blogu ("nesne" satirindan "son"a, ikisi dahil).
bool ajan_varlik_blogu(const char *metin, uint32_t i, const char **bas, size_t *uzunluk);

// Varligin yeni halini satirlardan kurar; sahneye DOKUNMAZ (*out'a yazar).
//   "konum 1 2 3"          ayni anahtarli satirin yerine gecer, yoksa eklenir
//   "nesne \"Yeni ad\""    yeniden adlandirir
//   "ebeveyn \"Kule\""     ad ya da #indeks (dosya bicimindeki duz indeks de olur)
//   "-govde"               satiri siler (yoksa hata); ozellik: "-ozellik \"can\""
// i == d.entity_count: YENI varlik (yeni_ad zorunlu). metin/yama: cagiranin gecici tamponlari (ayni boy).
// gecici: ayristirma hedefi (SceneDesc yuzlerce KB: statik ver). false: err sebebi ve hatali satiri tasir.
bool ajan_varlik_yama(const content::SceneDesc &d, uint32_t i, const char *yeni_ad, const char *const *satir, uint32_t n,
                      char *metin, char *yama, size_t cap, content::SceneDesc *gecici, content::SceneEntity *out, char *err,
                      size_t err_cap);

// Dunya satirlari (gunes, golge, kamera, huzme, zaman, sis). `metin` = scene_write ciktisi; yerinde yalniz o satirlara iner.
size_t ajan_dunya_metni(char *metin);
bool ajan_dunya_yama(const content::SceneDesc &d, const char *const *satir, uint32_t n, char *metin, size_t cap,
                     content::SceneDesc *gecici, content::SceneWorld *out, char *err, size_t err_cap);

// --- Butun sahneyi uygulama -------------------------------------------------------------------
struct AjanFark {
  uint32_t islem = 0;                           // gunluge giren islem (tek geri al grubu)
  uint32_t eklenen = 0, silinen = 0, degisen = 0;
  uint32_t yeni_kaynak = 0, yeni_doku = 0;
  bool dunya = false;
};
// `yeni`yi d'ye GERI ALINABILIR bicimde uygular (varliklar indekse gore eslenir). `yeni`nin kaynak/doku indeksleri
// d'nin tablolarina cevrilir (yeni degistirilir): tablolar yalniz buyur, eski geri al kayitlari gecerli kalir.
// Islem sayisi `kapasite`yi asacaksa HICBIR SEY uygulanmaz (yarim geri al birakmamak icin) ve err dolar.
bool ajan_sahne_uygula(content::SceneDesc &d, content::SceneHistory &h, uint32_t kapasite, content::SceneDesc &yeni,
                       AjanFark *out, char *err, size_t err_cap);

} // namespace tulpar::engine::app
