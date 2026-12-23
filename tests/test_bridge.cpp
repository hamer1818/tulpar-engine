// Tulpar kopru (bridge/engine_api): Tulpar betiginin gordugu C ABI'nin kendisi
// kosturulur — kurulum (headless), varlik kurma, fizik (zeminli oturur /
// zeminsiz duser: KONTROL), nesil etiketli id (silinen id hata loglar ve 0 doner;
// canli id loglamaz: KONTROL), kare disi HUD cagrisinin reddi, tus adi eslemesi,
// ve PPM ciktisinin gercekten SAHNE icermesi (bos kareyle piksel farki; iki bos
// kare arasinda 0 fark: KONTROL).
//
// Sonradan eklenen yetenekler, hepsi KONTROLLU:
//   sahne kuvveti   dinamik govde durtuyle yer degistirir; KONTROL: sabit govde
//                   kimildamaz ve cagri hata sayacini bir artirir.
//   bolum gecisi    eng_scene_unload sonrasi sahne varligi 0, govde duser, cizim
//                   azalir; ardindan yeniden yukleme basarili (govde geri gelir).
//   animasyon       pozlu cizim statik cizimden FARKLI piksel verir; KONTROL: ayni
//                   poz iki kez cizilince fark 0.
//   ses             calan ses sayaci ve tepe deger artar; KONTROL: durdurunca
//                   ikisi de sifirlanir. Cihaz yoksa GORUNUR atlanir.
//   kodla betik     teng_script_attach (10d): kanca sirasi ve argumanlari, kanca
//                   icinden sil/bagla/uret, havuz tavani; KONTROL: kancasiz ad ve
//                   olu id HATA sayar, sahne sayaci etkilenmez, kapanista
//                   toplam baslat == toplam bitir.
//   ozellikler      teng_scene_prop_* (4.8): ustune yazilmis vs varsayilan (4 tur),
//                   baslat icinden okuma, nokta dunya uzayinda; KONTROL: donuk
//                   ebeveynli nokta donussuzden farkli, eksik ozellik hata SAYMAZ,
//                   tur uyusmazligi / ad kurali / sinir disi sayar, AllocGate 0.
//
// Tek surecte tek motor ornegi var (global baglam): kapilar BIR oturumun icinde
// kosar. Kapanistan sonra ayni surecte yeni oturum kurulabilir (Tuzaklar 8ct);
// onu sondaki bridge_second_session_in_same_process_starts_clean olcer.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <unistd.h>

#include "bridge/embed_dt.hpp"
#include "bridge/engine_api.h"
#include "sim/schedule.hpp"
#include "content/scene.hpp"
#include "content/scene_blob.hpp"
#include "content/scene_compile.hpp"
#include "core/memory/alloc_gate.hpp"
#include "core/memory/arena.hpp"
#include "platform/memory.hpp"
#include "platform/thread.hpp"
#include "platform/time.hpp"
#include "rhi/vk_api.hpp"
#include "sim/schedule.hpp"
#if defined(_WIN32)
#include <cstdlib>
// Windows CRT'sinde setenv/unsetenv yok; _putenv_s ayni isi gorur
// ("DEGISKEN=" bos deger = silme).
static inline int setenv(const char *k, const char *v, int) { return _putenv_s(k, v ? v : ""); }
static inline int unsetenv(const char *k) { return _putenv_s(k, ""); }
#endif

#include "bridge/android_lifecycle.hpp"
#include "bridge/asset_filter.hpp"
#include "bridge/bridge_host.hpp"
#include "tests/test.hpp"

using namespace tulpar::engine;
using namespace tulpar::engine::test;

namespace {
// PPM (P6) oku: basligi atla, pikselleri say. Donus: piksel sayisi (0 = hata).
uint32_t read_ppm(const char *path, uint8_t *out, uint32_t max_px, uint32_t *w_out, uint32_t *h_out) {
  FILE *f = std::fopen(path, "rb");
  if (!f) return 0;
  char magic[3] = {0};
  unsigned w = 0, h = 0, maxv = 0;
  if (std::fscanf(f, "%2s %u %u %u", magic, &w, &h, &maxv) != 4 || std::strcmp(magic, "P6") != 0 || maxv != 255) { std::fclose(f); return 0; }
  std::fgetc(f); // tek bosluk
  const uint32_t n = w * h;
  if (n == 0 || n > max_px) { std::fclose(f); return 0; }
  const size_t got = std::fread(out, 3, n, f);
  std::fclose(f);
  if (w_out) *w_out = w;
  if (h_out) *h_out = h;
  return got == n ? n : 0;
}
// 16 bit PCM WAV yaz (ses kapilari): `kanal` 1/2, sinus `hz`, genlik `amp`
// (0..1). Iki kanalda iki kanal AYNI ornegi tasir (mono ile karsilastirma).
bool wav_yaz(const char *path, uint32_t kanal, uint32_t kare, uint32_t hiz, float amp, float hz) {
  FILE *f = std::fopen(path, "wb");
  if (!f) return false;
  const uint32_t veri = kare * kanal * 2;
  auto u32 = [f](uint32_t v) { uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)}; std::fwrite(b, 1, 4, f); };
  auto u16 = [f](uint32_t v) { uint8_t b[2] = {(uint8_t)v, (uint8_t)(v >> 8)}; std::fwrite(b, 1, 2, f); };
  std::fwrite("RIFF", 1, 4, f); u32(36 + veri); std::fwrite("WAVEfmt ", 1, 8, f);
  u32(16); u16(1); u16(kanal); u32(hiz); u32(hiz * kanal * 2); u16(kanal * 2); u16(16);
  std::fwrite("data", 1, 4, f); u32(veri);
  for (uint32_t i = 0; i < kare; i++) {
    const float x = amp * std::sin(6.2831853f * hz * (float)i / (float)hiz);
    const int16_t v = (int16_t)std::lround(x * 32767.0f);
    for (uint32_t c = 0; c < kanal; c++) u16((uint16_t)v);
  }
  std::fclose(f);
  return true;
}
// Sikistirmasiz (deflate "stored") RGBA PNG yaz — resim kapisi icin bilinen pikseller.
bool png_yaz(const char *path, uint32_t w, uint32_t h, const uint8_t *rgba) {
  static uint32_t tablo[256];
  static bool kuruldu = false;
  if (!kuruldu) {
    for (uint32_t n = 0; n < 256; n++) { uint32_t c = n; for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1; tablo[n] = c; }
    kuruldu = true;
  }
  FILE *f = std::fopen(path, "wb");
  if (!f) return false;
  auto be32 = [](uint8_t *o, uint32_t v) { o[0] = (uint8_t)(v >> 24); o[1] = (uint8_t)(v >> 16); o[2] = (uint8_t)(v >> 8); o[3] = (uint8_t)v; };
  auto parca = [&](const char *tur, const uint8_t *veri, uint32_t n) {
    uint8_t b4[4];
    be32(b4, n); std::fwrite(b4, 1, 4, f);
    uint32_t crc = 0xFFFFFFFFu;
    for (int i = 0; i < 4; i++) crc = tablo[(crc ^ (uint8_t)tur[i]) & 0xFF] ^ (crc >> 8);
    for (uint32_t i = 0; i < n; i++) crc = tablo[(crc ^ veri[i]) & 0xFF] ^ (crc >> 8);
    std::fwrite(tur, 1, 4, f);
    if (n) std::fwrite(veri, 1, n, f);
    be32(b4, crc ^ 0xFFFFFFFFu); std::fwrite(b4, 1, 4, f);
  };
  static const uint8_t imza[8] = {137, 80, 78, 71, 13, 10, 26, 10};
  std::fwrite(imza, 1, 8, f);
  uint8_t ihdr[13];
  be32(ihdr, w); be32(ihdr + 4, h); ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
  parca("IHDR", ihdr, 13);
  // ham = her satir: filtre 0 + satir; zlib: 78 01, tek stored blok (kucuk resim), adler32
  static uint8_t z[1 << 16];
  const uint32_t ham_n = h * (1 + w * 4);
  if (ham_n + 11 > sizeof z || ham_n > 65535) { std::fclose(f); return false; }
  uint32_t k = 0, a = 1, bsum = 0;
  z[k++] = 0x78; z[k++] = 0x01; z[k++] = 1;
  z[k++] = (uint8_t)ham_n; z[k++] = (uint8_t)(ham_n >> 8); z[k++] = (uint8_t)~ham_n; z[k++] = (uint8_t)(~ham_n >> 8);
  for (uint32_t y = 0; y < h; y++)
    for (uint32_t x = 0; x <= w * 4; x++) {
      const uint8_t v = x == 0 ? 0 : rgba[(y * w) * 4 + (x - 1)];
      z[k++] = v; a = (a + v) % 65521; bsum = (bsum + a) % 65521;
    }
  be32(z + k, (bsum << 16) | a); k += 4;
  parca("IDAT", z, k);
  parca("IEND", nullptr, 0);
  std::fclose(f);
  return true;
}
uint32_t diff_px(const uint8_t *a, const uint8_t *b, uint32_t n) {
  uint32_t d = 0;
  for (uint32_t i = 0; i < n; i++) {
    const int dr = a[i * 3] - b[i * 3], dg = a[i * 3 + 1] - b[i * 3 + 1], db = a[i * 3 + 2] - b[i * 3 + 2];
    if (dr * dr + dg * dg + db * db > 64) d++;
  }
  return d;
}
void run_frames(int n) {
  for (int i = 0; i < n; i++) { teng_frame_begin(); teng_frame_end(); }
}
constexpr uint32_t kW = 320, kH = 200;
// Varlik dizini: kaynak yollari SAHNE DOSYASININ yanindan cozulur, bu yuzden
// gecici blob da oraya yazilir (/tmp'ye yazsak glTF'ler bulunamazdi).
const char *assets_dir() {
  const char *d = std::getenv("TULPAR_ENGINE_ASSETS");
  if (d && *d) return d;
  static char buf[512];
  std::snprintf(buf, sizeof buf, "%s/tests/assets", ENGINE_SOURCE_DIR);
  return buf;
}

// KODLA BAGLANAN betikler icin sahte VM (10d). Tulpar'a gerek yok: olculen
// sey MOTORUN kimi, ne zaman, hangi argumanlarla cagirdigi. Her cagri sabit bir
// kayda duser (STL yok, ayirma yok); birkac "betik" motoru kanca ICINDEN
// yeniden cagirir — sil / bagla / uret yeniden giris yollarini kosturmak icin.
namespace kod {
struct Cagri {
  char fn[40];
  double a[8];
  int argc;
  int kare;  // teng_frame() cagri aninda
  int canli; // teng_alive(id) cagri aninda (bitir'de 1 olmali)
};
constexpr int kMax = 8192; // ~0.9 MB statik; tasma sayilir ve kapi onu 0 bekler
Cagri kayit[kMax];
int n = 0, tasma = 0;
bool kaydet = true;
int baslat = 0, bitir = 0; // kayittan bagimsiz toplamlar (her baslat'a bir bitir)
int dogan = 0, dogurgan_kare = -1, intihar_ata = -1;
// Her betikte baslat + bitir var: "her baslat'a tam bir bitir" invaryanti
// toplamlarla olculebilsin (kapanista baslat == bitir).
const char *const kVar[] = {"dusman_baslat",     "dusman_guncelle",   "dusman_carpisma", "dusman_bitir",     "dusman_bolge_girdi",
                            "dusman_bolge_cikti", "tuzak_baslat",      "tuzak_tetik_girdi", "tuzak_tetik_cikti", "tuzak_bitir",
                            "iz_baslat",          "iz_bitir",          "intihar_baslat",  "intihar_guncelle",  "intihar_bitir",
                            "dogurgan_baslat",    "dogurgan_guncelle", "dogurgan_bitir"};
int has(const char *fn) {
  for (const char *v : kVar)
    if (std::strcmp(fn, v) == 0) return 1;
  return 0; // "yok_*" ve digerleri: kanca YOK yolu
}
int call(const char *fn, const double *a, int argc) {
  const int id = argc > 0 ? (int)a[0] : 0;
  if (std::strstr(fn, "_baslat")) baslat++;
  if (std::strstr(fn, "_bitir")) bitir++;
  if (kaydet) {
    if (n < kMax) {
      Cagri &c = kayit[n++];
      std::snprintf(c.fn, sizeof c.fn, "%s", fn);
      for (int i = 0; i < 8; i++) c.a[i] = i < argc ? a[i] : -999;
      c.argc = argc;
      c.kare = teng_frame();
      c.canli = teng_alive(id);
    } else tasma++;
  }
  // Yeniden giris yollari (kanca icinden motor):
  if (!std::strcmp(fn, "intihar_guncelle")) teng_despawn(id);            // guncelle dongusunde kendini sil
  else if (!std::strcmp(fn, "intihar_bitir")) {                           // bitir icinde: kendine bagla (RED) + kendini sil (yok sayilir)
    intihar_ata = teng_script_attach(id, "dusman");
    teng_despawn(id);
  } else if (!std::strcmp(fn, "dogurgan_guncelle") && !dogan) {           // guncelle dongusunde URET + BAGLA
    dogan = teng_spawn_sphere(teng_x(id) + 2.0, 0.9, teng_z(id), 0.4, 1, 0x30c030ff);
    teng_script_attach(dogan, "dusman");
    dogurgan_kare = teng_frame();
  }
  return 1;
}
int say(const char *fn, int id) {
  int k = 0;
  for (int i = 0; i < n; i++)
    if (!std::strcmp(kayit[i].fn, fn) && (id == 0 || (int)kayit[i].a[0] == id)) k++;
  return k;
}
int ilk(const char *fn, int id, int from = 0) {
  for (int i = from; i < n; i++)
    if (!std::strcmp(kayit[i].fn, fn) && (id == 0 || (int)kayit[i].a[0] == id)) return i;
  return -1;
}
// Eski yol (resolve/invoke YOK): motor kancayi `has` ile sorar, adla `call` eder.
const TengScriptVm vm{has, call, nullptr, nullptr};
} // namespace kod

// KANCA HIZLI YOLU icin sahte VM'ler (10c2). Ayni "betikler" iki VM'den gecer:
//   eski  {has, call}                  motor adi her cagrida kurar
//   hizli {has, call, resolve, invoke}  motor YUKLEMEDE cozer, kare icinde isaretciyle cagirir
// `resolve` tablo indisini opak isaretci olarak verir, `invoke` onu ada geri
// cevirip AYNI kayda yazar: iki kosumun kaydi ayni olmali. Kayit STL'siz,
// sabit dizi; tasma sayilir ve kapi onu 0 bekler.
namespace hiz {
struct Kayit {
  char fn[32];
  double a[8];
  int argc;
  int kare; // kosumun ilk karesine gore
};
constexpr int kMax = 3000;
struct Iz {
  Kayit k[kMax];
  int n = 0, tasma = 0;
  int ids[16]; // bu kosumda uretilen kopru id'leri (normallestirme)
  int id_n = 0;
};
Iz iz[3];     // 0 eski, 1 hizli, 2 hizli + BIR kanca dusuruldu (pozitif kontrol)
int aktif = 0;
int kare0 = 0;
// Hangi kanca "var" ve hizli yolda hangi ariteyle. -1: arite bilinmiyor (dlsym
// yedegi), motor argc'yi gecirir. Aritenin cagriyi etkilemesi sahte VM'in isi
// degil (uretilmis eng_script_invoke'un isi); burada yalniz motorun resolve'un
// verdigi ariteyi invoke'a AYNEN tasidigi olculur.
struct Tanim { const char *ad; int arite; };
const Tanim kTanim[] = {
    {"hdev_baslat", 1},      {"hdev_guncelle", 2},     {"hdev_carpisma", 7},    {"hdev_bolge_girdi", 2},
    {"hdev_bolge_cikti", 2}, {"hdev_bitir", 1},        {"halarm_baslat", 1},    {"halarm_tetik_girdi", 3},
    {"halarm_tetik_cikti", 3}, {"halarm_bitir", -1},   {"kdev_baslat", 1},      {"kdev_guncelle", 2},
    {"kdev_carpisma", 8},    {"kdev_bolge_girdi", 3},  {"kdev_bolge_cikti", 3}, {"kdev_bitir", -1},
    {"ktuzak_tetik_girdi", 3}, {"ktuzak_tetik_cikti", 3}, {"ktuzak_bitir", 1},
    {"hdokuz_guncelle", 9}, // tavan disi: motor hizli yolda REDDETMELI (HATA)
};
constexpr int kTanimN = (int)(sizeof kTanim / sizeof kTanim[0]);
const char *dusur = nullptr; // pozitif kontrol: hizli VM bu kancayi "yok" der
int has_n = 0, call_n = 0, resolve_n = 0, invoke_n = 0, arite_uyumsuz = 0;
int bul(const char *fn) {
  for (int i = 0; i < kTanimN; i++)
    if (!std::strcmp(kTanim[i].ad, fn)) return i;
  return -1;
}
void kaydet(const char *fn, const double *a, int argc) {
  Iz &z = iz[aktif];
  if (z.n >= kMax) { z.tasma++; return; }
  Kayit &c = z.k[z.n++];
  std::snprintf(c.fn, sizeof c.fn, "%s", fn);
  for (int i = 0; i < 8; i++) c.a[i] = i < argc ? a[i] : -999;
  c.argc = argc;
  c.kare = teng_frame() - kare0;
}
int has(const char *fn) { has_n++; return bul(fn) >= 0 ? 1 : 0; }
int call(const char *fn, const double *a, int argc) { call_n++; kaydet(fn, a, argc); return 1; }
void *resolve(const char *fn, int *arity) {
  resolve_n++;
  const int i = bul(fn);
  if (i < 0 || (dusur && !std::strcmp(dusur, fn))) { if (arity) *arity = -1; return nullptr; }
  if (arity) *arity = kTanim[i].arite;
  return (void *)(uintptr_t)(i + 1); // opak: motor ICINE bakmaz
}
int invoke(void *fn, int arity, const double *a, int argc) {
  invoke_n++;
  const int i = (int)(uintptr_t)fn - 1;
  if (i < 0 || i >= kTanimN) { arite_uyumsuz++; return 0; }
  if (arity != kTanim[i].arite) arite_uyumsuz++;
  kaydet(kTanim[i].ad, a, argc);
  return 1;
}
const TengScriptVm eski{has, call, nullptr, nullptr};
const TengScriptVm hizli{has, call, resolve, invoke};
// Karsilastirma bicimi: kopru id'leri (nesil kosumdan kosuma degisir) kosumun
// uretim sirasina, carpisma `olay` indisi (halka SIRASI belirlenimli degil,
// Tuzaklar 8cc) 0'a cekilir; sonra her kare kendi icinde (ad, argumanlar) ile
// siralanir — ayni karedeki sahne carpisma kancalari halka sirasiyla gelir.
void normallestir(Iz &z) {
  for (int r = 0; r < z.n; r++) {
    Kayit &c = z.k[r];
    for (int i = 0; i < c.argc && i < 8; i++) {
      if (c.a[i] < 65536.0) continue;
      for (int k = 0; k < z.id_n; k++)
        if ((int)c.a[i] == z.ids[k]) { c.a[i] = 1e7 + k; break; }
    }
    if (std::strstr(c.fn, "_carpisma") && c.argc > 2) c.a[2] = 0;
  }
  std::sort(z.k, z.k + z.n, [](const Kayit &x, const Kayit &y) {
    if (x.kare != y.kare) return x.kare < y.kare;
    const int c = std::strcmp(x.fn, y.fn);
    if (c) return c < 0;
    if (x.argc != y.argc) return x.argc < y.argc;
    for (int i = 0; i < 8; i++)
      if (x.a[i] != y.a[i]) return x.a[i] < y.a[i];
    return false;
  });
}
// Ilk farkli kaydin sirasi; -1 ayni.
int ilk_fark(const Iz &x, const Iz &y) {
  const int n = x.n < y.n ? x.n : y.n;
  for (int r = 0; r < n; r++) {
    const Kayit &p = x.k[r], &q = y.k[r];
    if (p.kare != q.kare || std::strcmp(p.fn, q.fn) || p.argc != q.argc) return r;
    for (int i = 0; i < 8; i++)
      if (p.a[i] != q.a[i]) return r;
  }
  return x.n == y.n ? -1 : n;
}
int say(const Iz &z, const char *onek) {
  int k = 0;
  for (int r = 0; r < z.n; r++)
    if (!std::strncmp(z.k[r].fn, onek, std::strlen(onek))) k++;
  return k;
}
// Tek kosum: VM'i kur, sahneyi yukle, kopru varliklarini uret + bagla, `kare`
// kare kostur, sil + bosalt. Kayit iz[hangi]'ye. Uc kosum AYNI sirayla ayni
// cagrilari yapar; sahne ve kopru govdeleri her kosumda sifirdan kurulur.
// Dinamik-dinamik temas BILEREK yok: Jolt o ciftte govde1'i kimlik sirasiyla
// secer ve kimlikler kosumdan kosuma degisir (temas noktasi karsi yuzeye
// gecerdi). Butun temaslar dinamik kure -> sabit sahne zemini.
void kosum(int hangi, const TengScriptVm *vm, const char *blob, int kare) {
  aktif = hangi;
  Iz &z = iz[hangi];
  z.n = z.tasma = z.id_n = 0;
  kare0 = teng_frame();
  if (vm->resolve) teng_set_script_vm_v2(vm); // uretilmis baglamanin kurulumu
  else teng_set_script_vm(vm);
  CHECK(teng_scene_load(blob) == 1);
  // K1 sahne kulesinden (halarm) gecip sahne zeminine duser; K3 kodla
  // kurulan tetigin (K2, ktuzak) icinden gecip zemine duser.
  const int k1 = teng_spawn_sphere(304, 4.0, 300, 0.4, 1, 0xff0000ff);
  const int k2 = teng_spawn_trigger_box(296, 1.5, 300, 1.0, 0.5, 1.0);
  const int k3 = teng_spawn_sphere(296, 4.5, 300, 0.4, 1, 0x00ff00ff);
  z.ids[z.id_n++] = k1;
  z.ids[z.id_n++] = k2;
  z.ids[z.id_n++] = k3;
  CHECK(k1 && k2 && k3);
  CHECK(teng_script_attach(k1, "kdev") == 1 && teng_script_attach(k2, "ktuzak") == 1 && teng_script_attach(k3, "kdev") == 1);
  run_frames(kare);
  teng_despawn(k1);
  teng_despawn(k2);
  teng_despawn(k3);
  teng_scene_unload();
}
} // namespace hiz
} // namespace

ENGINE_TEST(bridge_runs_a_scripted_game_headless) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  char shot_scene[512], shot_empty[512], shot_empty2[512];
  tmp_template(shot_scene, sizeof shot_scene, "kopru_sahne");
  tmp_template(shot_empty, sizeof shot_empty, "kopru_bos");
  tmp_template(shot_empty2, sizeof shot_empty2, "kopru_bos2");
  char *shots[3] = {shot_scene, shot_empty, shot_empty2};
  for (int i = 0; i < 3; i++) { const int fd = mkstemp(shots[i]); if (fd >= 0) close(fd); }

  teng_log_level(1); // kapi ciktisi sessiz kalsin; HATA yine gorunur
  teng_set_headless(100000, nullptr); // kare sinirina takilma: donguyu test surer
  // Govde eslemesi DENETIMI bu oturumun TAMAMINDA acik: her carpisma / tetik /
  // isin eslemesi eski dogrusal taramayla da yapilir ve fark HATA sayar — yani
  // asagidaki butun bolumler eslemeyi de olcuyor (10c2 toplami okur).
  setenv("TULPAR_ENGINE_GOVDE_DENETIM", "1", 1);
  const int ok = teng_init("kopru kapisi", kW, kH);
  unsetenv("TULPAR_ENGINE_GOVDE_DENETIM"); // yalniz teng_init'te okunur
  if (!ok) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  CHECK(teng_headless() == 1);
  CHECK(teng_running() == 1);
  CHECK(teng_width() == (int)kW && teng_height() == (int)kH);
  std::printf("    [bilgi] GPU: %s, %dx%d\n", teng_gpu_name(), teng_width(), teng_height());
  const int err0 = teng_error_count();

  // --- 1) Bos kare (kontrol icin): hicbir varlik yok ---
  teng_camera(0, 4, 10, 0, 0.5, 0);
  run_frames(2);
  CHECK(teng_screenshot(shot_empty) == 1);
  run_frames(1);
  CHECK(teng_screenshot(shot_empty2) == 1);

  // --- 2) Sahne: zemin + dusen kutu + kure + isik ---
  const int zemin = teng_spawn_ground(8.0, 0xCED4DAFF);
  const int kutu = teng_spawn_box(0, 4.0, 0, 0.5, 0.5, 0.5, 1, 0xE63946FF);
  const int kure = teng_spawn_sphere(2.0, 1.0, 0, 0.5, 0, 0x2A9D8FFF);
  const int isik = teng_spawn_light(0, 3, 2, 0xF77F00FF, 3.0, 8.0);
  CHECK(zemin > 0 && kutu > 0 && kure > 0 && isik > 0);
  CHECK(teng_count() == 4);
  CHECK(teng_alive(kutu) == 1);
  CHECK(teng_is_dynamic(kutu) == 1 && teng_is_dynamic(kure) == 0);
  // Ayni yuva, farkli varlik: id'ler cakismaz.
  CHECK(kutu != kure && kutu != zemin);

  // Fizik: 2 s (120 kare) sonra kutu zemine oturur (yarim kenar 0.5 -> y ~0.5).
  run_frames(120);
  const double y_zeminli = teng_y(kutu);
  CHECK(y_zeminli > 0.3 && y_zeminli < 0.8);
  CHECK(teng_body_count() == 3); // zemin + kutu + kure (isik govdesiz)
  CHECK(teng_light_count() == 1);
  CHECK(teng_draw_count() == 3); // zemin + kutu + kure (isik cizim degil)
  CHECK(teng_screenshot(shot_scene) == 1);

  // --- 3) KONTROL: zemin silinince ayni kutu duser ---
  teng_despawn(zemin);
  CHECK(teng_alive(zemin) == 0);
  CHECK(teng_count() == 3);
  teng_set_pos(kutu, 0, 4.0, 0); // isinla: govde yeniden kurulur, hiz sifir
  CHECK(std::fabs(teng_vy(kutu)) < 0.001);
  run_frames(120);
  const double y_zeminsiz = teng_y(kutu);
  CHECK(y_zeminsiz < -3.0);
  std::printf("    [bilgi] kutu y: zeminli %.3f, zeminsiz %.3f (2 s)\n", y_zeminli, y_zeminsiz);

  // --- 4) Hiz / itme ---
  teng_set_velocity(kutu, 0, 0, 0);
  teng_set_pos(kutu, 0, 2.0, 0);
  teng_impulse(kutu, 3.0, 0, 0);
  CHECK(teng_vx(kutu) > 2.5);
  run_frames(30);
  CHECK(teng_x(kutu) > 0.5); // +x'e gitti

  // --- 4.5) Derlenmis sahne (.sahneb): editor -> engine_sahnec -> oyun yolu ---
  // Sahne metni burada derlenir (engine_sahnec'in yaptigi is), varlik dizinine
  // yazilir ve KOPRU uzerinden yuklenir: modeller, isiklar ve govdeler gelir.
  // Kapi bayraklari: kasitli hata sayisi hangi bolumlerin kostuguna bagli.
  bool sahne_kapisi = false, anim_kapisi = false, ses_kapisi = false;
  int ortam_hatasi = 0; // ortamdan gelen (kasitsiz) hatalar: cihaz/kaynak yok
  int mesh_hata = 0;    // P1 kodla mesh: kasitli reddedilenler (10a'da sayilir)
  int oz_hata = 0;      // 4.8 nesne ozellikleri: kasitli hatalar (orada tek tek sayilir)
  int lod_hata = 0;     // A7 kopru LOD: kasitli gecersiz cagrilar
  const TengScriptVm *sahte_vm = nullptr; // 4.5c'nin VM'i (4.8 kendi VM'ini kurup geri koyar)
  {
    static SystemArena arena;
    if (arena.capacity() == 0) arena.reserve(64u << 20, "bridge_scene_test");
    char src[768], blob[768];
    std::snprintf(src, sizeof src, "%s/editor.sahne", assets_dir());
    std::snprintf(blob, sizeof blob, "%s/_kopru_test.sahneb", assets_dir());
    static content::SceneDesc desc;
    content::SceneError serr{};
    const bool authored = content::scene_load(arena, src, &desc, &serr);
    if (!authored) std::printf("    [bilgi] sahne kaynagi yok (%s): %s\n", src, serr.msg);
    // KAPALI bir betik BELLEKTE ekleniyor, editor.sahne'ye DEGIL: o dosya
    // "kanonik metin" kapisinin oznesi ve buraya bir satir daha koymak bu
    // testin ihtiyacini paylasilan bir fixture'a tasirdi. Amac dar: "atanmis
    // ama kapali" durumunu kosturmak.
    for (uint32_t i = 0; i < desc.entity_count; i++) {
      if (std::strcmp(desc.entities[i].name, "kure_1") != 0) continue;
      desc.entities[i].components |= content::kSceneScript;
      std::snprintf(desc.entities[i].script_file, sizeof desc.entities[i].script_file, "tulpar/examples/engine_arena.tpr");
      desc.entities[i].script_enabled = false;
      // H5: ayni varliga esintisiz bir ruzgar (konumsuz, butun sahne): teng_wind tam yon*siddet okumali.
      desc.entities[i].components |= content::kSceneWind;
      desc.entities[i].wind_direction = Vec2{0.0f, 2.0f}; // normalize edilir -> (0, 1)
      desc.entities[i].wind_strength = 2.5f;
      desc.entities[i].wind_gustiness = 0.0f;
      // G3: ayni varliga KENDILIGINDEN YAYMAYAN parcacik (yogunluk 0): betik patlatir.
      desc.entities[i].components |= content::kSceneParticle;
      desc.entities[i].particle_spawn_rate = 0.0f;
      desc.entities[i].particle_lifetime_min = desc.entities[i].particle_lifetime_max = 5.0f;
    }
    if (authored) CHECK(teng_wind(1, 2) == 0 && teng_wind_x() == 0.0 && teng_wind_z() == 0.0); // KONTROL: sahne yok -> ruzgar yok
    if (authored && content::scene_blob_save(arena, desc, blob, &serr)) {
      sahne_kapisi = true;
      const int draws_before = teng_draw_count();
      const int bodies_before = teng_body_count();
      const int errs_scene = teng_error_count();
      CHECK(teng_scene_load(blob) == 1);
      CHECK(teng_error_count() == errs_scene); // KONTROL: basarili yukleme hata uretmez
      CHECK(teng_scene_count() == (int)desc.entity_count);
      CHECK(teng_wind(-7, 3) == 1 && std::fabs(teng_wind_x()) < 1e-6 && std::fabs(teng_wind_z() - 2.5) < 1e-5); // H5
      const int kup = teng_scene_find("kup_dusen");
      const int duvar = teng_scene_find("duvar_sabit");
      CHECK(kup >= 0 && duvar >= 0);
      CHECK(teng_scene_find("olmayan_varlik") == -1);
      CHECK(std::strcmp(teng_scene_name(kup), "kup_dusen") == 0);
      if (kup >= 0 && duvar >= 0) {
        const double kup_y0 = teng_scene_y(kup), duvar_y0 = teng_scene_y(duvar);
        run_frames(90);
        const double kup_y1 = teng_scene_y(kup), duvar_y1 = teng_scene_y(duvar);
        // Dinamik sahne govdesi sim'den gelir (duser), sabit olan yazar konumunda kalir.
        CHECK(kup_y1 < kup_y0 - 1.0);
        CHECK(duvar_y1 == duvar_y0);
        std::printf("    [bilgi] sahne: %d varlik, kup_dusen y %.2f -> %.2f, duvar sabit %.2f\n", teng_scene_count(), kup_y0, kup_y1, duvar_y1);
      }
      // Sahne cizimleri ve govdeleri kopruye eklendi.
      run_frames(1);
      CHECK(teng_draw_count() > draws_before);
      CHECK(teng_body_count() > bodies_before);
      // KONTROL: ikinci yukleme ve olmayan dosya reddedilir (her biri bir hata).
      const int errs_dup = teng_error_count();
      CHECK(teng_scene_load(blob) == 0);
      CHECK(teng_error_count() == errs_dup + 1);
      CHECK(teng_scene_load("/olmayan/dizin/x.sahneb") == 0);
      CHECK(teng_error_count() == errs_dup + 2);
      // Sinir disi sahne dizini de hata verir, 0 doner.
      CHECK(teng_scene_x(9999) == 0.0);
      CHECK(teng_error_count() == errs_dup + 3);
      // G3: betikten parcacik. Yogunluk 0: kendiliginden hic dogmadi; patlatma tam sayiyi dogurur, _at verilen noktada.
      {
        const int kure = teng_scene_find("kure_1");
        CHECK(kure >= 0 && teng_particle_alive() == 0);
        const int errs_p = teng_error_count();
        CHECK(teng_particle_burst(kure, 12) == 12 && teng_particle_alive() == 12);
        CHECK(teng_particle_burst_at(kure, 8, 40.0, 3.0, -40.0) == 8 && teng_particle_alive() == 20);
        CHECK(teng_particle_rate(kure, 120.0) == 1);
        run_frames(30);
        const int sonra = teng_particle_alive();
        CHECK(sonra > 30); // ezme: yayici artik kendiliginden yayiyor
        CHECK(teng_particle_rate(kure, -1.0) == 1);
        CHECK(teng_error_count() == errs_p); // KONTROL: dogru cagrilar hata uretmez
        // KONTROL: parcaciksiz varlik, sinir disi sayi, NaN hiz -> her biri bir hata, 0.
        CHECK(teng_particle_burst(teng_scene_find("duvar_sabit"), 5) == 0 && teng_error_count() == errs_p + 1);
        CHECK(teng_particle_burst(kure, 0) == 0 && teng_particle_burst(kure, 1 << 20) == 0 && teng_error_count() == errs_p + 3);
        CHECK(teng_particle_rate(kure, std::nan("")) == 0 && teng_error_count() == errs_p + 4);
        std::printf("    [bilgi] betikten parcacik: 20 patlatildi, hiz ezmesiyle 30 karede %d canli\n", sonra);
      }

      // --- 4.5c) BETIK YASAM DONGUSU: motor betigi CAGIRIYOR mu? ---------
      // Sahte bir betik VM'i kuruluyor: Tulpar'a hic ihtiyac yok, olculen sey
      // MOTORUN davranisi. Kayit tutuyor, boylece "cagrildi mi" sorusu
      // dolayli degil DOGRUDAN yanitlaniyor.
      {
        static int n_baslat = 0, n_guncelle = 0, n_bitir = 0, n_carpisma = 0, n_yok = 0;
        static char son[160];
        static double son_carp[8] = {0};
        static int son_carp_argc = -1, carp_indis_hatali = 0;
        // Tetik: sira + argumanlar. "T+"/"T-" bolgenin, "B+"/"B-" girenin kancasi.
        static char tetik_iz[128];
        static double tetik_arg[4][3];
        static int n_tetik = 0;
        tetik_iz[0] = 0; n_tetik = 0;
        n_baslat = 0; n_guncelle = 0; n_bitir = 0; n_carpisma = 0; n_yok = 0; son[0] = 0;
        son_carp_argc = -1; carp_indis_hatali = 0;
        struct Sahte {
          static int has(const char *fn) {
            // "henuz_yazilmadi_*" BILEREK yok: eksik kanca yolunu olcuyoruz.
            if (std::strstr(fn, "henuz_yazilmadi")) { n_yok++; return 0; }
            // tetik_* YALNIZ "alarm" tabaninda: baska (tetik olmayan) bir
            // varlikta tetik_* bulunsaydi motor bunu hata olarak bildirir —
            // dogru davranis, ama bu kapinin kasitli hata sayacini bozardi.
            if (std::strstr(fn, "_tetik_")) return std::strncmp(fn, "alarm_", 6) == 0 ? 1 : 0;
            if (std::strstr(fn, "_bolge_")) return 1;
            return std::strstr(fn, "_baslat") || std::strstr(fn, "_guncelle") || std::strstr(fn, "_bitir") || std::strstr(fn, "_carpisma") ? 1 : 0;
          }
          static int call(const char *fn, const double *args, int argc) {
            std::snprintf(son, sizeof son, "%s(%d)", fn, argc);
            if (std::strstr(fn, "_baslat")) { n_baslat++; if (argc != 1) { std::printf("    FAIL baslat argc=%d (1 olmali)\n", argc); Registry::failures++; } }
            if (std::strstr(fn, "_guncelle")) { n_guncelle++; if (argc != 2) { std::printf("    FAIL guncelle argc=%d (2 olmali)\n", argc); Registry::failures++; } }
            if (std::strstr(fn, "_bitir")) { n_bitir++; if (argc != 1) { std::printf("    FAIL bitir argc=%d (1 olmali)\n", argc); Registry::failures++; } }
            if (std::strstr(fn, "_carpisma")) {
              n_carpisma++;
              son_carp_argc = argc;
              for (int i = 0; i < argc && i < 8; i++) son_carp[i] = args[i];
              if (argc != 7) { std::printf("    FAIL carpisma argc=%d (7 olmali)\n", argc); Registry::failures++; }
              // POZITIF KONTROL, kanca ICINDEN: `olay` bir halka indisi ve
              // SOZLESME o indisin kanca suresince okunabilir olmasi. Ayni
              // temas noktasi iki yoldan geliyor (arguman + halka); tutmazsa
              // indis yanlis ve `eng_carpisma_nx(olay)` alakasiz bir olayi
              // okurdu — sessizce, cunku her ikisi de gecerli sayi.
              else if (teng_collision_x((int)args[2]) != args[3]) carp_indis_hatali++;
            }
            const bool tg = std::strstr(fn, "_tetik_girdi"), tc = std::strstr(fn, "_tetik_cikti");
            const bool bg = std::strstr(fn, "_bolge_girdi"), bc = std::strstr(fn, "_bolge_cikti");
            if (tg || tc || bg || bc) {
              const size_t l = std::strlen(tetik_iz);
              std::snprintf(tetik_iz + l, sizeof tetik_iz - l, "%s%s ", tg || tc ? "T" : "B", tg || bg ? "+" : "-");
              if (n_tetik < 4) for (int i = 0; i < 3; i++) tetik_arg[n_tetik][i] = i < argc ? args[i] : -99;
              n_tetik++;
              const int bekle = tg || tc ? 3 : 2;
              if (argc != bekle) { std::printf("    FAIL %s argc=%d (%d olmali)\n", fn, argc, bekle); Registry::failures++; }
            }
            (void)args;
            return 1;
          }
        };
        // STATIK: motor isaretciyi kopyalamiyor ve bu blok bitince de kurulu
        // kaliyor ("sonraki bolumler icin geri kur"). Ilk yazimda yigindaydi:
        // blok kapaninca sonraki her kare, kapsami bitmis bir yapinin islev
        // isaretcilerini okuyordu (tanimsiz davranis; sans eseri bozulmadi).
        static const TengScriptVm vm{Sahte::has, Sahte::call, nullptr, nullptr}; // eski yol: resolve/invoke yok
        sahte_vm = &vm;
        const int errs_hook = teng_error_count();
        teng_scene_unload();
        teng_set_script_vm(&vm);
        CHECK(teng_scene_load(blob) == 1);
        // kup_dusen ETKIN betikli, kure_1 KAPALI, digerleri bilesensiz.
        // Yani tam BIR varlik icin baslat beklenir.
        CHECK(n_baslat == 1);
        CHECK(teng_script_hooks_active() == 1);
        // KONTROL: kapali betik cozulmuyor — kure_1 icin hic sorulmadi.
        // (Sorulsaydi n_baslat 2 olurdu.)
        const int b0 = n_guncelle;
        run_frames(5);
        std::printf("    [bilgi] betik yasam dongusu: baslat %d, guncelle %d (5 kare), eksik %d, son cagri \"%s\"\n", n_baslat,
                    n_guncelle - b0, teng_script_missing_count(), son);
        // Her kare TAM bir guncelle: az olsa kancalar duruyor, cok olsa
        // birden fazla yerden cagriliyor demektir.
        CHECK(n_guncelle - b0 == 5);
        CHECK(n_baslat == 1); // baslat TEKRARLANMADI
        CHECK(teng_script_call_count() >= 6);

        // --- carpisma kancasi: fizik olayi betige ULASIYOR mu? ------------
        // editor.sahne'de zemin YOK (kup_dusen sonsuza duser), o yuzden
        // carpacak seyi TEST KURUYOR: olayin ne zaman olustugu sahnenin
        // tesadufune degil buradaki duzene bagli olsun.
        const int kupi = teng_scene_find("kup_dusen");
        CHECK(kupi >= 0);
        CHECK(n_carpisma == 0); // KONTROL: carpmadan ONCE sifir
        const int zemin = teng_spawn_box(teng_scene_x(kupi), teng_scene_y(kupi) - 1.5, teng_scene_z(kupi), 1.5, 0.5, 1.5, 0, 0x606060);
        CHECK(zemin != 0);
        teng_scene_set_velocity(kupi, 0, -20, 0); // 1 m'lik bosluk birkac karede kapanir
        int carp_kare = 0;
        while (n_carpisma == 0 && carp_kare < 240) { teng_frame_begin(); teng_frame_end(); carp_kare++; }
        std::printf("    [bilgi] carpisma kancasi: %d karede %d cagri, argc %d, id %.0f, diger %.0f, olay %.0f, nokta y %.2f, hiz %.2f\n",
                    carp_kare, n_carpisma, son_carp_argc, son_carp[0], son_carp[1], son_carp[2], son_carp[4], son_carp[6]);
        CHECK(n_carpisma > 0);
        CHECK(son_carp_argc == 7);
        CHECK((int)son_carp[0] == kupi); // kanca DOGRU varliga gitti
        // Karsi taraf bir KOPRU varligi (sahnede degil) -> -1. Bu ayni
        // zamanda "her govde sahne varligidir" varsayiminin kontrolu.
        CHECK((int)son_carp[1] == -1);
        CHECK(carp_indis_hatali == 0);
        teng_despawn(zemin);
        // Guncelle sayaci carpisma karelerinde de artti; sonraki olcumler
        // taze bir tabandan baslasin.
        run_frames(1);
        // KONTROL: EKSIK kanca sessiz kalmiyor — hata sayaci artti.
        // editor.sahne'de bilerek yazilmamis bir betik YOK, o yuzden bu
        // kontrol bellekte eklenen varlikla yapiliyor (asagida).
        CHECK(teng_error_count() == errs_hook);
        // --- bitir kancasi: sahne bosalirken betik haber aliyor mu? ------
        // Bosaltma YIKIMDAN once cagirmali; kanca icinde sahne hala okunur
        // olmali. Burada olculen sey sayilar, o sozlesmenin kendisi degil —
        // onu motor tarafindaki yorum tasiyor.
        const int bitir0 = n_bitir;
        teng_scene_unload();
        std::printf("    [bilgi] bitir kancasi: bosaltmada %d cagri (1 olmali: tek etkin betikli varlik)\n", n_bitir - bitir0);
        CHECK(n_bitir - bitir0 == 1);
        CHECK(teng_script_hooks_active() == 0); // tablo KAPANDI
        // VM'i KALDIR: kancalar susmali (eski davranis geri gelmeli).
        teng_set_script_vm(nullptr);
        CHECK(teng_scene_load(blob) == 1);
        const int b1 = n_guncelle;
        run_frames(5);
        std::printf("    [bilgi] KONTROL VM kaldirildi: 5 karede guncelle %d (0 olmali), kancalar etkin %d\n", n_guncelle - b1,
                    teng_script_hooks_active());
        CHECK(n_guncelle - b1 == 0 && teng_script_hooks_active() == 0);
        // KONTROL: VM yokken bosaltma `bitir` de CAGIRMAZ (kanca cozulmedi).
        // Bu, yukaridaki 1'in "her bosaltmada bir kez" degil "cozulmus kanca
        // varsa bir kez" oldugunu gosteriyor.
        const int bitir1 = n_bitir;
        // SIRA ONEMLI: once bosalt, SONRA VM'i kur. Tersi motorun kendi
        // uyarisini tetikliyor ("sahne zaten yuklu, kancalar cozulmedi") —
        // ve bu testin ilk yaziminda tam olarak oyle oldu, kasitli hata
        // sayaci 16/15 dedi. Kapi kendi kuralini kendi uzerimde olctu.
        teng_scene_unload();
        CHECK(n_bitir == bitir1);

        // --- tetik / bolge kancalari -------------------------------------
        // kup_dusen'in dusus yoluna bir TETIK hacmi (y 1.5..2.5) BELLEKTE
        // ekleniyor (editor.sahne kanonik metin kapisinin oznesi). Kup
        // (yarim kenar 0.5) y=6'dan duser: alt yuzu 2.5'e inince girer, ust
        // yuzu 1.5'in altina inince cikar. Zemin yok, kup durmadan gecer —
        // sensor tepki vermiyorsa.
        {
          static content::SceneDesc tet;
          tet = desc;
          content::SceneEntity al{};
          std::snprintf(al.name, sizeof al.name, "alarm");
          al.components = content::kSceneBody | content::kSceneScript;
          al.pos = Vec3{6, 2, 3};
          al.shape = content::SceneShape::Box;
          al.half = Vec3{1.5f, 0.5f, 1.5f};
          al.body_sensor = true;
          al.script_enabled = true;
          std::snprintf(al.script_file, sizeof al.script_file, "tulpar/examples/davranis/alarm.tpr");
          CHECK(tet.insert_entity(tet.entity_count, al));
          char tblob[800];
          std::snprintf(tblob, sizeof tblob, "%s/_kopru_tetik.sahneb", assets_dir());
          CHECK(content::scene_blob_save(arena, tet, tblob, &serr));
          const int errs_t = teng_error_count();
          teng_set_script_vm(&vm);
          CHECK(teng_scene_load(tblob) == 1);
          const int ai = teng_scene_find("alarm"), ki = teng_scene_find("kup_dusen");
          int kare = 0;
          for (; kare < 150 && n_tetik < 4; kare++) { teng_frame_begin(); teng_frame_end(); }
          std::printf("    [bilgi] tetik kancalari: %d karede \"%s\" (alarm=%d kup=%d); ilk T+ (%.0f, %.0f, %.0f), ilk B+ (%.0f, %.0f)\n", kare,
                      tetik_iz, ai, ki, tetik_arg[0][0], tetik_arg[0][1], tetik_arg[0][2], tetik_arg[1][0], tetik_arg[1][1]);
          // Sira: once giris (bolge sonra giren), sonra cikis. Ayni olayda
          // bolgenin kancasi girenin kancasindan ONCE — motordaki sira.
          CHECK(!std::strcmp(tetik_iz, "T+ B+ T- B- "));
          CHECK((int)tetik_arg[0][0] == ai && (int)tetik_arg[0][1] == ki && (int)tetik_arg[0][2] == 0); // kopru varligi degil -> 0
          CHECK((int)tetik_arg[1][0] == ki && (int)tetik_arg[1][1] == ai);
          CHECK(teng_scene_y(ki) < 1.0); // kup sensorun icinden GECTI (tepki yok)
          CHECK(teng_error_count() == errs_t);
          teng_scene_unload();
          std::remove(tblob);
        }
        teng_set_script_vm(&vm); // sonraki bolumler icin geri kur
        CHECK(teng_scene_load(blob) == 1);
      }

      // --- 4.5d) SAHNE KARAKTERI: editorde yerlestirilen karakter dogar mi? ---
      // Bellekte (editor.sahne kanonik metin kapisinin oznesi): uzakta bir zemin
      // kutusu, ustunde editorun "Karakter Kontrolcusu" hazir nesnesinin AYNISI
      // (karakter + dinamik kutu govdesi) ve yolunda bir tetik. Olculen: govde
      // DOGURULMADI (karakter yerini aldi), ilk konum yazar konumunda (kapsul
      // ORTALI), sahne API'siyle yurume, tetik kuyrugunda SAHNE dizini, hiz_ver HATA.
      {
        static content::SceneDesc kd;
        kd = desc;
        content::SceneEntity z{};
        std::snprintf(z.name, sizeof z.name, "k_zemin");
        z.components = content::kSceneBody;
        z.pos = Vec3{100, -0.5f, 100};
        z.half = Vec3{10, 0.5f, 10}; // ust yuz y=0
        CHECK(kd.insert_entity(kd.entity_count, z));
        content::SceneEntity nb{};
        std::snprintf(nb.name, sizeof nb.name, "nobetci");
        nb.components = content::kSceneCharacter | content::kSceneBody; // editor hazir nesnesiyle ayni ikili
        nb.pos = Vec3{100, 0.9f, 100};                                   // ORTA nokta: ayak y=0
        nb.half = Vec3{0.4f, 0.9f, 0.4f};
        nb.dynamic = true;
        nb.char_radius = 0.4f;
        nb.char_height = 1.8f;
        CHECK(kd.insert_entity(kd.entity_count, nb));
        content::SceneEntity kt{};
        std::snprintf(kt.name, sizeof kt.name, "k_gecit");
        kt.components = content::kSceneBody;
        kt.pos = Vec3{102, 1, 100};
        kt.half = Vec3{0.5f, 1, 2};
        kt.body_sensor = true;
        CHECK(kd.insert_entity(kd.entity_count, kt));
        char kblob[800];
        std::snprintf(kblob, sizeof kblob, "%s/_kopru_karakter.sahneb", assets_dir());
        CHECK(content::scene_blob_save(arena, kd, kblob, &serr));
        teng_scene_unload();
        const int govde0 = teng_body_count();
        CHECK(teng_scene_load(kblob) == 1);
        const int ni = teng_scene_find("nobetci"), gi = teng_scene_find("k_gecit");
        // editor.sahne'nin 3 govdesi (kup, duvar) + k_zemin + k_gecit + karakterin IC govdesi;
        // nobetci'nin KUTU govdesi YOK.
        const int govde1 = teng_body_count();
        std::printf("    [bilgi] sahne karakteri: nobetci=%d karakter %d (k_zemin karakter %d), fizik govdesi %d -> %d, ilk merkez y %.3f\n", ni,
                    teng_scene_is_character(ni), teng_scene_is_character(teng_scene_find("k_zemin")), govde0, govde1, teng_scene_y(ni));
        CHECK(ni >= 0 && gi >= 0 && teng_scene_is_character(ni) == 1 && teng_scene_is_character(gi) == 0);
        // 5 = kup_dusen + duvar_sabit + k_zemin + k_gecit + karakterin ic govdesi.
        // Nobetci'nin kutu govdesi de dogsaydi 6 olurdu (karakter kendi kutusuna takilirdi).
        CHECK(govde1 - govde0 == 5);
        CHECK(std::fabs(teng_scene_y(ni) - 0.9) < 1e-3 && std::fabs(teng_scene_x(ni) - 100.0) < 1e-3); // kapsul ORTALI
        const double x0 = teng_scene_x(ni);
        teng_scene_character_move(ni, 2.0, 0.0, 0);
        int gir = 0, cik = 0;
        for (int f = 0; f < 90; f++) {
          teng_frame_begin(); teng_frame_end();
          for (int i = 0; i < teng_trigger_count(); i++)
            if (teng_trigger_zone_scene(i) == gi && teng_trigger_other_scene(i) == ni) (teng_trigger_entered(i) ? gir : cik)++;
        }
        const double yol = teng_scene_x(ni) - x0;
        std::printf("    [bilgi] sahne karakteri yurudu %.2f m (analitik 3.00), merkez y %.3f, zeminde %d, hiz x %.2f; gecit giris %d cikis %d\n", yol,
                    teng_scene_y(ni), teng_scene_character_grounded(ni), teng_scene_vx(ni), gir, cik);
        CHECK(yol > 2.7 && yol < 3.1);
        CHECK(teng_scene_character_grounded(ni) == 1 && std::fabs(teng_scene_y(ni) - 0.9) < 0.05);
        CHECK(gir == 1 && cik == 1);
        const int errs_k = teng_error_count();
        teng_scene_set_velocity(ni, 5, 0, 0); // KONTROL: karakterde HATA
        CHECK(teng_error_count() == errs_k + 1);
        teng_scene_unload();
        CHECK(teng_body_count() == govde0); // karakter ic govdesiyle birlikte gitti
        std::remove(kblob);
        CHECK(teng_scene_load(blob) == 1); // sonraki bolumler icin geri
      }

      // --- 4.5b) BETIK ATAMASI: editorde atanan .tpr oyuna ulasiyor mu? ---
      // Motor betigi CALISTIRMIYOR; tasidigi sey bir ETIKET. Kapi dort durumu
      // birden ayirt ediyor, cunku ucu ayni goruntuyu verebilir ve oyun
      // yanlis dallanir.
      const int kure = teng_scene_find("kure_1");
      CHECK(kure >= 0);
      if (kup >= 0 && kure >= 0 && duvar >= 0) {
        // 1) ETKIN: yol okunuyor, bayrak 1.
        CHECK(std::strcmp(teng_scene_script(kup), "tulpar/examples/engine_ilk_oyun.tpr") == 0);
        CHECK(teng_scene_script_enabled(kup) == 1);
        // 2) KAPALI: yol YINE okunuyor ama bayrak 0. Ikisini bos metne
        //    dusurmek tasarimcinin kapattigi betigi gorunmez yapardi.
        CHECK(std::strcmp(teng_scene_script(kure), "tulpar/examples/engine_arena.tpr") == 0);
        CHECK(teng_scene_script_enabled(kure) == 0);
        // 3) KONTROL — bileseni YOK: bos metin ve bu bir HATA DEGIL.
        const int errs_before_script = teng_error_count();
        CHECK(teng_scene_script(duvar)[0] == 0);
        CHECK(teng_scene_script_enabled(duvar) == 0);
        CHECK(teng_error_count() == errs_before_script);
        // 4) KONTROL — sinir disi: yine bos metin AMA hata sayaci artiyor.
        //    Bu olmadan (3)'teki bos donusun sinir denetiminden mi yoksa
        //    tesaduften mi geldigi anlasilmazdi.
        CHECK(teng_scene_script(9999)[0] == 0);
        CHECK(teng_error_count() == errs_before_script + 1);
        std::printf("    [bilgi] betik atamasi: kup=\"%s\"(etkin %d) kure_1=\"%s\"(etkin %d) duvar=\"%s\" — bileseni yok HATA degil, sinir disi hata\n",
                    teng_scene_script(kup), teng_scene_script_enabled(kup), teng_scene_script(kure), teng_scene_script_enabled(kure),
                    teng_scene_script(duvar));
      }

      // --- 4.6) SAHNE VARLIGINA KUVVET: dinamik govde itilir ---
      // (Sahne bugune kadar yalniz okunuyordu; kuvvet olmadan bolum icinde
      // oynanis yapilamiyordu.) KONTROL: sabit govde kimildamaz + hata sayar.
      if (kup >= 0 && duvar >= 0) {
        CHECK(teng_scene_is_dynamic(kup) == 1);
        CHECK(teng_scene_is_dynamic(duvar) == 0);
        teng_scene_set_velocity(kup, 0, 0, 0);
        CHECK(std::fabs(teng_scene_vx(kup)) < 0.001);
        const double kx0 = teng_scene_x(kup);
        teng_scene_impulse(kup, 4.0, 0, 0);
        CHECK(teng_scene_vx(kup) > 3.0);
        run_frames(30);
        const double kx1 = teng_scene_x(kup);
        CHECK(kx1 > kx0 + 0.5); // durtu tasidi
        // KONTROL: sabit govde — konum AYNI kalir, cagri bir hata uretir.
        const double dx0 = teng_scene_x(duvar);
        const int errs_static = teng_error_count();
        teng_scene_impulse(duvar, 9.0, 0, 0);
        CHECK(teng_error_count() == errs_static + 1);
        run_frames(30);
        CHECK(teng_scene_x(duvar) == dx0);
        std::printf("    [bilgi] sahne kuvveti: kup x %.2f -> %.2f (durtu 4.0), duvar sabit %.2f (durtu yok sayildi)\n", kx0, kx1, dx0);
      }

      // --- 4.7) BOLUM GECISI: bosalt -> sayaclar duser -> yeniden yukle ---
      {
        run_frames(1);
        const int draws_scene = teng_draw_count();
        const int bodies_scene = teng_body_count();
        CHECK(teng_scene_loaded() == 1);
        CHECK(teng_scene_unload() == 1);
        CHECK(teng_scene_loaded() == 0);
        CHECK(teng_scene_count() == 0);
        const int bodies_empty = teng_body_count();
        CHECK(bodies_empty < bodies_scene); // sahne govdeleri fizikten cikti
        run_frames(1);
        const int draws_empty = teng_draw_count();
        CHECK(draws_empty < draws_scene); // cizim de durdu
        // KONTROL: bos sahnede bosaltma hata verir (sessiz gecmez).
        const int errs_unload = teng_error_count();
        CHECK(teng_scene_unload() == 0);
        CHECK(teng_error_count() == errs_unload + 1);
        // Bolum gecisi: ayni blob yeniden yuklenir (birinci yuklemede reddediliyordu).
        CHECK(teng_scene_load(blob) == 1);
        CHECK(teng_scene_loaded() == 1);
        CHECK(teng_scene_count() == (int)desc.entity_count);
        run_frames(1);
        CHECK(teng_body_count() == bodies_scene);
        CHECK(teng_draw_count() == draws_scene);
        std::printf("    [bilgi] bolum gecisi: cizim %d -> %d -> %d, govde %d -> %d -> %d\n", draws_scene, draws_empty, teng_draw_count(),
                    bodies_scene, bodies_empty, teng_body_count());
      }
      // --- 4.8) NESNE OZELLIKLERI (E4): editorde verilen deger oyuna ulasiyor mu? ---
      // Bellekte kucuk bir sahne (editor.sahne kanonik metin kapisinin oznesi):
      //   kaide    kok, DONUK (0 90 0), olcekli (2 2 2); ozelliksiz
      //   muhafiz  kaide'nin COCUGU, betikli ("ozbekci"); dort tur ustune yazilmis
      //   er       kok, donussuz; ozelliksiz (her okuma varsayilan)
      //   zemin    sabit kutu govde: navmesh BAKE edilir (editorun Derle'si gibi)
      // Olculen: ustune yazilmis vs varsayilan (4 tur + has); eksik ozellik HATA
      // SAYMAZ, varsayilan DEGISMEDEN doner; tur uyusmazligi / uzun ad / gecersiz
      // ad / sinir disi HATA sayar; donuk ebeveynli noktanin dunya degeri
      // donussuz hesaptan FARKLI (pozitif kontrol); ayni yerel ofsetli varsayilan
      // ile ustune yazilmis nokta BIT-TAM ayni (tek kural); baslat kancasi
      // ozelligi GORUYOR (aralik kancalardan once kuruldu) ve navmesh'i de
      // (Tuzaklar 8cg: nav eskiden kancalardan SONRA kuruluyordu); okuyan karelerde
      // AllocGate 0; okuma basina ns (1e5 okuma, 5 kosumun medyani).
      {
        static content::SceneDesc od;
        content::scene_desc_reset(od);
        content::SceneEntity ka{};
        std::snprintf(ka.name, sizeof ka.name, "kaide");
        ka.pos = Vec3{10, 0, -4}; ka.rot_deg = Vec3{0, 90, 0}; ka.scale = Vec3{2, 2, 2};
        content::SceneEntity mu{};
        std::snprintf(mu.name, sizeof mu.name, "muhafiz");
        mu.parent = 0;
        mu.pos = Vec3{1, 0, 0};
        mu.components = content::kSceneScript;
        mu.script_enabled = true;
        std::snprintf(mu.script_file, sizeof mu.script_file, "davranis/ozbekci.tpr");
        const float can[3] = {250, 0, 0}, hiz[3] = {5.5f, 0, 0}, evet[3] = {1, 0, 0}, dev[3] = {-2.0f, 0.0f, -1.5f};
        CHECK(content::scene_prop_set(mu, "can", content::kScenePropTam, can) && content::scene_prop_set(mu, "hiz", content::kScenePropSayi, hiz) &&
              content::scene_prop_set(mu, "kalkan", content::kScenePropBayrak, evet) &&
              content::scene_prop_set(mu, "devriye_a", content::kScenePropNokta, dev));
        content::SceneEntity er{};
        std::snprintf(er.name, sizeof er.name, "er");
        er.pos = Vec3{-3, 0, 2};
        content::SceneEntity ze{};
        std::snprintf(ze.name, sizeof ze.name, "zemin");
        ze.components = content::kSceneBody;
        ze.pos = Vec3{0, -0.5f, 0};
        ze.half = Vec3{20, 0.5f, 20}; // ust yuz y=0, sabit: navmesh bake girdisi
        CHECK(od.insert_entity(0, ka) && od.insert_entity(1, mu) && od.insert_entity(2, er) && od.insert_entity(3, ze));
        char oblob[800];
        std::snprintf(oblob, sizeof oblob, "%s/_kopru_ozellik.sahneb", assets_dir());
        content::SceneCompileOptions copt;
        copt.measure_resident = false; // kaynak yok; yalniz navmesh (editorun Derle'si ile ayni ayar)
        copt.bake_nav = true;
        content::SceneBlobExtras ox;
        content::SceneCompileReport orep;
        CHECK(content::scene_compile(arena, od, assets_dir(), copt, &ox, &orep) && orep.nav_ok);
        CHECK(content::scene_blob_save_ex(arena, od, &ox, oblob, &serr));
        // Betik VM'i: yalniz ozbekci_baslat var; icinden ozellik okur. Aralik
        // kancalardan SONRA kurulsaydi burada -1 (varsayilan) okunurdu — sessizce.
        static int oz_baslat_n = 0, oz_baslat_can = 0, oz_baslat_nav = -1;
        oz_baslat_n = 0; oz_baslat_can = 0; oz_baslat_nav = -1;
        struct OzVm {
          static int has(const char *fn) { return std::strcmp(fn, "ozbekci_baslat") == 0 ? 1 : 0; }
          static int call(const char *fn, const double *args, int argc) {
            if (!std::strcmp(fn, "ozbekci_baslat") && argc == 1) {
              oz_baslat_n++;
              oz_baslat_can = teng_scene_prop_int((int)args[0], "can", -1);
              oz_baslat_nav = teng_nav_ok();
            }
            return 1;
          }
        };
        static const TengScriptVm ozvm{OzVm::has, OzVm::call, nullptr, nullptr}; // eski yol
        teng_scene_unload();
        teng_set_script_vm(&ozvm);
        const int e0 = teng_error_count();
        CHECK(teng_scene_load(oblob) == 1);
        CHECK(teng_error_count() == e0);
        const int ki = teng_scene_find("kaide"), mi = teng_scene_find("muhafiz"), ei = teng_scene_find("er");
        CHECK(ki == 0 && mi == 1 && ei == 2);
        std::printf("    [bilgi] ozellik: baslat %d kez, baslat icinde can = %d (250 olmali; -1 = aralik kancalardan SONRA kurulmus), "
                    "nav_ok = %d (1 olmali; yuklemeden sonra %d)\n",
                    oz_baslat_n, oz_baslat_can, oz_baslat_nav, teng_nav_ok());
        CHECK(oz_baslat_n == 1 && oz_baslat_can == 250);
        CHECK(teng_nav_ok() == 1 && oz_baslat_nav == 1); // Tuzaklar 8cg: baslat navmesh'i GORUYOR
        // (a) ustune yazilmis vs varsayilan — HATA YOK.
        CHECK(teng_scene_prop_int(mi, "can", 100) == 250 && teng_scene_prop_int(ei, "can", 100) == 100);
        CHECK(teng_scene_prop_num(mi, "hiz", 3.0) == 5.5);
        CHECK(teng_scene_prop_num(ei, "hiz", 0.1) == 0.1); // varsayilan DEGISMEDEN (float'a yuvarlanmadan) doner
        CHECK(teng_scene_prop_flag(mi, "kalkan", 0) == 1 && teng_scene_prop_flag(ei, "kalkan", 0) == 0 && teng_scene_prop_flag(ei, "kalkan", 1) == 1);
        CHECK(teng_scene_prop_has(mi, "can") == 1 && teng_scene_prop_has(mi, "devriye_a") == 1 && teng_scene_prop_has(ei, "can") == 0 &&
              teng_scene_prop_has(mi, "yok") == 0);
        CHECK(teng_scene_prop_int(mi, "abcdefghijklmnopqrstuvw", 7) == 7); // 23 karakter: gecerli ad, yok -> hata DEGIL (sinir kontrolu)
        // nokta: ustune yazilmis -> blob'daki DUNYA degeri = scene_prop_point_world (bit-tam).
        float wexp[3];
        content::scene_prop_point_world(od, (uint32_t)mi, dev, wexp);
        CHECK(teng_scene_prop_point(mi, "devriye_a", 0, 0, 0) == 1);
        const double mx = teng_scene_prop_px(), my = teng_scene_prop_py(), mz = teng_scene_prop_pz();
        CHECK(mx == (double)wexp[0] && my == (double)wexp[1] && mz == (double)wexp[2]);
        // varsayilan nokta, donussuz kok: dunya = konum + yerel, TAM.
        CHECK(teng_scene_prop_point(ei, "devriye_a", -2.0, 0.0, -1.5) == 0);
        CHECK(teng_scene_prop_px() == -5.0 && teng_scene_prop_py() == 0.0 && teng_scene_prop_pz() == 0.5);
        // (b) TEK KURAL: ayni yerel ofsetli VARSAYILAN (muhafiz'da "yok_nokta")
        // ustune yazilmis devriye_a ile BIT-TAM ayni dunya noktasini verir.
        CHECK(teng_scene_prop_point(mi, "yok_nokta", -2.0, 0.0, -1.5) == 0);
        const bool ayni = teng_scene_prop_px() == mx && teng_scene_prop_py() == my && teng_scene_prop_pz() == mz;
        CHECK(ayni);
        CHECK(teng_error_count() == e0); // eksik ozellik HATA degil (8 okuma yukarida)
        // (c) POZITIF KONTROL: donuk ebeveyn noktayi dondurdu. Donussuz hesap
        // (varligin dunya konumu + yerel) ve yerelin kendisi FARKLI olmali.
        const double wpx = teng_scene_x(mi), wpy = teng_scene_y(mi), wpz = teng_scene_z(mi);
        const double d_donussuz = std::sqrt((mx - (wpx - 2.0)) * (mx - (wpx - 2.0)) + (my - wpy) * (my - wpy) + (mz - (wpz - 1.5)) * (mz - (wpz - 1.5)));
        const double d_boy = std::sqrt((mx - wpx) * (mx - wpx) + (my - wpy) * (my - wpy) + (mz - wpz) * (mz - wpz));
        std::printf("    [bilgi] ozellik nokta: muhafiz (%.4f %.4f %.4f) @ (%.4f %.4f %.4f), donussuzden %.3f m, varliga %.4f (yerel boy 2.5; olcek 2 "
                    "uygulansaydi 5.0); er varsayilani (-5 0 0.5) tam; ayni ofset varsayilan == ustune yazilmis: %s\n",
                    mx, my, mz, wpx, wpy, wpz, d_donussuz, d_boy, ayni ? "bit-tam" : "FARKLI");
        CHECK(d_donussuz > 1.0);
        CHECK(std::fabs(d_boy - 2.5) < 1e-5);
        // (d) HATALAR: sayilir, varsayilan doner.
        int e = teng_error_count();
        CHECK(teng_scene_prop_point(mi, "can", -2.0, 0.0, -1.5) == 0); // tam'i nokta olarak
        CHECK(teng_scene_prop_px() == mx && teng_scene_prop_pz() == mz); // varsayilan YINE dunyaya cevrildi (oyun calismaya devam)
        CHECK(teng_scene_prop_int(mi, "hiz", 7) == 7);        // sayi'yi tam olarak
        CHECK(teng_scene_prop_num(mi, "kalkan", 1.5) == 1.5); // bayrak'i sayi olarak
        CHECK(teng_scene_prop_flag(mi, "devriye_a", 1) == 1); // nokta'yi bayrak olarak
        CHECK(teng_error_count() == e + 4);
        e = teng_error_count();
        CHECK(teng_scene_prop_int(mi, "abcdefghijklmnopqrstuvwx", 9) == 9); // 24 karakter
        CHECK(teng_scene_prop_num(mi, "Can", 2.0) == 2.0);                  // editor boyle ad yazamaz
        CHECK(teng_scene_prop_has(mi, "") == 0);
        CHECK(teng_error_count() == e + 3);
        e = teng_error_count();
        CHECK(teng_scene_prop_int(9999, "can", 4) == 4 && teng_scene_prop_has(-1, "can") == 0);
        CHECK(teng_scene_prop_point(9999, "devriye_a", 1.0, 2.0, 3.0) == 0);
        CHECK(teng_scene_prop_px() == 1.0 && teng_scene_prop_py() == 2.0 && teng_scene_prop_pz() == 3.0); // cevrilemez: oldugu gibi
        CHECK(teng_error_count() == e + 3);
        oz_hata += 10;
        // (e) AllocGate: ozellik okuyan kareler. KONTROL penceresi ayni kareleri
        // okumadan kosar — kare kendisi ayiriyorsa fark orada gorunur.
        uint64_t al_kontrol = 0, al_okuma = 0, al_dongu = 0;
        double acc = 0;
        {
          AllocGate::begin_frame();
          for (int f = 0; f < 10; f++) { teng_frame_begin(); teng_frame_end(); }
          al_kontrol = AllocGate::end_frame();
          AllocGate::begin_frame();
          for (int f = 0; f < 10; f++) {
            teng_frame_begin();
            for (int i = 0; i < 3; i++) {
              acc += teng_scene_prop_num(i, "hiz", 1.0) + teng_scene_prop_int(i, "can", 1) + teng_scene_prop_flag(i, "kalkan", 0) +
                     teng_scene_prop_has(i, "can");
              teng_scene_prop_point(i, "devriye_a", 0.5, 0, 0);
              acc += teng_scene_prop_px();
            }
            teng_frame_end();
          }
          al_okuma = AllocGate::end_frame();
        }
        // (f) okuma basina maliyet: 1e5 okuma x 5 kosum, medyan. Uc bicim:
        // bulunan (aralikta ilk kayit), eksik (araligin tamami taranir),
        // varsayilan nokta (tarama + dunya cevirisi).
        constexpr int kOkuma = 100000;
        double ns_bul[5], ns_yok[5], ns_nok[5];
        AllocGate::begin_frame();
        for (int r = 0; r < 5; r++) {
          uint64_t t0 = platform::now_ns();
          for (int k = 0; k < kOkuma; k++) acc += teng_scene_prop_int(mi, "can", k);
          uint64_t t1 = platform::now_ns();
          for (int k = 0; k < kOkuma; k++) acc += teng_scene_prop_num(mi, "zzz_yok", (double)k);
          uint64_t t2 = platform::now_ns();
          for (int k = 0; k < kOkuma; k++) { teng_scene_prop_point(mi, "yok_nokta", (double)k, 0, 0); acc += teng_scene_prop_px(); }
          uint64_t t3 = platform::now_ns();
          ns_bul[r] = (double)(t1 - t0) / kOkuma;
          ns_yok[r] = (double)(t2 - t1) / kOkuma;
          ns_nok[r] = (double)(t3 - t2) / kOkuma;
        }
        al_dongu = AllocGate::end_frame();
        std::sort(ns_bul, ns_bul + 5);
        std::sort(ns_yok, ns_yok + 5);
        std::sort(ns_nok, ns_nok + 5);
        std::printf("    [bilgi] ozellik okuma maliyeti (1e5 x 5, medyan): bulunan %.1f ns, eksik (4 kayit taranir) %.1f ns, varsayilan nokta %.1f ns "
                    "[%s]; AllocGate: kontrol 10 kare %llu, okuyan 10 kare %llu, 1.5e6 okuma %llu (toplam %.0f)\n",
                    ns_bul[2], ns_yok[2], ns_nok[2], teng_gpu_name(), (unsigned long long)al_kontrol, (unsigned long long)al_okuma,
                    (unsigned long long)al_dongu, acc);
        // Iddia ikiye ayrilir (test_rhi ile ayni sinif): (a) BIZIM kod — okuma
        // dongusu karesiz, surucusuz: 0, her cihazda; (b) okuyan KARELER surucuyu
        // da sayar (global new ayni surec). Surucu kare icinde ayirmiyorsa
        // (olculdu: NVIDIA 0) okuyan kareler de 0 olmali; ayiriyorsa (test_rhi:
        // MoltenVK 28/kare) sayi CIHAZ VERISI — basilir, iddia edilmez.
        CHECK(al_dongu == 0);
        if (al_kontrol == 0) CHECK(al_okuma == 0);
        else skip("surucu kare icinde operator new cagiriyor (test_rhi: MoltenVK sinifi): okuyan-kare sayisi cihaz verisi; okuma dongusu 0 olculdu");
        CHECK(teng_error_count() == e + 3); // olcum dongulerinde hata yok
        teng_scene_unload();
        std::remove(oblob);
        teng_set_script_vm(sahte_vm); // 4.5c'nin VM'i: onceki durum aynen geri
        CHECK(teng_scene_load(blob) == 1);
      }
      unlink(blob);
    } else if (authored) {
      std::printf("    [bilgi] blob yazilamadi (%s): %s\n", blob, serr.msg);
      CHECK(false);
    } else skip("sahne varligi yok (editor.sahne)");
  }

  // --- 5) Nesil etiketli id: silinen id HATA loglar ve 0 doner ---
  const int errs_before = teng_error_count();
  CHECK(teng_x(kure) != 0.0 || teng_y(kure) != 0.0); // canli id: sorun yok
  CHECK(teng_error_count() == errs_before);          // KONTROL: canli id hata URETMEZ
  teng_despawn(kure);
  CHECK(teng_alive(kure) == 0);
  const double olu_x = teng_x(kure);
  CHECK(olu_x == 0.0);
  CHECK(teng_error_count() == errs_before + 1); // tam bir hata (sessiz yutma yok)
  teng_set_velocity(kure, 1, 1, 1);             // olu id: bir hata daha
  CHECK(teng_error_count() == errs_before + 2);

  // --- 6) Kare disi HUD cagrisi reddedilir (kare icinde kabul) ---
  const int errs_hud = teng_error_count();
  teng_text("kare disi", 10, 10, 1.0, 0xFFFFFFFF);
  CHECK(teng_error_count() == errs_hud + 1);
  teng_frame_begin();
  teng_text("kare ici", 10, 10, 1.0, 0xFFFFFFFF);
  teng_rect(10, 40, 100, 20, 0x000000AA);
  teng_frame_end();
  CHECK(teng_error_count() == errs_hud + 1); // KONTROL: kare icinde hata yok

  // --- 7) Tus adi eslemesi: bilinmeyen ad hata, bilinen ad sessiz ---
  const int errs_key = teng_error_count();
  CHECK(teng_key_down("W") == 0); // headless: girdi yok ama ad gecerli
  CHECK(teng_key_down("SPACE") == 0);
  CHECK(teng_key_down("7") == 0);
  CHECK(teng_error_count() == errs_key); // KONTROL: gecerli adlar hata uretmez
  CHECK(teng_key_down("YOKTUS") == 0);
  CHECK(teng_error_count() == errs_key + 1);

  // --- 8) Kare sayaci ve zaman ilerledi ---
  CHECK(teng_frame() > 250);
  CHECK(teng_time() > 4.0); // headless dt = 1/60
  CHECK(teng_dt() > 0.0);

  // --- 9) Piksel: sahne karesi bos kareden FARKLI, iki bos kare AYNI (kontrol) ---
  static uint8_t px_scene[kW * kH * 3], px_empty[kW * kH * 3], px_empty2[kW * kH * 3];
  uint32_t w = 0, h = 0;
  const uint32_t n1 = read_ppm(shot_scene, px_scene, kW * kH, &w, &h);
  const uint32_t n2 = read_ppm(shot_empty, px_empty, kW * kH, nullptr, nullptr);
  const uint32_t n3 = read_ppm(shot_empty2, px_empty2, kW * kH, nullptr, nullptr);
  CHECK(n1 > 0 && n1 == n2 && n2 == n3 && w == kW && h == kH);
  if (n1 > 0 && n1 == n2 && n2 == n3) {
    const uint32_t d_scene = diff_px(px_scene, px_empty, n1), d_ctrl = diff_px(px_empty, px_empty2, n1);
    std::printf("    [bilgi] piksel farki: sahne-bos %u, bos-bos %u (%ux%u)\n", d_scene, d_ctrl, w, h);
    // Sanal GPU'da (Apple Paravirtual, CI macOS) sahne karesi bos cikiyor —
    // ayni sinif test.hpp'de 2026-09-14'te belgelendi. ATLAMA YALNIZ PIKSEL
    // BLOGUNA: kaparin geri kalani (yasam dongusu, varlik, fizik, girdi, hata
    // sayaci, kare/zaman) macOS'ta da KOSUYOR. Butun kapiyi atlamak o kapsami
    // bedavaya kaybetmek olurdu.
    if (test::gpu_is_virtual(teng_gpu_name())) {
      skip("sanal GPU (Apple Paravirtual, CI macOS): kaparin PIKSEL blogu gercek cihazda olculur");
    } else {
      CHECK(d_scene > 1000);
      CHECK(d_ctrl == 0);
    }
  }
  unlink(shot_scene); unlink(shot_empty); unlink(shot_empty2);

  // --- 10) MODEL ANIMASYONU: pozlu cizim statikten FARKLI piksel verir -------
  // KONTROL: ayni poz iki kez cizilince fark 0 (yazici sabit cikti veriyor).
  // Sahne bosaltilir ve butun kopru varliklari silinir: kare yalniz modeli
  // icersin, yoksa dusen kutu farki kendi basina uretir (yanlis yesil).
  {
    // KONTROL (once): animasyon model OLMAYAN varlikta hata verir.
    const int errs_anim0 = teng_error_count();
    teng_set_anim(kutu, 0, 1.0, 1);
    CHECK(teng_error_count() == errs_anim0 + 1);

    if (teng_scene_loaded()) teng_scene_unload();
    teng_despawn(kutu);
    teng_despawn(isik);
    CHECK(teng_count() == 0);
    char model_path[768];
    std::snprintf(model_path, sizeof model_path, "%s/skin_tube.gltf", assets_dir());
    const int model = teng_load_model(model_path);
    if (model < 0) {
      ortam_hatasi++; // yuklenemeyen kaynak = ortam hatasi, kasitli degil
      skip("skin_tube.gltf yok — animasyon kapisi kosmadi");
    } else {
      anim_kapisi = true;
      CHECK(teng_model_clip_count(model) == 1);
      CHECK(std::strcmp(teng_model_clip_name(model, 0), "bend") == 0);
      const double sure = teng_model_clip_duration(model, 0);
      CHECK(sure > 0.5);
      // KONTROL: olmayan klip hata verir ve 0 doner.
      const int errs_clip = teng_error_count();
      CHECK(teng_model_clip_duration(model, 9) == 0.0);
      CHECK(teng_error_count() == errs_clip + 1);

      char shot_stat[512], shot_stat2[512], shot_anim[512], shot_bos[512];
      tmp_template(shot_stat, sizeof shot_stat, "kopru_stat");
      tmp_template(shot_stat2, sizeof shot_stat2, "kopru_stat2");
      tmp_template(shot_anim, sizeof shot_anim, "kopru_anim");
      tmp_template(shot_bos, sizeof shot_bos, "kopru_bos");
      char *ashots[4] = {shot_stat, shot_stat2, shot_anim, shot_bos};
      for (int i = 0; i < 4; i++) { const int fd = mkstemp(ashots[i]); if (fd >= 0) close(fd); }

      // BOS kare (model yok): klipsiz iskeletli model BIND pozunda GORUNMELI
      // (Tuzaklar 8da). Eskiden pozsuz iskeletli mesh hic cizilmiyordu ve
      // "statik" kare bu bos kareydi — pozlu-statik farki modelin KENDISIYDI.
      teng_camera(0, 1.2, 3.2, 0, 1.0, 0);
      run_frames(2);
      CHECK(teng_screenshot(shot_bos) == 1);
      const int ent = teng_spawn_model(model, 0, 0, 0, 1.0, 0xFFFFFFFF);
      CHECK(ent > 0);
      run_frames(2);
      CHECK(teng_screenshot(shot_stat) == 1);
      run_frames(1);
      CHECK(teng_screenshot(shot_stat2) == 1); // KONTROL karesi: ayni (statik) poz
      // Klip ata: klibin ortasina kadar ilerlet (headless dt = 1/60).
      teng_set_anim(ent, 0, 1.0, 1);
      CHECK(teng_anim_time(ent) == 0.0);
      run_frames(30);
      const double t_anim = teng_anim_time(ent);
      CHECK(t_anim > 0.4 && t_anim < 0.6);
      CHECK(teng_anim_done(ent) == 0); // dongulu klip bitmez
      CHECK(teng_screenshot(shot_anim) == 1);

      static uint8_t px_s[kW * kH * 3], px_s2[kW * kH * 3], px_a[kW * kH * 3], px_b[kW * kH * 3];
      const uint32_t m1 = read_ppm(shot_stat, px_s, kW * kH, nullptr, nullptr);
      const uint32_t m2 = read_ppm(shot_stat2, px_s2, kW * kH, nullptr, nullptr);
      const uint32_t m3 = read_ppm(shot_anim, px_a, kW * kH, nullptr, nullptr);
      const uint32_t m4 = read_ppm(shot_bos, px_b, kW * kH, nullptr, nullptr);
      CHECK(m1 > 0 && m1 == m2 && m2 == m3 && m3 == m4);
      if (m1 > 0 && m1 == m2 && m2 == m3 && m3 == m4) {
        const uint32_t d_anim = diff_px(px_a, px_s, m1), d_ctrl = diff_px(px_s, px_s2, m1);
        const uint32_t d_bind = diff_px(px_s, px_b, m1), d_anim_bos = diff_px(px_a, px_b, m1);
        std::printf("    [bilgi] animasyon: klip \"%s\" %.2f s, t=%.2f; piksel farki pozlu-statik %u, statik-statik %u, "
                    "statik(bind)-bos %u, pozlu-bos %u\n",
                    teng_model_clip_name(model, 0), sure, t_anim, d_anim, d_ctrl, d_bind, d_anim_bos);
        if (test::gpu_is_virtual(teng_gpu_name())) {
          skip("sanal GPU (Apple Paravirtual, CI macOS): animasyon PIKSEL karsilastirmasi gercek cihazda");
        } else {
          CHECK(d_anim > 100);
          CHECK(d_ctrl == 0);
          CHECK(d_bind > 100);     // klipsiz model GORUNUR (bind pozu)
          CHECK(d_anim_bos > 100); // pozlu da gorunur: fark olcusu iki yonde de modeli goruyor
        }
      }
      // Tek sefer calan klip: sure dolunca biter (dongulude bitmiyordu).
      teng_set_anim(ent, 0, 4.0, 0);
      run_frames(60);
      CHECK(teng_anim_done(ent) == 1);
      // A2: yumusak gecis (teng_anim_crossfade). Sure boyunca "geciyor", sonra biter; kontroller: sure 0 / klipsiz / set_anim aninda.
      teng_set_anim(ent, 0, 1.0, 1);
      run_frames(10);
      teng_anim_crossfade(ent, 0, 2.0, 1, 0.5);
      CHECK(teng_anim_fading(ent) == 1);
      run_frames(15);                          // 0.25 s < 0.5 s
      CHECK(teng_anim_fading(ent) == 1);
      run_frames(20);                          // 0.58 s > 0.5 s
      CHECK(teng_anim_fading(ent) == 0);
      teng_anim_crossfade(ent, 0, 1.0, 1, 0.0);                 // sure 0 = aninda (gecis YOK)
      CHECK(teng_anim_fading(ent) == 0);
      teng_anim_crossfade(ent, 0, 1.0, 1, 1.0);
      CHECK(teng_anim_fading(ent) == 1);
      teng_set_anim(ent, 0, 1.0, 1);                            // set_anim acik gecisi iptal eder
      CHECK(teng_anim_fading(ent) == 0);
      teng_set_anim(ent, -1, 1.0, 0);
      teng_anim_crossfade(ent, 0, 1.0, 1, 0.5);                 // calan klip yok: gecis degil, aninda baslar
      CHECK(teng_anim_fading(ent) == 0 && teng_anim_time(ent) == 0.0);
      teng_set_anim(ent, -1, 1.0, 0); // statige don (hata degil)
      CHECK(teng_anim_time(ent) == 0.0);
      // A3: animator (durum makinesi): a (dongu) --x>0.5--> b (tek, 1 s) --bitince--> a. Tanim dosyasi test dizininde.
      {
        char adir[512], ayol[600];
        CHECK(test::tmp_mkdir(adir, sizeof adir, "animator_kopru"));
        std::snprintf(ayol, sizeof ayol, "%s/t.animator", adir);
        char metin[800];
        std::snprintf(metin, sizeof metin,
                      "tulpar-animator 1\nparam x sayi 0\nparam t tetik\ndurum a klip %s dongu\ndurum b klip %s tek\n"
                      "gecis a b sure 0.2 eger x > 0.5\ngecis b a sure 0.1 bitince\nbaslangic a\n",
                      teng_model_clip_name(model, 0), teng_model_clip_name(model, 0));
        std::FILE *af = std::fopen(ayol, "wb");
        CHECK(af != nullptr);
        if (af) { std::fputs(metin, af); std::fclose(af); }
        CHECK(teng_animator_set(ent, ayol) == 1);
        CHECK(std::strcmp(teng_animator_state(ent), "a") == 0 && teng_animator_fading(ent) == 0);
        run_frames(10);
        CHECK(std::strcmp(teng_animator_state(ent), "a") == 0);              // kosul yok: a'da KALIR (kontrol)
        teng_animator_param(ent, "x", 1.0);
        run_frames(2);
        CHECK(std::strcmp(teng_animator_state(ent), "b") == 0 && teng_animator_fading(ent) == 1);
        run_frames(20);                                                      // 0.33 s > 0.2 s gecis
        CHECK(teng_animator_fading(ent) == 0 && std::strcmp(teng_animator_state(ent), "b") == 0);
        teng_animator_param(ent, "x", 0.0);
        run_frames(90);                                                      // b tek klip (1 s) biter -> bitince a
        CHECK(std::strcmp(teng_animator_state(ent), "a") == 0);
        teng_animator_clear(ent);
        CHECK(std::strcmp(teng_animator_state(ent), "") == 0);
        unlink(ayol);
      }
      // A4: kok hareketi + olay kuyrugu (skin_karakter.gltf: 'yuru' klibi kok z 0 -> 1 m / 1 s).
      {
        char kp[768], adir[512], ayol[600];
        std::snprintf(kp, sizeof kp, "%s/skin_karakter.gltf", assets_dir());
        const int km = teng_load_model(kp);
        CHECK(km >= 0);
        CHECK(test::tmp_mkdir(adir, sizeof adir, "animator_kok"));
        char kok_yol[600], sabit_yol[600];
        std::snprintf(kok_yol, sizeof kok_yol, "%s/kok.animator", adir);
        std::snprintf(sabit_yol, sizeof sabit_yol, "%s/sabit.animator", adir);
        if (std::FILE *f = std::fopen(kok_yol, "wb")) { std::fputs("tulpar-animator 1\ndurum y klip yuru dongu kok\nolay y 0.5 adim\n", f); std::fclose(f); }
        if (std::FILE *f = std::fopen(sabit_yol, "wb")) { std::fputs("tulpar-animator 1\ndurum y klip yuru dongu\n", f); std::fclose(f); }
        const int k1 = teng_spawn_model(km, 0, 0, 0, 2.0, 0xFFFFFFFF);
        CHECK(k1 > 0 && teng_animator_set(k1, kok_yol) == 1);
        run_frames(60);                                                       // 1 s: 1 m * olcek 2 = ~2 m, +z
        const double z1 = teng_z(k1);
        std::printf("    [bilgi] kok hareketi: 1 s sonra z = %.3f (beklenen ~2.0), x = %.3f\n", z1, teng_x(k1));
        CHECK(z1 > 1.9 && z1 < 2.1 && std::fabs(teng_x(k1)) < 1e-3);
        teng_set_yaw(k1, 90.0);                                               // yaw 90: +z yerel -> dunyada +x
        const double x0 = teng_x(k1), z0 = teng_z(k1);
        run_frames(30);                                                       // 0.5 s -> ~1 m
        CHECK(teng_x(k1) - x0 > 0.9 && teng_x(k1) - x0 < 1.1 && std::fabs(teng_z(k1) - z0) < 1e-2);
        // olay: faz 0.5'te 'adim' (dongu basina bir kez; ~2.5 tur -> 2-3 olay), kuyruk bosalinca ""
        run_frames(6);                                                        // 1.6 s: 2. tur olayi (faz 0.5) float yuvarlama payini asar
        int olay = 0;        for (int i = 0; i < 8; i++) { const char *o = teng_animator_event(k1); if (o && !std::strcmp(o, "adim")) olay++; }
        std::printf("    [bilgi] animator olaylari: %d adet\n", olay);
        CHECK(olay >= 2 && olay <= 3);
        CHECK(std::strcmp(teng_animator_event(k1), "") == 0);
        // KONTROL: 'kok' yazilmayan durum varligi HAREKET ettirmez
        const int k2 = teng_spawn_model(km, 5, 0, 0, 2.0, 0xFFFFFFFF);
        CHECK(k2 > 0 && teng_animator_set(k2, sabit_yol) == 1);
        run_frames(60);
        CHECK(std::fabs(teng_z(k2)) < 1e-4 && std::fabs(teng_x(k2) - 5.0) < 1e-4);
        teng_despawn(k1); teng_despawn(k2);
        unlink(kok_yol); unlink(sabit_yol);
      }
      teng_despawn(ent);
      unlink(shot_stat); unlink(shot_stat2); unlink(shot_anim); unlink(shot_bos);
      // A7 (2026-11-22): calisma aninda LOD mesafesi + cihaz sinifi butcesi. skin_karakter: LOD0 1032 / LOD1 537 / LOD2 290 tekil kose
      // (model.hpp A7 olcumu). Karakter kameradan 10 m derinlikte; mesafeler degisince SON KAREDEKI iskeletli kose farki hesapla:
      // uzak esik (100/200) -> LOD0, (5/50) -> LOD1 (fark 495), (5/8) -> LOD2 (fark 742). Fark kullanilir: sahnede baska iskeletli
      // cizim varsa taban degisir, fark degismez. KONTROL: gecersiz cagri (lod2 < lod1, NaN, olmayan model) 0 doner ve cizimi DEGISTIRMEZ.
      {
        char kp[768];
        std::snprintf(kp, sizeof kp, "%s/skin_karakter.gltf", assets_dir());
        const int km = teng_load_model(kp);
        CHECK(km >= 0);
        teng_camera(0, 1, 0, 0, 1, -1);
        const int k3 = teng_spawn_model(km, 0, 0, -10, 1.0, 0xFFFFFFFF);
        CHECK(k3 > 0 && teng_model_lod(km, 100, 200) == 1);
        run_frames(2);
        const int v0 = teng_skin_verts();
        CHECK(teng_model_lod(km, 5, 50) == 1);
        run_frames(2);
        const int v1 = teng_skin_verts();
        CHECK(teng_model_lod(km, 5, 8) == 1);
        run_frames(2);
        const int v2 = teng_skin_verts();
        const int e0 = teng_error_count();
        CHECK(teng_model_lod(km, 20, 10) == 0 && teng_model_lod(km, std::nan(""), 1) == 0 && teng_model_lod(9999, 1, 2) == 0 && teng_model_lod(km, -1, 0) == 0);
        CHECK(teng_error_count() - e0 == 4);
        lod_hata += teng_error_count() - e0;
        run_frames(2);
        const int v3 = teng_skin_verts();
        const int tier = teng_device_tier(), butce = teng_skin_budget();
        std::printf("    [bilgi] kopru LOD: iskeletli kose %d -> %d -> %d (fark %d / %d; beklenen 495 / 742), gecersizden sonra %d; cihaz sinifi %d (%s), butce %d\n",
                    v0, v1, v2, v0 - v1, v0 - v2, v3, tier, teng_gpu_name(), butce);
        CHECK(v0 - v1 == 495 && v0 - v2 == 742 && v3 == v2);
        CHECK(tier >= 0 && tier <= 2 && butce == (tier == 0 ? 50000 : tier == 1 ? 100000 : 200000));
        CHECK(teng_model_lod(km, 0, 0) == 1);   // varsayilana don
        teng_despawn(k3);
      }
    }
  }

  // --- 10a0) A5 MORPH TARGET: agirlik -> kopya mesh -> GORUNUR degisim; hata kontrolleri; yuva geri verilir ----------------------------------
  {
    char mp[512];
    std::snprintf(mp, sizeof mp, "%s/morph_kup.gltf", assets_dir());
    const int mm = teng_load_model(mp);
    if (mm < 0) { ortam_hatasi++; skip("morph_kup.gltf yok — morph kapisi kosmadi"); }
    else {
      const int errs0 = teng_error_count();
      CHECK(teng_model_morph_count(mm) == 2);
      const int ent = teng_spawn_model(mm, 0, 0, 0, 1.0, 0xFFFFFFFF);
      CHECK(ent > 0);
      teng_camera(0, 1.0, 4.0, 0, 0.5, 0);
      char sa[512], sb[512], sc[512];
      tmp_template(sa, sizeof sa, "kopru_morph_a"); tmp_template(sb, sizeof sb, "kopru_morph_b"); tmp_template(sc, sizeof sc, "kopru_morph_c");
      char *ms[3] = {sa, sb, sc};
      for (int i = 0; i < 3; i++) { const int fd = mkstemp(ms[i]); if (fd >= 0) close(fd); }
      run_frames(3);
      CHECK(teng_screenshot(sa) == 1);                                    // agirlik 0: taban kup
      CHECK(teng_morph_get(ent, 0) == 0.0);
      teng_morph_weight(ent, 0, 1.0);                                     // uzat: 2 m boyunda
      CHECK(std::fabs(teng_morph_get(ent, 0) - 1.0) < 1e-9);
      run_frames(3);
      CHECK(teng_screenshot(sb) == 1);
      teng_morph_weight(ent, 0, 0.0);                                     // geri: tabana donmeli (yeniden karisim dogru)
      run_frames(3);
      CHECK(teng_screenshot(sc) == 1);
      static uint8_t pa[kW * kH * 3], pb[kW * kH * 3], pc[kW * kH * 3];
      const uint32_t n1 = read_ppm(sa, pa, kW * kH, nullptr, nullptr), n2 = read_ppm(sb, pb, kW * kH, nullptr, nullptr), n3 = read_ppm(sc, pc, kW * kH, nullptr, nullptr);
      CHECK(n1 > 0 && n1 == n2 && n2 == n3);
      if (n1 > 0 && n1 == n2 && n2 == n3) {
        const uint32_t d_morph = diff_px(pa, pb, n1), d_geri = diff_px(pa, pc, n1);
        std::printf("    [bilgi] morph: piksel farki agirlik 1-0 %u, geri donus (0 olmali) %u\n", d_morph, d_geri);
        if (test::gpu_is_virtual(teng_gpu_name())) skip("sanal GPU (Apple Paravirtual, CI macOS): morph PIKSEL karsilastirmasi gercek cihazda");
        else { CHECK(d_morph > 200); CHECK(d_geri == 0); }
      }
      // KONTROL: kasitli hatalar (hedef aralik disi, NaN, morph'suz model, model olmayan varlik) -> 4 hata, durum bozulmaz
      CHECK(teng_morph_rejected() == 0);
      teng_morph_weight(ent, 5, 1.0);
      teng_morph_weight(ent, 0, std::nan(""));
      const int kutu = teng_spawn_light(9, 3, 9, 0xFFFFFF, 1.0, 5.0);   // govdesiz varlik: fizik durumuna dokunmaz (kanca izi kapisi buna duyarli)
      teng_morph_weight(kutu, 0, 1.0);
      CHECK(teng_model_morph_count(99) == 0);
      CHECK(teng_error_count() == errs0 + 4);
      mesh_hata += 4;
      // Yuva geri verilir: despawn sonra yeni varlik AYNI yuvayi (ve kopya mesh'leri) yeniden kullanir -> mesh sayisi artmaz
      const int draw0 = teng_draw_count();
      teng_despawn(ent); teng_despawn(kutu);
      const int e2 = teng_spawn_model(mm, 0, 0, 0, 1.0, 0xFFFFFFFF);
      teng_morph_weight(e2, 1, 1.0);
      run_frames(3);
      CHECK(teng_morph_rejected() == 0 && teng_draw_count() >= 1);
      (void)draw0;
      teng_despawn(e2);
      for (int i = 0; i < 3; i++) unlink(ms[i]);
    }
  }

  // --- 10a0b) A5 MORPH KLIBI (glTF weights kanali): teng_set_anim iskeletsiz klibi calar, agirliklar her kare kopya mesh'e;
  // klip kapaninca taban sekle doner. Eskiden iskeletsiz klip yuklenmezdi (klip 0 yok hatasi). Hata SAYISI degismemeli
  // (poz yolu "klip degerlendirilemedi" deyip animasyonu kapatmamali).
  {
    char mp[512];
    std::snprintf(mp, sizeof mp, "%s/morph_kup_anim.gltf", assets_dir());
    const int mm = teng_load_model(mp);
    if (mm < 0) { ortam_hatasi++; skip("morph_kup_anim.gltf yok — morph klibi kapisi kosmadi"); }
    else {
      const int errs0 = teng_error_count();
      CHECK(teng_model_clip_count(mm) == 1 && !std::strcmp(teng_model_clip_name(mm, 0), "nefes"));
      const int ent = teng_spawn_model(mm, 0, 0, 0, 1.0, 0xFFFFFFFF);
      teng_camera(0, 1.0, 4.0, 0, 0.5, 0);
      char sa[512], sb[512], sc[512];
      tmp_template(sa, sizeof sa, "kopru_mklip_a"); tmp_template(sb, sizeof sb, "kopru_mklip_b"); tmp_template(sc, sizeof sc, "kopru_mklip_c");
      char *ms[3] = {sa, sb, sc};
      for (int i = 0; i < 3; i++) { const int fd = mkstemp(ms[i]); if (fd >= 0) close(fd); }
      run_frames(3);
      CHECK(teng_screenshot(sa) == 1);                                    // klipsiz: taban kup
      teng_set_anim(ent, 0, 0.0, 1);                                      // hiz 0: an sabit
      run_frames(60);
      CHECK(std::fabs(teng_anim_time(ent)) < 1e-6);                       // KONTROL: hiz 0'da an ilerlemez
      teng_set_anim(ent, 0, 1.0, 1);
      run_frames(60);                                                     // basliksiz dt = 1/60: ~1 s -> uzat 1, genislet 0.5
      CHECK(std::fabs(teng_anim_time(ent) - 1.0) < 0.05);
      CHECK(teng_screenshot(sb) == 1);
      teng_set_anim(ent, -1, 1.0, 1);                                     // klip kapandi: elle agirlik (0) -> taban
      run_frames(3);
      CHECK(teng_screenshot(sc) == 1);
      CHECK(teng_error_count() == errs0);
      static uint8_t pa[kW * kH * 3], pb[kW * kH * 3], pc[kW * kH * 3];
      const uint32_t n1 = read_ppm(sa, pa, kW * kH, nullptr, nullptr), n2 = read_ppm(sb, pb, kW * kH, nullptr, nullptr), n3 = read_ppm(sc, pc, kW * kH, nullptr, nullptr);
      CHECK(n1 > 0 && n1 == n2 && n2 == n3);
      if (n1 > 0 && n1 == n2 && n2 == n3) {
        const uint32_t d_klip = diff_px(pa, pb, n1), d_geri = diff_px(pa, pc, n1);
        std::printf("    [bilgi] morph klibi: piksel farki t=1 s ile taban %u, klip kapaninca (0 olmali) %u\n", d_klip, d_geri);
        if (test::gpu_is_virtual(teng_gpu_name())) skip("sanal GPU (Apple Paravirtual, CI macOS): morph klibi PIKSEL karsilastirmasi gercek cihazda");
        else { CHECK(d_klip > 200); CHECK(d_geri == 0); }
      }
      teng_despawn(ent);
      for (int i = 0; i < 3; i++) unlink(ms[i]);
    }
  }

  // --- 10a0c) A5 ISKELETLI + MORPH: pozlu cizim yolunda (klip calarken) morph kopyasi kullanilir. Eskiden iskeletli mesh'in morph'u
  // yuklenmezdi; morph_weight pozlu varlikta GORUNMEZDI (pozlu yol modelin ortak mesh'ini ciziyordu).
  {
    char mp[512];
    std::snprintf(mp, sizeof mp, "%s/morph_iskelet.gltf", assets_dir());
    const int mm = teng_load_model(mp);
    if (mm < 0) { ortam_hatasi++; skip("morph_iskelet.gltf yok — iskeletli morph kapisi kosmadi"); }
    else {
      const int errs0 = teng_error_count();
      CHECK(teng_model_morph_count(mm) == 2 && teng_model_clip_count(mm) == 2);
      const int ent = teng_spawn_model(mm, 0, 0, 0, 1.0, 0xFFFFFFFF);
      teng_camera(0, 1.0, 4.0, 0, 0.5, 0);
      char sa[512], sb[512], sc[512], sd[512], se[512];
      tmp_template(sa, sizeof sa, "kopru_imorph_a"); tmp_template(sb, sizeof sb, "kopru_imorph_b");
      tmp_template(sc, sizeof sc, "kopru_imorph_c"); tmp_template(sd, sizeof sd, "kopru_imorph_d"); tmp_template(se, sizeof se, "kopru_imorph_e");
      char *ms[5] = {sa, sb, sc, sd, se};
      for (int i = 0; i < 5; i++) { const int fd = mkstemp(ms[i]); if (fd >= 0) close(fd); }
      teng_set_anim(ent, 0, 0.0, 1);                                      // hiz 0, an 0: poz bind, iz agirligi 0 (pozlu yol)
      run_frames(3);
      CHECK(teng_screenshot(sa) == 1);
      teng_set_anim(ent, 1, 0.0, 1);                                      // 'don' (weights izi yok), an 0 = ayni bind pozu
      teng_morph_weight(ent, 1, 1.0);                                     // genislet: pozlu yolda GORUNMELI
      run_frames(3);
      CHECK(teng_screenshot(sb) == 1);
      teng_morph_weight(ent, 1, 0.0);
      run_frames(3);
      CHECK(teng_screenshot(sc) == 1);
      teng_morph_weight(ent, 1, 1.0);                                     // 'salla' bunu EZER (weights kanali tum hedefleri surer)
      teng_set_anim(ent, 0, 1.0, 1);
      run_frames(60);                                                     // t ~ 1 s: ust 30 derece + uzat 1 (genislet 0)
      CHECK(teng_screenshot(sd) == 1);
      teng_morph_weight(ent, 1, 0.0);
      teng_set_anim(ent, 1, 1.0, 1);                                      // KONTROL: 'don' ayni poz, morph izi yok
      run_frames(60);
      CHECK(teng_screenshot(se) == 1);
      CHECK(teng_error_count() == errs0 && teng_morph_rejected() == 0);
      static uint8_t pa[kW * kH * 3], pb[kW * kH * 3], pc[kW * kH * 3], pd[kW * kH * 3], pe[kW * kH * 3];
      const uint32_t n1 = read_ppm(sa, pa, kW * kH, nullptr, nullptr), n2 = read_ppm(sb, pb, kW * kH, nullptr, nullptr);
      const uint32_t n3 = read_ppm(sc, pc, kW * kH, nullptr, nullptr), n4 = read_ppm(sd, pd, kW * kH, nullptr, nullptr);
      const uint32_t n5 = read_ppm(se, pe, kW * kH, nullptr, nullptr);
      CHECK(n1 > 0 && n1 == n2 && n2 == n3 && n3 == n4 && n4 == n5);
      if (n1 > 0 && n1 == n2 && n2 == n3 && n3 == n4 && n4 == n5) {
        const uint32_t d_elle = diff_px(pa, pb, n1), d_geri = diff_px(pa, pc, n1), d_klip = diff_px(pa, pd, n1), d_iz = diff_px(pd, pe, n1);
        std::printf("    [bilgi] iskeletli morph (pozlu yol): elle genislet %u, geri (0 olmali) %u, klip t=1 s (poz + uzat) %u, ayni poz izsiz klibe gore %u piksel\n",
                    d_elle, d_geri, d_klip, d_iz);
        if (test::gpu_is_virtual(teng_gpu_name())) skip("sanal GPU (Apple Paravirtual, CI macOS): iskeletli morph PIKSEL karsilastirmasi gercek cihazda");
        else { CHECK(d_elle > 200); CHECK(d_geri == 0); CHECK(d_klip > 200); CHECK(d_iz > 200); }
      }
      teng_despawn(ent);
      for (int i = 0; i < 5; i++) unlink(ms[i]);
    }
  }

  // --- 10a) P1 KODLA MESH: kurucu, cokgen yukseltme, tavan SAYILIR, model olarak cizilir --------------------------------------
  {
    const int errs0 = teng_error_count();
    CHECK(teng_mesh_begin() == 1);
    // elle ucgen: 3 kose + 1 ucgen
    CHECK(teng_mesh_vertex(0, 0, 0, 0, 0) == 0 && teng_mesh_vertex(1, 0, 0, 1, 0) == 1 && teng_mesh_vertex(0, 0, 1, 0, 1) == 2);
    CHECK(teng_mesh_tri(0, 2, 1) == 1 && teng_mesh_tri_count() == 1 && teng_mesh_vertex_count() == 3);
    CHECK(teng_mesh_tri(0, 1, 3) == 0 && teng_mesh_rejected() == 1);              // KONTROL: aralik disi indeks reddedilir ve SAYILIR
    // cokgen: L bicimli (ICBUKEY) 6 nokta, 2 m yuksek => ust 4 ucgen + taban 4 + yan 6 kenar x 2 = 20 ucgen (+ onceki 1)
    const double L[6][2] = {{0, 0}, {2, 0}, {2, 1}, {1, 1}, {1, 2}, {0, 2}};
    for (int i = 0; i < 6; i++) CHECK(teng_mesh_poly_point(L[i][0], L[i][1]) == i + 1);
    CHECK(teng_mesh_poly_extrude(2.0) == 20);
    CHECK(teng_mesh_tri_count() == 21 && teng_mesh_vertex_count() == 3 + 6 + 6 + 24);
    // KONTROL: gecersiz cokgen (2 nokta) hicbir sey eklemez, sayilir
    const int r0 = teng_mesh_rejected();
    teng_mesh_poly_point(0, 0); teng_mesh_poly_point(1, 0);
    CHECK(teng_mesh_poly_extrude(1.0) == 0 && teng_mesh_rejected() == r0 + 1 && teng_mesh_tri_count() == 21);
    teng_mesh_color(0xFF8800);
    const int m = teng_mesh_end();
    CHECK(m >= 0);
    const int ent = teng_spawn_model(m, 60, 0, 60, 1.0, 0xFFFFFFFF);
    CHECK(ent > 0);
    run_frames(2);
    const int cizim1 = teng_draw_count();
    teng_despawn(ent);
    run_frames(2);
    std::printf("    [bilgi] kodla mesh cizimi: varlikli %d, varliksiz %d cizim\n", cizim1, teng_draw_count());
    CHECK(cizim1 == teng_draw_count() + 1);                                       // model gercekten cizildi (KONTROL: kalkinca tam 1 eksilir)
    CHECK(teng_mesh_end() == -1);                                                 // KONTROL: kurucu kapandi, ikinci bitir reddedilir
    // tavan: 4096 koseyi doldur, bir fazlasi -1 doner ve sayilir
    CHECK(teng_mesh_begin() == 1);
    int son = 0;
    for (int i = 0; i < 4096; i++) son = teng_mesh_vertex(i, 0, 0, 0, 0);
    CHECK(son == 4095 && teng_mesh_vertex(0, 0, 0, 0, 0) == -1 && teng_mesh_rejected() == 1);
    CHECK(teng_mesh_end() == -1);                                                 // ucgen yok: bos mesh reddedilir
    // hata sayaci: yukaridaki kasitli reddedilenler loglandi (BERR) ama kare/ayirma kapilarini bozmaz
    std::printf("    [bilgi] kodla mesh: model %d, hata logu +%d (kasitli reddedilenler)\n", m, teng_error_count() - errs0);
    const int p1_hata = teng_error_count() - errs0;
    CHECK(p1_hata == 5);
    mesh_hata += p1_hata;
  }

  // --- 10b) KODLA TETIK: gorunmez bolge, kuyruk, tasima -----------------------
  // Sahnenin uzaginda (30, *, 30): sabit bir zemin kutusu, onun ustune binen
  // bir TETIK kutusu ve yukaridan birakilan bir kure. Kure tetigin icinden
  // gecip zemine iner ve ICERDE kalir. Olculen: giris olayinin kimlikleri,
  // tetigin cizilmemesi ve yakinlik sorgusunda gorunmemesi, TASIMANIN
  // icerde duran kure icin olay uretmemesi, disari tasimanin tek cikis.
  {
    const int errs0 = teng_error_count();
    run_frames(1);
    const int cizim0 = teng_draw_count();
    const int zem = teng_spawn_box(30, 0, 30, 3, 0.5, 3, 0, 0x404040);       // ust yuz y=0.5
    const int tet = teng_spawn_trigger_box(30, 1.5, 30, 2, 1, 2);            // y 0.5..2.5
    const int top = teng_spawn_sphere(30, 5, 30, 0.5, 1, 0xff8800);
    CHECK(zem && tet && top && teng_alive(tet));
    CHECK(teng_trigger_count() == 0); // KONTROL: henuz adim yok
    run_frames(1);
    const int cizim1 = teng_draw_count();
    std::printf("    [bilgi] tetik cizilmiyor: 3 varlik eklendi, cizim %d -> %d (+2 olmali: zemin + kure)\n", cizim0, cizim1);
    CHECK(cizim1 - cizim0 == 2);
    int gir = 0, cik = 0, bilinmeyen = 0, gir_kare = -1;
    int bolge_sahne = 99, diger_sahne = 99;
    auto tara = [&](int kare) {
      for (int i = 0; i < teng_trigger_count(); i++) {
        if (teng_trigger_zone(i) != tet || teng_trigger_other(i) != top) { bilinmeyen++; continue; }
        bolge_sahne = teng_trigger_zone_scene(i);
        diger_sahne = teng_trigger_other_scene(i);
        if (teng_trigger_entered(i)) { gir++; if (gir_kare < 0) gir_kare = kare; }
        else cik++;
      }
    };
    for (int f = 0; f < 150; f++) { teng_frame_begin(); teng_frame_end(); tara(f); }
    const double top_y = teng_y(top);
    std::printf("    [bilgi] kodla tetik: giris %d (kare %d), cikis %d, bilinmeyen %d; kure y %.2f (zeminde, tetigin ICINDE)\n", gir, gir_kare, cik,
                bilinmeyen, top_y);
    CHECK(gir == 1 && cik == 0 && bilinmeyen == 0);
    CHECK(bolge_sahne == -1 && diger_sahne == -1); // ikisi de kopru varligi
    CHECK(top_y > 0.8 && top_y < 1.2);             // tetik TUTMADI, zemin tuttu
    // Yakinlik: tetik merkezinde 0.1'lik sorgu tetigi DONDURMEZ (hedef degil).
    const int yakin = teng_nearest(30, 1.5, 30, 3.0, 0);
    CHECK(yakin != tet);
    // Tasima: kure icerde kalacak kadar kaydir -> olay YOK (silip kursaydi sahte giris).
    teng_set_pos(tet, 30.4, 1.5, 30);
    int g1 = gir, c1 = cik;
    for (int f = 0; f < 10; f++) { teng_frame_begin(); teng_frame_end(); tara(1000 + f); }
    const int tasi_olay = (gir - g1) + (cik - c1);
    // Disari tasi -> tam bir cikis.
    teng_set_pos(tet, 40, 1.5, 30);
    g1 = gir; c1 = cik;
    for (int f = 0; f < 10; f++) { teng_frame_begin(); teng_frame_end(); tara(2000 + f); }
    std::printf("    [bilgi] tetik tasima: icerde kaydirinca %d olay (0 olmali), disari tasiyinca giris %d cikis %d\n", tasi_olay, gir - g1, cik - c1);
    CHECK(tasi_olay == 0);
    CHECK(gir - g1 == 0 && cik - c1 == 1);
    CHECK(teng_error_count() == errs0);
    // KONTROL: sinir disi olay dizini hata loglar (sessiz 0 "olay yok" gibi okunurdu).
    CHECK(teng_trigger_zone(9999) == 0);
    CHECK(teng_error_count() == errs0 + 1);
    teng_despawn(top);
    teng_despawn(tet);
    teng_despawn(zem);
  }

  // --- 10c) KARAKTER DENETLEYICISI --------------------------------------------
  // Sahnenin uzaginda (70, *, 70): zemin kutusu (ust yuz y=0.5), yolun ustunde
  // bir tetik. Karakter havada dogar, iner, +x'e 2 m/s yurur, tetigi gecer,
  // zipar, isinlanir. Olculen: iniste zemin, yurume mesafesi (hiz x zaman),
  // tetik kuyrugunda KARAKTERIN id'si (ic govde eslemesi), isinin karaktere
  // carpmasi ve skip_id ile karakterin icinden atilan isinin ayagin altindaki
  // zemini BULMASI (eski yaklasik atlama bunu kacirirdi), en_yakin'da gorunmesi,
  // hiz_ver'in karakterde HATA vermesi.
  {
    const int errs0 = teng_error_count();
    const int zem = teng_spawn_box(70, 0, 70, 20, 0.5, 20, 0, 0x404040);
    const int tet = teng_spawn_trigger_box(72, 1.5, 70, 0.5, 1, 2); // x 71.5..72.5 (yurume 70 -> 73)
    const int ch = teng_spawn_character(70, 2.0, 70, 0.3, 1.8, 0x3399ff);
    CHECK(zem && tet && ch);
    int inis = -1;
    for (int f = 0; f < 120 && inis < 0; f++) { teng_frame_begin(); teng_frame_end(); if (teng_character_grounded(ch)) inis = f; }
    const double ayak = teng_y(ch);
    std::printf("    [bilgi] karakter: %d. karede indi, ayak y %.3f (zemin 0.5), zemin durumu %d\n", inis, ayak, teng_character_ground_state(ch));
    CHECK(inis > 0 && ayak > 0.45 && ayak < 0.55);
    CHECK(teng_character_ground_state(ch) == 0);
    // Yuru: 2 m/s x 90 kare (1.5 s) -> ~3 m. Tetik yolun ustunde.
    const double x0 = teng_x(ch);
    teng_character_move(ch, 2.0, 0.0, 0);
    int gir = 0, cik = 0;
    for (int f = 0; f < 90; f++) {
      teng_frame_begin(); teng_frame_end();
      for (int i = 0; i < teng_trigger_count(); i++)
        if (teng_trigger_zone(i) == tet && teng_trigger_other(i) == ch) (teng_trigger_entered(i) ? gir : cik)++;
    }
    const double yol = teng_x(ch) - x0;
    std::printf("    [bilgi] karakter yurudu: %.2f m (analitik 3.00), hiz x %.2f; tetik giris %d cikis %d\n", yol, teng_vx(ch), gir, cik);
    CHECK(yol > 2.7 && yol < 3.1);
    CHECK(gir == 1 && cik == 1); // tetigin icinden gecti, kuyrukta KARAKTERIN id'si
    // Isin: tepeden asagi karaktere carpar; skip_id ile karakterin ICINDEN
    // atilan isin ayagin altindaki zemini bulur.
    const double cx = teng_x(ch), cz = teng_z(ch);
    const double d_ust = teng_raycast(cx, 5.0, cz, 0, -1, 0, 10, 0);
    const int vurulan = teng_ray_id();
    const double d_ic = teng_raycast(cx, ayak + 0.9, cz, 0, -1, 0, 3, ch);
    const int vurulan_ic = teng_ray_id();
    std::printf("    [bilgi] isin: tepeden %.2f m -> #%d (karakter #%d); icinden skip ile %.2f m -> #%d (zemin #%d)\n", d_ust, vurulan, ch, d_ic,
                vurulan_ic, zem);
    CHECK(vurulan == ch);
    CHECK(vurulan_ic == zem && d_ic > 0.85 && d_ic < 0.95);
    CHECK(teng_nearest(cx, 1.0, cz, 2.0, 0) == ch);
    // Zipla: dur, bir kez zipla, havaya kalk, geri in.
    teng_character_move(ch, 0.0, 0.0, 1);
    double tepe = ayak;
    int havada = 0, yere = -1;
    for (int f = 0; f < 120; f++) {
      teng_frame_begin(); teng_frame_end();
      if (f == 0) teng_character_move(ch, 0.0, 0.0, 0); // kenar-tetikli: istek bir kez
      if (teng_y(ch) > tepe) tepe = teng_y(ch);
      if (!teng_character_grounded(ch)) havada++;
      else if (havada > 0 && yere < 0) yere = f;
    }
    std::printf("    [bilgi] ziplama: tepe %.2f m (v=4 -> analitik 0.82 m), %d kare havada, %d. karede indi\n", tepe - ayak, havada, yere);
    CHECK(tepe - ayak > 0.7 && tepe - ayak < 0.95);
    CHECK(yere > 0);
    // Isinla: konum + hiz sifir.
    teng_set_pos(ch, 80, 3.0, 70);
    CHECK(std::fabs(teng_x(ch) - 80.0) < 1e-3 && teng_vx(ch) == 0.0);
    CHECK(teng_error_count() == errs0);
    // KONTROL: karakterde hiz_ver HATA (sessizce yok sayilsaydi "karakter neden itilmiyor" diye aranirdi).
    teng_set_velocity(ch, 5, 0, 0);
    CHECK(teng_error_count() == errs0 + 1);
    const int govde_once = teng_body_count();
    teng_despawn(ch);
    CHECK(!teng_alive(ch) && teng_body_count() == govde_once - 1); // ic govde de gitti
    teng_despawn(tet);
    teng_despawn(zem);
  }

  // --- 10c2) KANCA HIZLI YOLU + GOVDE ESLEMESI --------------------------------
  // Kancalar artik YUKLEMEDE cozulup kare icinde isaretciyle cagriliyor
  // (TengScriptVm::resolve/invoke); eski yol her cagrida adi kuruyordu ve
  // Tulpar tarafinda her cagri yeni bir dizgi ayiriyordu. Iddia: AYNI betikli
  // sahne eski ve hizli VM'le AYNI cagri izini uretir — her kanca turu, sahne
  // ve kodla baglanan, arguman arguman. Pozitif kontrol: hizli VM'den BIR kanca
  // dusurulunce iz ayrisir ve kapi bunu gorur. Ayrica: hizli yol gercekten
  // kullanildi (hizli kosumda `has` ve `call` 0 kez), VM degisince isaretci
  // yeni VM'e verilmez, 8'den fazla parametreli kanca reddedilir. Govde
  // eslemesi (O(1)) bu oturum boyunca TULPAR_ENGINE_GOVDE_DENETIM ile her
  // sorguda eski dogrusal taramaya karsi denetleniyor; pozitif kontrol bir
  // girdiyi bozup uyusmazligin sayildigini olcer.
  int hiz_hata = 0;
  {
    static SystemArena harena;
    if (harena.capacity() == 0) harena.reserve(16u << 20, "bridge_hizli_yol");
    static content::SceneDesc hd;
    content::SceneEntity zm{};
    std::snprintf(zm.name, sizeof zm.name, "h_zemin");
    zm.components = content::kSceneBody;
    zm.pos = Vec3{300, -0.5f, 300};
    zm.half = Vec3{8, 0.5f, 8}; // ust yuz y=0
    content::SceneEntity tp{};
    std::snprintf(tp.name, sizeof tp.name, "h_top");
    tp.components = content::kSceneBody | content::kSceneScript;
    tp.pos = Vec3{300, 3, 300};
    tp.shape = content::SceneShape::Sphere;
    tp.radius = 0.4f;
    tp.dynamic = true;
    std::snprintf(tp.script_file, sizeof tp.script_file, "davranis/hdev.tpr");
    content::SceneEntity bl{};
    std::snprintf(bl.name, sizeof bl.name, "h_bolge");
    bl.components = content::kSceneBody | content::kSceneScript;
    bl.pos = Vec3{300, 1.5f, 300};
    bl.half = Vec3{1, 0.5f, 1}; // y 1..2: h_top icinden gecer
    bl.body_sensor = true;
    std::snprintf(bl.script_file, sizeof bl.script_file, "davranis/halarm.tpr");
    content::SceneEntity ku = bl;
    std::snprintf(ku.name, sizeof ku.name, "h_kule");
    ku.pos = Vec3{304, 1.5f, 300}; // K1 icinden gecer
    CHECK(hd.insert_entity(0, zm) && hd.insert_entity(1, tp) && hd.insert_entity(2, bl) && hd.insert_entity(3, ku));
    char hblob[800];
    std::snprintf(hblob, sizeof hblob, "%s/_kopru_hizli_yol.sahneb", assets_dir());
    content::SceneError he{};
    CHECK(content::scene_blob_save(harena, hd, hblob, &he));
    if (teng_scene_loaded()) teng_scene_unload();

    const int errs0 = teng_error_count();
    const int denetim0 = teng_body_map_audit_checks();
    constexpr int kKare = 90;
    hiz::has_n = hiz::call_n = hiz::resolve_n = hiz::invoke_n = hiz::arite_uyumsuz = 0;
    hiz::kosum(0, &hiz::eski, hblob, kKare);
    const int e_has = hiz::has_n, e_call = hiz::call_n, e_res = hiz::resolve_n, e_inv = hiz::invoke_n;
    hiz::has_n = hiz::call_n = hiz::resolve_n = hiz::invoke_n = 0;
    hiz::kosum(1, &hiz::hizli, hblob, kKare);
    const int h_has = hiz::has_n, h_call = hiz::call_n, h_res = hiz::resolve_n, h_inv = hiz::invoke_n;
    hiz::dusur = "kdev_bolge_girdi"; // POZITIF KONTROL: hizli VM bu kancayi "yok" der
    hiz::kosum(2, &hiz::hizli, hblob, kKare);
    hiz::dusur = nullptr;
    CHECK(teng_error_count() == errs0); // uc kosum da temiz
    std::remove(hblob);
    for (int i = 0; i < 3; i++) {
      CHECK(hiz::iz[i].tasma == 0);
      hiz::normallestir(hiz::iz[i]);
    }
    const hiz::Iz &e = hiz::iz[0], &h = hiz::iz[1], &d = hiz::iz[2];
    const int fark = hiz::ilk_fark(e, h), fark_kontrol = hiz::ilk_fark(e, d);
    std::printf("    [bilgi] kanca izi (%d kare): eski %d cagri (has %d, call %d), hizli %d cagri (resolve %d, invoke %d, has %d, call %d); "
                "ilk fark %d (-1 olmali)\n",
                kKare, e.n, e_has, e_call, h.n, h_res, h_inv, h_has, h_call, fark);
    std::printf("    [bilgi] kanca turleri (eski): baslat %d guncelle %d carpisma %d tetik %d bolge %d bitir %d; hdev_carpisma %d kdev_carpisma %d\n",
                hiz::say(e, "hdev_baslat") + hiz::say(e, "kdev_baslat"), hiz::say(e, "hdev_guncelle") + hiz::say(e, "kdev_guncelle"),
                hiz::say(e, "hdev_carpisma") + hiz::say(e, "kdev_carpisma"), hiz::say(e, "halarm_tetik") + hiz::say(e, "ktuzak_tetik"),
                hiz::say(e, "hdev_bolge") + hiz::say(e, "kdev_bolge"), hiz::say(e, "hdev_bitir") + hiz::say(e, "halarm_bitir") +
                    hiz::say(e, "kdev_bitir") + hiz::say(e, "ktuzak_bitir"),
                hiz::say(e, "hdev_carpisma"), hiz::say(e, "kdev_carpisma"));
    std::printf("    [bilgi] POZITIF KONTROL (kdev_bolge_girdi dusuruldu): %d cagri, eskiyle ilk fark %d (>= 0 olmali), eksik %d\n", d.n,
                fark_kontrol, e.n - d.n);
    // Kapsam: her kanca turu iki tarafta da (sahne + kod) en az bir kez kostu.
    CHECK(hiz::say(e, "hdev_baslat") == 1 && hiz::say(e, "halarm_baslat") == 2 && hiz::say(e, "kdev_baslat") == 2);
    CHECK(hiz::say(e, "hdev_guncelle") == kKare && hiz::say(e, "kdev_guncelle") == 2 * kKare);
    CHECK(hiz::say(e, "hdev_carpisma") >= 1 && hiz::say(e, "kdev_carpisma") >= 2);
    CHECK(hiz::say(e, "halarm_tetik_girdi") >= 2 && hiz::say(e, "halarm_tetik_cikti") >= 2 && hiz::say(e, "ktuzak_tetik_girdi") >= 1);
    CHECK(hiz::say(e, "hdev_bolge_girdi") >= 1 && hiz::say(e, "kdev_bolge_girdi") >= 2 && hiz::say(e, "kdev_bolge_cikti") >= 2);
    CHECK(hiz::say(e, "hdev_bitir") == 1 && hiz::say(e, "halarm_bitir") == 2 && hiz::say(e, "kdev_bitir") == 2 && hiz::say(e, "ktuzak_bitir") == 1);
    // Asil iddia: iki yol ayni izi uretti.
    CHECK(e.n > 0 && fark == -1);
    // POZITIF KONTROL: dusurulen kanca izi ayirdi ve eksik tam o kancanin sayisi.
    CHECK(fark_kontrol >= 0 && e.n - d.n == hiz::say(e, "kdev_bolge_girdi") && hiz::say(d, "kdev_bolge_girdi") == 0);
    // Yol gercekten ayriydi: eski kosum yalniz has/call, hizli kosum yalniz resolve/invoke.
    CHECK(e_has > 0 && e_res == 0 && e_inv == 0 && e_call == e.n);
    CHECK(h_res > 0 && h_has == 0 && h_call == 0 && h_inv == h.n && hiz::arite_uyumsuz == 0);

    // SURUM KAYMASI: 4 alanli yapi ESKI setter'la kurulursa motor resolve/invoke'a
    // DOKUNMAZ (eski baglama 2 alanli; sonrasi cop olabilirdi) — adla calisir.
    {
      teng_set_script_vm(&hiz::hizli);
      hiz::aktif = 0;
      hiz::iz[0].n = 0;
      hiz::has_n = hiz::call_n = hiz::resolve_n = hiz::invoke_n = 0;
      const int k = teng_spawn_light(300, -50, 300, 0xffffffff, 0.0, 1.0);
      CHECK(teng_script_attach(k, "kdev") == 1);
      run_frames(1);
      std::printf("    [bilgi] eski setter + 4 alanli yapi: has %d call %d, resolve %d invoke %d (0/0 olmali)\n", hiz::has_n, hiz::call_n,
                  hiz::resolve_n, hiz::invoke_n);
      CHECK(hiz::has_n > 0 && hiz::call_n >= 2 && hiz::resolve_n == 0 && hiz::invoke_n == 0);
      teng_despawn(k);
    }
    // VM kurulumdan sonra degisirse isaretci YENI VM'e verilmez: cagri adla gider.
    {
      teng_set_script_vm_v2(&hiz::hizli);
      hiz::aktif = 0;
      hiz::iz[0].n = 0;
      const int k = teng_spawn_light(300, -50, 300, 0xffffffff, 0.0, 1.0);
      CHECK(teng_script_attach(k, "kdev") == 1); // hizli yolda cozuldu (baslat invoke ile)
      hiz::call_n = hiz::invoke_n = 0;
      teng_set_script_vm(&hiz::eski);
      run_frames(1);
      const int eski_call = hiz::call_n, eski_inv = hiz::invoke_n;
      teng_set_script_vm_v2(&hiz::hizli);
      run_frames(1);
      std::printf("    [bilgi] VM degisimi: eski VM'le 1 kare call %d invoke %d (1/0 olmali), cozen VM geri gelince invoke %d (1 olmali)\n", eski_call,
                  eski_inv, hiz::invoke_n - eski_inv);
      CHECK(eski_call == 1 && eski_inv == 0 && hiz::invoke_n - eski_inv == 1 && hiz::call_n == eski_call);
      teng_despawn(k);
    }
    // Tavan: 9 parametreli kanca hizli yolda REDDEDILIR (eski yol 8'de sessizce keserdi).
    {
      const int e9 = teng_error_count();
      const int k = teng_spawn_light(300, -50, 300, 0xffffffff, 0.0, 1.0);
      CHECK(teng_script_attach(k, "hdokuz") == 0);
      CHECK(teng_error_count() == e9 + 2); // arite HATA + "kanca YOK" HATA
      hiz_hata += 2;
      teng_despawn(k);
    }

    // Govde eslemesi: denetim bu oturumda KOSTU (olcu kor degil) ve su ana kadar temiz.
    const int denetim1 = teng_body_map_audit_checks(), uyusmaz1 = teng_body_map_audit_mismatches();
    std::printf("    [bilgi] govde eslemesi denetimi: oturum basindan %d sorgu (bu bolumde %d), %d uyusmazlik\n", denetim1, denetim1 - denetim0, uyusmaz1);
    CHECK(denetim1 - denetim0 > 100 && uyusmaz1 == 0);
    // POZITIF KONTROL: bir girdiyi boz -> isin sonucu "kopru varligi degil" der,
    // denetim tam BIR uyusmazlik ve BIR hata sayar; geri alinca temiz.
    {
      const int kutu = teng_spawn_box(320, 0, 320, 1, 0.5, 1, 0, 0x808080ff);
      run_frames(1); // genis faz agaci
      const int e1 = teng_error_count();
      teng_raycast(320, 5, 320, 0, -1, 0, 10, 0);
      const int saglam = teng_ray_id();
      CHECK(teng_debug_body_map_corrupt(kutu) == 1);
      teng_raycast(320, 5, 320, 0, -1, 0, 10, 0);
      const int bozuk = teng_ray_id();
      const int uyusmaz2 = teng_body_map_audit_mismatches(), e2 = teng_error_count();
      CHECK(teng_debug_body_map_corrupt(kutu) == 1); // geri al
      teng_raycast(320, 5, 320, 0, -1, 0, 10, 0);
      const int onarilmis = teng_ray_id();
      std::printf("    [bilgi] govde eslemesi POZITIF KONTROL: isin #%d -> bozuk girdiyle #%d (0 olmali), uyusmazlik +%d hata +%d (1/1), onarinca #%d\n",
                  saglam, bozuk, uyusmaz2 - uyusmaz1, e2 - e1, onarilmis);
      CHECK(saglam == kutu && bozuk == 0 && onarilmis == kutu);
      CHECK(uyusmaz2 - uyusmaz1 == 1 && e2 - e1 == 1 && teng_body_map_audit_mismatches() == uyusmaz2 && teng_error_count() == e2);
      hiz_hata += 1;
      teng_despawn(kutu);
    }
  }

  // --- 10d) KODLA URETILEN VARLIGA BETIK BAGLAMA -----------------------------
  // Sahne kancalarinin kod ikizi (teng_script_attach). Olculen: `id` KOPRU id'si
  // (sahne indisi degil), guncelle YUVA sirasiyla (baglama sirasiyla degil),
  // carpisma argumanlari (diger = kopru id, diger_sahne = -1 / sahne dizini),
  // tetik: once bolgenin kancasi sonra girenin, sil/coz/yeniden bagla/kapanis
  // hepsinde TAM BIR bitir, bitir sirasinda varlik canli, kanca icinden sil /
  // bagla / uret, havuz tavani, sahne sayaclarinin ETKILENMEMESI. Kasitli
  // hatalar tek tek sayilir (kod_hata), kapanis toplamina eklenir.
  int kod_hata = 0;
  {
    teng_set_script_vm(&kod::vm);
    const int errs0 = teng_error_count();
    const int zem = teng_spawn_box(110, 0, 110, 20, 0.5, 20, 0, 0x404040); // ust yuz y=0.5
    // A, B, C sirali uretilir (artan yuva); BAGLAMA sirasi TERS. SABIT kureler:
    // zeminle temas olayi uretmesinler (guncelle sayimi yalniz guncelle olsun).
    const int A = teng_spawn_sphere(100, 0.9, 100, 0.4, 0, 0xff0000ff);
    const int B = teng_spawn_sphere(102, 0.9, 100, 0.4, 0, 0x00ff00ff);
    const int C = teng_spawn_sphere(104, 0.9, 100, 0.4, 0, 0x0000ffff);
    CHECK(zem && A && B && C);
    const int yA = A & 0xFFFF, yB = B & 0xFFFF, yC = C & 0xFFFF;
    CHECK(yA < yB && yB < yC);
    CHECK(teng_script_count() == 0);
    CHECK(teng_script_attach(C, "dusman") == 1);
    CHECK(teng_script_attach(A, "davranis/dusman.tpr") == 1); // yol verilirse taban ad
    CHECK(teng_script_attach(B, "dusman.tpr") == 1);
    CHECK(teng_script_count() == 3);
    CHECK(std::strcmp(teng_script_name(A), "dusman") == 0 && std::strcmp(teng_script_name(zem), "") == 0);
    // baslat HEMEN, baglama sirasiyla; `id` kopru id'si (nesil<<16 -> >= 65536:
    // sahne indisi olsaydi < 256 olurdu).
    CHECK(kod::n == 3 && kod::say("dusman_baslat", 0) == 3);
    if (kod::n == 3) {
      CHECK((int)kod::kayit[0].a[0] == C && (int)kod::kayit[1].a[0] == A && (int)kod::kayit[2].a[0] == B);
      CHECK(kod::kayit[0].argc == 1 && kod::kayit[0].a[0] >= 65536.0);
    }
    // guncelle: her kare TAM BIR, YUVA sirasi (A, B, C), dt headless 1/60.
    const int g0 = kod::n;
    run_frames(3);
    CHECK(kod::n - g0 == 9);
    bool sira_ok = kod::n - g0 == 9;
    for (int f = 0; f < 3 && sira_ok; f++) {
      const kod::Cagri *c = &kod::kayit[g0 + f * 3];
      sira_ok = !std::strcmp(c[0].fn, "dusman_guncelle") && (int)c[0].a[0] == A && (int)c[1].a[0] == B && (int)c[2].a[0] == C &&
                c[0].argc == 2 && std::fabs(c[0].a[1] - 1.0 / 60.0) < 1e-6 && c[0].kare == c[2].kare;
    }
    std::printf("    [bilgi] kodla betik: baslat sirasi C,A,B (baglama), guncelle sirasi A,B,C (yuva %d<%d<%d): %s\n", yA, yB, yC,
                sira_ok ? "dogru" : "YANLIS");
    CHECK(sira_ok);

    // --- carpisma: kure havadan zemine; diger = zeminin KOPRU id'si ------
    const int D = teng_spawn_sphere(115, 3.0, 110, 0.4, 1, 0xffaa00ff);
    const int Z = teng_spawn_trigger_box(115, 2.0, 110, 1.0, 0.5, 1.0); // y 1.5..2.5: D icinden gecer
    CHECK(teng_script_attach(D, "dusman") == 1 && teng_script_attach(Z, "tuzak") == 1);
    // KONTROL: carpmadan once sifir carpisma cagrisi.
    CHECK(kod::say("dusman_carpisma", D) == 0);
    int kare = 0;
    while (kod::say("dusman_carpisma", D) == 0 && kare < 180) { run_frames(1); kare++; }
    const int ic = kod::ilk("dusman_carpisma", D);
    CHECK(ic >= 0);
    if (ic >= 0) {
      const kod::Cagri &c = kod::kayit[ic];
      std::printf("    [bilgi] kodla carpisma: %d karede, argc %d, id #%.0f diger #%.0f (zemin #%d) olay %.0f nokta y %.2f hiz %.2f diger_sahne %.0f\n",
                  kare, c.argc, c.a[0], c.a[1], zem, c.a[2], c.a[4], c.a[6], c.a[7]);
      CHECK(c.argc == 8 && (int)c.a[1] == zem && (int)c.a[7] == -1);
      CHECK(c.a[6] > 3.0 && c.a[6] < 9.0); // ~2.1 m serbest dusus: v ~ 6.4 m/s
    }
    // tetik: D, Z'nin icinden gecti. Her olayda ONCE bolgenin kancasi.
    const int tg = kod::ilk("tuzak_tetik_girdi", Z), bg = kod::ilk("dusman_bolge_girdi", D);
    const int tc = kod::ilk("tuzak_tetik_cikti", Z), bc = kod::ilk("dusman_bolge_cikti", D);
    std::printf("    [bilgi] kodla tetik: T+ %d B+ %d T- %d B- %d (kayit sirasi)\n", tg, bg, tc, bc);
    CHECK(tg >= 0 && bg == tg + 1 && tc > bg && bc == tc + 1);
    if (tg >= 0 && bg >= 0) {
      CHECK(kod::kayit[tg].argc == 3 && (int)kod::kayit[tg].a[1] == D && (int)kod::kayit[tg].a[2] == -1);
      CHECK(kod::kayit[bg].argc == 3 && (int)kod::kayit[bg].a[1] == Z && (int)kod::kayit[bg].a[2] == -1);
    }

    // --- sahne tarafi: diger = 0, SON arguman sahne dizini ----------------
    // Bellekte kucuk bir sahne: sabit blok + tetik bolge + dinamik kup.
    // Kodla uretilen F sahne bolgesinden gecip sahne blogunun ustune duser;
    // sahne kupu KODLA uretilen bir bolgeden (Z2) gecer.
    {
      static SystemArena sarena;
      if (sarena.capacity() == 0) sarena.reserve(16u << 20, "bridge_kod_betik");
      static content::SceneDesc sd; // buyuk: yigina sigmaz, tek kullanim
      content::SceneEntity blok{};
      std::snprintf(blok.name, sizeof blok.name, "s_blok");
      blok.components = content::kSceneBody;
      blok.pos = Vec3{155, 0, 150};
      blok.half = Vec3{12, 0.5f, 2}; // ust yuz y=0.5, x 143..167
      content::SceneEntity bolge{};
      std::snprintf(bolge.name, sizeof bolge.name, "s_bolge");
      bolge.components = content::kSceneBody;
      bolge.pos = Vec3{150, 2, 150};
      bolge.half = Vec3{1, 0.5f, 1};
      bolge.body_sensor = true;
      content::SceneEntity kup{};
      std::snprintf(kup.name, sizeof kup.name, "s_kup");
      kup.components = content::kSceneBody;
      kup.pos = Vec3{160, 4, 150};
      kup.half = Vec3{0.3f, 0.3f, 0.3f};
      kup.dynamic = true;
      CHECK(sd.insert_entity(0, blok) && sd.insert_entity(1, bolge) && sd.insert_entity(2, kup));
      char sblob[800];
      std::snprintf(sblob, sizeof sblob, "%s/_kopru_kod_betik.sahneb", assets_dir());
      content::SceneError se{};
      CHECK(content::scene_blob_save(sarena, sd, sblob, &se));
      const int Z2 = teng_spawn_trigger_box(160, 2.0, 150, 1.0, 0.5, 1.0);
      CHECK(Z2 && teng_script_attach(Z2, "tuzak") == 1);
      if (teng_scene_loaded()) teng_scene_unload();
      CHECK(teng_scene_load(sblob) == 1);
      const int iblok = teng_scene_find("s_blok"), ibolge = teng_scene_find("s_bolge"), ikup = teng_scene_find("s_kup");
      const int F = teng_spawn_sphere(150, 3.0, 150, 0.4, 1, 0xaa00ffff);
      CHECK(F && teng_script_attach(F, "dusman") == 1);
      kare = 0;
      while ((kod::say("dusman_carpisma", F) == 0 || kod::say("tuzak_tetik_girdi", Z2) == 0) && kare < 240) { run_frames(1); kare++; }
      const int fb = kod::ilk("dusman_bolge_girdi", F), fc = kod::ilk("dusman_carpisma", F), zg = kod::ilk("tuzak_tetik_girdi", Z2);
      CHECK(fb >= 0 && fc >= 0 && zg >= 0);
      if (fb >= 0 && fc >= 0 && zg >= 0) {
        const kod::Cagri &b1 = kod::kayit[fb], &c1 = kod::kayit[fc], &z1 = kod::kayit[zg];
        std::printf("    [bilgi] kod<->sahne: F bolge_girdi(bolge #%.0f, bolge_sahne %.0f; s_bolge=%d), carpisma(diger #%.0f, diger_sahne %.0f; s_blok=%d), "
                    "Z2 tetik_girdi(diger #%.0f, diger_sahne %.0f; s_kup=%d)\n",
                    b1.a[1], b1.a[2], ibolge, c1.a[1], c1.a[7], iblok, z1.a[1], z1.a[2], ikup);
        CHECK((int)b1.a[1] == 0 && (int)b1.a[2] == ibolge);
        CHECK((int)c1.a[1] == 0 && (int)c1.a[7] == iblok);
        CHECK((int)z1.a[1] == 0 && (int)z1.a[2] == ikup);
      }
      // Sahne sayaci kodla baglanan cagrilari SAYMIYOR: yukleme onu sifirladi,
      // sahnede betik yok, bu karelerde yalniz kopru kancalari kostu.
      std::printf("    [bilgi] sahne kanca sayaci bu karelerde %d (0 olmali: kopru kancalari ayri sayilir)\n", teng_script_call_count());
      CHECK(teng_script_call_count() == 0);
      teng_scene_unload();
      std::remove(sblob);
      teng_despawn(F);
      teng_despawn(Z2);
      CHECK(kod::say("dusman_bitir", F) == 1 && kod::say("tuzak_bitir", Z2) == 1);
    }

    // --- belirlenimli carpisma sirasi: 32 kure AYNI adimda zemine ----------
    // Halka is parcaciklarindan yaziliyor (Tuzaklar 8cc); kancalar YUVA sirasiyla
    // gelmeli. Baglama sirasi yine TERS.
    {
      int kk[32];
      for (int i = 0; i < 32; i++) kk[i] = teng_spawn_sphere(112 + (i % 8) * 1.5, 1.2, 116 + (i / 8) * 1.5, 0.4, 1, 0x8080ffff);
      for (int i = 31; i >= 0; i--) CHECK(teng_script_attach(kk[i], "dusman") == 1);
      int halka_sirasiz = 0, kanca_sirasiz = 0, toplam = 0;
      for (int f = 0; f < 30; f++) {
        const int f0 = kod::n;
        run_frames(1);
        // bu karenin kopru carpisma kancalari: yuva sirasi azalmamali
        int son = -1;
        for (int i = f0; i < kod::n; i++) {
          if (std::strcmp(kod::kayit[i].fn, "dusman_carpisma")) continue;
          const int y = (int)kod::kayit[i].a[0] & 0xFFFF;
          if (y < son) kanca_sirasiz++;
          son = y;
          toplam++;
        }
        // KONTROL (bilgi): ayni karenin HALKA sirasi — siralama olmasaydi kancalar bunu izlerdi.
        int hs = -1;
        for (int i = 0; i < teng_collision_count(); i++) {
          const int a = teng_collision_a(i), b = teng_collision_b(i);
          const int y = ((a > b ? a : b) & 0xFFFF);
          if (y < hs) halka_sirasiz++;
          hs = y;
        }
      }
      std::printf("    [bilgi] carpisma sirasi: %d kopru kancasi, yuva sirasini bozan %d (0 olmali); ayni karelerin HALKA sirasinda %d ters adim\n",
                  toplam, kanca_sirasiz, halka_sirasiz);
      CHECK(toplam >= 32 && kanca_sirasiz == 0);
      for (int i = 0; i < 32; i++) teng_despawn(kk[i]);
    }

    // --- hatalar: gorunur, onceki baglanti DEGISMEZ -------------------------
    int e = teng_error_count();
    const int n0 = kod::n;
    CHECK(teng_script_attach(A, "yok_boyle") == 0); // kanca YOK
    CHECK(teng_error_count() == e + 1 && std::strcmp(teng_script_name(A), "dusman") == 0 && kod::n == n0); // bitir/baslat yok
    kod_hata++;
    const int E = teng_spawn_sphere(90, 0.9, 90, 0.4, 1, 0xffffffff);
    teng_despawn(E);
    e = teng_error_count();
    CHECK(teng_script_attach(E, "dusman") == 0 && teng_script_detach(E) == 0 && teng_script_name(E)[0] == 0); // olu id: uc hata
    CHECK(teng_script_attach(0, "dusman") == 0);                                                           // id 0: hata
    CHECK(teng_error_count() == e + 4);
    kod_hata += 4;
    // KONTROL: coz/ad'da id 0 ailenin "yok"u — sessiz (kanca icinde betik_adi(diger), diger = 0).
    CHECK(teng_script_detach(0) == 0 && teng_script_name(0)[0] == 0 && teng_error_count() == e + 4);
    teng_set_script_vm(nullptr);
    e = teng_error_count();
    CHECK(teng_script_attach(B, "iz") == 0 && teng_error_count() == e + 1); // VM yok
    kod_hata++;
    teng_set_script_vm(&kod::vm);
    // tetik_* kancali betik TETIK olmayan varliga: hata, ama baglanir (sahneyle ayni kural).
    const int K = teng_spawn_sphere(92, 0.9, 92, 0.4, 1, 0xffffffff);
    e = teng_error_count();
    CHECK(teng_script_attach(K, "tuzak") == 1 && teng_error_count() == e + 1);
    kod_hata++;
    teng_despawn(K);

    // --- yeniden baglama: ONCE eskinin bitir'i, SONRA yeninin baslat'i ------
    int r0 = kod::n;
    CHECK(teng_script_attach(A, "iz") == 1);
    CHECK(kod::n == r0 + 2 && kod::n >= 2 && !std::strcmp(kod::kayit[r0].fn, "dusman_bitir") && !std::strcmp(kod::kayit[r0 + 1].fn, "iz_baslat"));
    CHECK(kod::n > r0 && kod::kayit[r0].canli == 1); // bitir sirasinda varlik canli
    CHECK(std::strcmp(teng_script_name(A), "iz") == 0 && teng_script_count() == 5); // A B C D Z
    // --- coz: bitir; ikinci coz sessiz 0 (hata degil) ------------------------
    e = teng_error_count();
    r0 = kod::n;
    CHECK(teng_script_detach(A) == 1 && kod::n == r0 + 1 && !std::strcmp(kod::kayit[r0].fn, "iz_bitir"));
    CHECK(teng_script_detach(A) == 0 && teng_error_count() == e && teng_script_name(A)[0] == 0);
    CHECK(teng_alive(A) == 1); // coz varligi SILMEZ
    // --- sil: bitir bir kez, varlik bitir sirasinda canli --------------------
    r0 = kod::n;
    teng_despawn(B);
    CHECK(kod::say("dusman_bitir", B) == 1 && kod::n > r0 && kod::kayit[kod::n - 1].canli == 1);
    CHECK(teng_script_count() == 3); // C D Z

    // --- kanca icinden: guncelle'de kendini sil, bitir'de kendine bagla + sil --
    const int X = teng_spawn_sphere(94, 0.9, 94, 0.4, 1, 0xffffffff);
    CHECK(teng_script_attach(X, "intihar") == 1);
    e = teng_error_count();
    run_frames(1);
    CHECK(teng_alive(X) == 0 && kod::say("intihar_guncelle", X) == 1 && kod::say("intihar_bitir", X) == 1);
    CHECK(kod::intihar_ata == 0 && teng_error_count() == e + 1); // bitir icinden kendine bagla REDDEDILDI
    kod_hata++;
    CHECK(teng_script_count() == 3);
    // --- kanca icinden URET + BAGLA: yeni betik o karede GUNCELLENMEZ -------
    const int Y = teng_spawn_sphere(96, 0.9, 96, 0.4, 1, 0xffffffff);
    CHECK(teng_script_attach(Y, "dogurgan") == 1);
    run_frames(3);
    CHECK(kod::dogan != 0);
    const int dg = kod::ilk("dusman_guncelle", kod::dogan);
    std::printf("    [bilgi] kanca icinden baglanan #%d: dogdugu kare %d, ilk guncelle kare %d (bir sonraki olmali)\n", kod::dogan, kod::dogurgan_kare,
                dg >= 0 ? kod::kayit[dg].kare : -1);
    CHECK(dg >= 0 && kod::kayit[dg].kare == kod::dogurgan_kare + 1);
    CHECK(kod::say("dusman_baslat", kod::dogan) == 1);

    // --- havuz tavani: dolunca HATA, sessiz buyume yok ----------------------
    {
      static int isiklar[600];
      int ok = 0, red = 0;
      kod::kaydet = false;
      const int once = teng_script_count();
      const int m = 512 - once + 3; // tavanin 3 fazlasi: tam 3 red beklenir
      e = teng_error_count();
      for (int i = 0; i < m && i < 600; i++) {
        isiklar[i] = teng_spawn_light(0, -50, 0, 0xffffffff, 0.0, 1.0);
        if (teng_script_attach(isiklar[i], "iz")) ok++;
        else red++;
      }
      std::printf("    [bilgi] betik havuzu: %d bagli + %d yeni = %d (tavan), %d reddedildi, hata +%d\n", once, ok, teng_script_count(), red,
                  teng_error_count() - e);
      CHECK(once + ok == 512 && teng_script_count() == 512 && red == 3 && teng_error_count() == e + red);
      kod_hata += red;
      for (int i = 0; i < m && i < 600; i++) teng_despawn(isiklar[i]);
      kod::kaydet = true;
    }
    CHECK(kod::tasma == 0);
    CHECK(teng_error_count() - errs0 == kod_hata);
    teng_despawn(D);
    teng_despawn(Z);
    teng_despawn(zem);
    std::printf("    [bilgi] kodla betik: %d cagri kaydedildi, baslat %d / bitir %d, bagli %d (kapanista bitir alacak), kasitli hata %d\n", kod::n,
                kod::baslat, kod::bitir, teng_script_count(), kod_hata);
    // C, Y ve dogan BAGLI kaliyor: kapanis bitir'i asagida olculur.
  }

  // --- 11) SES: calan ses sayaci ve tepe deger; KONTROL: durdurunca sifir ----
  {
    int a_ok = teng_audio_open(0, 0);
    bool null_backend = false;
    if (!a_ok) {
      // Gercek cihaz yok (CI konteyneri): null arka uc POZITIF KONTROL olarak
      // kosar — callback thread'i gercekten calisir, sayaclar gercektir.
      ortam_hatasi++;
      setenv("TULPAR_ENGINE_AUDIO_NULL", "1", 1);
      a_ok = teng_audio_open(0, 0);
      null_backend = a_ok != 0;
      if (!a_ok) ortam_hatasi++;
      unsetenv("TULPAR_ENGINE_AUDIO_NULL");
    }
    if (!a_ok) {
      skip("ses cihazi yok (gercek de null arka uc da acilmadi)");
    } else {
      ses_kapisi = true;
      std::printf("    [bilgi] ses: %s%s\n", teng_audio_backend(), null_backend ? "  (null arka uc)" : "");
      CHECK(teng_audio_ok() == 1);
      const int klip = teng_audio_tone(440.0, 1.0);
      CHECK(klip >= 0);
      CHECK(teng_audio_tone(440.0, 1.0) == klip); // ayni ton = ayni tutamac (arena buyumez)
      // KONTROL: hicbir ses calmiyorken sayac ve tepe 0.
      platform::thread_sleep_us(150000);
      CHECK(teng_audio_playing() == 0);
      CHECK(teng_audio_peak() == 0.0);
      const int ses = teng_audio_play(klip, 0.5, 1);
      CHECK(ses != 0);
      platform::thread_sleep_us(250000);
      const int calan = teng_audio_playing();
      const double tepe = teng_audio_peak();
      CHECK(calan >= 1);
      CHECK(tepe > 0.05);
      // KONTROL: durdurulunca ikisi de sifira doner.
      teng_audio_stop(ses);
      platform::thread_sleep_us(250000);
      const int calan_sonra = teng_audio_playing();
      const double tepe_sonra = teng_audio_peak();
      std::printf("    [bilgi] ses kapisi: calan %d tepe %.2f -> durdurunca calan %d tepe %.2f\n", calan, tepe, calan_sonra, tepe_sonra);
      CHECK(calan_sonra == 0);
      CHECK(tepe_sonra == 0.0);
      // Gecersiz argumanlar: iki kasitli hata.
      const int errs_audio = teng_error_count();
      CHECK(teng_audio_play(999, 1.0, 0) == 0);
      CHECK(teng_audio_tone(-5.0, 1.0) == -1);
      CHECK(teng_error_count() == errs_audio + 2);
      teng_audio_master(0.5); // ana seviye: calan ses yokken de kabul edilir
      teng_audio_stop_all();
      teng_audio_close();
      CHECK(teng_audio_ok() == 0);
      // Cihaz kapaliyken cagri COKMEZ: hata loglanir, cagri yok sayilir.
      const int errs_off = teng_error_count();
      CHECK(teng_audio_play(klip, 1.0, 0) == 0);
      CHECK(teng_audio_playing() == 0);
      CHECK(teng_error_count() == errs_off + 1);
    }
  }

  // --- 12) Kapanis: kasitli hata sayisi (kosan kapilara gore) ----------------
  // Ortamdan gelen hatalar (ses cihazi yok, kaynak yok) ayri sayilir; onlar
  // kasitli degil ve makineye gore degisir.
  int beklenen = 2 /*olu id*/ + 1 /*kare disi HUD*/ + 1 /*gecersiz tus adi*/ + 1 /*model olmayan varlikta animasyon*/ + 1 /*sinir disi tetik olayi*/ + 1 /*karakterde hiz_ver*/;
  beklenen += kod_hata; // 10d: kodla betik baglamanin kasitli reddleri (orada tek tek sayildi)
  beklenen += hiz_hata; // 10c2: 9 parametreli kanca (2) + bozulan esleme girdisi (1)
  if (sahne_kapisi) beklenen += 3 /*ikinci yukleme, olmayan dosya, sinir disi dizin*/ + 1 /*sabit govdeye durtu*/ + 1 /*bos sahnede bosaltma*/ + 1 /*sinir disi betik erisimi*/ + 1 /*sahne karakterine hiz_ver*/ + 4 /*G3: parcaciksiz varlik, sayi 0, sayi fazla, NaN hiz*/;
  beklenen += mesh_hata; // 10a: kodla mesh'in kasitli reddleri (aralik disi indeks, gecersiz cokgen, kapali kurucu, tavan, bos mesh)
  beklenen += lod_hata; // A7: gecersiz LOD mesafesi (lod2 < lod1, NaN, olmayan model, negatif)
  beklenen += oz_hata; // 4.8: nesne ozelliklerinin kasitli hatalari (tur uyusmazligi, ad kurali, sinir disi)
  if (anim_kapisi) beklenen += 1 /*olmayan klip*/;
  if (ses_kapisi) beklenen += 3 /*olmayan klip, negatif frekans, kapali cihazda cal*/;
  const int errs_total = teng_error_count() - err0 - ortam_hatasi;
  std::printf("    [bilgi] kasitli hata %d/%d (sahne kapisi %d, animasyon %d, ses %d), ortam hatasi %d, uyari %d\n", errs_total, beklenen,
              (int)sahne_kapisi, (int)anim_kapisi, (int)ses_kapisi, ortam_hatasi, teng_warning_count());
  CHECK(errs_total == beklenen);
  // Govde eslemesi: oturumun TAMAMINDA tek uyusmazlik, 10c2'nin kasitli bozdugu.
  std::printf("    [bilgi] govde eslemesi denetimi (oturum): %d sorgu, %d uyusmazlik (1 olmali: pozitif kontrol)\n", teng_body_map_audit_checks(),
              teng_body_map_audit_mismatches());
  CHECK(teng_body_map_audit_mismatches() == 1);
  teng_close();
  CHECK(teng_running() == 0);
  // Kapanis: hala bagli betiklere (10d'den C, Y, dogan) TAM BIR bitir, yuva
  // sirasiyla. Invaryant: toplam baslat == toplam bitir (her baslat'a bir bitir).
  const int bagli = teng_script_count(), bitir0 = kod::bitir, kn0 = kod::n;
  teng_shutdown();
  int kap_sira = 1, son_yuva = -1;
  for (int i = kn0; i < kod::n; i++) {
    const int y = (int)kod::kayit[i].a[0] & 0xFFFF;
    if (y < son_yuva || !std::strstr(kod::kayit[i].fn, "_bitir") || kod::kayit[i].canli != 1) kap_sira = 0;
    son_yuva = y;
  }
  std::printf("    [bilgi] kapanis: %d bagli -> %d bitir (yuva sirasi %s); toplam baslat %d / bitir %d\n", bagli, kod::bitir - bitir0,
              kap_sira ? "dogru" : "YANLIS", kod::baslat, kod::bitir);
  CHECK(bagli == 3 && kod::bitir - bitir0 == bagli && kap_sira);
  CHECK(kod::baslat == kod::bitir);
  CHECK(teng_script_count() == 0);
}

// --- Yarim kurulum GERI ALINIYOR mu (Tuzaklar 8cq) -----------------------------
// teng_init dusunce (yukleyici yok / yukleyici var ama ICD yok) o ana kadar
// aldigi her seyi birakmali: 512 MB arena rezervi, worker thread'leri, acilan
// Vulkan yukleyicisi. Olcu: ayni surecte N kez "dusen init + shutdown"
// dongusunden sonra sanal boyut, RSS ve thread sayisi dongu ONCESIYLE ayni.
// Isinma turu olcumun disinda: ilk dusen init surec basina bir kez olan
// seyleri (cokme raporlayicisi, log halkasi, Bridge nesnesinin sayfalari) da
// dokundurur.
//
// POZITIF KONTROL (ayni iki test, DUZELTMESIZ bridge/engine_api.cpp; RTX 5080 /
// Linux 7.2.8, 16 cekirdek, 2026-10-05): 8 dongu -> iki senaryoda da sanal
// +5316 MB, thread +120 (dongu basina 15 worker), RSS +33,8 MB; uc kontrol
// KIRMIZI. Duzeltmeyle: +0 MB, +0 thread, RSS +0..8 KB. Esikler (64 MB sanal,
// 4 MB RSS) tek bir kacak arenanin (512 MB) / tek dongunun worker yiginlarinin
// altinda.
namespace {
struct SurecOlcumu {
  size_t rss, sanal;
  uint32_t thread;
};
SurecOlcumu surec_olc() { return {platform::os_resident_bytes(), platform::os_virtual_bytes(), platform::os_thread_count()}; }
// Bir "dusen kurulum + kapanis" dongusu. Donus: kurulum beklenmedik sekilde
// BASARILI oldu mu (o zaman olculen yol kosmamistir).
bool dusen_kurulum(const char *baslik) {
  teng_set_headless(3, nullptr); // pencere ACILMAZ
  const int ok = teng_init(baslik, 64, 64);
  if (ok) { teng_shutdown(); return true; }
  CHECK(teng_running() == 0);
  CHECK(teng_last_error()[0] != 0);
  teng_shutdown(); // kurulmamis motorda guvenli (sozlesme)
  return false;
}
// N dongu kosturur, uc olcuyu karsilastirir. `beklenen_hata`: eng_last_error
// bu dizgiyi icermeli — dogru ASAMADA dustugumuzun kaniti; baska bir sebeple
// dusen kurulum baska bir yolu olcer. Donus: olcum yapilabildi mi (kurulum
// basarili olursa yapilamaz; cagiran ne diyecegine karar verir).
bool kacak_kapisi(const char *senaryo, const char *beklenen_hata, int n) {
  teng_log_level(1);
  if (dusen_kurulum("isinma")) return false;
  if (!std::strstr(teng_last_error(), beklenen_hata)) {
    std::printf("    [bilgi] %s: kurulum beklenen yerden dusmedi: '%s' (beklenen '*%s*')\n", senaryo, teng_last_error(), beklenen_hata);
    CHECK(false);
    return true;
  }
  const SurecOlcumu a = surec_olc();
  for (int i = 0; i < n; i++)
    if (dusen_kurulum("yeniden deneme")) { CHECK(false); return true; }
  const SurecOlcumu b = surec_olc();
  const long long d_rss = (long long)b.rss - (long long)a.rss, d_sanal = (long long)b.sanal - (long long)a.sanal;
  const int d_thread = (int)b.thread - (int)a.thread;
  std::printf("    [bilgi] %s, %d dusen kurulum ('%s'): RSS %zu -> %zu KB (%+lld KB), sanal %+lld MB, thread %u -> %u (%+d)\n", senaryo, n,
              teng_last_error(), a.rss / 1024, b.rss / 1024, d_rss / 1024, d_sanal / (1024 * 1024), a.thread, b.thread, d_thread);
  CHECK(a.rss > 0 && a.sanal > 0 && a.thread > 0); // olcu aletleri bu platformda calisiyor
  // Worker'lar JOIN edildi. Esik "deneme basina en az bir sizan thread"in
  // altinda (kacak sinifi her denemede cekirdek-1 >= 1 worker birakir), sifir
  // DEGIL: tam kosumda onceki testlerin surucu/ses thread'leri es zamanli
  // bitip baslayabiliyor — olculdu CI ubuntu-latest lavapipe 2026-10-05:
  // 41 -> 42 (+1), ayni kosumda ICD senaryosu +0.
  CHECK(d_thread < n);
  CHECK(d_sanal < 64ll * 1024 * 1024);             // tek bir kacak arena bile 512 MB olurdu
  CHECK(d_rss < 4ll * 1024 * 1024);                // dokunulan arena sayfalari + thread yiginlari geri dondu
  return true;
}
} // namespace

ENGINE_TEST(bridge_failed_init_without_loader_leaves_no_residue) {
  // Yukleyici kapatilir (TULPAR_ENGINE_NO_VULKAN, vk_api_load'un pozitif
  // kontrol anahtari): kurulum arena + is sistemi + profiler'dan SONRA,
  // yukleyicide duser. Her makinede kosar.
  setenv("TULPAR_ENGINE_NO_VULKAN", "1", 1);
  const bool olculdu = kacak_kapisi("yukleyici yok", "Vulkan loader yok", 8);
  unsetenv("TULPAR_ENGINE_NO_VULKAN");
  if (!olculdu) {
    std::printf("    [bilgi] TULPAR_ENGINE_NO_VULKAN=1 iken kurulum BASARILI — anahtar calismiyor\n");
    CHECK(false);
  }
}

ENGINE_TEST(bridge_failed_init_without_icd_leaves_no_residue) {
  // Windows CI'nin gercek yolu: yukleyici VAR, ICD YOK -> vkCreateInstance
  // VK_ERROR_INCOMPATIBLE_DRIVER. Burada ICD listesi olmayan bir dosyaya
  // yonlendirilerek uretilir (VK_DRIVER_FILES; eski yukleyiciler icin
  // VK_ICD_FILENAMES). Yukleyici yoksa olculemez (ATLANDI); yukleyici
  // dogrudan MoltenVK ise degisken yok sayilir ve kurulum basarili olur — o
  // da ATLANDI (olculen yol kosmadi). Bu yolda yukleyici dlopen EDILMISTIR:
  // geri alma onu da kapatmali.
#if defined(__APPLE__)
  // macOS'ta bu yol YOK: ICD gizlenince rhi/device.cpp'nin yedegi MoltenVK'yi
  // DOGRUDAN yukler ve kurulum basarir (olculdu CI macos-latest 2026-10-05:
  // "[rhi] loader ATLANDI: MoltenVK DOGRUDAN yuklendi", GPU Apple Paravirtual).
  // Dusen kurulumun geri alinmasi orada yukleyici-yok senaryosuyla olculur.
  skip("macOS: ICD gizlenince kurulum MoltenVK'yi dogrudan yukleyip basarir — 'yukleyici var, ICD yok' yolu bu platformda yok");
  return;
#endif
  {
    rhi::VkApi api;
    if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok — 'yukleyici var, ICD yok' yolu olculemez"); return; }
    rhi::vk_api_unload(api);
  }
  char yok[512];
  std::snprintf(yok, sizeof yok, "%s/tulpar_icd_yok.json", tmp_dir());
  setenv("VK_DRIVER_FILES", yok, 1);
  setenv("VK_ICD_FILENAMES", yok, 1);
  // Gizleme GERCEKTEN tuttu mu? Motor kurulmadan ham bir vkCreateInstance ile
  // sorulur: tutmadiysa kurulum basarir ve bu kapi olculmek istenen yolu degil,
  // basarili bir ikinci oturumu kostururdu (o yolu ayrica
  // bridge_second_session_in_same_process_starts_clean olcer, 8ct). Windows'ta YONETICI surec
  // bu degiskenleri YOK SAYAR (CI windows-latest, lavapipe kayit defterinden;
  // olculdu 2026-10-05) — orada bu yol yalniz yonetici olmayan surecte olculur.
  {
    rhi::VkApi api;
    VkResult r = VK_ERROR_INITIALIZATION_FAILED;
    if (rhi::vk_api_load(api)) {
      VkApplicationInfo ai{};
      ai.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
      ai.apiVersion = VK_API_VERSION_1_1;
      VkInstanceCreateInfo ci{};
      ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
      ci.pApplicationInfo = &ai;
      VkInstance inst = VK_NULL_HANDLE;
      r = api.vkCreateInstance(&ci, nullptr, &inst);
      if (r == VK_SUCCESS) {
        rhi::vk_api_load_instance(api, inst);
        api.vkDestroyInstance(inst, nullptr);
      }
      rhi::vk_api_unload(api);
    }
    if (r == VK_SUCCESS) {
      unsetenv("VK_DRIVER_FILES");
      unsetenv("VK_ICD_FILENAMES");
      skip("yukleyici VK_DRIVER_FILES/VK_ICD_FILENAMES'i yok sayiyor (Windows yonetici sureci) — ICD gizlenemedi, 'yukleyici var, ICD yok' yolu olculmedi");
      return;
    }
  }
  const bool olculdu = kacak_kapisi("yukleyici var, ICD yok", "INCOMPATIBLE_DRIVER", 8);
  unsetenv("VK_DRIVER_FILES");
  unsetenv("VK_ICD_FILENAMES");
  if (!olculdu) skip("ICD gizlenemedi (yukleyici VK_DRIVER_FILES'i yok sayiyor; dogrudan MoltenVK?) — kurulum basarili oldu, yol olculmedi");
}

// --- Ayni surecte IKINCI (ve N.) basarili oturum (Tuzaklar 8ct) ---------------
// teng_init -> kareler -> teng_shutdown, ayni surecte tekrar tekrar. Eskiden
// kapanis yalniz `inited = false` diyordu: 512 MB arena rezervi, profiler ve
// Bridge'in butun alanlari (varliklar, sahne, betik havuzlari, sayaclar) kaliyor,
// ikinci teng_init eskisinin ustune yeni arena rezerv ediyor ve bayat
// tablolarla kuruluyordu (CI macOS 2026-10-05: ikinci oturum SIGSEGV).
// Olculen, her oturumda: taze baslangic (varlik 0, kare 0), sahne gercekten
// ciziliyor (bos kareyle piksel farki) ve ILK oturumun karesiyle AYNI (ayni
// sahne + ayni kare sayisi; bayat durum farki gosterirdi), onceki oturumun
// id'si yeni oturumda olu (nesil korunuyor), hata sayaci artmiyor. Isinma
// oturumundan sonra N oturum: sanal boyut, RSS, thread sayisi ve kapanista
// canli Vulkan nesnesi (teng_vk_live) BUYUMUYOR.
// POZITIF KONTROL (RTX 5080 / Linux, 2026-10-05): duzeltmesiz kopru ->
// ikinci oturumda 5 kontrol KIRMIZI (varlik 3, kare 32, eski id CANLI, cizim
// sayisi yanlis) ve ikinci kapanis SIGSEGV.
// Bu, editorun F5'i DEGIL: F5 oyunu her seferinde AYRI SURECTE baslatir
// (app/editor_game.hpp). Bu yol: oyunun "motoru kapat / yeniden ac" akisi
// (ayar degisince yeniden kurulum, Android'de surec canliyken etkinlik yeniden
// yaratilinca android_main'in yeniden cagrilmasi).
namespace {
constexpr int kOturumKare = 30;
alignas(16) uint8_t g_ilk_sahne[kW * kH * 3];
alignas(16) uint8_t g_oturum_bos[kW * kH * 3];
alignas(16) uint8_t g_oturum_sahne[kW * kH * 3];
struct OturumOlcu {
  bool kuruldu = false;
  int vk_canli = -1;           // kapanistan sonra teng_vk_live
  uint32_t sahne_bos_fark = 0; // sahne karesi - bos kare (piksel)
  uint32_t ilk_fark = 0;       // sahne karesi - ilk oturumun sahne karesi
  int kutu = 0;                // bu oturumun kutu id'si
  bool sanal_gpu = false;      // test::gpu_is_virtual (kurulu iken okunur)
};
// teng_init'in stdout'a bastigi satirlari yakala (kurulum satirinin kare
// oneki olculsun). Yakalanan metin gercek stdout'a da aynen basilir.
char g_init_log[4096];
int init_yakala(const char *baslik) {
  g_init_log[0] = 0;
  char yol[512];
  tmp_template(yol, sizeof yol, "oturum_log");
  const int fd = mkstemp(yol);
  if (fd < 0) return teng_init(baslik, kW, kH);
  std::fflush(stdout);
  const int eski = dup(1);
  dup2(fd, 1);
  const int ok = teng_init(baslik, kW, kH);
  std::fflush(stdout);
  dup2(eski, 1);
  close(eski);
  lseek(fd, 0, SEEK_SET);
  const long n = (long)read(fd, g_init_log, sizeof g_init_log - 1);
  g_init_log[n > 0 ? n : 0] = 0;
  close(fd);
  unlink(yol);
  std::fputs(g_init_log, stdout);
  return ok;
}
// tur 0: ilk oturum (sahne karesi g_ilk_sahne'ye). `onceki_kutu`: bir onceki
// oturumun id'si — bu oturumda OLU olmali.
OturumOlcu oturum_kos(int tur, int onceki_kutu, const char *yol_bos, const char *yol_sahne) {
  OturumOlcu o;
  teng_set_headless(100000, nullptr); // ayarlar oturuma tasinmaz: her kurulumdan ONCE
  if (!init_yakala("ikinci oturum")) return o;
  o.kuruldu = true;
  // Kurulum satirinin kare oneki bu oturumun karesi (0): eskiden ayni
  // surecteki ikinci oturum onceki oturumun son karesini basiyordu (Android
  // emulatorunde etkinlik yeniden yaratilinca `k60 bilgi kurulum`, olculdu
  // 2026-10-06). Log seviyesi 1: bilgi satirlari basilir.
  CHECK(std::strstr(g_init_log, "[engine_bridge] k0 bilgi kurulum") != nullptr);
  o.sanal_gpu = test::gpu_is_virtual(teng_gpu_name());
  CHECK(teng_running() == 1);
  CHECK(teng_count() == 0); // onceki oturumun varliklari yok
  CHECK(teng_frame() == 0); // sayaclar sifirdan
  CHECK(teng_scene_count() == 0);
  teng_camera(0, 4, 10, 0, 0.5, 0);
  run_frames(2);
  CHECK(teng_screenshot(yol_bos) == 1);
  const int zemin = teng_spawn_ground(8.0, 0xCED4DAFF);
  o.kutu = teng_spawn_box(0, 2.0, 0, 0.5, 0.5, 0.5, 1, 0xE63946FF);
  const int isik = teng_spawn_light(0, 3, 2, 0xF77F00FF, 3.0, 8.0);
  CHECK(zemin > 0 && o.kutu > 0 && isik > 0);
  CHECK(teng_count() == 3);
  if (onceki_kutu) {
    CHECK(teng_alive(onceki_kutu) == 0); // ayni yuva, yeni nesil: eski id ona DENK GELMEZ
    CHECK(o.kutu != onceki_kutu);
  }
  run_frames(kOturumKare);
  CHECK(teng_draw_count() == 2); // zemin + kutu
  CHECK(teng_screenshot(yol_sahne) == 1);
  teng_shutdown();
  CHECK(teng_running() == 0);
  o.vk_canli = teng_vk_live();
  uint32_t w = 0, h = 0;
  const uint32_t nb = read_ppm(yol_bos, g_oturum_bos, kW * kH, &w, &h);
  uint8_t *hedef = tur == 0 ? g_ilk_sahne : g_oturum_sahne;
  const uint32_t ns = read_ppm(yol_sahne, hedef, kW * kH, &w, &h);
  CHECK(nb == kW * kH && ns == kW * kH);
  if (nb == kW * kH && ns == kW * kH) {
    o.sahne_bos_fark = diff_px(hedef, g_oturum_bos, ns);
    o.ilk_fark = tur == 0 ? 0 : diff_px(hedef, g_ilk_sahne, ns);
  }
  return o;
}
} // namespace

ENGINE_TEST(bridge_second_session_in_same_process_starts_clean) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  char yol_bos[512], yol_sahne[512];
  tmp_template(yol_bos, sizeof yol_bos, "oturum_bos");
  tmp_template(yol_sahne, sizeof yol_sahne, "oturum_sahne");
  char *yollar[2] = {yol_bos, yol_sahne};
  for (int i = 0; i < 2; i++) { const int fd = mkstemp(yollar[i]); if (fd >= 0) close(fd); }
  teng_log_level(1);
  const int err0 = teng_error_count();
  // Isinma: surec basina bir kez olan seyler (surucunun ilk yuklenisi,
  // shader/PSO onbellegi, cokme raporlayicisi) olcumun disinda kalsin.
  const OturumOlcu ilk = oturum_kos(0, 0, yol_bos, yol_sahne);
  if (!ilk.kuruldu) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  // Oturum basina ARTIS olculur, uc fark degil (Tuzaklar 8cs dersi): olculdu
  // RTX 5080 / Linux, 2026-10-05, 10 ek oturum — ikinci oturumda TEK SEFERLIK
  // ~+19-21 MB RSS ve +86..150 MB sanal (glibc ana yigininin tepe noktasi:
  // mallinfo2 "kullanimda" 0,76 -> 0,88 MB, "arena" 17 -> 40 MB; bosaltilan ama
  // sisteme geri verilmeyen yigin), sonra duz (0-4 KB/oturum); sanal boyutta
  // ara sira +64 MB basamak (glibc'nin thread basina malloc arenasi rezervi;
  // RSS'e yansimiyor). CI ubuntu lavapipe (ayni gun): oturum basina +1,2..2,9 MB
  // RSS SURUYOR (canli vk sabit 4; ayni kod RTX 5080'de 0-4 KB, MoltenVK'de
  // 80-272 KB — surucu davranisi, olculur ve basilir, iddia edilmez).
  // Kacak sinifi ise HER oturumda artar: arena +512 MB sanal, worker'lar
  // cekirdek-1 thread. Olcu bu yuzden oturum artislarinin EN KUCUGU (tek
  // seferlik ya da ara sira basamaklar onu oynatmaz): en kucuk sanal artis
  // < 256 MB, en kucuk RSS artisi < 4 MB, thread toplami < kN.
  // Esiklerin pozitif kontrolu (RTX 5080, 2026-10-05): teste oturum basina
  // 512 MB'lik kacak rezerv enjekte edilince her oturum +512..576 MB -> KIRMIZI.
  constexpr int kN = 5;
  SurecOlcumu onceki_olcu = surec_olc();
  const SurecOlcumu a = onceki_olcu;
  int onceki = ilk.kutu, vk_esit = 1;
  long long sanal_max = 0, rss_max = 0, sanal_min = 1ll << 62, rss_min = 1ll << 62;
  uint32_t ilk_fark_max = 0, sahne_bos_min = ilk.sahne_bos_fark;
  bool hepsi_kuruldu = true;
  for (int i = 0; i < kN; i++) {
    const OturumOlcu o = oturum_kos(i + 1, onceki, yol_bos, yol_sahne);
    if (!o.kuruldu) {
      std::printf("    [bilgi] oturum %d KURULAMADI: %s\n", i + 2, teng_last_error());
      hepsi_kuruldu = false;
      break;
    }
    onceki = o.kutu;
    if (o.vk_canli != ilk.vk_canli) vk_esit = 0;
    ilk_fark_max = std::max(ilk_fark_max, o.ilk_fark);
    sahne_bos_min = std::min(sahne_bos_min, o.sahne_bos_fark);
    const SurecOlcumu m = surec_olc();
    const long long ds = (long long)m.sanal - (long long)onceki_olcu.sanal, dr = (long long)m.rss - (long long)onceki_olcu.rss;
    onceki_olcu = m;
    sanal_min = std::min(sanal_min, ds);
    rss_min = std::min(rss_min, dr);
    sanal_max = std::max(sanal_max, ds);
    rss_max = std::max(rss_max, dr);
    std::printf("    [bilgi] oturum %d: sahne-bos %u px, ilk oturumdan fark %u px, kapanista canli vk %d; RSS %+lld KB, sanal %+lld MB, thread %u\n",
                i + 2, o.sahne_bos_fark, o.ilk_fark, o.vk_canli, dr / 1024, ds / (1024 * 1024), m.thread);
  }
  const SurecOlcumu b = surec_olc();
  const int d_thread = (int)b.thread - (int)a.thread;
  std::printf("    [bilgi] %d ek oturum (isinmadan sonra): RSS %zu -> %zu KB, sanal %zu -> %zu MB, thread %u -> %u (%+d); oturum basina RSS "
              "%+lld..%+lld KB, sanal %+lld..%+lld MB (en kucuk..en buyuk); kapanista canli vk %d (hepsi esit %d)\n",
              kN, a.rss / 1024, b.rss / 1024, a.sanal >> 20, b.sanal >> 20, a.thread, b.thread, d_thread, rss_min / 1024, rss_max / 1024,
              sanal_min / (1024 * 1024), sanal_max / (1024 * 1024), ilk.vk_canli, vk_esit);
  std::remove(yol_bos);
  std::remove(yol_sahne);
  CHECK(hepsi_kuruldu);
  CHECK(teng_error_count() == err0);
  // Sahne gercekten cizildi (her oturumda) ve ilk oturumla ayni kare. Olculdu
  // RTX 5080 2026-10-05: sahne-bos 37402 px, ilk oturumdan fark 0 px; bayat
  // durumla (duzeltmesiz kod) ikinci oturum eski varliklari da cizer.
  // Sanal GPU'da (Apple Paravirtual, CI macOS) PIKSEL blogu atlanir — olculdu
  // CI macos-latest 2026-10-05: sahne-bos 0 px (dosyanin diger piksel
  // kapilariyla ayni sinif); taze durum, olu id, vk ve surec kapilari orada da kosar.
  if (ilk.sanal_gpu) {
    skip("sanal GPU (Apple Paravirtual, CI macOS): ikinci oturumun PIKSEL blogu gercek cihazda olculur");
  } else {
    CHECK(sahne_bos_min > 500);
    CHECK(ilk_fark_max <= 64);
  }
  // Vulkan: kapanista cihazin yalniz kendi nesneleri; oturumdan oturuma ayni.
  CHECK(ilk.vk_canli >= 0);
  CHECK(vk_esit == 1);
  CHECK(a.rss > 0 && a.sanal > 0 && a.thread > 0);
  CHECK(sanal_min < 256ll * 1024 * 1024);
  CHECK(rss_min < 4ll * 1024 * 1024);
  CHECK(d_thread < kN);
}

// Kapanis raporunun "hata N, uyari N"si oturuma ait (8ct'nin devami): ayni
// surecte ikinci oturumun raporu onceki oturumun hatalarini da sayiyordu
// (Huawei P20 Pro, Android 10, 2026-10-07: pencere gelmeyen 5 oturumun
// raporlari "uyari 1..5"). teng_error_count() SUREC toplami olarak kalir.
namespace {
char g_kapanis_log[8192];
void kapanis_yakala() {
  g_kapanis_log[0] = 0;
  char yol[512];
  tmp_template(yol, sizeof yol, "kapanis_log");
  const int fd = mkstemp(yol);
  if (fd < 0) { teng_shutdown(); return; }
  std::fflush(stdout);
  const int eski = dup(1);
  dup2(fd, 1);
  teng_shutdown();
  std::fflush(stdout);
  dup2(eski, 1);
  close(eski);
  lseek(fd, 0, SEEK_SET);
  const long n = (long)read(fd, g_kapanis_log, sizeof g_kapanis_log - 1);
  g_kapanis_log[n > 0 ? n : 0] = 0;
  close(fd);
  unlink(yol);
  std::fputs(g_kapanis_log, stdout);
}
} // namespace

ENGINE_TEST(bridge_shutdown_report_counts_this_session_only) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  const int err0 = teng_error_count();
  // Oturum 1: bilerek BIR hata (olu id).
  teng_set_headless(100000, nullptr);
  if (!teng_init("rapor sayaci 1", kW, kH)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  (void)teng_x(987654); // KONTROL: olu id hata loglar
  kapanis_yakala();
  CHECK(teng_error_count() == err0 + 1);
  CHECK(std::strstr(g_kapanis_log, ", hata 1, uyari 0") != nullptr);
  // Oturum 2: hatasiz. Rapor 0 demeli; surec toplami degismemeli.
  teng_set_headless(100000, nullptr);
  CHECK(teng_init("rapor sayaci 2", kW, kH) == 1);
  kapanis_yakala();
  CHECK(std::strstr(g_kapanis_log, ", hata 0, uyari 0") != nullptr); // duzeltmesiz kod "hata 1" basar
  CHECK(teng_error_count() == err0 + 1);
}

// --- Tulpar yerel eklenti bildiriminin ABI kilidi (K303) ----------------------
// TulparLang eng_* cagrisini tulpar-ext.json'daki C tipleriyle DOGRUDAN
// teng_*'e indirir ve statik arsivde tip goremez. Tip uyumunu
// bridge/tulpar_abi.cpp DERLEMEDE kilitler; bu test o tabloyu baglar, yani
// bildirimdeki her sembolun arsivde TANIMLI olmasini da zorlar (yoksa
// engine_tests linklenmez). Sayi bildirimle ayni kaynaktan (SPEC).
namespace tulpar::engine::bridge {
using TulparAbiFn = void (*)(void);
extern const TulparAbiFn kTulparAbiTable[];
extern const int kTulparAbiCount;
} // namespace tulpar::engine::bridge

#define TENG_ABI(R, NAME, SYM, PARAMS)
#include "bridge/tulpar_ext_abi.inc"
#undef TENG_ABI

ENGINE_TEST(bridge_tulpar_abi_lock_links_every_manifest_symbol) {
  std::printf("    [bilgi] Tulpar eklenti bildirimi: %d fonksiyon, ABI tablosu %d\n", TENG_ABI_COUNT,
              tulpar::engine::bridge::kTulparAbiCount);
  CHECK(tulpar::engine::bridge::kTulparAbiCount == TENG_ABI_COUNT);
  int bos = 0;
  for (int i = 0; i < tulpar::engine::bridge::kTulparAbiCount; i++)
    if (!tulpar::engine::bridge::kTulparAbiTable[i]) bos++;
  CHECK(bos == 0);
}

// --- Android APK varlik suzgeci (bridge/asset_filter.hpp, 2026-10-07) ----------
// Suzgec yalniz Android'de derleniyordu ve `.mp3`/`.flac` eksikti: oyunun
// muzigi telefonda CIKARILMIYOR, masaustunde caliyordu (docs/OYUN_GERI_BILDIRIM.md
// madde 1). Kapi: ses kod cozucunun cozdugu her bicim (WAV, MP3, FLAC — audio/
// miniaudio_impl.c) ve oyunlarin kullandigi varlik turleri cikarilir; buyuk harfli
// uzanti da. KONTROL: uzantisiz ad, `.tmp`, `.tpr` (kaynak) ve uzantinin bir
// parcasi (`.mp`) cikarilMAZ — suzgec "hepsini al" diye yesil gecmesin.
ENGINE_TEST(bridge_android_asset_filter_keeps_every_decodable_audio_format) {
  using tulpar::engine::bridge::android_asset_wanted;
  const char *istenen[] = {"assets/sesler/muzik_savas.mp3", "a/b.flac", "ses_ok.wav", "MUZIK.MP3", "x.Flac",
                           "savas.sahneb", "savas.sahne", "modeller/kup.gltf", "fonts/DejaVuSans.ttf", "ikon.png",
                           // 2026-11-16: animator / STL / OBJ / MTL / ice aktarma ayari (A3/A8, M1, M2) — eksiktiler
                           "karakter.animator", "modeller/kale.stl", "kaya.OBJ", "kaya.mtl", "karakter.glb.ayar",
                           "Walking.fbx", "karakter.FBX"};   // madde 4: FBX
  const char *istenmeyen[] = {"OKUBENI", "kayit.tmp", "oyun.tpr", "x.mp", "mp3", "", "a.mp3.bak"};
  int ok = 0, red = 0;
  for (const char *n : istenen) { const bool w = android_asset_wanted(n); CHECK(w); ok += w ? 1 : 0; }
  for (const char *n : istenmeyen) { const bool w = android_asset_wanted(n); CHECK(!w); red += w ? 0 : 1; }
  CHECK(!android_asset_wanted(nullptr));
  std::printf("    [bilgi] varlik suzgeci: %d/%d istenen cikarilir, %d/%d istenmeyen elenir\n", ok,
              (int)(sizeof istenen / sizeof istenen[0]), red, (int)(sizeof istenmeyen / sizeof istenmeyen[0]));
}

// --- Android yasam dongusu komut adlari (bridge/android_lifecycle.hpp) ---------
// Geri bildirim #18: tablo yalniz Android'de derleniyordu ve 16 glue komutunun
// 12'sini biliyordu; her acilista 4-5 `android cmd ?` satiri. Kapi: 0..15 her
// komutun adi var, adlar BIRBIRINDEN farkli (kopyala-yapistir ayni adi iki
// komuta vermesin), tablo disi sayi nullptr (cagiran sayiyla basar). Sayilarin
// glue'ya esitligi Android derlemesinde static_assert (android_host.cpp).
// KONTROL: ayni olcu, eski 12 adli tabloyu (switch'in bildikleri) 4 eksikle
// kirmizi gorur — kapi "hepsi adli" demeyi gercekten ayirt ediyor.
// N1 (2026-10-23): guvenli alan = centik ile sistem cubuklarinin kenar kenar en buyugu. Sayilar
// emulatorden (Pixel 10 Pro XL 2992x1344, U3 2026-10-23: hareket cubugu alt seridin ortasinda,
// centik boslugu 0) ve P20 Pro'dan (yatay ~84 px sol centik, cubuksuz tam ekran). Cubuk yuksekligi
// 63 px (24 dp x 2.625) varsayim: cihazdaki gercek deger host'un log satirinda basilir, burada
// IDDIA edilmez — yalniz birlestirme kurali olculur.
ENGINE_TEST(bridge_android_safe_insets_merge_bars) {
  using namespace tulpar::engine::bridge;
  int32_t out[4];
  const int32_t emu_cut[4] = {0, 0, 0, 0}, emu_bar[4] = {0, 0, 0, 63};
  merge_safe_insets(emu_cut, emu_bar, true, out);
  CHECK(out[0] == 0 && out[1] == 0 && out[2] == 0 && out[3] == 63);
  const int32_t p20_cut[4] = {84, 0, 0, 0}, p20_bar[4] = {0, 0, 0, 0};
  merge_safe_insets(p20_cut, p20_bar, true, out);
  CHECK(out[0] == 84 && out[1] == 0 && out[2] == 0 && out[3] == 0);
  const int32_t iki_bar[4] = {0, 0, 0, 63};
  merge_safe_insets(p20_cut, iki_bar, true, out);
  CHECK(out[0] == 84 && out[3] == 63);
  const int32_t buyuk_cut[4] = {0, 0, 0, 90}, bozuk[4] = {-5, -1, 0, 40};
  merge_safe_insets(buyuk_cut, bozuk, true, out);
  CHECK(out[0] == 0 && out[1] == 0 && out[3] == 90);   // negatif 0; centik buyukse centik
  // KONTROL: eski kural (yalniz centik; TULPAR_ENGINE_INSET_ESKI=1) emulatorde alt boslugu 0 verir —
  // ayni olcu, hareket cubugunun karta binmesini yakalar.
  merge_safe_insets(emu_cut, emu_bar, false, out);
  CHECK(out[3] == 0);
  std::printf("    [bilgi] guvenli alan: emulator alt %d (cubuk) / eski kural %d; P20 sol 84 korunur\n", 63, out[3]);
}

ENGINE_TEST(bridge_android_lifecycle_names_every_glue_command) {
  using namespace tulpar::engine::bridge;
  int adli = 0, cift = 0;
  for (int32_t c = 0; c < kAndroidCmdCount; c++) {
    const char *a = android_cmd_name(c);
    CHECK(a && a[0]);
    if (a && a[0]) adli++;
    for (int32_t d = 0; d < c; d++)
      if (a && android_cmd_name(d) && std::strcmp(a, android_cmd_name(d)) == 0) cift++;
  }
  CHECK(cift == 0);
  CHECK(android_cmd_name(-1) == nullptr && android_cmd_name(kAndroidCmdCount) == nullptr);
  CHECK(kAndroidCmdCount == 16 && kAndroidCmdDestroy == 15 && kAndroidCmdLowMemory == 9);
  CHECK(std::strcmp(android_cmd_name(kAndroidCmdContentRectChanged), "CONTENT_RECT_CHANGED") == 0);
  // KONTROL: eski host'un switch'inin bildigi 12 komut — ayni olcu eksigi sayar.
  const int32_t eski[] = {kAndroidCmdInitWindow, kAndroidCmdTermWindow, kAndroidCmdWindowResized, kAndroidCmdGainedFocus,
                          kAndroidCmdLostFocus,  kAndroidCmdConfigChanged, kAndroidCmdStart, kAndroidCmdResume,
                          kAndroidCmdPause,      kAndroidCmdStop,          kAndroidCmdDestroy, kAndroidCmdLowMemory};
  int eski_eksik = 0;
  for (int32_t c = 0; c < kAndroidCmdCount; c++) {
    bool var = false;
    for (int32_t e : eski) var = var || e == c;
    if (!var) eski_eksik++;
  }
  CHECK(eski_eksik == 4);
  std::printf("    [bilgi] android komut adlari: %d/%d adli, %d cift; KONTROL: eski tabloda %d adsiz komut (INPUT_CHANGED, "
              "WINDOW_REDRAW_NEEDED, CONTENT_RECT_CHANGED, SAVE_STATE)\n",
              adli, (int)kAndroidCmdCount, cift, eski_eksik);
}

// --- Pencere kurulum sirasinda degisirse (Tuzaklar 8fj) --------------------------
// Belirti (bir oyun gelistiricisi, 2026-12): "oyun bir kez BOS EKRANLA acildi,
// sonraki 14 acilista tekrarlamadi". teng_init kurulumun ortasinda host'u bir
// kez yokluyor ve sonucu ATIYORDU: Android'de pencere tam o arada yeniden
// yaratildiysa (TERM_WINDOW + INIT_WINDOW) WindowChanged bir kez doner, atilinca
// bir daha gelmez — swapchain OLU pencerenin yuzeyine kurulur ve oyun oturum
// boyunca kimsenin gormedigi bir yuzeye cizer. Ayni sonucun ikinci yolu:
// VK_ERROR_SURFACE_LOST_KHR sessizce yutuluyordu.
//
// Olcu: sahte host pencereye NESIL verir, gercek Vulkan yuzeyi
// VK_EXT_headless_surface'tir; vkQueuePresentKHR sarilir ve her sunumun GUNCEL
// pencereye mi eski pencereye mi gittigi sayilir. KONTROL: olaysiz oturum.
namespace {
using tulpar::engine::bridge::BridgeHost;
using tulpar::engine::bridge::HostPoll;
struct SahtePencere {
  const HostPoll *senaryo = nullptr; // yoklama basina olay; bitince hep Run
  int senaryo_n = 0, yoklama = 0;
  int nesil = 1;                     // yasayan pencere
  int yuzey_kurma = 0, yuzey_dusur = 0; // dusur: siradaki N create_surface basarisiz
  VkSurfaceKHR yuzey[16] = {};
  int yuzey_nesil[16] = {};
  VkSwapchainKHR zincir = VK_NULL_HANDLE;
  int zincir_nesil = 0;
  int guncel = 0, bayat = 0;         // guncel / eski pencereye sunum
  int sunum_kayip = -1, alma_kayip = -1; // kacinci cagri SURFACE_LOST donsun (-1: hic)
  int sunum_n = 0, alma_n = 0;
  int alma_olu = -1;                 // acquire'i kayip donen yuzey (kacinci kurma)
  int olu_kurma = -1;                // sunumu kayip donen yuzey (kacinci kurma)
  rhi::VkApi *api = nullptr;
  PFN_vkCreateSwapchainKHR g_create = nullptr;
  PFN_vkAcquireNextImageKHR g_acquire = nullptr;
  PFN_vkQueuePresentKHR g_present = nullptr;
} g_sp;
VKAPI_ATTR VkResult VKAPI_CALL sp_create(VkDevice d, const VkSwapchainCreateInfoKHR *ci, const VkAllocationCallbacks *al, VkSwapchainKHR *out) {
  const VkResult r = g_sp.g_create(d, ci, al, out);
  if (r == VK_SUCCESS) {
    g_sp.zincir = *out;
    g_sp.zincir_nesil = 0;
    for (int i = 0; i < 16; i++) if (g_sp.yuzey[i] == ci->surface) g_sp.zincir_nesil = g_sp.yuzey_nesil[i]; // en son eslesen
  }
  return r;
}
VKAPI_ATTR VkResult VKAPI_CALL sp_acquire(VkDevice d, VkSwapchainKHR s, uint64_t t, VkSemaphore sem, VkFence f, uint32_t *i) {
  if (g_sp.alma_n++ == g_sp.alma_kayip) g_sp.alma_olu = g_sp.yuzey_kurma;
  if (g_sp.alma_olu == g_sp.yuzey_kurma) return VK_ERROR_SURFACE_LOST_KHR;
  return g_sp.g_acquire(d, s, t, sem, f, i);
}
VKAPI_ATTR VkResult VKAPI_CALL sp_present(VkQueue q, const VkPresentInfoKHR *pi) {
  if (g_sp.zincir_nesil == g_sp.nesil) g_sp.guncel++; else g_sp.bayat++;
  const VkResult r = g_sp.g_present(q, pi);
  // Kayip yuzey KALICIDIR: ayni yuzeye her sunum yine kayip doner.
  if (g_sp.sunum_n++ == g_sp.sunum_kayip) g_sp.olu_kurma = g_sp.yuzey_kurma;
  if (g_sp.olu_kurma == g_sp.yuzey_kurma) { g_sp.guncel--; g_sp.bayat++; return VK_ERROR_SURFACE_LOST_KHR; }
  return r;
}
const char *const *sp_exts(void *, uint32_t *n) {
  static const char *e[] = {"VK_KHR_surface", "VK_EXT_headless_surface"};
  *n = 2;
  return e;
}
bool sp_surface(void *, rhi::VkApi &api, VkInstance inst, VkSurfaceKHR *out) {
  g_sp.api = &api;
  if (g_sp.yuzey_dusur > 0) { g_sp.yuzey_dusur--; return false; }
  auto fn = (PFN_vkCreateHeadlessSurfaceEXT)api.vkGetInstanceProcAddr(inst, "vkCreateHeadlessSurfaceEXT");
  if (!fn || g_sp.yuzey_kurma >= 16) return false;
  VkHeadlessSurfaceCreateInfoEXT ci{};
  ci.sType = VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT;
  if (fn(inst, &ci, nullptr, out) != VK_SUCCESS) return false;
  g_sp.yuzey[g_sp.yuzey_kurma] = *out;
  g_sp.yuzey_nesil[g_sp.yuzey_kurma++] = g_sp.nesil;
  return true;
}
HostPoll sp_poll(void *, uint32_t *w, uint32_t *h) {
  // Cihaz tablosu init_device'ta dolar: kancalar ilk yoklamada (swapchain'den once) takilir.
  if (!g_sp.g_present && g_sp.api) {
    g_sp.g_create = g_sp.api->vkCreateSwapchainKHR;
    g_sp.g_acquire = g_sp.api->vkAcquireNextImageKHR;
    g_sp.g_present = g_sp.api->vkQueuePresentKHR;
    g_sp.api->vkCreateSwapchainKHR = sp_create;
    g_sp.api->vkAcquireNextImageKHR = sp_acquire;
    g_sp.api->vkQueuePresentKHR = sp_present;
  }
  const HostPoll p = g_sp.yoklama < g_sp.senaryo_n ? g_sp.senaryo[g_sp.yoklama] : HostPoll::Run;
  g_sp.yoklama++;
  if (p == HostPoll::NoWindow) return p; // Android gibi: olcu YAZILMAZ
  *w = 320; *h = 180;
  if (p == HostPoll::WindowChanged) g_sp.nesil++;
  return p;
}
bool sp_open(BridgeHost *out) {
  *out = BridgeHost{};
  out->instance_extensions = sp_exts;
  out->create_surface = sp_surface;
  out->poll = sp_poll;
  return true;
}
// Bir oturum: kur, kKare kare cagir, kapat. Donus teng_init sonucu.
constexpr int kPencereKare = 12;
int sp_oturum(const char *ad, const HostPoll *s, int n, int dusur, int alma_kayip, int sunum_kayip) {
  g_sp = SahtePencere{};
  g_sp.senaryo = s; g_sp.senaryo_n = n;
  g_sp.alma_kayip = alma_kayip; g_sp.sunum_kayip = sunum_kayip;
  tulpar::engine::bridge::bridge_host_test_open(sp_open);
  const int ok = teng_init(ad, 320, 180);
  tulpar::engine::bridge::bridge_host_test_open(nullptr);
  g_sp.yuzey_dusur = dusur;
  int surdu = 0;
  for (int i = 0; ok && i < kPencereKare && teng_running(); i++) { teng_frame_begin(); teng_frame_end(); surdu++; }
  if (ok) teng_shutdown();
  std::printf("    [bilgi] %-34s kurulum %d, %2d kare: guncel pencereye %2d sunum, ESKI pencereye %2d; yuzey kurma %d\n", ad, ok, surdu,
              g_sp.guncel, g_sp.bayat, g_sp.yuzey_kurma);
  return ok;
}
} // namespace

ENGINE_TEST(bridge_window_replaced_during_init_is_not_blank) {
  if (std::getenv("TULPAR_ENGINE_HEADLESS")) { skip("TULPAR_ENGINE_HEADLESS acik: pencere yolu kosmaz"); return; }
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  uint32_t en = 0;
  api.vkEnumerateInstanceExtensionProperties(nullptr, &en, nullptr);
  static VkExtensionProperties ep[128];
  if (en > 128) en = 128;
  api.vkEnumerateInstanceExtensionProperties(nullptr, &en, ep);
  bool var = false;
  for (uint32_t i = 0; i < en; i++) var = var || std::strcmp(ep[i].extensionName, "VK_EXT_headless_surface") == 0;
  if (!var) { skip("VK_EXT_headless_surface yok: sahte pencere kurulamaz"); return; }
  teng_log_level(1);

  // KONTROL: olaysiz acilis — her kare guncel pencereye.
  if (!sp_oturum("kontrol", nullptr, 0, 0, -1, -1)) { skip("bu surucude penceresiz yuzeye sunum kurulamadi"); return; }
  CHECK(g_sp.guncel == kPencereKare && g_sp.bayat == 0 && g_sp.yuzey_kurma == 1);

  // Pencere cihaz kurulurken yeniden yaratildi: olay teng_init'in KENDI yoklamasina duser.
  const HostPoll degisti[] = {HostPoll::WindowChanged};
  CHECK(sp_oturum("kurulumda pencere degisti", degisti, 1, 0, -1, -1) == 1);
  CHECK(g_sp.bayat == 0);
  CHECK(g_sp.guncel == kPencereKare);

  // TERM_WINDOW kurulumda, INIT_WINDOW biraz sonra.
  const HostPoll gitti_geldi[] = {HostPoll::NoWindow, HostPoll::NoWindow, HostPoll::WindowChanged};
  CHECK(sp_oturum("kurulumda pencere gitti, geldi", gitti_geldi, 3, 0, -1, -1) == 1);
  CHECK(g_sp.bayat == 0);
  CHECK(g_sp.guncel == kPencereKare);

  // Kurulum sirasinda cikis: yarim oturum kalmaz.
  const HostPoll cik[] = {HostPoll::Quit};
  CHECK(sp_oturum("kurulumda cikis", cik, 1, 0, -1, -1) == 0);

  // Yuzey kaybi (olaysiz): acquire / present SURFACE_LOST. En cok 2 kare kayip.
  CHECK(sp_oturum("acquire SURFACE_LOST (kare 3)", nullptr, 0, 0, 3, -1) == 1);
  CHECK(g_sp.yuzey_kurma == 2);
  CHECK(g_sp.guncel >= kPencereKare - 2);
  CHECK(sp_oturum("present SURFACE_LOST (kare 3)", nullptr, 0, 0, -1, 3) == 1);
  CHECK(g_sp.yuzey_kurma == 2);
  CHECK(g_sp.guncel >= kPencereKare - 2);

  // Oyun surerken pencere degisti, yuzey ilk 2 denemede kurulamadi: oyun kapanmaz, sonraki kare yeniden dener.
  const HostPoll ortada[] = {HostPoll::Run, HostPoll::Run, HostPoll::Run, HostPoll::WindowChanged};
  CHECK(sp_oturum("oyunda degisti, yuzey 2 kez dustu", ortada, 4, 2, -1, -1) == 1);
  CHECK(g_sp.bayat == 0);
  CHECK(g_sp.guncel >= kPencereKare - 3);
}

// --- Geri tusu (Geri bildirim #8) ------------------------------------------------
// Android'de geri tusu etkinligi KAPATIYORDU (savas kayboluyordu). Iki parca:
// (1) host mandali: `input keyevent KEYCODE_BACK` DOWN ile UP'i AYNI pompada
// verir — "su an basili mi" tutan bir host basisi kaybeder; mandal SAYAR.
// (2) cekirdek: eng_back_pressed tam BIR kare true, oyun sorunca host'a
// "tuket" der (cihazda: tools/android_yasam_dongusu.sh). KONTROL: ayni olay
// dizisini "kare basinda basili mi" diye ornekleyen saf okuma basisi kaybeder.
ENGINE_TEST(bridge_back_key_latch_keeps_press_released_in_same_pump) {
  using namespace tulpar::engine::bridge;
  BackKeyLatch l;
  BackKeySample smp;
  CHECK(!smp.sample(l.presses));
  // Pompa 1: DOWN + UP (adb keyevent / hizli parmak) — kare ornegi ARADA degil.
  l.on_key(true, 0);
  l.on_key(false, 0);
  const bool saf_okuma = l.down; // KONTROL: eski "basili mi" ornegi
  const bool k1 = smp.sample(l.presses);
  CHECK(k1 && smp.count == 1);
  CHECK(!saf_okuma);
  CHECK(!smp.sample(l.presses)); // sonraki kare: kenar yok
  // Basili tutma: tekrar olaylari yeni basis degil.
  l.on_key(true, 0);
  CHECK(smp.sample(l.presses) && l.down);
  l.on_key(true, 1);
  l.on_key(true, 2);
  CHECK(!smp.sample(l.presses) && l.down);
  l.on_key(false, 0);
  CHECK(!smp.sample(l.presses) && !l.down);
  // Iki basis tek pompada: BIR kenar, sayisi 2.
  l.on_key(true, 0); l.on_key(false, 0); l.on_key(true, 0); l.on_key(false, 0);
  CHECK(smp.sample(l.presses) && smp.count == 2);
  std::printf("    [bilgi] geri mandali: DOWN+UP ayni pompada -> kenar %d (saf 'basili mi' okumasi %d), tekrarlar sayilmaz, cift basis count %u\n",
              (int)k1, (int)saf_okuma, smp.count);
}

ENGINE_TEST(bridge_back_pressed_is_one_frame_edge_headless) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("geri tusu", kW, kH)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  const int e0 = teng_error_count();
  teng_frame_begin();
  CHECK(teng_back_pressed() == 0); // KONTROL: enjeksiyonsuz kare
  teng_frame_end();
  teng_back_test_press();
  teng_frame_begin();
  const int k1 = teng_back_pressed();
  const int k1b = teng_back_pressed(); // ayni kare, ikinci soru: yine true (tuketmez)
  const int esc = teng_key_pressed("ESC"); // masaustu/penceresiz: Esc tusu ayri, eslenmez
  teng_frame_end();
  teng_frame_begin();
  const int k2 = teng_back_pressed();
  teng_frame_end();
  CHECK(k1 == 1 && k1b == 1 && k2 == 0 && esc == 0);
  CHECK(teng_key_pressed("GERI") == 0 && teng_error_count() == e0); // "GERI"/"BACK" gecerli tus adi
  std::printf("    [bilgi] geri: enjekte kare %d (ikinci soru %d), sonraki kare %d, penceresizde ESC %d\n", k1, k1b, k2, esc);
  kapanis_yakala();
  CHECK(std::strstr(g_kapanis_log, "kapanis (geri tusu): 1 basis, oyuna bagli evet") != nullptr);
}

// --- Model / mesh / doku havuzu (oyun 10 sus + 30 karakter; hikaye modu 77) ------
// Kup-kure oyunu 40 model yukluyordu, hikaye modu 77 yukler (TASARIM §14); eskiden
// kopru 16, sonra 64 modelde, renderer 64 mesh'te (her iskeletsiz glTF = 3 mesh
// tutamaci: LOD0 + 2 LOD) duruyordu. Olcu (M4, 2026-10-09): 128 model (20 LOD'lu +
// 108 iskeletli = 168 mesh) yuklenir, cizilir; 65. model (eski tavanin bir fazlasi)
// gecerli tutamac alir. KONTROL: 129. model tavani gercekten asamaz — -1 doner, HATA
// sayilir ve kapanis satirindaki "tavan reddi" sayaci 1 olur (tavan sessiz degil).
ENGINE_TEST(bridge_model_pool_holds_game_characters_and_reports) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("model havuzu", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  char lod[768], skin[768];
  std::snprintf(lod, sizeof lod, "%s/lod_sphere.gltf", assets_dir());
  std::snprintf(skin, sizeof skin, "%s/skin_tube.gltf", assets_dir());
  const int e0 = teng_error_count();
  int ok = 0, son_lod = -1, son_skin = -1, m65 = -2;
  for (int i = 0; i < 128; i++) {
    const int m = teng_load_model(i < 20 ? lod : skin);
    if (m >= 0) { ok++; if (i < 20) son_lod = m; else son_skin = m; }
    if (i == 64) m65 = m;
  }
  CHECK(ok == 128 && teng_error_count() == e0);
  CHECK(m65 == 64); // eski tavanin (64) bir fazlasi artik gecerli
  // KONTROL: tavan hala tavan.
  CHECK(teng_load_model(skin) == -1);
  CHECK(teng_error_count() == e0 + 1);
  // Son yuklenenler cizilebilir: iskeletli olan klipli de klipsiz de (bind pozu).
  const int a = teng_spawn_model(son_lod, -1, 0, 0, 1.0, 0xFFFFFFFF);
  const int b = teng_spawn_model(son_skin, 1, 0, 0, 1.0, 0xFFFFFFFF);
  const int c = teng_spawn_model(son_skin, 2, 0, 0, 1.0, 0xFFFFFFFF);
  CHECK(a > 0 && b > 0 && c > 0);
  teng_set_anim(c, 0, 1.0, 1);
  teng_camera(0, 1.2, 5.0, 0.5, 1.0, 0);
  for (int k = 0; k < 3; k++) { teng_frame_begin(); teng_frame_end(); }
  CHECK(teng_error_count() == e0 + 1);
  std::printf("    [bilgi] model havuzu: %d model yuklendi (20 LOD'lu, 108 iskeletli), 65. -> %d, 129. -> -1 (+1 hata)\n", ok, m65);
  kapanis_yakala();
  const char *r = std::strstr(g_kapanis_log, "kapanis (kaynak havuzu): model 128/128, mesh ");
  CHECK(r != nullptr);
  if (r) {
    unsigned mesh = 0, mesh_max = 0;
    std::sscanf(r, "kapanis (kaynak havuzu): model 128/128, mesh %u/%u", &mesh, &mesh_max);
    std::printf("    [bilgi] kapanis raporu: mesh %u/%u (eski tavan 64)\n", mesh, mesh_max);
    CHECK(mesh > 128 && mesh <= mesh_max);
  }
  const char *bed = std::strstr(g_kapanis_log, "kapanis (model bedeli): yuva ");
  CHECK(bed != nullptr);
  if (bed) {
    unsigned yuva_b = 0, tavan = 0, yuva_kb = 0, arena_kb = 0, basina = 0, red = 99;
    std::sscanf(bed, "kapanis (model bedeli): yuva %u B x %u = %u KB sabit, arena %u KB toplam (model basina ~%u KB), tavan reddi %u",
                &yuva_b, &tavan, &yuva_kb, &arena_kb, &basina, &red);
    std::printf("    [bilgi] model bedeli: yuva %u B (x%u = %u KB), arena %u KB (model basina ~%u KB), red %u\n", yuva_b, tavan, yuva_kb, arena_kb, basina, red);
    CHECK(tavan == 128 && red == 1 && arena_kb > 0);
  }
}

// --- Arka planda ses (Geri bildirim #9) -------------------------------------------
// Android'de ana ekrana donunce oyunun AAudio akisi `state:started` kaliyordu.
// Cekirdek host'un arka plan durumunu kare basinda gorur ve ses cihazini
// DURDURUR, donuste SURDURUR. Penceresizde host yok: teng_debug_app_pause taklit
// eder (cihazda: tools/android_yasam_dongusu.sh `dumpsys audio`). Olcu: mixer
// callback sayaci (NULL arka uc). KONTROL: on plandayken ayni bekleme sayaci artirir.
ENGINE_TEST(bridge_app_pause_stops_and_resumes_audio_headless) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  setenv("TULPAR_ENGINE_AUDIO_NULL", "1", 1);
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("arka plan", kW, kH)) { unsetenv("TULPAR_ENGINE_AUDIO_NULL"); skip("Vulkan cihazi/kurulum yok"); return; }
  const int e0 = teng_error_count();
  CHECK(teng_audio_open(0, 0) == 1);
  const int ton = teng_audio_tone(440, 0.5);
  CHECK(ton >= 0 && teng_audio_play(ton, 0.2, 1) > 0);
  auto kare = [] { teng_frame_begin(); teng_frame_end(); };
  kare();
  platform::thread_sleep_us(100000);
  const long long c0 = teng_debug_audio_callbacks();
  platform::thread_sleep_us(100000);
  const long long c1 = teng_debug_audio_callbacks(); // KONTROL: on planda artar
  CHECK(teng_app_paused() == 0);
  teng_debug_app_pause(1);
  kare(); // gecis kare basinda
  const int p1 = teng_app_paused();
  const long long c2 = teng_debug_audio_callbacks();
  platform::thread_sleep_us(150000);
  kare();
  const long long c3 = teng_debug_audio_callbacks(); // arka planda sabit
  CHECK(teng_audio_play(ton, 0.2, 0) > 0);           // ses cagrilari arka planda da gecerli (hata degil)
  teng_debug_app_pause(0);
  kare();
  const int p2 = teng_app_paused();
  platform::thread_sleep_us(150000);
  const long long c4 = teng_debug_audio_callbacks();
  std::printf("    [bilgi] arka plan: on planda +%lld callback / 100 ms, arka planda +%lld / 150 ms, donuste +%lld / 150 ms; paused %d -> %d\n",
              c1 - c0, c3 - c2, c4 - c3, p1, p2);
  CHECK(c1 > c0 && c3 == c2 && c4 > c3);
  CHECK(p1 == 1 && p2 == 0 && teng_error_count() == e0 && teng_low_memory_count() == 0);
  kapanis_yakala();
  unsetenv("TULPAR_ENGINE_AUDIO_NULL");
  CHECK(std::strstr(g_kapanis_log, "kapanis (yasam dongusu): 1 kez arka plan, ses 1 kez durduruldu") != nullptr);
}

// --- Mono kaynak mono klip (M2, 2026-10-09) ---------------------------------------
// Eskiden her klip karistiricinin kanal sayisina (stereo) acilirdi: mono SFX
// arenada iki kat yer tutuyordu. Olcu: mono WAV -> klip 1 kanal, arena payi stereo
// WAV'in yarisi; NULL arka uçta ayni genlikli mono ve stereo klip AYNI tepeyi verir
// (karistirici mono ornegi iki kanala yazar). KONTROL: stereo WAV hala 2 kanal.
ENGINE_TEST(bridge_mono_wav_stays_mono_clip_same_peak) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  setenv("TULPAR_ENGINE_AUDIO_NULL", "1", 1);
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("mono klip", kW, kH)) { unsetenv("TULPAR_ENGINE_AUDIO_NULL"); skip("Vulkan cihazi/kurulum yok"); return; }
  const int e0 = teng_error_count();
  CHECK(teng_audio_open(0, 0) == 1);
  char dir[512], mono[600], stereo[600];
  CHECK(tmp_mkdir(dir, sizeof dir, "mono_klip"));
  std::snprintf(mono, sizeof mono, "%s/mono.wav", dir);
  std::snprintf(stereo, sizeof stereo, "%s/stereo.wav", dir);
  CHECK(wav_yaz(mono, 1, 48000, 48000, 0.5f, 440.0f));
  CHECK(wav_yaz(stereo, 2, 48000, 48000, 0.5f, 440.0f));
  const long long a0 = teng_debug_sys_arena_used();
  const int km = teng_audio_load(mono);
  const long long a1 = teng_debug_sys_arena_used();
  const int ks = teng_audio_load(stereo);
  const long long a2 = teng_debug_sys_arena_used();
  CHECK(km >= 0 && ks >= 0);
  CHECK(teng_debug_clip_channels(km) == 1);
  CHECK(teng_debug_clip_channels(ks) == 2); // KONTROL
  const long long pm = a1 - a0, ps = a2 - a1;
  CHECK(pm > 0 && ps > 0 && pm * 2 <= ps + 64);
  auto tepe_olc = [](int klip) {
    const int v = teng_audio_play(klip, 0.8, 1);
    platform::thread_sleep_us(120000);
    double m = 0;
    for (int k = 0; k < 6; k++) { const double p = teng_audio_peak(); if (p > m) m = p; platform::thread_sleep_us(20000); }
    teng_audio_stop(v);
    platform::thread_sleep_us(80000);
    return m;
  };
  const double tm = tepe_olc(km), ts = tepe_olc(ks);
  std::printf("    [bilgi] mono klip: kanal %d / stereo %d, arena %lld / %lld B, tepe %.4f / %.4f\n", teng_debug_clip_channels(km),
              teng_debug_clip_channels(ks), pm, ps, tm, ts);
  CHECK(tm > 0.3 && std::fabs(tm - ts) < 0.002);
  CHECK(teng_error_count() == e0);
  teng_audio_close();
  teng_shutdown();
  unsetenv("TULPAR_ENGINE_AUDIO_NULL");
  std::remove(mono); std::remove(stereo); rmdir(dir);
}

// --- Sahne malzeme havuzu bolum gecisinde buyumez (Tuzaklar 8dc, 2026-10-09) -----------
// Renderer'da malzeme silme yok; her yukleme cizim kaydi basina yeni malzeme kurunca
// kup-kure savas sahnesi (~96 malzeme) 4 gecisle 512'lik havuzu doldurdu ve sonraki
// sahnenin varliklari SESSIZCE cizilmedi (M5 olcumu). Olcu: ayni sahne 8 kez yukle/
// bosalt -> kapanista malzeme sayisi = 1 yuklemeninki; "sahne malzemesi" satiri ilk
// yuklemede N kurar, sonra 7N yeniden kullanir. KONTROL: N > 0 (sahne gercekten malzeme
// istiyor) ve tek yuklemeli oturumun malzemesi de ayni sayida (olcu birikimi goruyor).
static unsigned malzeme_say(const char *log) {
  const char *r = std::strstr(log, "kapanis (kaynak havuzu): model ");
  if (!r) return 0;
  const char *m = std::strstr(r, "malzeme ");
  unsigned n = 0;
  if (m) std::sscanf(m, "malzeme %u", &n);
  return n;
}
ENGINE_TEST(bridge_scene_reload_reuses_materials) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  static SystemArena arena;
  if (arena.capacity() == 0) arena.reserve(64u << 20, "malzeme_havuzu_test");
  char dir[512], src[600], blob[600];
  CHECK(tmp_mkdir(dir, sizeof dir, "malzeme_havuzu"));
  std::snprintf(src, sizeof src, "%s/ilkel.sahne", dir);
  std::snprintf(blob, sizeof blob, "%s/ilkel.sahneb", dir);
  // 40 ilkel varlik (kup-kure savas sahnesinin bicimi: model kaynak -1 + ilkel).
  FILE *f = std::fopen(src, "w");
  CHECK(f != nullptr);
  if (!f) return;
  std::fprintf(f, "tulpar-sahne 1\nisik-yon 0.45 1 0.35\nisik-ortam 0.14 0.15 0.19\nisik-gunes 0.9\n");
  for (int i = 0; i < 40; i++)
    std::fprintf(f, "nesne \"k%d\"\n  konum %d 0.5 0\n  donus 0 0 0\n  olcek 0.8 0.8 0.8\n  model kaynak -1 0.%d 0.5 0.4\n  ilkel %d\nson\n", i,
                 i - 20, 1 + i % 9, i % 2 ? 10 : 11);
  std::fclose(f);
  static content::SceneDesc desc;
  content::SceneError serr{};
  arena.reset();
  if (!content::scene_load(arena, src, &desc, &serr) || !content::scene_blob_save(arena, desc, blob, &serr)) {
    std::printf("    [bilgi] sahne: %s\n", serr.msg);
    CHECK(false);
    return;
  }
  unsigned tek = 0, sekiz = 0, kur = 0, yeniden = 0;
  for (int tur = 0; tur < 2; tur++) {
    teng_log_level(1);
    teng_set_headless(100000, nullptr);
    if (!teng_init("malzeme havuzu", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); std::remove(blob); return; }
    const int e0 = teng_error_count();
    const int n = tur == 0 ? 1 : 8;
    for (int k = 0; k < n; k++) {
      CHECK(teng_scene_load(blob) == 1);
      teng_frame_begin(); teng_frame_end();
      CHECK(teng_scene_unload() == 1);
    }
    CHECK(teng_error_count() == e0);
    kapanis_yakala();
    if (tur == 0) tek = malzeme_say(g_kapanis_log);
    else {
      sekiz = malzeme_say(g_kapanis_log);
      const char *r = std::strstr(g_kapanis_log, "kapanis (sahne malzemesi): ");
      if (r) std::sscanf(r, "kapanis (sahne malzemesi): %u kuruldu, %u yeniden", &kur, &yeniden);
    }
  }
  std::printf("    [bilgi] sahne malzemesi: 1 yukleme %u malzeme, 8 yukleme %u (kurulan %u, yeniden %u; havuzsuz 8 yukleme %u olurdu)\n", tek, sekiz,
              kur, yeniden, tek + 7 * kur);
  CHECK(kur == 40 && tek > kur);             // KONTROL: sahne her cizime malzeme istiyor
  CHECK(sekiz == tek && yeniden == 7 * kur); // 8 gecis havuzu buyutmez
  std::remove(src); std::remove(blob); rmdir(dir);
}

// --- Klip tavani 128 + tek sesin seviyesi (M3, 2026-10-09) ------------------------
// Hikaye modu ~88 klip yukler; 32'lik tavan 33. klipte -1 veriyordu. Calan sesin
// seviyesi kopruye acildi (Mixer::set_gain, blok boyunca rampali): NULL arka uçta
// gain 0.5 tepeyi yarilar. KONTROL: gain 1.0'a geri donunce tepe eski degerine
// doner (olcu seviye degisimini goruyor); 129. klip hala -1 + HATA.
ENGINE_TEST(bridge_clip_pool_128_and_voice_gain_halves_peak) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  setenv("TULPAR_ENGINE_AUDIO_NULL", "1", 1);
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("klip havuzu", kW, kH)) { unsetenv("TULPAR_ENGINE_AUDIO_NULL"); skip("Vulkan cihazi/kurulum yok"); return; }
  const int e0 = teng_error_count();
  CHECK(teng_audio_open(0, 0) == 1);
  int ok = 0, k33 = -2, ilk = -1;
  for (int i = 0; i < 128; i++) {
    const int k = teng_audio_tone(200.0 + i, 0.25);
    if (k >= 0) ok++;
    if (i == 0) ilk = k;
    if (i == 32) k33 = k;
  }
  CHECK(ok == 128 && k33 == 32 && teng_error_count() == e0);
  CHECK(teng_audio_tone(999.0, 0.25) == -1); // KONTROL: tavan hala tavan
  CHECK(teng_error_count() == e0 + 1);
  auto tepe = [] {
    double m = 0;
    for (int k = 0; k < 6; k++) { const double p = teng_audio_peak(); if (p > m) m = p; platform::thread_sleep_us(20000); }
    return m;
  };
  const int v = teng_audio_play(ilk, 1.0, 1);
  CHECK(v > 0);
  platform::thread_sleep_us(120000);
  const double t1 = tepe();
  teng_audio_gain(v, 0.5);
  platform::thread_sleep_us(80000);
  const double t05 = tepe();
  teng_audio_gain(v, 1.0);
  platform::thread_sleep_us(80000);
  const double t1b = tepe();
  teng_audio_stop(v);
  std::printf("    [bilgi] klip havuzu %d/128 (33. -> %d), tepe gain 1.0 %.4f, 0.5 %.4f, geri 1.0 %.4f\n", ok, k33, t1, t05, t1b);
  CHECK(t1 > 0.3 && std::fabs(t05 - 0.5 * t1) < 0.01 && std::fabs(t1b - t1) < 0.01);
  CHECK(teng_error_count() == e0 + 1);
  teng_audio_close();
  teng_shutdown();
  unsetenv("TULPAR_ENGINE_AUDIO_NULL");
}

// --- Muzik yuvasi sayisi/suresi init secenegi (karar 12, 2026-10-26) -----------------
// 2 x 64 s sabit yuva her ses acilisinda arenadan ~23 MB (s16 stereo 48 kHz) aliyordu,
// muzik yuvasi kullanmayan oyunda da. teng_music_slots(sayi, saniye) ses acilmadan once:
// 0 -> tampon hic alinmaz; 1 x 10 s -> ~1.8 MB. Uc ayri oturum (her teng_init taze arena):
// arena farki secenekle OLCULUR (POZITIF KONTROL: varsayilan oturum > 20 MB alir — farki
// olcen yol gercekten tamponu goruyor). RSS farki basilir: dokunulmayan arena sayfasi
// RSS'e girmez (iddia edilmez, olculur). Ret yollari: ses acikken ve aralik disinda HATA.
static long long muzik_oturumu(int sayi, int saniye, int *rss_fark) {
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("muzik secenegi", kW, kH)) return -1;
  if (sayi >= 0) CHECK(teng_music_slots(sayi, saniye) == 1);
  const long long a0 = teng_debug_sys_arena_used();
  const int r0 = teng_rss_kb();
  CHECK(teng_audio_open(0, 0) == 1);
  const long long a1 = teng_debug_sys_arena_used();
  *rss_fark = teng_rss_kb() - r0;
  return a1 - a0;
}
ENGINE_TEST(bridge_music_slots_option_sizes_buffers_before_audio_open) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  setenv("TULPAR_ENGINE_AUDIO_NULL", "1", 1);
  int rss_a = 0, rss_b = 0, rss_c = 0;
  // A: yuva yok
  const long long da = muzik_oturumu(0, 64, &rss_a);
  if (da < 0) { unsetenv("TULPAR_ENGINE_AUDIO_NULL"); skip("Vulkan cihazi/kurulum yok"); return; }
  int e0 = teng_error_count();
  CHECK(teng_music_slot_clip(0) == -1 && teng_error_count() == e0 + 1);
  teng_audio_close();
  teng_shutdown();
  // B: varsayilan (2 x 64 s)
  const long long db = muzik_oturumu(-1, 0, &rss_b);
  CHECK(db >= 0);
  teng_audio_close();
  teng_shutdown();
  // C: 1 x 10 s; 2. yuva yok, 11 s parca reddedilir, ses acikken secenek HATA
  const long long dc = muzik_oturumu(1, 10, &rss_c);
  CHECK(dc >= 0);
  e0 = teng_error_count();
  CHECK(teng_music_slots(2, 64) == 0 && teng_error_count() == e0 + 1);
  CHECK(teng_music_slot_clip(1) == -1 && teng_error_count() == e0 + 2);
  char dir[512], kisa[600], uzun[600];
  CHECK(tmp_mkdir(dir, sizeof dir, "muzik_secenek"));
  std::snprintf(kisa, sizeof kisa, "%s/kisa.wav", dir);
  std::snprintf(uzun, sizeof uzun, "%s/uzun.wav", dir);
  CHECK(wav_yaz(kisa, 2, 96000, 48000, 0.5f, 440.0f));      // 2 s
  CHECK(wav_yaz(uzun, 2, 11 * 48000, 48000, 0.5f, 440.0f)); // 11 s > 10 s
  CHECK(teng_music_slot_load(0, kisa) == 2000);
  CHECK(teng_music_slot_load(0, uzun) == -2);
  teng_audio_close();
  teng_shutdown();
  // Aralik disi (taze oturum, ses kapali)
  teng_set_headless(100000, nullptr);
  if (teng_init("muzik secenegi ret", kW, kH)) {
    const int e1 = teng_error_count();
    CHECK(teng_music_slots(3, 64) == 0 && teng_music_slots(1, 0) == 0 && teng_music_slots(1, 601) == 0);
    CHECK(teng_error_count() == e1 + 3);
    teng_shutdown();
  }
  unsetenv("TULPAR_ENGINE_AUDIO_NULL");
  std::remove(kisa); std::remove(uzun); rmdir(dir);
  std::printf("    [bilgi] muzik yuvasi secenegi: arena 0 yuva %lld B, 2 x 64 s %lld B, 1 x 10 s %lld B; RSS %+d / %+d / %+d KB\n", da, db, dc, rss_a,
              rss_b, rss_c);
  CHECK(db - da > 20ll * 1024 * 1024);                        // POZITIF KONTROL: varsayilan tamponu aliyor
  CHECK(da < 64 * 1024);                                      // 0 yuva: tampon yok
  CHECK(dc - da > 1500000 && dc - da < 2500000);              // 10 s x 48 kHz x 2 kanal x 2 B = 1.92 MB
}

// --- Muzik yuvalari (M3b, 2026-10-09) ---------------------------------------------
// Her dongu muzigi kendi klibi olunca arena parca basina buyuyordu (geri verilmez).
// Iki sabit yuva x 64 s: ayni yuvaya art arda farkli parcalar -> arena BUYUMEZ, yuvanin
// klip tutamaci sabit, sure ms doner. YARIS: yuva CALARKEN 20 kez yeniden yuklenir
// (yukleme calani durdurur, karistiricinin bir callback'ini bekler, sonra yazar);
// hata 0, zaman asimi 0, her yuklemeden sonra calinan parca yeni parcadir (tepe
// genligi parcaya gore). KONTROL: 65 s'lik parca -2 ile reddedilir, HATA ve kapanis
// satirinda "uzun red" sayilir; yuklenmemis yuva calinamaz (HATA).
ENGINE_TEST(bridge_music_slot_reuses_buffer_and_rejects_long_track) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  setenv("TULPAR_ENGINE_AUDIO_NULL", "1", 1);
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("muzik yuvasi", kW, kH)) { unsetenv("TULPAR_ENGINE_AUDIO_NULL"); skip("Vulkan cihazi/kurulum yok"); return; }
  const int e0 = teng_error_count();
  CHECK(teng_audio_open(0, 0) == 1);
  char dir[512], a[600], bb[600], uzun[600];
  CHECK(tmp_mkdir(dir, sizeof dir, "muzik_yuvasi"));
  std::snprintf(a, sizeof a, "%s/a.wav", dir);
  std::snprintf(bb, sizeof bb, "%s/b.wav", dir);
  std::snprintf(uzun, sizeof uzun, "%s/uzun.wav", dir);
  CHECK(wav_yaz(a, 2, 96000, 48000, 0.6f, 440.0f));    // 2 s, tepe 0.6
  CHECK(wav_yaz(bb, 2, 144000, 48000, 0.3f, 660.0f));  // 3 s, tepe 0.3
  CHECK(wav_yaz(uzun, 2, 65 * 48000, 48000, 0.2f, 330.0f));
  const int k0 = teng_music_slot_clip(0);
  CHECK(k0 >= 0);
  // KONTROL: bos yuva calinamaz.
  CHECK(teng_audio_play(k0, 1.0, 1) == 0);
  CHECK(teng_error_count() == e0 + 1);
  const long long ar0 = teng_debug_sys_arena_used();
  CHECK(teng_music_slot_load(0, a) == 2000);
  const long long ar1 = teng_debug_sys_arena_used();
  CHECK(teng_music_slot_load(0, bb) == 3000);
  const long long ar2 = teng_debug_sys_arena_used();
  CHECK(ar1 == ar0 && ar2 == ar0 && teng_music_slot_clip(0) == k0);
  auto tepe = [] {
    double m = 0;
    for (int k = 0; k < 5; k++) { const double p = teng_audio_peak(); if (p > m) m = p; platform::thread_sleep_us(15000); }
    return m;
  };
  const int rss0 = teng_rss_kb();
  int yanlis = 0;
  double ta = 0, tb = 0;
  for (int t = 0; t < 20; t++) {
    const bool cift = (t % 2) == 0;
    const int v = teng_audio_play(k0, 1.0, 1);
    CHECK(v > 0);
    platform::thread_sleep_us(40000);
    const double p = tepe();
    // calan parca: cift turda en son yuklenen b (0.3), tek turda a (0.6)
    const double bek = cift ? 0.3 : 0.6;
    if (std::fabs(p - bek) > 0.02) yanlis++;
    if (cift) tb = p; else ta = p;
    CHECK(teng_music_slot_load(0, cift ? a : bb) > 0); // CALARKEN yeniden yukle
  }
  const int rss1 = teng_rss_kb();
  std::printf("    [bilgi] muzik yuvasi: arena %lld -> %lld -> %lld B, 20 calarken yukleme: yanlis parca %d, tepe a %.3f b %.3f, RSS %+d KB\n", ar0, ar1, ar2,
              yanlis, ta, tb, rss1 - rss0);
  CHECK(yanlis == 0);
  CHECK(rss1 - rss0 < 4096);
  CHECK(teng_error_count() == e0 + 1);
  // KONTROL: 64 s'den uzun parca reddedilir ve sayilir; yuva BOS kalir (eski parca degil).
  CHECK(teng_music_slot_load(1, uzun) == -2);
  CHECK(teng_error_count() == e0 + 2);
  teng_audio_stop_all();
  teng_audio_close();
  kapanis_yakala();
  unsetenv("TULPAR_ENGINE_AUDIO_NULL");
  const char *r = std::strstr(g_kapanis_log, "kapanis (muzik yuvasi): 2 yuva x 64 s");
  CHECK(r != nullptr);
  if (r) {
    unsigned mb = 0, y0 = 0, y1 = 0, r0 = 9, r1 = 9, b0 = 0, b1 = 0, za = 9;
    // S16 yuva (yayin adimi 3): 2 x 64 s x 48 kHz x 2 kanal x 2 B = 23 MB (f32'de 46 MB).
    std::sscanf(r, "kapanis (muzik yuvasi): 2 yuva x 64 s (%u MB s16), yukleme %u/%u, uzun red %u/%u, bekleme %u/%u (zaman asimi %u)", &mb, &y0, &y1, &r0, &r1, &b0, &b1, &za);
    std::printf("    [bilgi] kapanis: %u MB, yukleme %u/%u, red %u/%u, bekleme %u/%u, zaman asimi %u\n", mb, y0, y1, r0, r1, b0, b1, za);
    CHECK(mb == 23 && y0 == 22 && y1 == 0 && r0 == 0 && r1 == 1 && b0 == 20 && za == 0);
  }
  std::remove(a); std::remove(bb); std::remove(uzun); rmdir(dir);
}

// --- Arayuz resmi (M1, 2026-10-09) -----------------------------------------------
// PNG -> sRGB doku -> HUD dortgeni. Bilinen 4x4 PNG (sol yari A, sag yari B) 160x160
// px cizilir; ayni A rengiyle cizilen DUZ DIKDORTGEN ayni tonda cikmali (ui.frag tepe
// rengini sRGB'den dogrusala cevirir; doku sRGB bicimde degilse resim kayar: UNORM
// doku A=(200,100,50)'yi ~(229,168,123) cizerdi (hesap: 200/255 dogrusal sayilip
// sRGB'ye kodlanir) — tuzak adayi, burada pikselle olculur). KONTROLLER: resimsiz karede ayni piksel A
// degil; yanlis uv (yalniz sag yari) sol bolgeye B getirir; 33. resim -1 + HATA, ayni
// yol ayni tutamac; kare disi cizim HATA.
static void ekran_al(const char *ad, uint8_t *px, uint32_t *w, uint32_t *h) {
  char shot[512];
  tmp_template(shot, sizeof shot, ad);
  const int fd = mkstemp(shot);
  if (fd >= 0) close(fd);
  *w = 0; *h = 0;
  if (teng_screenshot(shot) != 1 || read_ppm(shot, px, kW * kH, w, h) != kW * kH) { *w = 0; *h = 0; }
  std::remove(shot);
}
ENGINE_TEST(bridge_ui_image_draws_srgb_png_like_rect) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("arayuz resmi", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  const int e0 = teng_error_count();
  char dir[512], yol[600], yol2[600];
  CHECK(tmp_mkdir(dir, sizeof dir, "arayuz_resmi"));
  std::snprintf(yol, sizeof yol, "%s/a.png", dir);
  uint8_t rgba[4 * 4 * 4];
  for (int y = 0; y < 4; y++)
    for (int x = 0; x < 4; x++) {
      uint8_t *p = rgba + (y * 4 + x) * 4;
      if (x < 2) { p[0] = 200; p[1] = 100; p[2] = 50; } else { p[0] = 40; p[1] = 180; p[2] = 90; }
      p[3] = 255;
    }
  CHECK(png_yaz(yol, 4, 4, rgba));
  const int r = teng_image_load(yol);
  CHECK(r >= 0 && teng_image_w(r) == 4 && teng_image_h(r) == 4);
  CHECK(teng_image_load(yol) == r); // ayni yol ayni tutamac
  static uint8_t px[kW * kH * 3];
  uint32_t w = 0, h = 0;
  auto at = [&](int x, int y) { return px + ((size_t)y * kW + x) * 3; };
  auto yakin = [](const uint8_t *a, const uint8_t *b, int tol) { return std::abs(a[0] - b[0]) <= tol && std::abs(a[1] - b[1]) <= tol && std::abs(a[2] - b[2]) <= tol; };
  // 1) KONTROL: resimsiz kare (yalniz A renkli dikdortgen).
  teng_frame_begin();
  teng_rect(200, 10, 100, 80, 0xC86432FF);
  teng_frame_end();
  ekran_al("resim_yok", px, &w, &h);
  CHECK(w == kW);
  uint8_t bos[3] = {at(60, 50)[0], at(60, 50)[1], at(60, 50)[2]};
  // 2) Resim + ayni dikdortgen.
  teng_frame_begin();
  teng_image(r, 10, 10, 160, 160, 0xFFFFFFFF);
  teng_rect(200, 10, 100, 80, 0xC86432FF);
  teng_frame_end();
  ekran_al("resim_var", px, &w, &h);
  uint8_t sol[3] = {at(60, 50)[0], at(60, 50)[1], at(60, 50)[2]};
  uint8_t sag[3] = {at(140, 50)[0], at(140, 50)[1], at(140, 50)[2]};
  uint8_t dik[3] = {at(250, 50)[0], at(250, 50)[1], at(250, 50)[2]};
  // 3) KONTROL: yanlis uv (yalniz sag yari) -> sol bolge B olur.
  teng_frame_begin();
  teng_image_uv(r, 10, 10, 160, 160, 0.5, 0.0, 1.0, 1.0, 0xFFFFFFFF);
  teng_frame_end();
  ekran_al("resim_uv", px, &w, &h);
  uint8_t uv_sol[3] = {at(60, 50)[0], at(60, 50)[1], at(60, 50)[2]};
  std::printf("    [bilgi] resim: sol %u,%u,%u (dikdortgen %u,%u,%u), sag %u,%u,%u, resimsiz %u,%u,%u, yanlis uv sol %u,%u,%u\n", sol[0], sol[1], sol[2], dik[0], dik[1],
              dik[2], sag[0], sag[1], sag[2], bos[0], bos[1], bos[2], uv_sol[0], uv_sol[1], uv_sol[2]);
  CHECK(yakin(sol, dik, 2));            // sRGB: resim ile ayni renkli dikdortgen ayni ton
  CHECK(std::abs((int)dik[0] - 200) <= 2 && std::abs((int)dik[1] - 100) <= 2 && std::abs((int)dik[2] - 50) <= 2);
  CHECK(yakin(sag, uv_sol, 2) && !yakin(sol, uv_sol, 20)); // KONTROL: uv olcuyor
  CHECK(!yakin(sol, bos, 20));          // KONTROL: resimsiz kare farkli
  CHECK(std::abs((int)sag[1] - 180) <= 2);
  CHECK(teng_error_count() == e0);
  // 4) KONTROL: tavan (96; WoE 2026-11-08'e kadar 32) + kare disi cizim.
  const int kTavan = 96;
  int ok = 1;
  for (int i = 1; i < kTavan; i++) {
    std::snprintf(yol2, sizeof yol2, "%s/k%d.png", dir, i);
    if (png_yaz(yol2, 4, 4, rgba) && teng_image_load(yol2) >= 0) ok++;
  }
  std::snprintf(yol2, sizeof yol2, "%s/k%d.png", dir, kTavan);
  CHECK(png_yaz(yol2, 4, 4, rgba));
  CHECK(ok == kTavan && teng_image_load(yol2) == -1);
  teng_image(r, 0, 0, 10, 10, 0xFFFFFFFF); // kare disi
  CHECK(teng_error_count() == e0 + 2);
  kapanis_yakala();
  char beklenen[128];
  std::snprintf(beklenen, sizeof beklenen, "kapanis (resim): %d/%d resim, 2 cizim (2 opak yoldan), tavan reddi 1", kTavan, kTavan);
  CHECK(std::strstr(g_kapanis_log, beklenen) != nullptr);
  for (int i = 1; i <= kTavan; i++) { std::snprintf(yol2, sizeof yol2, "%s/k%d.png", dir, i); std::remove(yol2); }
  std::remove(yol); rmdir(dir);
}

// --- 9 dilim + atlas hucresi (F6, 2026-11-02) ----------------------------------------------
// Iddia: teng_image_nine, oyunun eski 9 ayri teng_image_uv cagrisiyla PIKSEL PIKSEL ayni kareyi
// cizer; teng_image_cell elle hesaplanan UV ile ayni. Pozitif kontroller: farkli kaynak kenari ve
// komsu hucre FARKLI kare verir (karsilastirma bir sey olcuyor). Hata yollari sayilir.
// --- Arayuz alfa titretmesi (teng_image_dither, E1c 2026-11-04) -----------------------------------------
// Belirti: acilis isiltisi (384 px radyal alfa, 670 px'e buyutulmus, alfa 0.13) koyu zeminde halka cizdi;
// penceresiz olcumde R kanali 4'er kod atliyordu (8 bitlik nicemleme dogrusal 1/255 adimlarinda gorundu).
// Kapi: 256 px'lik yatay alfa rampasinin ilk ceyregi (0..63) koyu zemine alfa 33 ile 300 px genislikte cizilir. Satirdaki
// ayni-deger kosularinin EN UZUNU olculur: titretmesiz uzun duz bantlar (kontrol), titretmeli kisa.
// Ayrica: titretme ACILMAMIS resim bayt bayt ayni (varsayilan degismedi), titretmenin ortalama tonu
// kaydirmadigi (satir ortalamasi farki < 0.5 kod) ve resmin disina dokunmadigi.
namespace {
int en_uzun_kosu(const uint8_t *px, uint32_t y, uint32_t x0, uint32_t x1) {
  int best = 0, n = 0, prev = -1;
  for (uint32_t x = x0; x < x1; x++) {
    const int v = px[(y * kW + x) * 3];
    if (v == prev) n++;
    else { if (n > best) best = n; n = 1; prev = v; }
  }
  return n > best ? n : best;
}
double satir_ort(const uint8_t *px, uint32_t y0, uint32_t y1, uint32_t x0, uint32_t x1) {
  double s = 0;
  for (uint32_t y = y0; y < y1; y++)
    for (uint32_t x = x0; x < x1; x++) s += px[(y * kW + x) * 3];
  return s / (double)((y1 - y0) * (x1 - x0));
}
} // namespace

ENGINE_TEST(bridge_ui_image_dither_breaks_bands_default_unchanged) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("titretme", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  const int e0 = teng_error_count();
  char dir[512], yol[600];
  CHECK(tmp_mkdir(dir, sizeof dir, "titretme"));
  std::snprintf(yol, sizeof yol, "%s/rampa.png", dir);
  static uint8_t rgba[256 * 4 * 4];
  for (int y = 0; y < 4; y++)
    for (int x = 0; x < 256; x++) {
      uint8_t *q = rgba + (y * 256 + x) * 4;
      q[0] = q[1] = q[2] = 255;
      q[3] = (uint8_t)x;
    }
  CHECK(png_yaz(yol, 256, 4, rgba));
  const int r = teng_image_load(yol);
  CHECK(r >= 0);
  static uint8_t a0[kW * kH * 3], a1[kW * kH * 3], a2[kW * kH * 3];
  uint32_t w = 0, h = 0;
  auto ciz = [&](const char *ad, uint8_t *out) {
    teng_frame_begin();
    teng_rect(0, 0, kW, kH, 0x1E2A4CFF);
    teng_image_uv(r, 10, 40, 300, 100, 0.0, 0.0, 0.25, 1.0, 0xFFBA5C21); // rampanin ilk ceyregi x alfa 33 (isilti kenari gibi)
    teng_frame_end();
    ekran_al(ad, out, &w, &h);
  };
  ciz("titretme_yok", a0);
  ciz("titretme_yok2", a2);
  CHECK(teng_image_dither(r, 1) == 1);
  ciz("titretme_var", a1);
  CHECK(teng_image_dither(r, 0) == 1);
  ciz("titretme_kapali", a2);
  const bool varsayilan_ayni = std::memcmp(a0, a2, sizeof a0) == 0;
  const int k0 = en_uzun_kosu(a0, 90, 12, 308), k1 = en_uzun_kosu(a1, 90, 12, 308);
  const double m0 = satir_ort(a0, 50, 130, 12, 308), m1 = satir_ort(a1, 50, 130, 12, 308);
  // resmin disi (zemin) dokunulmamis
  bool bos_ayni = true;
  for (uint32_t y = 0; y < kH; y++)
    for (uint32_t x : {2u, 5u, 314u, 318u})
      if (a1[(y * kW + x) * 3] != a0[(y * kW + x) * 3]) bos_ayni = false;
  std::printf("    [bilgi] titretme: en uzun duz kosu titretmesiz %d px, titretmeli %d px | ortalama R %.3f -> %.3f | "
              "varsayilan bayt bayt ayni %d | resim disi ayni %d\n", k0, k1, m0, m1, varsayilan_ayni ? 1 : 0, bos_ayni ? 1 : 0);
  CHECK(k0 >= 12);              // KONTROL: titretmesiz rampa bant ciziyor (olcum bunu goruyor)
  CHECK(k1 * 2 <= k0);          // titretme bantlari en az yariya boler
  CHECK(m1 - m0 < 0.5 && m0 - m1 < 0.5);
  CHECK(varsayilan_ayni && bos_ayni);
  CHECK(teng_error_count() == e0);
  teng_shutdown();
}

ENGINE_TEST(bridge_ui_image_nine_and_cell_match_manual_uv) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("dokuz dilim", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  const int e0 = teng_error_count();
  char dir[512], yol[600];
  CHECK(tmp_mkdir(dir, sizeof dir, "dokuz_dilim"));
  std::snprintf(yol, sizeof yol, "%s/atlas.png", dir);
  static uint8_t rgba[32 * 32 * 4];
  for (int y = 0; y < 32; y++)
    for (int x = 0; x < 32; x++) {
      uint8_t *p = rgba + (y * 32 + x) * 4;
      p[0] = (uint8_t)(x * 8); p[1] = (uint8_t)(y * 8); p[2] = (uint8_t)(((x / 4) ^ (y / 4)) & 1 ? 220 : 30); p[3] = 255;
    }
  CHECK(png_yaz(yol, 32, 32, rgba));
  const int r = teng_image_load(yol);
  CHECK(r >= 0);
  static uint8_t a[kW * kH * 3], bb[kW * kH * 3];
  uint32_t w = 0, h = 0;
  auto ayni = [&](const uint8_t *p, const uint8_t *q) { return std::memcmp(p, q, (size_t)kW * kH * 3) == 0; };
  // Oyunun eski yolu (Kupler ile Kureler arayuz.tpr k_cerceve) — ayni formul, 9 cagri.
  auto elle = [&](double x, double y, double ww, double hh, double u0, double v0, double u1, double v1, double ks, double c) {
    if (c * 2 > ww) c = ww * 0.5;
    if (c * 2 > hh) c = hh * 0.5;
    const double du = ks / 32.0, dv = ks / 32.0;
    const double ub = u0 + du, uc = u1 - du, vb = v0 + dv, vc = v1 - dv;
    const double x1 = x + c, x2 = x + ww - c, y1 = y + c, y2 = y + hh - c, mw = x2 - x1, mh = y2 - y1;
    teng_image_uv(r, x, y, c, c, u0, v0, ub, vb, 0xFFFFFFFF);
    teng_image_uv(r, x2, y, c, c, uc, v0, u1, vb, 0xFFFFFFFF);
    teng_image_uv(r, x, y2, c, c, u0, vc, ub, v1, 0xFFFFFFFF);
    teng_image_uv(r, x2, y2, c, c, uc, vc, u1, v1, 0xFFFFFFFF);
    if (mw > 0.5) { teng_image_uv(r, x1, y, mw, c, ub, v0, uc, vb, 0xFFFFFFFF); teng_image_uv(r, x1, y2, mw, c, ub, vc, uc, v1, 0xFFFFFFFF); }
    if (mh > 0.5) { teng_image_uv(r, x, y1, c, mh, u0, vb, ub, vc, 0xFFFFFFFF); teng_image_uv(r, x2, y1, c, mh, uc, vb, u1, vc, 0xFFFFFFFF); }
    if (mw > 0.5 && mh > 0.5) teng_image_uv(r, x1, y1, mw, mh, ub, vb, uc, vc, 0xFFFFFFFF);
  };
  // 1) 9 dilim: genis panel + kose kutuya sigmayan dar panel.
  teng_frame_begin();
  teng_image_nine(r, 10, 10, 200, 90, 0.0, 0.0, 0.5, 0.5, 4, 24, 0xFFFFFFFF);
  teng_image_nine(r, 230, 10, 30, 140, 0.5, 0.0, 1.0, 0.5, 4, 24, 0xFFFFFFFF);
  teng_frame_end();
  ekran_al("dokuz", a, &w, &h);
  CHECK(w == kW);
  teng_frame_begin();
  elle(10, 10, 200, 90, 0.0, 0.0, 0.5, 0.5, 4, 24);
  elle(230, 10, 30, 140, 0.5, 0.0, 1.0, 0.5, 4, 24);
  teng_frame_end();
  ekran_al("dokuz_elle", bb, &w, &h);
  const bool dokuz_ayni = ayni(a, bb);
  // KONTROL: kaynak kenari 4 -> 6 farkli kare vermeli.
  teng_frame_begin();
  teng_image_nine(r, 10, 10, 200, 90, 0.0, 0.0, 0.5, 0.5, 6, 24, 0xFFFFFFFF);
  teng_image_nine(r, 230, 10, 30, 140, 0.5, 0.0, 1.0, 0.5, 4, 24, 0xFFFFFFFF);
  teng_frame_end();
  ekran_al("dokuz_kontrol", bb, &w, &h);
  const bool dokuz_kontrol_farkli = !ayni(a, bb);
  // 2) Atlas: 16x16 hucre, 2 piksel ic bosluk -> 4 hucre.
  CHECK(teng_image_grid(r, 16, 16, 2) == 4);
  teng_frame_begin();
  teng_image_cell(r, 3, 20, 120, 64, 64, 0xFFFFFFFF);
  teng_frame_end();
  ekran_al("hucre", a, &w, &h);
  teng_frame_begin();
  teng_image_uv(r, 20, 120, 64, 64, 18.0 / 32, 18.0 / 32, 30.0 / 32, 30.0 / 32, 0xFFFFFFFF);
  teng_frame_end();
  ekran_al("hucre_elle", bb, &w, &h);
  const bool hucre_ayni = ayni(a, bb);
  teng_frame_begin();
  teng_image_cell(r, 2, 20, 120, 64, 64, 0xFFFFFFFF); // KONTROL: komsu hucre
  teng_frame_end();
  ekran_al("hucre_kontrol", bb, &w, &h);
  const bool hucre_kontrol_farkli = !ayni(a, bb);
  std::printf("    [bilgi] 9 dilim elle ile ayni %d (kontrol farkli %d), hucre elle ile ayni %d (kontrol farkli %d)\n", dokuz_ayni, dokuz_kontrol_farkli, hucre_ayni,
              hucre_kontrol_farkli);
  CHECK(dokuz_ayni && dokuz_kontrol_farkli && hucre_ayni && hucre_kontrol_farkli);
  CHECK(teng_error_count() == e0);
  // 3) Hata yollari: gecersiz izgara, disarida numara, izgarasiz resim — her biri HATA, cizim yok.
  CHECK(teng_image_grid(r, 0, 16, 0) == 0);
  CHECK(teng_image_grid(r, 16, 16, 8) == 0);
  teng_frame_begin();
  teng_image_cell(r, 4, 0, 0, 10, 10, 0xFFFFFFFF);
  teng_frame_end();
  CHECK(teng_error_count() == e0 + 3);
  kapanis_yakala();
  CHECK(std::strstr(g_kapanis_log, "9 dilim 4 cagri, atlas hucresi 2 cagri") != nullptr);
  std::remove(yol); rmdir(dir);
}

// --- Girdi kilidi (F6, 2026-11-02) ---------------------------------------------------------
// (1) Oyun eng_ui_begin'i cagirmadigi karelerde (acilis, kilitli ekran) basilan parmak, kilit
// acilinca "yeni basis" sayilmaz, birakisi altindaki dugmeyi TIKLAMAZ. KONTROL: her kare
// orneklenen ayni basis tiklar. (2) click_once: ayni karede ekran degisip yeni ekranin dugmesi
// ayni yere cizilince ayni tiklama ikinciye gitmez. KONTROL: kapaliyken iki dugme de tiklar (#29).
ENGINE_TEST(bridge_ui_input_lock_stale_press_and_click_once) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("girdi kilidi", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  const int e0 = teng_error_count();
  auto kare = [&](bool ui, const char *ad) -> int {
    teng_frame_begin();
    int t = 0;
    if (ui) { teng_ui_begin(); t = teng_ui_button(ad, 40, 40, 100, 60); teng_ui_end(); }
    teng_frame_end();
    return t;
  };
  // (1) gorulmeyen basis
  kare(true, "A");
  teng_debug_touch(1, 80, 60, 1);
  kare(false, "A"); kare(false, "A");          // kilitli: ui ornenmiyor
  const int k1 = kare(true, "A");             // kilit acildi, parmak hala basili
  teng_debug_touch(1, 80, 60, 0);
  const int k2 = kare(true, "A");             // birakis
  const int bayat = teng_ui_ignored(0);
  // KONTROL: her kare orneklenen basis tiklar
  kare(true, "A");
  teng_debug_touch(1, 80, 60, 1);
  const int c1 = kare(true, "A");
  teng_debug_touch(1, 80, 60, 0);
  const int c2 = kare(true, "A");
  // (2) click_once
  auto iki = [&](int once, int *a, int *b) {
    teng_ui_test_click(80, 60);
    teng_frame_begin();
    teng_ui_begin();
    teng_ui_click_once(once);
    *a = teng_ui_button("Eski ekran", 40, 40, 100, 60);
    *b = teng_ui_button("Yeni ekran", 40, 40, 100, 60); // ayni karede yeni ekranin dugmesi
    teng_ui_end();
    teng_frame_end();
  };
  int oa = 0, ob = 0, ka = 0, kb = 0;
  iki(1, &oa, &ob);
  const int engel = teng_ui_ignored(1);
  iki(0, &ka, &kb);
  std::printf("    [bilgi] gorulmeyen basis: acilinca %d birakista %d (bayat %d); KONTROL orneklenen basis %d+%d; click_once %d/%d (engel %d), KONTROL kapali %d/%d\n", k1, k2,
              bayat, c1, c2, oa, ob, engel, ka, kb);
  CHECK(k1 == 0 && k2 == 0 && bayat == 1);
  CHECK(c1 == 0 && c2 == 1);       // KONTROL: ayni dugme normal basista tikliyor
  CHECK(oa == 1 && ob == 0 && engel == 1);
  CHECK(ka == 1 && kb == 1);       // KONTROL: eski davranis (#29) — iki dugme de tikliyor
  CHECK(teng_error_count() == e0);
  kapanis_yakala();
  CHECK(std::strstr(g_kapanis_log, "gorulmeyen basis 1 (tiklamadi), click_once engeli 1") != nullptr);
}

// --- Parmak kimligi (M6, 2026-10-09) ------------------------------------------------
// teng_touch_x/y(i) sikistirilmis dizinle okur: bir parmak kalkinca obur parmaklarin
// dizini KAYAR. Kimlik kopruye acildi. Olcu: enjekte iki parmak (kimlik 7 sol, 9 sag),
// 7 kalkinca kalan parmak dizin 0'a kayar ama kimligi 9 kalir, konumu sagdaki.
// KONTROL: kalkmadan once dizin 1 = 9 (kayma gercekten oldu); parmak yoksa -1.
ENGINE_TEST(bridge_touch_id_survives_index_shift) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("parmak kimligi", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  const int e0 = teng_error_count();
  teng_frame_begin(); teng_frame_end();
  const int yok = teng_touch_id(0);
  teng_debug_touch(7, 40, 100, 1);
  teng_debug_touch(9, 280, 100, 1);
  teng_frame_begin();
  const int n2 = teng_touch_count(), i0 = teng_touch_id(0), i1 = teng_touch_id(1);
  const double x1 = teng_touch_x(1);
  teng_frame_end();
  teng_debug_touch(7, 0, 0, 0);
  teng_frame_begin();
  const int n1 = teng_touch_count(), j0 = teng_touch_id(0), j1 = teng_touch_id(1);
  const double xj = teng_touch_x(0);
  teng_frame_end();
  std::printf("    [bilgi] parmak: once n %d kimlik [%d,%d] x1 %.0f; 7 kalkinca n %d kimlik [%d,%d] x0 %.0f; parmaksiz %d\n", n2, i0, i1, x1, n1, j0, j1, xj, yok);
  CHECK(yok == -1);
  CHECK(n2 == 2 && i0 == 7 && i1 == 9 && x1 == 280.0);   // KONTROL: kayma oncesi dizin 1 = 9
  CHECK(n1 == 1 && j0 == 9 && j1 == -1 && xj == 280.0);  // dizin kaydi, kimlik kaldi
  CHECK(teng_error_count() == e0);
  teng_shutdown();
}

// --- Guvenli alan (Geri bildirim #17) ---------------------------------------------
// Telefonda pencere centige uzaninca (TulparLang [android] cutout = "short_edges")
// HUD centigin altina girmesin diye oyun kenar bosluklarini okur. Host degeri
// kare basinda alinir; penceresizde host yok, teng_debug_safe_insets taklit eder
// (cihazda: tools/android_yasam_dongusu.sh "guvenli alan" satiri). KONTROL:
// taklitsiz ve masaustu/penceresiz 0 — "hep 81" donen bir yol da yesil olmasin.
ENGINE_TEST(bridge_safe_insets_follow_host_each_frame_headless) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("guvenli alan", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  auto kare = [] { teng_frame_begin(); teng_frame_end(); };
  kare();
  const int s0 = teng_safe_inset_left() + teng_safe_inset_top() + teng_safe_inset_right() + teng_safe_inset_bottom();
  teng_debug_safe_insets(81, 0, 0, 12);
  const int once = teng_safe_inset_left(); // kare basindan once degismez
  kare();
  const int l = teng_safe_inset_left(), t = teng_safe_inset_top(), r = teng_safe_inset_right(), b = teng_safe_inset_bottom();
  teng_debug_safe_insets(0, 0, 81, 0); // yon degisti: centik saga gecti
  kare();
  const int r2 = teng_safe_inset_right(), l2 = teng_safe_inset_left();
  teng_debug_safe_insets(-1, -1, -1, -1); // taklit kapali: penceresizde 0
  kare();
  const int s3 = teng_safe_inset_left() + teng_safe_inset_right() + teng_safe_inset_bottom();
  std::printf("    [bilgi] guvenli alan: baslangic %d, taklit (81,0,0,12) -> (%d,%d,%d,%d), yon (0,0,81,0) -> sol %d sag %d, kapali %d\n", s0, l, t, r,
              b, l2, r2, s3);
  CHECK(s0 == 0 && once == 0);
  CHECK(l == 81 && t == 0 && r == 0 && b == 12);
  CHECK(l2 == 0 && r2 == 81 && s3 == 0);
  teng_shutdown();
}

// --- Geri bildirim #10: fizik duraklatma + zaman olcegi ------------------------
// Oyunun duraklat menusunde mermiler ucmaya devam ediyordu: teng_frame_end fizigi
// her kare adimliyordu ve kopruden durdurmanin yolu yoktu. Olcu (uc oturum, ayni
// surecte, her biri sifirdan): A = 40 kare + 25 kare DURAKLI + 60 kare; B = 100
// kare duraklamasiz. Duraklatma birikimi DONDURUR (sim::FixedStep), yani A'nin
// son durumu B'ninkiyle BIT-TAM ayni olmali; duraklik boyunca govde KIPIRDAMAZ,
// temas/tetik olayi gelmez, sim adimi sayaci artmaz. KONTROL: govde gercekten
// hareket ediyor (B'de kare 40 ile 100 arasi fark var) -- yoksa "ayni" bir sey
// soylemezdi. Zaman olcegi 0.5: 100 karede 50 sim adimi ve son durum 50 karelik
// olceksiz kosuyla bit-tam ayni (olcek girdiye uygulanir, adima degil).
namespace {
struct FizikIz {
  double x, y, z, vy;
  int tick;
};
// Bir oturum: zemine dusup yuvarlanan kure + yuksekten dusen kutu. `once` kare
// sonra `durakli` kare duraklatilir (negatifse KONTROL: duraklatmadan sayilir).
FizikIz fizik_oturumu(const char *ad, int once, int durakli, int sonra, double olcek, int *durakli_hareket, int *durakli_olay,
                      int *durakli_tick) {
  FizikIz iz{};
  teng_set_headless(100000, nullptr);
  if (!teng_init(ad, kW, kH)) return iz;
  teng_spawn_ground(20, 0xffffffff);
  const int top = teng_spawn_sphere(0.3, 6.0, 0.1, 0.4, 1, 0xff0000ff);
  const int kutu = teng_spawn_box(-0.5, 9.2, 0.0, 0.3, 0.3, 0.3, 1, 0x00ff00ff); // ~kare 81 de zemine: duraklik penceresinde
  teng_set_velocity(top, 1.5, 0, 0.25);
  if (olcek != 1.0) teng_time_scale(olcek);
  run_frames(once);
  if (durakli != 0) {
    // durakli < 0: KONTROL kosusu — ayni pencere DURAKLATMADAN sayilir.
    const bool gercek = durakli > 0;
    if (durakli < 0) durakli = -durakli;
    if (gercek) teng_physics_pause(1);
    CHECK(teng_physics_paused() == (gercek ? 1 : 0));
    const double x0 = teng_x(top), y0 = teng_y(top), k0 = teng_y(kutu);
    const int t0 = teng_sim_tick();
    int olay = 0;
    for (int i = 0; i < durakli; i++) {
      run_frames(1);
      olay += teng_collision_count();
    }
    *durakli_hareket = (teng_x(top) != x0 || teng_y(top) != y0 || teng_y(kutu) != k0) ? 1 : 0;
    *durakli_olay = olay;
    *durakli_tick = teng_sim_tick() - t0;
    teng_physics_pause(0);
    CHECK(teng_physics_paused() == 0);
  }
  run_frames(sonra);
  iz.x = teng_x(top);
  iz.y = teng_y(top);
  iz.z = teng_z(kutu);
  iz.vy = teng_vy(top);
  iz.tick = teng_sim_tick();
  teng_shutdown();
  return iz;
}
} // namespace

ENGINE_TEST(bridge_physics_pause_freezes_and_resumes_deterministically) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("fizik duraklatma sondasi", kW, kH)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  teng_shutdown();
  int hareket = -1, olay = -1, dtick = -1, h2 = 0, o2 = 0, t2 = 0;
  // Kare 70'te top zeminde yuvarlaniyor, kutu ~kare 81'de zemine carpar:
  // duraklik penceresi (70..95) yeni temasin OLDUGU yerde (olay 0 bir sey soylesin).
  int kh = 0, ko = 0, kt = 0;
  const FizikIz a = fizik_oturumu("durakli", 70, 25, 30, 1.0, &hareket, &olay, &dtick);
  const FizikIz k = fizik_oturumu("kontrol", 70, -25, 5, 1.0, &kh, &ko, &kt); // ayni pencere, duraklatmadan
  const FizikIz b = fizik_oturumu("duz", 100, 0, 0, 1.0, &h2, &o2, &t2);
  std::printf("    [bilgi] duraklatma: A (70+25 durakli+30) top (%.6f %.6f) tick %d | B (100) top (%.6f %.6f) tick %d | "
              "pencerede hareket/olay/tick: durakli %d/%d/%d, KONTROL %d/%d/%d\n", a.x, a.y, a.tick, b.x, b.y, b.tick, hareket, olay, dtick, kh,
              ko, kt);
  CHECK(hareket == 0 && olay == 0 && dtick == 0);
  CHECK(kh == 1 && ko > 0 && kt == 25); // KONTROL: ayni pencerede govde hareket eder, temas olayi gelir
  CHECK(a.tick == b.tick && a.tick > 0);
  CHECK(a.x == b.x && a.y == b.y && a.z == b.z && a.vy == b.vy); // BIT-TAM: duraklatma sonucu degistirmez
  CHECK(k.x == b.x && k.y == b.y);                              // kontrol kosusu da ayni 100 adim
  // Zaman olcegi: 0.5 ile 100 kare = 50 adim, 50 olceksiz kareyle bit-tam ayni.
  const FizikIz y = fizik_oturumu("yarim", 100, 0, 0, 0.5, &h2, &o2, &t2);
  const FizikIz d50 = fizik_oturumu("duz50", 50, 0, 0, 1.0, &h2, &o2, &t2);
  std::printf("    [bilgi] zaman olcegi 0.5: 100 kare -> tick %d, top (%.6f %.6f) | olceksiz 50 kare tick %d (%.6f %.6f)\n", y.tick, y.x, y.y,
              d50.tick, d50.x, d50.y);
  CHECK(y.tick == d50.tick && y.tick >= 49 && y.tick <= 50);
  CHECK(y.x == d50.x && y.y == d50.y && y.vy == d50.vy);
}

// --- Elle sim adimi (teng_physics_steps, N2b 2026-10-23) ------------------------
// Ag 1v1 kilit adimi: oyun hibrit sim'i fizikten okuyor (TASARIM §10.6), fizik kare suresiyle adimlaniyordu;
// iki cihazin kare sureleri farkli oldugundan "k tik, k fizik adimi" gruplamasi farkli olur ve sim ayrisir.
// Kapi: elle kipte kare basina DUZENSIZ kuyruk (0,3,1,0,2 ...; toplam 100) + anlamsiz zaman olcegi (0.25)
// tam 100 adim atar ve son durum 100 olceksiz kareyle BIT-TAM ayni; duraklatma kuyrugu dondurur; normal
// kipe donus kare suresine geri gecer. POZITIF KONTROL: ayni kuyruk ve olcek elle kip KAPALIYKEN 100 adim
// VERMEZ (olcek 0.25 -> ~25), yani esitlik elle kipin isi.
namespace {
FizikIz elle_oturum(const char *ad, bool elle, int *durakli_tick) {
  FizikIz iz{};
  teng_set_headless(100000, nullptr);
  if (!teng_init(ad, kW, kH)) return iz;
  teng_spawn_ground(20, 0xffffffff);
  const int top = teng_spawn_sphere(0.3, 6.0, 0.1, 0.4, 1, 0xff0000ff);
  const int kutu = teng_spawn_box(-0.5, 9.2, 0.0, 0.3, 0.3, 0.3, 1, 0x00ff00ff);
  teng_set_velocity(top, 1.5, 0, 0.25);
  teng_time_scale(0.25);
  static const int kDesen[5] = {0, 3, 1, 0, 2};
  int verilen = 0, kare = 0;
  while (verilen < 100) {
    int n = kDesen[kare % 5];
    if (verilen + n > 100) n = 100 - verilen;
    if (elle) teng_physics_steps(n);
    verilen += n;
    kare++;
    run_frames(1);
    if (elle && kare == 7) { // duraklatma: kuyruk durur, devamda atilir
      teng_physics_pause(1);
      teng_physics_steps(2);
      verilen += 2;
      const int t0 = teng_sim_tick();
      run_frames(3);
      *durakli_tick = teng_sim_tick() - t0;
      teng_physics_pause(0);
    }
  }
  run_frames(1); // son kuyruk (duraklatmada birikenler dahil) burada atilmis olur
  iz.x = teng_x(top);
  iz.y = teng_y(top);
  iz.z = teng_z(kutu);
  iz.vy = teng_vy(top);
  iz.tick = teng_sim_tick();
  if (elle) {
    CHECK(teng_physics_manual() == 1);
    teng_physics_steps(-1); // normal kipe donus: olcek 0.25 ile 8 kare = 2 adim
    CHECK(teng_physics_manual() == 0);
    const int t0 = teng_sim_tick();
    run_frames(8);
    iz.vy = teng_sim_tick() - t0 == 2 ? iz.vy : -999.0;
  }
  teng_shutdown();
  return iz;
}
} // namespace

ENGINE_TEST(bridge_physics_manual_steps_exact_count_independent_of_dt) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("elle adim sondasi", kW, kH)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  teng_shutdown();
  int dt_elle = -1, dt_k = -1, a = 0, b = 0;
  const FizikIz e = elle_oturum("elle", true, &dt_elle);
  const FizikIz k = elle_oturum("kontrol", false, &dt_k);
  const FizikIz d = fizik_oturumu("duz100", 100, 0, 0, 1.0, &a, &b, &a);
  std::printf("    [bilgi] elle adim: elle tick %d top (%.6f %.6f) durakli tick %d | olceksiz 100 kare tick %d (%.6f %.6f) | "
              "KONTROL (elle kapali, olcek 0.25) tick %d\n", e.tick, e.x, e.y, dt_elle, d.tick, d.x, d.y, k.tick);
  CHECK(e.tick == 100 && d.tick == 100);                       // 98 desen + 2 duraklatmada kuyruga giren
  CHECK(dt_elle == 0);                                         // duraklatma kuyrugu dondurur
  CHECK(e.x == d.x && e.y == d.y && e.z == d.z && e.vy == d.vy); // BIT-TAM + normal kipe donus 2 adim (vy -999 degil)
  CHECK(k.tick != 100 && k.tick < 60);                         // POZITIF KONTROL: elle kip olmadan kare suresi * 0.25
}

// --- Tek biriktirici (teng_sim_fixed, F6 2026-11-04) ----------------------------
// Tuzaklar 8dj'nin tek oyunculu yuzu: oyun tik'leri kendi biriktiricisiyle, fizik FixedStep'le (float
// saniye) ilerliyordu; kare basina "k tik, k' fizik adimi" k != k' olabiliyordu. Kapi: her karede oyun
// zaman olcegini degistirir (1, 0.35 agir cekim, 3 hizli, duraklatma), SONRA teng_sim_ticks sorar;
// (a) kare basina fizik adimi == o karenin tik sayisi, (b) karede ikinci cagri ayni deger, (c) dizi
// sim::TickClock'a karenin GUNCEL olcegiyle verilen diziyle ayni (tembel hesap), (d) elle kip kazanir,
// (e) kapaliyken teng_sim_ticks HATA + 0. POZITIF KONTROL: ayni dizi kare BASINDAKI (onceki) olcekle
// hesaplansaydi toplam farkli olurdu — esitlik tembel hesabin isi; ve tek biriktirici kapaliyken
// (FixedStep) kare basina fizik adimi tik dizisinden en az bir karede sapar.
namespace {
double sabit_olcek(int f) { return f < 40 ? 1.0 : f < 80 ? 0.35 : f < 120 ? 3.0 : 2.0; }
} // namespace

ENGINE_TEST(bridge_sim_fixed_game_ticks_equal_physics_steps) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("tek biriktirici", kW, kH)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  teng_spawn_ground(20, 0xffffffff);
  teng_spawn_sphere(0.3, 3.0, 0.1, 0.4, 1, 0xff0000ff);
  const int h0 = teng_error_count();
  CHECK(teng_sim_ticks() == 0); // (e) kapali
  CHECK(teng_error_count() == h0 + 1);
  CHECK(teng_sim_fixed(60, 4) == 1);
  sim::TickClock ref, eski;
  uint64_t top = 0, top_eski = 0;
  int kare_fark = 0, ikinci_fark = 0, ref_fark = 0;
  double onceki = 1.0;
  for (int f = 0; f < 160; f++) {
    teng_frame_begin();
    const double s = sabit_olcek(f);
    const bool durak = f >= 140 && f < 150;
    teng_time_scale(s);
    teng_physics_pause(durak ? 1 : 0);
    const int n = teng_sim_ticks();
    if (teng_sim_ticks() != n) ikinci_fark++;
    if ((uint32_t)n != ref.advance((double)(1.0f / 60.0f), s, durak)) ref_fark++;
    top_eski += eski.advance((double)(1.0f / 60.0f), onceki, durak);
    onceki = s;
    const int t0 = teng_sim_tick();
    teng_frame_end();
    if (teng_sim_tick() - t0 != n) kare_fark++;
    top += (uint64_t)n;
  }
  // (d) elle kip kazanir: 3 elle adim, tik sorgusu 0
  teng_physics_steps(3);
  teng_frame_begin();
  const int elle_n = teng_sim_ticks();
  const int t1 = teng_sim_tick();
  teng_frame_end();
  const int elle_adim = teng_sim_tick() - t1;
  teng_physics_steps(-1);
  std::printf("    [bilgi] tek biriktirici: 160 kare %llu tik (kare basina fark %d, ikinci cagri fark %d, TickClock fark %d) | "
              "elle kip: tik %d adim %d | KONTROL kare basi olcegiyle %llu tik\n",
              (unsigned long long)top, kare_fark, ikinci_fark, ref_fark, elle_n, elle_adim, (unsigned long long)top_eski);
  CHECK(kare_fark == 0 && ikinci_fark == 0 && ref_fark == 0);
  CHECK(top == 40 + 14 + 120 + 60); // 40x1, 40x0.35=14, 40x3, 40x2 (10 karesi durakli)
  CHECK(elle_n == 0 && elle_adim == 3);
  CHECK(top_eski != top); // POZITIF KONTROL: olcek kare basinda okunsaydi tutmazdi
  teng_shutdown();

  // POZITIF KONTROL: tek biriktirici kapali (FixedStep) — ayni olcek dizisinde kare basina fizik adimi
  // TickClock dizisinden sapar (iki biriktirici)
  teng_set_headless(100000, nullptr);
  if (!teng_init("tek biriktirici kontrol", kW, kH)) { CHECK(false); return; }
  teng_spawn_ground(20, 0xffffffff);
  sim::TickClock ref2;
  int fs_fark = 0;
  for (int f = 0; f < 160; f++) {
    teng_frame_begin();
    const double s = sabit_olcek(f);
    teng_time_scale(s);
    const uint32_t n = ref2.advance((double)(1.0f / 60.0f), s, false);
    const int t0 = teng_sim_tick();
    teng_frame_end();
    if ((uint32_t)(teng_sim_tick() - t0) != n) fs_fark++;
  }
  teng_shutdown();
  std::printf("    [bilgi] KONTROL (FixedStep): kare basina fizik adimi tik dizisinden farkli %d kare\n", fs_fark);
  CHECK(fs_fark > 0);
}

// --- Ic cozunurluk olcegi (teng_render_scale, 2026-10-07) ---------------------
// Renderer'in dinamik cozunurlugu (set_render_scale) koprude yoktu; ilk gercek
// oyun (Kupler ile Kurelerin Savasi) P20 Pro / Mali-G72'de 2159x1080'de bos
// sahnede bile 60 fps tutamadi: parlama acik 43.8 fps, kapali 55.6 fps;
// parlama acik + olcek 0.7 ile 59.6 fps (docs/OYUN_GERI_BILDIRIM.md madde 2).
// Kapi: (1) olcek ic hedefin KULLANILAN alt-dikdortgenini kucultur ve sahne
// yine tam kareye cizilir (olcekli kare bos kareden belirgin farkli, tam
// cozunurluklu kareden de farkli — yani gercekten ayri bir yol kostu);
// (2) aralik disi deger HATA sayar ve olcegi degistirmez, 0.5'in alti
// kenetlenir; (3) POZITIF KONTROL: parlama KAPALI kurulumda olcek 1.0 doner,
// UYARI sayar ve kare bayt bayt degismez (sessiz "dusurdum" yok).
namespace {
alignas(16) uint8_t g_olcek_bos[kW * kH * 3];
alignas(16) uint8_t g_olcek_tam[kW * kH * 3];
alignas(16) uint8_t g_olcek_yarim[kW * kH * 3];
bool olcek_sahnesi(const char *yol_bos, const char *yol_tam, const char *yol_yarim, double olcek, double *uygulanan) {
  teng_set_headless(100000, nullptr);
  if (!teng_init("olcek", kW, kH)) return false;
  teng_camera(0, 4, 10, 0, 0.5, 0);
  run_frames(2);
  CHECK(teng_screenshot(yol_bos) == 1);
  CHECK(teng_spawn_ground(8.0, 0xCED4DAFF) > 0);
  CHECK(teng_spawn_box(0, 1.0, 0, 0.6, 0.6, 0.6, 0, 0xE63946FF) > 0);
  CHECK(teng_spawn_sphere(-2.0, 1.0, 1.0, 0.7, 0, 0x2A9D8FFF) > 0);
  run_frames(3);
  CHECK(teng_screenshot(yol_tam) == 1);
  *uygulanan = teng_render_scale(olcek);
  run_frames(3);
  CHECK(teng_screenshot(yol_yarim) == 1);
  return true;
}
} // namespace

ENGINE_TEST(bridge_render_scale_draws_scene_smaller_and_reports_when_unavailable) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  char yb[512], yt[512], yy[512];
  tmp_template(yb, sizeof yb, "olcek_bos");
  tmp_template(yt, sizeof yt, "olcek_tam");
  tmp_template(yy, sizeof yy, "olcek_yarim");
  char *yollar[3] = {yb, yt, yy};
  for (int i = 0; i < 3; i++) { const int fd = mkstemp(yollar[i]); if (fd >= 0) close(fd); }
  teng_log_level(1);
  // (1) parlama acik: ic hedef var.
  teng_bloom(1, 1.0, 0.6);
  double uyg = -1.0;
  if (!olcek_sahnesi(yb, yt, yy, 0.5, &uyg)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  const bool sanal = test::gpu_is_virtual(teng_gpu_name());
  CHECK(teng_bloom_on() == 1);
  CHECK(uyg == 0.5);
  const int hata0 = teng_error_count();
  CHECK(teng_render_scale(1.5) == 0.5); // aralik disi: HATA, olcek degismez
  CHECK(teng_render_scale(0.0) == 0.5);
  CHECK(teng_error_count() == hata0 + 2);
  CHECK(teng_render_scale(0.2) == 0.5); // 0.5'e kenetlenir, hata degil
  CHECK(teng_error_count() == hata0 + 2);
  teng_shutdown();
  uint32_t w = 0, h = 0;
  const uint32_t nb = read_ppm(yb, g_olcek_bos, kW * kH, &w, &h);
  const uint32_t nt = read_ppm(yt, g_olcek_tam, kW * kH, &w, &h);
  const uint32_t ny = read_ppm(yy, g_olcek_yarim, kW * kH, &w, &h);
  CHECK(nb == kW * kH && nt == kW * kH && ny == kW * kH);
  uint32_t yarim_bos = 0, yarim_tam = 0;
  if (nb == kW * kH && nt == kW * kH && ny == kW * kH) {
    yarim_bos = diff_px(g_olcek_yarim, g_olcek_bos, ny);
    yarim_tam = diff_px(g_olcek_yarim, g_olcek_tam, ny);
  }
  // (3) pozitif kontrol: parlama KAPALI -> olcek uygulanamaz, gorunur.
  teng_bloom(0, 1.0, 0.0);
  double uyg2 = -1.0;
  const int uyari0 = teng_warning_count();
  CHECK(olcek_sahnesi(yb, yt, yy, 0.5, &uyg2));
  CHECK(teng_bloom_on() == 0);
  CHECK(uyg2 == 1.0);
  CHECK(teng_warning_count() == uyari0 + 1);
  teng_shutdown();
  const uint32_t nt2 = read_ppm(yt, g_olcek_tam, kW * kH, &w, &h);
  const uint32_t ny2 = read_ppm(yy, g_olcek_yarim, kW * kH, &w, &h);
  CHECK(nt2 == kW * kH && ny2 == kW * kH);
  const uint32_t kapali_fark = (nt2 == kW * kH && ny2 == kW * kH) ? diff_px(g_olcek_yarim, g_olcek_tam, ny2) : 9999u;
  for (int i = 0; i < 3; i++) std::remove(yollar[i]);
  std::printf("    [bilgi] olcek 0.5 (parlama acik): olcekli-bos %u px, olcekli-tam %u px; parlama kapali: olcek %.2f, kare farki %u px\n",
              yarim_bos, yarim_tam, uyg2, kapali_fark);
  if (sanal) { skip("sanal GPU (Apple Paravirtual, CI macOS): olcek PIKSEL blogu gercek cihazda olculur"); return; }
  CHECK(yarim_bos > 500);  // sahne olcekli yolda da cizildi
  CHECK(yarim_tam > 0);    // ve gercekten ayri (dusuk cozunurluklu) bir kare
  CHECK(kapali_fark == 0); // ic hedef yoksa kare degismez
}

// --- Grafik ayari: golge ac/kapa (yayin adimi 3, 2026-10-13) ----------------------
// Oyunun "Grafik: Dusuk" kademesi golgeyi kapatir (Mali'de golge haritasi gecisi).
// Olcu: zemin + kutu + yuksekten gunes (yon isiga dogru); golge ACIK ve KAPALI karenin farki > 200 px
// (kutunun golgesi kayboldu); yeniden ACINCA kare ilk kareyle BIT BIT ayni (durum
// tam geri gelir — bu ayni zamanda farkin gurultu olmadiginin kontrolu: ayni sahne
// iki kez 0 px fark veriyor). Hata ve uyari sayaci degismez. Olculdu 2026-10-13 RTX 5080:
// acik-kapali 641 px, geri 0 px. Esigin golgeyi olctugunun kaniti: ilk yazimda gunes
// yonu ters verilmisti (isik zeminin altindan, golge yok) ve kapi 0 px ile KIRMIZI dustu.
static uint8_t g_golge_a[kW * kH * 3], g_golge_k[kW * kH * 3], g_golge_a2[kW * kH * 3];
ENGINE_TEST(bridge_shadows_toggle_removes_and_restores_shadow) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  char ya[512], yk[512], ya2[512];
  tmp_template(ya, sizeof ya, "golge_acik");
  tmp_template(yk, sizeof yk, "golge_kapali");
  tmp_template(ya2, sizeof ya2, "golge_acik2");
  char *yollar[3] = {ya, yk, ya2};
  for (int i = 0; i < 3; i++) { const int fd = mkstemp(yollar[i]); if (fd >= 0) close(fd); }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("golge", kW, kH)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  const int h0 = teng_error_count(), u0 = teng_warning_count();
  teng_camera(0, 5, 8, 0, 0.5, 0);
  teng_sun(0.5, 1.0, 0.35, 1.0); // yon: ISIGA dogru (oyunun gunes() cagrilari gibi)
  CHECK(teng_spawn_ground(8.0, 0xCED4DAFF) > 0);
  CHECK(teng_spawn_box(0, 1.2, 0, 0.9, 0.9, 0.9, 0, 0xE63946FF) > 0);
  run_frames(3);
  CHECK(teng_screenshot(ya) == 1);
  CHECK(teng_shadows(0) == 0);
  run_frames(3);
  CHECK(teng_screenshot(yk) == 1);
  CHECK(teng_shadows(1) == 1);
  CHECK(teng_shadows(1) == 1); // KONTROL: ayni durum, degisim sayilmaz
  run_frames(3);
  CHECK(teng_screenshot(ya2) == 1);
  CHECK(teng_error_count() == h0 && teng_warning_count() == u0);
  // Cihaz adi KAPANISTAN ONCE okunur: teng_gpu_name() kapanistan sonra "" doner ve
  // sanal GPU atlamasi hic tetiklenmezdi (CI macOS Paravirtual'da 0 px ile KIRMIZI).
  const bool sanal = test::gpu_is_virtual(teng_gpu_name());
  teng_shutdown();
  uint32_t w = 0, h = 0;
  const uint32_t na = read_ppm(ya, g_golge_a, kW * kH, &w, &h);
  const uint32_t nk = read_ppm(yk, g_golge_k, kW * kH, &w, &h);
  const uint32_t na2 = read_ppm(ya2, g_golge_a2, kW * kH, &w, &h);
  for (int i = 0; i < 3; i++) std::remove(yollar[i]);
  CHECK(na == kW * kH && nk == kW * kH && na2 == kW * kH);
  if (na != kW * kH || nk != kW * kH || na2 != kW * kH) return;
  const uint32_t kapali_fark = diff_px(g_golge_k, g_golge_a, na);
  const uint32_t geri_fark = diff_px(g_golge_a2, g_golge_a, na);
  std::printf("    [bilgi] golge: acik-kapali %u px, yeniden acik-ilk %u px\n", kapali_fark, geri_fark);
  if (sanal) { skip("sanal GPU (Apple Paravirtual, CI macOS): golge PIKSEL blogu gercek cihazda olculur"); return; }
  CHECK(kapali_fark > 200);
  CHECK(geri_fark == 0);
}

// --- Geri bildirim #3: sahne parcaciklari derlenmis oyunda --------------------
// Kopru SceneRuntime::update'i HIC cagirmiyordu: `.sahne`deki yayicilar editorde
// doguyor, oyunda (eng_scene_load) hic dogmuyordu; dogsalardi da v8 blobu
// rengi tasimadigi icin beyaz olurlardi. Olcu: yesil (0,1,0) yayicili sahne,
// 30 kare; cizim sayisi + yesil piksel. KONTROL: ayni sahne dogum hizi 0 --
// cizim 0, yesil piksel 0 (kapi "sahnede bir sey var" degil parcacigi olcer).
ENGINE_TEST(bridge_scene_particles_spawn_with_authored_color) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("parcacik kapisi", kW, kH)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  static SystemArena sarena;
  if (sarena.capacity() == 0) sarena.reserve(16u << 20, "bridge_parcacik");
  static content::SceneDesc sd;
  static uint8_t px[kW * kH * 3];
  int draws[2] = {0, 0};
  uint32_t green[2] = {0, 0};
  for (int pass = 0; pass < 2; pass++) {
    content::scene_desc_reset(sd);
    content::SceneEntity e{};
    std::snprintf(e.name, sizeof e.name, "yesil_ates");
    e.components = content::kSceneParticle;
    e.pos = Vec3{0, 1, 0};
    e.particle_spawn_rate = pass == 0 ? 120.0f : 0.0f;
    e.particle_lifetime_min = e.particle_lifetime_max = 2.0f;
    e.particle_size_start = e.particle_size_end = 0.35f;
    e.particle_velocity = Vec3{0, 0.5f, 0};
    e.particle_jitter = Vec3{0.6f, 0.3f, 0.6f};
    e.particle_color_start = e.particle_color_end = Vec3{0, 1, 0};
    e.particle_gravity = 0.0f;
    CHECK(sd.insert_entity(0, e));
    char sblob[800], shot[512];
    std::snprintf(sblob, sizeof sblob, "%s/_kopru_parcacik.sahneb", assets_dir());
    content::SceneError se{};
    CHECK(content::scene_blob_save(sarena, sd, sblob, &se));
    if (teng_scene_loaded()) teng_scene_unload();
    CHECK(teng_scene_load(sblob) == 1);
    teng_camera(0, 2, 6, 0, 1, 0);
    run_frames(30);
    draws[pass] = teng_draw_count();
    tmp_template(shot, sizeof shot, "kopru_parcacik");
    const int fd = mkstemp(shot);
    if (fd >= 0) close(fd);
    CHECK(teng_screenshot(shot) == 1);
    uint32_t w = 0, h = 0;
    const uint32_t n = read_ppm(shot, px, kW * kH, &w, &h);
    CHECK(n == kW * kH);
    for (uint32_t i = 0; i < n; i++) {
      const int r = px[i * 3], gg = px[i * 3 + 1], b = px[i * 3 + 2];
      if (gg > 80 && gg > r + 40 && gg > b + 40) green[pass]++;
    }
    std::remove(shot);
    teng_scene_unload();
    std::remove(sblob);
  }
  std::printf("    [bilgi] sahne parcaciklari: cizim %d (kontrol %d), yesil piksel %u (kontrol %u) / %u\n", draws[0], draws[1], green[0], green[1],
              kW * kH);
  CHECK(draws[0] > 0 && draws[1] == 0); // duzeltmesiz kopru: 0 / 0
  // Sanal GPU'da (Apple Paravirtual, CI macOS) sahne karesi bos cikiyor (test.hpp,
  // 2026-09-14). ATLAMA YALNIZ PIKSEL BLOGUNA: cizim sayisi orada da olculur.
  if (test::gpu_is_virtual(teng_gpu_name())) skip("sanal GPU (Apple Paravirtual, CI macOS): parcacik rengi PIKSELDE gercek cihazda olculur");
  else CHECK(green[0] > 100 && green[1] == 0);
  teng_shutdown();
}

// --- Geri bildirim #11: sabit govde YERINDE isinlanir + kinematik govde --------
// Oyun birliklerini sabit govdeyle surseydi her `isinla` govdeyi silip yeniden
// kuracakti (60 birlik x 60 kare = saniyede ~3600 kurma); kinematik tur yoktu.
// Olcu: (1) sabit kutu 2000 kez isinlanir — kimlik ayni, isin YENI yere carpar,
// cagri basina ns; KONTROL ayni sayida dinamik isinlama (yeniden kurma yolu).
// (2) kinematik kutu eng_kinematic_move ile 1 m/s surulur: zemindeki kureyi
// iter, yercekimi onu dusurmez, hedef gelmeyince DURUR; dürtü HATA.
ENGINE_TEST(bridge_kinematic_body_and_in_place_teleport) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("kinematik kapisi", kW, kH)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  teng_spawn_ground(20, 0xffffffff);
  // (1) yerinde isinlama
  const int duvar = teng_spawn_box(0, 1, -5, 0.5, 1, 0.5, 0, 0x808080ff);
  const int dtop = teng_spawn_box(0, 1, 5, 0.5, 0.5, 0.5, 1, 0x808080ff);
  run_frames(1);
  constexpr int kN = 2000;
  uint64_t t0 = platform::now_ns();
  for (int i = 0; i < kN; i++) teng_set_pos(duvar, (double)(i % 9) - 4.0, 1, -5);
  const double ns_sabit = (double)(platform::now_ns() - t0) / kN;
  t0 = platform::now_ns();
  for (int i = 0; i < kN; i++) teng_set_pos(dtop, (double)(i % 9) - 4.0, 3, 5);
  const double ns_dinamik = (double)(platform::now_ns() - t0) / kN;
  teng_set_pos(duvar, 7, 1, -5);
  run_frames(1);
  const double d_yeni = teng_raycast(7, 6, -5, 0, -1, 0, 10, 0);
  const int vurulan = teng_ray_id();
  const double d_eski = teng_raycast(0, 6, -5, 0, -1, 0, 10, 0); // eski yerde yalniz zemin (y=0): 6 m
  std::printf("    [bilgi] isinlama x%d: sabit (yerinde) %.0f ns/cagri, dinamik (yeniden kurma) %.0f ns/cagri; isin yeni yer %.2f m (#%d), eski yer %.2f m\n",
              kN, ns_sabit, ns_dinamik, d_yeni, vurulan, d_eski);
  CHECK(teng_alive(duvar) && vurulan == duvar && std::fabs(d_yeni - 4.0) < 0.01 && std::fabs(d_eski - 6.0) < 0.01);
  teng_despawn(dtop);
  // (2) kinematik
  const int kin = teng_spawn_kinematic_box(-3, 0.6, 0, 0.5, 0.5, 0.5, 0x2080ffff);
  const int top = teng_spawn_sphere(0, 0.4, 0, 0.4, 1, 0xff4040ff);
  CHECK(kin && top && teng_is_kinematic(kin) == 1 && teng_is_dynamic(kin) == 0 && teng_is_kinematic(top) == 0);
  run_frames(60); // yercekimi: kinematik yerinde, top otursun
  const double ky0 = teng_y(kin), tx0 = teng_x(top);
  for (int f = 1; f <= 240; f++) {
    teng_frame_begin();
    teng_kinematic_move(kin, -3.0 + f / 60.0, 0.6, 0);
    teng_frame_end();
  }
  const double kx1 = teng_x(kin), tx1 = teng_x(top), kvx = teng_vx(kin);
  run_frames(30); // hedef yok: DURMALI
  const double kx2 = teng_x(kin);
  const int h0 = teng_error_count();
  teng_impulse(kin, 1, 0, 0);
  const int h1 = teng_error_count();
  std::printf("    [bilgi] kinematik: y %.4f (yercekimsiz), x -3 -> %.3f (hiz %.2f), 30 kare hedefsiz -> %.3f; kure x %.3f -> %.3f; durtu hatasi %d\n", ky0,
              kx1, kvx, kx2, tx0, tx1, h1 - h0);
  CHECK(std::fabs(ky0 - 0.6) < 1e-4);
  CHECK(std::fabs(kx1 - 1.0) < 0.01 && std::fabs(kvx - 1.0) < 0.05);
  CHECK(std::fabs(kx2 - kx1) < 1e-4); // durdu (hiz sifirlandi)
  CHECK(tx1 > tx0 + 0.5);             // itildi
  CHECK(h1 == h0 + 1);
  // Kinematik isinlama: yerinde, hiz sifir.
  teng_set_pos(kin, 5, 0.6, 3);
  run_frames(2);
  CHECK(std::fabs(teng_x(kin) - 5.0) < 1e-4 && std::fabs(teng_z(kin) - 3.0) < 1e-4);
  // Kapanis raporu yolu SAYAR: 2000 + 1 sabit + 1 kinematik yerinde, 2000
  // dinamik yeniden kurma. Duzeltmesiz kopru bu satiri hic basmaz (her
  // isinlama yeniden kurmaydi).
  kapanis_yakala();
  CHECK(std::strstr(g_kapanis_log, "kapanis (isinlama): 2002 yerinde") != nullptr);
  CHECK(std::strstr(g_kapanis_log, "2000 yeniden kurma (dinamik)") != nullptr);
}

// Carpisma gruplari koprude (Geri bildirim #25). Oyunda menzilli birligin
// mermisi ondeki DOST agir birlige carpip duruyordu. (1) kapali cift: kure
// duvarin icinden gecer; (2) DINAMIK govde isinlaninca yeniden kurulur (Jolt
// kimligi degisir) — grup varlikta tutuldugu icin yeni govdede de gecer:
// grubu yeniden yazmayan kopruda kure grup 0'a duser ve (0, 2) acik oldugu
// icin duvarda durur; (3) POZITIF KONTROL: cift acilinca ayni atis duvarda
// durur — (1) ve (2)'deki "gecti" olcumu kurulumdan gelmiyor.
ENGINE_TEST(bridge_collision_groups_pass_through_and_survive_rebuild) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("carpisma gruplari", kW, kH)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  teng_spawn_ground(20, 0xffffffff);
  const int duvar = teng_spawn_box(0, 1, 0, 0.5, 1, 1, 0, 0x808080ff);
  const int top = teng_spawn_sphere(-3, 0.8, 0, 0.2, 1, 0xff4040ff);
  CHECK(teng_collision_group(duvar, 2) == 1 && teng_collision_group(top, 3) == 1);
  CHECK(teng_collision_group_of(duvar) == 2 && teng_collision_pair_on(2, 3) == 1);
  CHECK(teng_collision_pair(2, 3, 0) == 1 && teng_collision_pair_on(3, 2) == 0 && teng_collision_pair_on(0, 2) == 1);
  auto at = [&]() {
    teng_set_pos(top, -3, 0.8, 0); // dinamik: govde yeniden kurulur
    teng_set_velocity(top, 8, 0, 0);
    run_frames(90);
    return teng_x(top);
  };
  run_frames(1);
  teng_set_velocity(top, 8, 0, 0);
  run_frames(90);
  const double x1 = teng_x(top), y1 = teng_y(top);
  const double x2 = at();
  CHECK(teng_collision_group_of(top) == 3);
  CHECK(teng_collision_pair(2, 3, 1) == 1);
  const double x3 = at();
  const int h0 = teng_error_count();
  CHECK(teng_collision_pair(0, 0, 0) == 0); // grupsuz cift kapatilamaz
  CHECK(teng_collision_group(top, 16) == 0);
  const int h1 = teng_error_count();
  std::printf("    [bilgi] gruplar: kapali cift kure x=%.2f (y %.2f), yeniden kurulmus govde x=%.2f, acik cift (pozitif kontrol) x=%.2f; kotu girdi hatasi %d\n",
              x1, y1, x2, x3, h1 - h0);
  CHECK(x1 > 1.0 && y1 > 0.1 && y1 < 0.4); // duvardan gecti, zeminde (grup 3 - grup 0 acik)
  CHECK(x2 > 1.0);                         // yeniden kurulan govde grubunu korudu
  CHECK(x3 < 0.0);                         // pozitif kontrol: duvarda durdu
  CHECK(h1 == h0 + 2);
  teng_shutdown();
}

// --- Geri bildirim #12: gorus acisi + ekran isini + secme + dunya->ekran -------
// Oyun dokunusla kule yuvasi secmek ve can cubugu cizmek icin izdusumu kendisi
// kuruyordu ve render_frame'in SABIT pi/3.5'ini kopyaliyordu: sabit degisirse
// oyun sessizce yanlis yere dokunur. Olcu: kirmizi kurenin merkezi dunya->ekran
// ile izdusulur; (1) o PIKSEL kirmizi (renderer'in projeksiyonuyla ayni
// gelenek: y asagi, gorunen en-boy), (2) o noktadan secme kureyi bulur, (3)
// ekran isini merkezden < 1 mm gecer. Gorus acisi 30 dereceye cekilince ayni
// uc olcu yeni projeksiyonla tutar. KONTROL: eski sabiti kopyalayan oyunun
// hesapladigi nokta (pi/3.5 ile) kureyi ISKALAR ve pikseli kirmizi degil; bos
// gokyuzunde secme -1.
namespace {
bool kirmizi_mi(const uint8_t *px, uint32_t w, uint32_t h, double sx, double sy) {
  const int x = (int)sx, y = (int)sy;
  if (x < 0 || y < 0 || x >= (int)w || y >= (int)h) return false;
  const uint8_t *p = px + ((size_t)y * w + (size_t)x) * 3;
  return p[0] > 120 && p[0] > p[1] + 60 && p[0] > p[2] + 60;
}
bool kare_kirmizi(const char *ad, double sx, double sy, bool *okundu) {
  static uint8_t px[kW * kH * 3];
  char shot[512];
  tmp_template(shot, sizeof shot, ad);
  const int fd = mkstemp(shot);
  if (fd >= 0) close(fd);
  uint32_t w = 0, h = 0;
  *okundu = teng_screenshot(shot) == 1 && read_ppm(shot, px, kW * kH, &w, &h) == kW * kH;
  std::remove(shot);
  return *okundu && kirmizi_mi(px, w, h, sx, sy);
}
} // namespace

ENGINE_TEST(bridge_camera_fov_screen_ray_pick_world_to_screen) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("kamera isini kapisi", kW, kH)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  CHECK(std::fabs(teng_camera_fov_get() - 180.0 / 3.5) < 1e-4);
  teng_spawn_ground(20, 0x404040ff);
  const double cx = 1.6, cy = 1.2, cz = -2.0;
  const int top = teng_spawn_sphere(cx, cy, cz, 0.35, 0, 0xff0000ff);
  teng_camera(0, 3, 8, 0, 1, 0);
  run_frames(2);
  const bool sanal = test::gpu_is_virtual(teng_gpu_name());
  double sx[2], sy[2], d_ray[2];
  int pick_id[2];
  bool kirmizi[2], okundu[2];
  for (int k = 0; k < 2; k++) {
    if (k == 1) { teng_camera_fov(30); run_frames(1); }
    CHECK(teng_world_to_screen(cx, cy, cz) == 1);
    sx[k] = teng_screen_x(); sy[k] = teng_screen_y();
    const double d = teng_pick(sx[k], sy[k], 50);
    pick_id[k] = teng_ray_id();
    CHECK(d > 0);
    CHECK(teng_screen_ray(sx[k], sy[k]) == 1);
    // isin merkezden ne kadar uzak: |(c - o) x d|
    const double ox = teng_screen_ray_ox(), oy = teng_screen_ray_oy(), oz = teng_screen_ray_oz();
    const double dx = teng_screen_ray_dx(), dy = teng_screen_ray_dy(), dz = teng_screen_ray_dz();
    const double vx = cx - ox, vy = cy - oy, vz = cz - oz;
    const double qx = vy * dz - vz * dy, qy = vz * dx - vx * dz, qz = vx * dy - vy * dx;
    d_ray[k] = std::sqrt(qx * qx + qy * qy + qz * qz);
    kirmizi[k] = kare_kirmizi("kamera_isin", sx[k], sy[k], &okundu[k]);
    CHECK(okundu[k]);
  }
  // KONTROL: oyunun eski kopyasi (pi/3.5 sabit) fov 30'da nereye dokunurdu.
  const double t_eski = std::tan(3.14159265358979 / 3.5 * 0.5), t_yeni = std::tan(30.0 * 3.14159265358979 / 180.0 * 0.5);
  const double ex = kW * 0.5 + (sx[1] - kW * 0.5) * t_yeni / t_eski, ey = kH * 0.5 + (sy[1] - kH * 0.5) * t_yeni / t_eski;
  teng_pick(ex, ey, 50);
  const int eski_id = teng_ray_id();
  bool ok_e = false;
  const bool eski_kirmizi = kare_kirmizi("kamera_isin_eski", ex, ey, &ok_e);
  const double bos = teng_pick(2, 2, 50); // sol ust: gokyuzu
  const int h0 = teng_error_count();
  teng_camera_fov(500);
  CHECK(teng_error_count() == h0 + 1 && std::fabs(teng_camera_fov_get() - 120.0) < 1e-4);
  std::printf("    [bilgi] kure merkezi ekranda: fov 51.4 -> (%.1f %.1f) secme #%d (kure #%d) isin %.2e m kirmizi %d | fov 30 -> (%.1f %.1f) secme #%d isin %.2e m kirmizi %d | "
              "KONTROL eski sabit (%.1f %.1f) secme #%d kirmizi %d, gokyuzu %.1f\n",
              sx[0], sy[0], pick_id[0], top, d_ray[0], kirmizi[0], sx[1], sy[1], pick_id[1], d_ray[1], kirmizi[1], ex, ey, eski_id, eski_kirmizi, bos);
  CHECK(pick_id[0] == top && pick_id[1] == top);
  CHECK(d_ray[0] < 1e-3 && d_ray[1] < 1e-3);
  CHECK(eski_id != top && bos < 0);
  CHECK(std::fabs(sx[1] - sx[0]) > 10.0); // fov gercekten degisti
  if (sanal) skip("sanal GPU (Apple Paravirtual, CI macOS): izdusumun PIKSEL dogrulamasi gercek cihazda olculur");
  else CHECK(kirmizi[0] && kirmizi[1] && !eski_kirmizi);
  teng_shutdown();
}

// --- N2c: yatay kamera aynasi (ag 1v1 katilani kendi kalesini solda gorur) -----
// Iddia (bizim kod): ayna acikken 3B sahne, aynasiz karenin YATAY CEVRIGI olur
// (isik/golge dunya uzayinda, yalniz ekran cevrilir); HUD cevrilmez; dunya->ekran
// x'i w - x olur ve ayni noktadan secme ayni varligi bulur. Olcu: asimetrik sahne
// (kirmizi kure solda, mavi kutu sagda-yukarida). Kenar pikselleri rasterlestirme
// kuralindan (sol-ust) farkli olabilir: esik %1. POZITIF KONTROLLER: (1) sarimi
// DUZ boru hatlariyla ayna (TULPAR_ENGINE_AYNA_SARIM_ESKI=1) -> tek yuzlu zemin
// ayiklanir, fark buyuk; (2) aynasiz konumdan aynali secme kureyi ISKALAR;
// (3) ayna kapaninca kare aynasiz kareyle bayt bayt ayni (gecis olcuyor).
namespace {
uint8_t g_ayna_a[kW * kH * 3], g_ayna_b[kW * kH * 3], g_ayna_c[kW * kH * 3], g_ayna_d[kW * kH * 3];
void ayna_kare(uint8_t *px, uint32_t *w, uint32_t *h) {
  for (int i = 0; i < 2; i++) {
    teng_frame_begin();
    teng_rect(10, 10, 30, 20, 0x20E040FF);
    teng_frame_end();
  }
  ekran_al("ayna", px, w, h);
}
bool hud_bolgesi(uint32_t x, uint32_t y) { return y >= 8 && y < 32 && ((x >= 8 && x < 42) || (x >= kW - 42 && x < kW - 8)); }
// b ile a'nin yatay cevriginin farkli piksel orani (HUD bolgeleri haric)
double cevrik_fark(const uint8_t *a, const uint8_t *b) {
  uint32_t n = 0, fark = 0;
  for (uint32_t y = 0; y < kH; y++)
    for (uint32_t x = 0; x < kW; x++) {
      if (hud_bolgesi(x, y)) continue;
      const uint8_t *pa = a + ((size_t)y * kW + (kW - 1 - x)) * 3, *pb = b + ((size_t)y * kW + x) * 3;
      n++;
      if (std::abs(pa[0] - pb[0]) > 40 || std::abs(pa[1] - pb[1]) > 40 || std::abs(pa[2] - pb[2]) > 40) fark++;
    }
  return n ? (double)fark / n : 1.0;
}
bool yesil_mi(const uint8_t *px, uint32_t x, uint32_t y) {
  const uint8_t *p = px + ((size_t)y * kW + x) * 3;
  return p[1] > 150 && p[0] < 90 && p[2] < 110;
}
} // namespace

ENGINE_TEST(bridge_camera_mirror_flips_scene_not_hud_pick_consistent) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  unsetenv("TULPAR_ENGINE_AYNA_SARIM_ESKI");
  if (!teng_init("kamera aynasi kapisi", kW, kH)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  const int e0 = teng_error_count();
  CHECK(teng_camera_mirror_get() == 0);
  teng_spawn_ground(20, 0x606060ff);
  const double cx = -3.0, cy = 1.2, cz = -2.0;
  const int top = teng_spawn_sphere(cx, cy, cz, 0.8, 0, 0xff0000ff);
  teng_spawn_box(2.5, 2.0, -1.0, 0.8, 0.8, 0.8, 0, 0x2040ffff);
  teng_camera(0, 3, 8, 0, 1, 0);
  run_frames(2);
  uint32_t w = 0, h = 0;
  // A: aynasiz
  ayna_kare(g_ayna_a, &w, &h);
  CHECK(w == kW && h == kH);
  CHECK(teng_world_to_screen(cx, cy, cz) == 1);
  const double ax = teng_screen_x(), ay = teng_screen_y();
  teng_pick(ax, ay, 50);
  const int pick_a = teng_ray_id();
  // B: aynali
  CHECK(teng_camera_mirror(1) == 1 && teng_camera_mirror_get() == 1);
  ayna_kare(g_ayna_b, &w, &h);
  CHECK(teng_world_to_screen(cx, cy, cz) == 1);
  const double bx = teng_screen_x(), by = teng_screen_y();
  teng_pick(bx, by, 50);
  const int pick_b = teng_ray_id();
  teng_pick(ax, ay, 50); // KONTROL: aynasiz konum aynada bos zemin
  const int pick_eski = teng_ray_id();
  // C: KONTROL — ayna acik, sarim duz
  setenv("TULPAR_ENGINE_AYNA_SARIM_ESKI", "1", 1);
  CHECK(teng_camera_mirror(1) == 1);
  ayna_kare(g_ayna_c, &w, &h);
  unsetenv("TULPAR_ENGINE_AYNA_SARIM_ESKI");
  // D: KONTROL — ayna kapali
  CHECK(teng_camera_mirror(0) == 0 && teng_camera_mirror_get() == 0);
  ayna_kare(g_ayna_d, &w, &h);
  const double f_b = cevrik_fark(g_ayna_a, g_ayna_b), f_c = cevrik_fark(g_ayna_a, g_ayna_c), f_a = cevrik_fark(g_ayna_a, g_ayna_a);
  uint32_t ad_fark = 0;
  for (uint32_t i = 0; i < kW * kH * 3; i++) ad_fark += g_ayna_a[i] != g_ayna_d[i];
  const bool sanal = test::gpu_is_virtual(teng_gpu_name());
  std::printf("    [bilgi] ayna: kure aynasiz (%.2f %.2f) secme #%d | aynali (%.2f %.2f) secme #%d (kure #%d), eski konum #%d | cevrik fark aynali %.4f, "
              "KONTROL sarim duz %.4f, KONTROL aynasiz-kendi %.4f, kapaninca bayt farki %u | HUD sol %d/%d sag %d\n",
              ax, ay, pick_a, bx, by, pick_b, top, pick_eski, f_b, f_c, f_a, ad_fark, yesil_mi(g_ayna_a, 25, 20), yesil_mi(g_ayna_b, 25, 20),
              yesil_mi(g_ayna_b, kW - 25, 20));
  CHECK(pick_a == top && pick_b == top && pick_eski != top);
  CHECK(std::fabs(bx - (kW - ax)) < 0.05 && std::fabs(by - ay) < 0.05);
  CHECK(std::fabs(ax - kW * 0.5) > 40.0); // kure merkezde degil: ayna gercekten tasidi
  CHECK(teng_error_count() == e0);
  if (sanal) skip("sanal GPU (Apple Paravirtual, CI macOS): aynanin PIKSEL dogrulamasi gercek cihazda olculur");
  else {
    CHECK(f_b < 0.01);   // aynali kare = aynasiz karenin yatay cevrigi
    CHECK(f_a > 0.05);   // KONTROL: sahne asimetrik (cevirmeden esit degil)
    CHECK(f_c > 0.05);   // KONTROL: sarim duz -> on yuzler ayiklanir
    CHECK(ad_fark == 0); // KONTROL: kapaninca ayni kare
    CHECK(yesil_mi(g_ayna_a, 25, 20) && yesil_mi(g_ayna_b, 25, 20) && !yesil_mi(g_ayna_b, kW - 25, 20)); // HUD cevrilmez
  }
  teng_shutdown();
}

// --- Geri bildirim #13: kare ici C++ ayirma (AllocGate) koprude olculur ---------
// Override yalniz engine_tests/demo/editor'e bagliydi; Tulpar oyununda "kare
// ici C++ ayirma 0" iddiasi olculemiyordu. Kopru artik ucunu ayri sayar: motor
// (frame_begin + frame_end govdesi, kancalar haric), betik kancalari, tum kare
// (oyun kodu + kare ici eng_* cagrilari). Olcu (bu surec override'i bagli):
// sakin kareler motor 0; oyun kodunda ayirma -> yalniz "tum kare"; kancada
// ayirma -> "betik kancasi", motor yine 0. POZITIF KONTROL:
// TULPAR_ENGINE_ALLOC_KONTROL=3 -> motor kare basina tam 3.
namespace ayirma {
int n_kanca = 0;
int has(const char *fn) { return fn && std::strstr(fn, "ayiran_guncelle") ? 1 : 0; }
int call(const char *fn, const double *, int) {
  if (!fn || !std::strstr(fn, "_guncelle")) return 0;
  void *p = ::operator new(48);
  ::operator delete(p);
  n_kanca++;
  return 1;
}
const TengScriptVm vm{has, call, nullptr, nullptr};
} // namespace ayirma

ENGINE_TEST(bridge_frame_allocs_are_counted_motor_hook_game) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  unsetenv("TULPAR_ENGINE_ALLOC_KONTROL");
  if (!teng_init("ayirma kapisi", kW, kH)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  CHECK(teng_alloc_gate_on() == 1);
  teng_spawn_ground(10, 0xffffffff);
  run_frames(20); // isinma (kare 6.. sayilir)
  const double motor0 = teng_frame_allocs_total();
  run_frames(30);
  const double motor_sakin = teng_frame_allocs_total() - motor0;
  // Oyun kodu ayirir (kare ici, eng_* disinda): motor DEGIL.
  const double c0 = teng_alloc_count();
  for (int i = 0; i < 10; i++) {
    teng_frame_begin();
    void *p = ::operator new(40);
    ::operator delete(p);
    teng_frame_end();
  }
  const double oyun = teng_alloc_count() - c0;
  const double motor_oyun = teng_frame_allocs_total() - motor0 - motor_sakin;
  // Kanca ayirir: betik kancasi, motor DEGIL.
  teng_set_script_vm(&ayirma::vm);
  const int id = teng_spawn_box(0, 3, 0, 0.3, 0.3, 0.3, 1, 0xffffffff);
  CHECK(teng_script_attach(id, "ayiran") == 1);
  const double m1 = teng_frame_allocs_total();
  run_frames(10);
  const double motor_kanca = teng_frame_allocs_total() - m1;
  teng_script_detach(id);
  teng_set_script_vm(nullptr);
  std::printf("    [bilgi] kare ici ayirma: sakin 30 kare motor %.0f; oyun kodu 10 ayirma -> surec %.0f, motor %.0f; kanca %d cagri -> motor %.0f; son kare %d\n",
              motor_sakin, oyun, motor_oyun, ayirma::n_kanca, motor_kanca, teng_frame_allocs());
  CHECK(motor_sakin == 0 && motor_oyun == 0 && motor_kanca == 0);
  CHECK(oyun >= 10 && ayirma::n_kanca >= 9);
  kapanis_yakala();
  // Yalniz BU oturumun ayirma satiri (yakalanan metinde baska satirlar da var).
  const char *satir = std::strstr(g_kapanis_log, "kapanis (kare ici ayirma, kare 6..");
  char tek[320] = {0};
  if (satir) {
    size_t n = 0;
    while (satir[n] && satir[n] != '\n' && n + 1 < sizeof tek) n++;
    std::memcpy(tek, satir, n);
  }
  CHECK(satir && std::strstr(tek, ": motor 0 ") != nullptr);
  CHECK(std::strstr(tek, "betik kancasi 10,") != nullptr); // kanca ayirmasi SAYILDI (ayri kova)
  // "tum kare" global sayactir: surucunun is parcaciklari da (MoltenVK, lavapipe)
  // girer, yani tam sayi platforma bagli — burada yalniz alt sinir olculur.
  // POZITIF KONTROL: motor gercekten ayirinca kapi goruyor.
  setenv("TULPAR_ENGINE_ALLOC_KONTROL", "3", 1);
  teng_set_headless(100000, nullptr);
  CHECK(teng_init("ayirma pozitif kontrol", kW, kH) == 1);
  unsetenv("TULPAR_ENGINE_ALLOC_KONTROL");
  run_frames(20);
  const double k0 = teng_frame_allocs_total();
  run_frames(10);
  const double k10 = teng_frame_allocs_total() - k0;
  std::printf("    [bilgi] KONTROL (TULPAR_ENGINE_ALLOC_KONTROL=3): 10 karede motor %.0f, son kare %d\n", k10, teng_frame_allocs());
  CHECK(k10 == 30 && teng_frame_allocs() == 3);
  teng_shutdown();
}

// --- Geri bildirim #15: dugme yazisi kutuya sigar -----------------------------
// ui_scale(h) yalniz yukseklikten; telefonun 2240x1080 ekraninda 6 dugmelik
// alt cubukta "Savas Arabasi" dugmeden TASIYORDU (oyun etiketleri kisaltti;
// telefonun fontu Roboto, masaustu DejaVu — genislikler farkli, bu yuzden kapi
// etiketlerden en az birinin eski olcekle tastigini ONCE olcer).
// Olcu (telefonun cozunurlugu, oyunun yerlesimi: bw = (W - 7*ara)/6, h = 76*s):
// sari yazi pikselleri YALNIZ dugme kutularinin icinde. KONTROL: eski olcekle
// (yalniz yukseklik) etiket genisligi dugmeyi asiyor — kapi bir sey olcuyor; en
// dar kutuda etiket "..." ile kirpilir ve bir kez UYARI basar.
ENGINE_TEST(bridge_ui_button_label_fits_width) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  constexpr uint32_t W = 2159, H = 1080; // P20 Pro penceresi (centik serit disi, Geri bildirim #17)
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("dugme yazisi kapisi", W, H)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  const double s = H / 720.0, ara = 10 * s, h = 76 * s, bw = (W - ara * 7) / 6, y = H - h - 20;
  const char *ad[6] = {"Sava\xC5\x9F" " Arabas\xC4\xB1", "Kaya Ya\xC4\x9Fmuru", "Manc\xC4\xB1n\xC4\xB1k Tak\xC4\xB1m\xC4\xB1", "Kule: Vazge\xC3\xA7", "Gelecek \xC3\x87" "a\xC4\x9F\xC4\xB1 Askeri", "\xC3\x87" "a\xC4\x9F Atla"};
  // Eski olcek (yalniz yukseklik, ui_scale ile ayni formul) ile en genis etiket:
  double eski_max = 0;
  for (int i = 0; i < 6; i++) {
    const double sc = h * 0.42 / 28.0 > 2.0 ? 2.0 : h * 0.42 / 28.0; // 1080p font 28 px
    const double tw = teng_text_width(ad[i], sc);
    if (tw > eski_max) eski_max = tw;
  }
  const int warn0 = teng_warning_count();
  teng_ui_theme(0x202430ff, 0xffff00ff, 0x3080ffff); // sari yazi: piksel sayimi icin
  for (int f = 0; f < 3; f++) {
    teng_frame_begin();
    teng_ui_begin();
    for (int i = 0; i < 6; i++) teng_ui_button(ad[i], ara + (bw + ara) * i, y, bw, h);
    teng_ui_button("Cok uzun bir dugme etiketi burada", 40, 40, 160, 70); // en dar kutu: kirpilir
    teng_ui_end();
    teng_frame_end();
  }
  char shot[512];
  tmp_template(shot, sizeof shot, "dugme_yazi");
  const int fd = mkstemp(shot);
  if (fd >= 0) close(fd);
  CHECK(teng_screenshot(shot) == 1);
  static uint8_t px[W * H * 3];
  uint32_t w = 0, hh = 0;
  const uint32_t n = read_ppm(shot, px, W * H, &w, &hh);
  std::remove(shot);
  CHECK(n == W * H);
  uint32_t ici = 0, disi = 0;
  for (uint32_t yy = (uint32_t)y; yy < (uint32_t)(y + h) && n; yy++)
    for (uint32_t xx = 0; xx < W; xx++) {
      const uint8_t *p = px + ((size_t)yy * W + xx) * 3;
      if (!(p[0] > 180 && p[1] > 180 && p[2] < 90)) continue; // sari
      bool kutuda = false;
      for (int i = 0; i < 6; i++) {
        const double bx = ara + (bw + ara) * i;
        if (xx >= bx && xx < bx + bw) kutuda = true;
      }
      (kutuda ? ici : disi)++;
    }
  const int kucuk = teng_ui_text_shrunk(), kirp = teng_ui_text_clipped();
  std::printf("    [bilgi] 2159x1080, dugme %.0fx%.0f: eski olcekle en genis etiket %.0f px (> %.0f); sari piksel kutuda %u, disarida %u; kucultulen %d cizim, kirpilan %d; uyari +%d\n",
              bw, h, eski_max, bw, ici, disi, kucuk, kirp, teng_warning_count() - warn0);
  CHECK(eski_max > bw); // KONTROL: duzeltmesiz kod tasardi
  CHECK(kucuk > 0 && kirp == 3 && teng_warning_count() == warn0 + 1); // dar kutu 3 karede kirpildi, UYARI bir kez
  if (test::gpu_is_virtual(teng_gpu_name())) skip("sanal GPU (Apple Paravirtual, CI macOS): yazinin PIKSEL siniri gercek cihazda olculur");
  else CHECK(ici > 500 && disi == 0);
  teng_shutdown();
}

// --- Geri bildirim #16: sahne karartma compose'da, tam ekran harmanli katman sayilir ---
// Oyun duraklat/ayar ekraninda sahneyi tam ekran YARI SAYDAM dortgenle
// karartiyordu: Mali'de (TBDR) ~3.5 ms (P20 Pro), kopru bunu gostermiyordu.
// Olcu (iki oturum): parlama ACIK -> eng_scene_dim(0.4) sahne pikselini koyultur,
// ustteki opak arayuz dortgeni AYNI kalir (karartma compose'da, arayuz ondan
// sonra), oyunun tam ekran katmani sayaci 0. KONTROL: oyunun yolu (tam ekran
// yari saydam teng_rect) ayni koyulugu verir ve sayaca girer. Parlama KAPALI ->
// yedek dortgen: sahne yine koyulur, oyun sayaci yine 0 (yedek kendi kovasinda).
namespace karartma {
struct Px { int r, g, b; };
Px oku(const char *ad, int x, int y) {
  static uint8_t px[kW * kH * 3];
  char shot[512];
  tmp_template(shot, sizeof shot, ad);
  const int fd = mkstemp(shot);
  if (fd >= 0) close(fd);
  uint32_t w = 0, h = 0;
  Px p{-1, -1, -1};
  if (teng_screenshot(shot) == 1 && read_ppm(shot, px, kW * kH, &w, &h) == kW * kH) {
    const uint8_t *q = px + ((size_t)y * w + (size_t)x) * 3;
    p = Px{q[0], q[1], q[2]};
  }
  std::remove(shot);
  return p;
}
// Bir kare: sahne + sol ustte opak beyaz arayuz dortgeni (+ istege bagli oyun karartmasi).
void kare(bool oyun_karartmasi) {
  teng_frame_begin();
  if (oyun_karartmasi) teng_rect(0, 0, kW, kH, 0x0000008c);
  teng_rect(4, 4, 40, 30, 0xffffffff);
  teng_frame_end();
}
} // namespace karartma

ENGINE_TEST(bridge_scene_dim_uses_compose_and_counts_fullscreen_blend) {
  using namespace karartma;
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  int fsb_compose = -1, fsb_oyun = -1, fsb_yedek = -1;
  Px sahne[2][3] = {}, ui[2][3] = {};
  bool post[2] = {false, false};
  for (int oturum = 0; oturum < 2; oturum++) {
    teng_bloom(oturum == 0 ? 1 : 0, 4.0, 0.0); // yogunluk 0: parlama gorunmez, compose gecisi VAR
    teng_set_headless(100000, nullptr);
    if (!teng_init(oturum == 0 ? "karartma compose" : "karartma yedek", kW, kH)) {
      std::printf("    [bilgi] kurulum: %s\n", teng_last_error());
      skip("Vulkan cihazi/kurulum yok");
      return;
    }
    post[oturum] = teng_bloom_on() == 1;
    teng_spawn_ground(20, 0xd0d0d0ff);
    teng_camera(0, 6, 8, 0, 0, 0);
    for (int i = 0; i < 3; i++) kare(false);
    sahne[oturum][0] = oku("karartma_a", kW / 2, kH * 3 / 4);
    ui[oturum][0] = oku("karartma_a", 20, 15);
    teng_scene_dim(0.4);
    for (int i = 0; i < 3; i++) kare(false);
    sahne[oturum][1] = oku("karartma_b", kW / 2, kH * 3 / 4);
    ui[oturum][1] = oku("karartma_b", 20, 15);
    if (oturum == 0) fsb_compose = teng_ui_fullscreen_blends();
    else fsb_yedek = teng_ui_fullscreen_blends();
    teng_scene_dim(1.0);
    if (oturum == 0) {
      for (int i = 0; i < 3; i++) kare(true); // KONTROL: oyunun eski yolu
      sahne[0][2] = oku("karartma_c", kW / 2, kH * 3 / 4);
      ui[0][2] = oku("karartma_c", 20, 15);
      fsb_oyun = teng_ui_fullscreen_blends();
    }
    kapanis_yakala();
  }
  std::printf("    [bilgi] karartma: compose oturumu (post %d) sahne g %d -> %d, arayuz %d -> %d, oyun katmani %d | oyunun yolu sahne %d arayuz %d, katman %d | "
              "yedek oturum (post %d) sahne %d -> %d, arayuz %d -> %d, oyun katmani %d\n",
              post[0], sahne[0][0].g, sahne[0][1].g, ui[0][0].g, ui[0][1].g, fsb_compose, sahne[0][2].g, ui[0][2].g, fsb_oyun, post[1], sahne[1][0].g,
              sahne[1][1].g, ui[1][0].g, ui[1][1].g, fsb_yedek);
  CHECK(post[0] && !post[1]);
  CHECK(fsb_compose == 0 && fsb_yedek == 0); // karartma oyunun tam ekran katmani DEGIL
  CHECK(fsb_oyun == 3);                      // KONTROL: oyunun yolu her karede sayildi
  if (test::gpu_is_virtual(teng_gpu_name())) { skip("sanal GPU (Apple Paravirtual, CI macOS): karartmanin PIKSEL dogrulamasi gercek cihazda olculur"); return; }
  for (int o = 0; o < 2; o++) {
    CHECK(sahne[o][0].g > 60 && sahne[o][1].g < sahne[o][0].g * 0.8); // sahne koyuldu
    CHECK(ui[o][1].g == ui[o][0].g && ui[o][0].g > 240);               // arayuz KARARTILMADI
  }
  CHECK(sahne[0][2].g < sahne[0][0].g * 0.8); // KONTROL: oyunun yolu ayni gorsel sonucu veriyor (bedeli farkli)
}

// --- Geri bildirim #20: tipografik karakterler '?' degil ------------------------
// HUD fontu yalniz ASCII + Latin-1 + Turkce'yi atlasa koyuyordu: `—` sessizce
// '?' ciziliyordu. Olcu: (1) `— – … “ ” ‘ ’ •` genislikleri '?'nunkinden FARKLI
// ve sifirdan buyuk (atlasta gercek glif), (2) buyuk olcekte cizilen `—` PIKSELDE
// ince yatay bir cubuk (yukseklik < genislik/4) — '?' ise uzun (yukseklik >
// genislik), (3) '?' sayaci 0. KONTROL: aralik disi U+2260 (≠) '?' cizer, sayac
// 1 olur ve bir kez UYARI basar; U+2192 (→) ASCII '>' eslemesiyle cizilir (sayilmaz).
namespace glif {
// Sari piksellerin sinir kutusu (x0, y0, x1, y1); bos ise x1 < x0.
void kutu(const char *ad, int out[4]) {
  static uint8_t px[kW * kH * 3];
  char shot[512];
  tmp_template(shot, sizeof shot, ad);
  const int fd = mkstemp(shot);
  if (fd >= 0) close(fd);
  uint32_t w = 0, h = 0;
  out[0] = out[1] = 1 << 20; out[2] = out[3] = -1;
  if (teng_screenshot(shot) == 1 && read_ppm(shot, px, kW * kH, &w, &h) == kW * kH)
    for (uint32_t y = 0; y < h; y++)
      for (uint32_t x = 0; x < w; x++) {
        const uint8_t *p = px + ((size_t)y * w + x) * 3;
        if (!(p[0] > 150 && p[1] > 150 && p[2] < 90)) continue;
        if ((int)x < out[0]) out[0] = (int)x;
        if ((int)y < out[1]) out[1] = (int)y;
        if ((int)x > out[2]) out[2] = (int)x;
        if ((int)y > out[3]) out[3] = (int)y;
      }
  std::remove(shot);
}
void ciz(const char *s) {
  teng_frame_begin();
  teng_text(s, 40, 40, 4.0, 0xffff00ff);
  teng_frame_end();
}
} // namespace glif

ENGINE_TEST(bridge_font_draws_typographic_punctuation) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("tipografik karakter kapisi", kW, kH)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  const double soru = teng_text_width("?", 1.0);
  const char *tip[8] = {"\xE2\x80\x94", "\xE2\x80\x93", "\xE2\x80\xA6", "\xE2\x80\x9C", "\xE2\x80\x9D", "\xE2\x80\x98", "\xE2\x80\x99", "\xE2\x80\xA2"};
  int farkli = 0;
  for (int i = 0; i < 8; i++) {
    const double w = teng_text_width(tip[i], 1.0);
    if (w > 0 && w != soru) farkli++;
  }
  const double w_tire = teng_text_width("\xE2\x80\x94", 1.0), w_ok = teng_text_width("\xE2\x86\x92", 1.0), w_buyuk = teng_text_width(">", 1.0);
  int k_tire[4], k_soru[4];
  glif::ciz("\xE2\x80\x94");
  glif::kutu("glif_tire", k_tire);
  glif::ciz("?");
  glif::kutu("glif_soru", k_soru);
  const int warn0 = teng_warning_count();
  glif::ciz("a \xE2\x89\xA0 b"); // ≠: aralik disi, esleme yok
  glif::ciz("a \xE2\x89\xA0 b");
  std::printf("    [bilgi] glif: 8 tipografik karakterin %d'i gercek glif (genislik != '?' %.1f); `—` %.1f px, → %.1f (= '>' %.1f); piksel kutusu `—` %dx%d, '?' %dx%d; uyari +%d\n",
              farkli, soru, w_tire, w_ok, w_buyuk, k_tire[2] - k_tire[0] + 1, k_tire[3] - k_tire[1] + 1, k_soru[2] - k_soru[0] + 1,
              k_soru[3] - k_soru[1] + 1, teng_warning_count() - warn0);
  CHECK(farkli == 8);
  CHECK(w_ok == w_buyuk);                           // ASCII eslemesi
  CHECK(teng_warning_count() == warn0 + 1);         // KONTROL: ≠ bir kez UYARI
  kapanis_yakala();
  CHECK(std::strstr(g_kapanis_log, "kapanis (font): ") != nullptr && std::strstr(g_kapanis_log, "U+2260") != nullptr);
  if (test::gpu_is_virtual(teng_gpu_name())) { skip("sanal GPU (Apple Paravirtual, CI macOS): glif PIKSEL sekli gercek cihazda olculur"); return; }
  const int tw = k_tire[2] - k_tire[0] + 1, th = k_tire[3] - k_tire[1] + 1, sw = k_soru[2] - k_soru[0] + 1, sh = k_soru[3] - k_soru[1] + 1;
  CHECK(tw > 20 && th * 4 < tw); // ince yatay cubuk
  CHECK(sw > 5 && sh > sw);      // KONTROL: '?' uzun (olcu sekli ayirt ediyor)
}

// --- G8: buyuk HUD metni SDF'le (2026-12-04) --------------------------------------
// Olcek >= 1,5 metin SDF atlasiyla cizilir. Olcu: "BOS" olcek 6'da (12 px font -> 72 px) sari; zemine gore ARA tonlu
// (kenar) piksellerin dolu piksellere orani. SDF'te kenar ~1 px, bitmap buyutmesinde ~olcek kadar: oran belirgin
// kucuk olmali. KONTROL: TULPAR_ENGINE_SDF_TEXT=0 ile ayni kare bitmap'ten (SDF sayaci 0, oran buyuk). Olcek 1 metin
// SDF'e girmez; genislik iki yolda da yakin (ortalanan baslik kaymaz).
namespace sdfkapi {
struct Olcu { int dolu = 0, ara = 0; };
Olcu olc(const char *ad) {
  static uint8_t px[kW * kH * 3];
  char shot[512];
  tmp_template(shot, sizeof shot, ad);
  const int fd = mkstemp(shot);
  if (fd >= 0) close(fd);
  uint32_t w = 0, h = 0;
  Olcu o;
  if (teng_screenshot(shot) == 1 && read_ppm(shot, px, kW * kH, &w, &h) == kW * kH) {
    const int zemin = px[0]; // sol ust kose: metin yok
    for (uint32_t i = 0; i < w * h; i++) {
      const int r = px[i * 3], b = px[i * 3 + 2];
      if (b > 90) continue; // sari ailesi (R=G, B~0) disi
      if (r >= 235) o.dolu++;
      else if (r > zemin + 25) o.ara++;
    }
  }
  std::remove(shot);
  return o;
}
void ciz(double olcek) {
  teng_frame_begin();
  teng_text("BOS", 20, 40, olcek, 0xffff00ff);
  teng_frame_end();
}
} // namespace sdfkapi

ENGINE_TEST(bridge_large_text_draws_sharp_with_sdf) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  sdfkapi::Olcu o[2];
  double gen[2] = {0, 0}, gen1[2] = {0, 0};
  bool sdf_say[2] = {false, false};
  for (int k = 0; k < 2; k++) {
    if (k == 1) setenv("TULPAR_ENGINE_SDF_TEXT", "0", 1);
    teng_set_headless(100000, nullptr);
    if (!teng_init(k ? "sdf metin kontrol" : "sdf metin kapisi", kW, kH)) {
      std::printf("    [bilgi] kurulum: %s\n", teng_last_error());
      unsetenv("TULPAR_ENGINE_SDF_TEXT");
      skip("Vulkan cihazi/kurulum yok");
      return;
    }
    gen[k] = teng_text_width("BOS", 6.0);
    gen1[k] = teng_text_width("BOS", 1.0);
    sdfkapi::ciz(1.0); // olcek 1: SDF'e girmez (sayac 0 kalmali)
    const int sdf1 = teng_text_shaped_stat(3);
    sdfkapi::ciz(6.0);
    o[k] = sdfkapi::olc(k ? "sdf_kapali" : "sdf_acik");
    sdf_say[k] = sdf1 == 0 && teng_text_shaped_stat(3) == 1;
    teng_shutdown();
    if (k == 1) unsetenv("TULPAR_ENGINE_SDF_TEXT");
  }
  const double oran_sdf = o[0].dolu ? (double)o[0].ara / o[0].dolu : 99.0, oran_bmp = o[1].dolu ? (double)o[1].ara / o[1].dolu : 99.0;
  std::printf("    [bilgi] olcek 6 \"BOS\": SDF dolu %d / ara %d (oran %.3f), bitmap dolu %d / ara %d (oran %.3f); genislik %.1f / %.1f px\n",
              o[0].dolu, o[0].ara, oran_sdf, o[1].dolu, o[1].ara, oran_bmp, gen[0], gen[1]);
  CHECK(sdf_say[0]);   // tam BIR buyuk metin SDF'le (olcek 1 cizimi sayilmadi)
  CHECK(!sdf_say[1]);  // KONTROL: kapali -> SDF yok (sayac 0)
  CHECK(gen1[0] == gen1[1]); // olcek 1: ayni (bitmap) yol
  CHECK(gen[0] > 0 && std::fabs(gen[0] - gen[1]) < 0.05 * gen[1]); // ortalanan baslik kaymaz
  if (test::gpu_is_virtual(teng_gpu_name())) { skip("sanal GPU (Apple Paravirtual, CI macOS): kenar PIKSELI gercek cihazda olculur"); return; }
  CHECK(o[0].dolu > 500 && o[1].dolu > 300); // metin gercekten cizildi
  CHECK(oran_sdf * 2.0 < oran_bmp);          // SDF kenari belirgin dar
}

// --- SIS oyunda (G5, Tuzaklar 8fd) ---------------------------------------------------------------------------
// Sis eskiden yalniz editorde vardi: blob'a girmiyordu, oyun hic gormuyordu. Olcu kopru yolunun kendisi: sisli sahne
// yuklenince (1) renderer'in sisi sahnedeki degerlerle acik, (2) arka plan (penceresiz: offscreen temizligi) sis rengi;
// sahne bosaltilinca (3) sis KAPANIR ve arka plan bos kareninkine bit-tam doner. Nesne pikselleri (yakin degismez /
// uzak sislenir) renderer_fog_fades_far_keeps_near'da. KONTROL: sissiz sahne yuklemek sisi acmaz (arka plan ayni).
namespace siskopru {
bool kose(const char *ad, uint8_t out[3]) {
  static uint8_t px[kW * kH * 3];
  char shot[512];
  tmp_template(shot, sizeof shot, ad);
  const int fd = mkstemp(shot);
  if (fd >= 0) close(fd);
  teng_frame_begin();
  teng_frame_end();
  uint32_t w = 0, h = 0;
  const bool ok = teng_screenshot(shot) == 1 && read_ppm(shot, px, kW * kH, &w, &h) == kW * kH;
  std::remove(shot);
  if (ok) std::memcpy(out, px, 3); // sol ust kose: sahne bos, yalniz arka plan
  return ok;
}
bool sahne(const char *ad, bool sis, char *yol, size_t cap) {
  static SystemArena arena;
  if (arena.capacity() == 0) arena.reserve(8u << 20, "kopru_sis");
  static content::SceneDesc d;
  content::scene_desc_reset(d);
  d.fog_enabled = sis;
  d.fog_type = 1; // ustel
  d.fog_density = 0.04f;
  d.fog_color = Vec3{0.2f, 0.6f, 0.9f};
  std::snprintf(yol, cap, "%s/%s", assets_dir(), ad);
  content::SceneError err{};
  return content::scene_blob_save(arena, d, yol, &err);
}
} // namespace siskopru

ENGINE_TEST(bridge_scene_fog_reaches_game) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("sis kapisi", kW, kH)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  char sisli[800], sissiz[800];
  CHECK(siskopru::sahne("_kopru_sisli.sahneb", true, sisli, sizeof sisli));
  CHECK(siskopru::sahne("_kopru_sissiz.sahneb", false, sissiz, sizeof sissiz));
  uint8_t bos[3] = {}, kontrol[3] = {}, sis[3] = {}, sonra[3] = {};
  const bool k0 = siskopru::kose("sis_bos", bos);
  CHECK(teng_scene_load(sissiz) == 1);
  const bool k1 = siskopru::kose("sis_kontrol", kontrol);
  CHECK(teng_debug_fog(0) == 0.0); // KONTROL: sissiz sahne sisi acmaz
  CHECK(teng_scene_unload() == 1);
  CHECK(teng_scene_load(sisli) == 1);
  CHECK(teng_debug_fog(0) == 2.0 && teng_debug_fog(1) == (double)0.04f && teng_debug_fog(3) == (double)0.6f); // ustel, sahnedeki deger
  const bool k2 = siskopru::kose("sis_acik", sis);
  CHECK(teng_scene_unload() == 1);
  CHECK(teng_debug_fog(0) == 0.0); // bosaltma sisi kapatir
  const bool k3 = siskopru::kose("sis_sonra", sonra);
  teng_shutdown();
  std::remove(sisli);
  std::remove(sissiz);
  CHECK(k0 && k1 && k2 && k3);
  std::printf("    [bilgi] arka plan: bos (%d,%d,%d), sissiz sahne (%d,%d,%d), sisli (%d,%d,%d), bosaltinca (%d,%d,%d)\n", bos[0], bos[1],
              bos[2], kontrol[0], kontrol[1], kontrol[2], sis[0], sis[1], sis[2], sonra[0], sonra[1], sonra[2]);
  if (test::gpu_is_virtual(teng_gpu_name())) { skip("sanal GPU (Apple Paravirtual, CI macOS): arka plan PIKSELI gercek cihazda olculur"); return; }
  CHECK(!std::memcmp(bos, kontrol, 3) && !std::memcmp(bos, sonra, 3));
  // Sis rengi (0.2, 0.6, 0.9) dogrusal; offscreen sRGB: ~(124, 203, 243). 8 bit temizlik yuvarlamasi icin +-3.
  CHECK(std::abs(sis[0] - 124) <= 3 && std::abs(sis[1] - 203) <= 3 && std::abs(sis[2] - 243) <= 3);
}

// --- METIN SHAPING kopruye bagli (2026-11-25) ----------------------------------
// Oyun ceviri metnini teng_text_table_add ile verir, teng_text_table_load shaping'li atlasi kurar; teng_text metnin
// butun glifleri atlastaysa shaping'le cizer. Olcu: (1) "سلام" (4 kod noktasi) yuklemeden ONCE bir kez cizilir: eski
// font 4 '?' sayar; (2) yuklemeden sonra ayni metin shaping'le cizilir (sayac 1) ve eski fontun '?' sayacina HICBIR SEY
// eklemez — kapanis tam "4 kod noktasi" der; (3) pikselde metin cizilmis ve genisligi olculen genislikle uyumlu.
// ("سلام"in 4 '?' genisligi shaping'li genislige tesadufen yakin — 21,9 / 21,2 px, RTX 5080 — genislik ayirt edici
// DEGIL, o yuzden sayac kullanilir.) KONTROL: tabloda olmayan metin ("Zebra": Z tabloda yok) eski fonta duser;
// bos tablo, iki kez load, load'dan sonra add HATA.
ENGINE_TEST(bridge_text_table_shapes_arabic) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("metin shaping kapisi", kW, kH)) { std::printf("    [bilgi] kurulum: %s\n", teng_last_error()); skip("Vulkan cihazi/kurulum yok"); return; }
  const char *selam = "\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85"; // سلام
  glif::ciz(selam); // yuklemeden once: eski font 4 '?' cizer ve sayar
  CHECK(teng_text_shaped_stat(0) == 0 && teng_text_shaped_stat(1) == 0);
  CHECK(teng_text_table_load() == 0); // KONTROL: bos tablo HATA
  CHECK(teng_text_table_add(selam) == 1);
  CHECK(teng_text_table_add("Merhaba d\xC3\xBCnya") == 1);
  const int yuklendi = teng_text_table_load();
  CHECK(yuklendi == 1);
  if (!yuklendi) { kapanis_yakala(); return; }
  CHECK(teng_text_table_load() == 0);     // KONTROL: iki kez HATA
  CHECK(teng_text_table_add("sonra") == 0); // KONTROL: load'dan sonra add HATA
  const double w_sonra = teng_text_width(selam, 1.0);
  int k_selam[4];
  glif::ciz(selam);
  glif::kutu("shaping_selam", k_selam);
  const int ciz1 = teng_text_shaped_stat(0), dus1 = teng_text_shaped_stat(1);
  glif::ciz("Zebra"); // Z tabloda yok -> eski font
  const int ciz2 = teng_text_shaped_stat(0), dus2 = teng_text_shaped_stat(1);
  glif::ciz("Merhaba d\xC3\xBCnya"); // tablodaki Latin metin de shaping'le
  const int ciz3 = teng_text_shaped_stat(0);
  const int kw = k_selam[2] - k_selam[0] + 1;
  std::printf("    [bilgi] shaping: atlas %d glif; سلام genislik %.1f px; cizim: shaping %d -> %d -> %d, eski fonta dusen %d -> %d; "
              "piksel kutusu %dx%d (olcek 4 ile beklenen ~%.0f)\n",
              teng_text_shaped_stat(2), w_sonra, ciz1, ciz2, ciz3, dus1, dus2, kw, k_selam[3] - k_selam[1] + 1, w_sonra * 4.0);
  CHECK(teng_text_shaped_stat(2) > 4);
  CHECK(w_sonra > 0);
  CHECK(ciz1 == 1 && dus1 == 0);
  CHECK(ciz2 == 1 && dus2 == 1); // KONTROL: tablo disi metin eski fonta
  CHECK(ciz3 == 2);
  kapanis_yakala();
  // Eski fontun '?' sayaci YALNIZ yukleme oncesi cizimden: shaping'li cizim ona bir sey eklemedi.
  CHECK(std::strstr(g_kapanis_log, "kapanis (font): 4 kod noktasi") != nullptr);
  if (test::gpu_is_virtual(teng_gpu_name())) { skip("sanal GPU (Apple Paravirtual, CI macOS): glif PIKSELI gercek cihazda olculur"); return; }
  CHECK(kw > 0 && std::fabs(kw - w_sonra * 4.0) < w_sonra * 4.0 * 0.35); // cizilen genislik olculenle uyumlu
}

// Hata ayiklama hizli sarmasi: TULPAR_ENGINE_HIZ=4 (masaustu; Android'de yalniz
// debug APK'da debug.tulpar.hiz) kurulumda zaman olcegini kurar; 60 karede 240
// sabit sim adimi (buyuk adim DEGIL). 8x'te kare basina 8 adim (tavan
// ceil+1 = 9; eskiden 4'te kirpilirdi). POZITIF KONTROL: degisken yokken 60 kare
// = 60 adim — yani 240 olcumu ortam degiskeninden geliyor.
static void hiz_env(const char *v) {
#if defined(_WIN32)
  _putenv_s("TULPAR_ENGINE_HIZ", v ? v : "");
#else
  if (v) setenv("TULPAR_ENGINE_HIZ", v, 1); else unsetenv("TULPAR_ENGINE_HIZ");
#endif
}
static int hiz_kosu(const char *env, double olcek_sonra, int *adim_8x) {
  hiz_env(env);
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("hiz", kW, kH)) { hiz_env(nullptr); return -1; }
  hiz_env(nullptr);
  run_frames(60);
  const int n = teng_sim_tick();
  if (olcek_sonra > 0) {
    teng_time_scale(olcek_sonra);
    run_frames(10);
    *adim_8x = teng_sim_tick() - n;
  }
  teng_shutdown();
  return n;
}
ENGINE_TEST(bridge_debug_speed_env_runs_more_fixed_steps) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  int a8 = 0, yok = 0;
  const int n4 = hiz_kosu("4", 8.0, &a8);
  if (n4 < 0) { skip("Vulkan cihazi/kurulum yok"); return; }
  const int n1 = hiz_kosu(nullptr, 0.0, &yok);
  std::printf("    [bilgi] hizli sarma: TULPAR_ENGINE_HIZ=4 -> 60 karede %d sim adimi, olcek 8 -> 10 karede %d; degiskensiz (pozitif kontrol) %d\n",
              n4, a8, n1);
  CHECK(n4 == 240);
  CHECK(a8 == 80);
  CHECK(n1 == 60);
}

// Sahne varligini gizle/goster (oyunda yikilan kale): gizli varlik cizilmez ve
// govdesi fizikten cikar — yukaridan atilan isin artik ona CARPMAZ; geri
// gosterince hem cizim hem carpisma doner. POZITIF KONTROL: gizlemeden once
// ayni isin duvara carpiyor (yani "carpmadi" olcumu isinin yanlis yere
// atilmasindan gelmiyor). Olcek/renk/ilkel okuyuculari blob'daki degerleri verir.
ENGINE_TEST(bridge_scene_entity_hide_removes_draw_and_body) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  static SystemArena arena;
  if (arena.capacity() == 0) arena.reserve(64u << 20, "sahne_gizle");
  char src[768], blob[768];
  std::snprintf(src, sizeof src, "%s/editor.sahne", assets_dir());
  std::snprintf(blob, sizeof blob, "%s/_gizle_test.sahneb", assets_dir());
  static content::SceneDesc desc;
  content::SceneError serr{};
  if (!content::scene_load(arena, src, &desc, &serr) || !content::scene_blob_save(arena, desc, blob, &serr)) {
    std::printf("    [bilgi] sahne: %s\n", serr.msg);
    CHECK(false);
    return;
  }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("sahne gizle", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  CHECK(teng_scene_load(blob) == 1);
  const int duvar = teng_scene_find("duvar_sabit");
  const int kup = teng_scene_find("kup_dusen");
  CHECK(duvar >= 0 && kup >= 0);
  if (duvar < 0 || kup < 0) { teng_shutdown(); return; }
  run_frames(2);
  const double x = teng_scene_x(duvar), z = teng_scene_z(duvar);
  const double d0 = teng_raycast(x, 6, z, 0, -1, 0, 20, 0);
  const int s0 = teng_ray_scene();
  const int draws0 = teng_draw_count();
  CHECK(teng_scene_visible(kup) == 1);
  CHECK(teng_scene_set_visible(duvar, 0) == 1 && teng_scene_set_visible(kup, 0) == 1);
  run_frames(2);
  const double d1 = teng_raycast(x, 6, z, 0, -1, 0, 20, 0);
  const int s1 = teng_ray_scene();
  const int draws1 = teng_draw_count();
  CHECK(teng_scene_set_visible(duvar, 1) == 1 && teng_scene_set_visible(kup, 1) == 1);
  run_frames(2);
  const double d2 = teng_raycast(x, 6, z, 0, -1, 0, 20, 0);
  const int s2 = teng_ray_scene();
  const int draws2 = teng_draw_count();
  std::printf("    [bilgi] gizle: isin duvar %.2f m (sahne #%d) -> gizli %.2f m (#%d) -> geri %.2f m (#%d); cizim %d -> %d -> %d; "
              "kup olcek %.2f renk %06x ilkel %d\n",
              d0, s0, d1, s1, d2, s2, draws0, draws1, draws2, teng_scene_sx(kup), teng_scene_tint(kup), teng_scene_primitive(kup));
  CHECK(s0 == duvar && d0 > 0);             // pozitif kontrol: once carpiyor
  CHECK(s1 != duvar);                       // gizliyken govde yok
  CHECK(draws1 == draws0 - 1);              // kup cizilmedi (duvarin cizimi yok)
  CHECK(s2 == duvar && std::fabs(d2 - d0) < 1e-4 && draws2 == draws0);
  CHECK(teng_scene_tint(kup) == 0xFFFFFF && teng_scene_primitive(kup) == -1 && teng_scene_sx(kup) > 0);
  // Yalniz cizim gizleme: kup cizilmez ama duvarin govdesi fizikte kalir (isin yine carpar).
  CHECK(teng_scene_drawn(kup) == 1);
  CHECK(teng_scene_set_drawn(duvar, 0) == 1 && teng_scene_set_drawn(kup, 0) == 1 && teng_scene_drawn(kup) == 0);
  run_frames(2);
  const double d3 = teng_raycast(x, 6, z, 0, -1, 0, 20, 0);
  const int s3 = teng_ray_scene();
  const int draws3 = teng_draw_count();
  CHECK(teng_scene_set_drawn(duvar, 1) == 1 && teng_scene_set_drawn(kup, 1) == 1);
  run_frames(2);
  const int draws4 = teng_draw_count();
  std::printf("    [bilgi] cizme: isin duvar %.2f m (#%d), cizim %d -> %d\n", d3, s3, draws3, draws4);
  CHECK(s3 == duvar && std::fabs(d3 - d0) < 1e-4);   // cizilmiyor ama govde yerinde
  CHECK(draws3 == draws0 - 1 && draws4 == draws0);    // kup cizilmedi, geri cizildi
  const int h0 = teng_error_count();
  CHECK(teng_scene_set_visible(9999, 0) == 0 && teng_error_count() == h0 + 1);
  CHECK(teng_scene_set_drawn(9999, 0) == 0 && teng_error_count() == h0 + 2);
  teng_shutdown();
}

// U10 B4b: sahne varligini tasi / dondur. duvar_sabit (sabit govde, yari boyut 2 x 0.75 x 0.25: X boyunca uzun)
// tasininca ISIN yeni yerde ona carpar, eski yerde carpmaz; Y'de 90 derece donunce uzun ekseni Z'ye gecer. Govde
// ve cizim ayni kaynaktan (entity_matrix) okundugu icin teng_scene_x da yeni yeri verir; home_x yazarinkinde kalir.
// POZITIF KONTROL: ayni isinlar hareketten ONCE eski durumu olcer (once (x+1.5) carpar, (z+1.5) carpmaz). Dinamik
// govdeli kup ve sinir disi indeks reddedilir (hata sayilir), yeniden yukleme her seyi yazarin yerine dondurur.
static bool duvara_carpar(int duvar, double x, double z) {
  const double d = teng_raycast(x, 6, z, 0, -1, 0, 20, 0);
  return d > 0 && teng_ray_scene() == duvar;
}
ENGINE_TEST(bridge_scene_entity_move_and_rotate_with_control) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  static SystemArena arena;
  if (arena.capacity() == 0) arena.reserve(64u << 20, "sahne_tasi");
  char src[768], blob[768];
  std::snprintf(src, sizeof src, "%s/editor.sahne", assets_dir());
  std::snprintf(blob, sizeof blob, "%s/_tasi_test.sahneb", assets_dir());
  static content::SceneDesc desc;
  content::SceneError serr{};
  if (!content::scene_load(arena, src, &desc, &serr) || !content::scene_blob_save(arena, desc, blob, &serr)) {
    std::printf("    [bilgi] sahne: %s\n", serr.msg);
    CHECK(false);
    return;
  }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("sahne tasi", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  CHECK(teng_scene_load(blob) == 1);
  const int duvar = teng_scene_find("duvar_sabit"), kup = teng_scene_find("kup_dusen"), lamba = teng_scene_find("lamba_kirmizi");
  CHECK(duvar >= 0 && kup >= 0 && lamba >= 0);
  if (duvar < 0 || kup < 0 || lamba < 0) { teng_shutdown(); return; }
  run_frames(2);
  const double x = teng_scene_x(duvar), y = teng_scene_y(duvar), z = teng_scene_z(duvar);
  // Kontrol: isinlar once yazar durumunu olcuyor.
  const bool once_uzun = duvara_carpar(duvar, x + 1.5, z), once_yan = duvara_carpar(duvar, x, z + 1.5);
  CHECK(once_uzun && !once_yan);
  // Tasi.
  const double nx = x + 10;
  CHECK(teng_scene_set_pos(duvar, nx, y, z) == 1);
  run_frames(1);
  const bool eski = duvara_carpar(duvar, x, z), yeni = duvara_carpar(duvar, nx, z);
  CHECK(!eski && yeni);
  CHECK(std::fabs(teng_scene_x(duvar) - nx) < 1e-4 && std::fabs(teng_scene_home_x(duvar) - x) < 1e-4);
  // Dondur: 90 derece Y -> uzun eksen Z'ye.
  CHECK(teng_scene_set_rot(duvar, 0, 90, 0) == 1);
  run_frames(1);
  const bool r_uzun = duvara_carpar(duvar, nx + 1.5, z), r_yan = duvara_carpar(duvar, nx, z + 1.5);
  CHECK(!r_uzun && r_yan);
  CHECK(std::fabs(teng_scene_x(duvar) - nx) < 1e-4); // donus konumu bozmaz
  // Goreli: 0'dan iki kez 45 = 90 (birikiyor).
  CHECK(teng_scene_set_rot(duvar, 0, 0, 0) == 1 && teng_scene_rotate(duvar, 0, 45, 0) == 1 && teng_scene_rotate(duvar, 0, 45, 0) == 1);
  run_frames(1);
  const bool g_uzun = duvara_carpar(duvar, nx + 1.5, z), g_yan = duvara_carpar(duvar, nx, z + 1.5);
  CHECK(!g_uzun && g_yan);
  // Govdesiz varlik (isik) tasinir.
  CHECK(teng_scene_set_pos(lamba, 1, 3, 1) == 1 && std::fabs(teng_scene_y(lamba) - 3) < 1e-4);
  // Ret: dinamik govde ve sinir disi indeks HATA, yer degismez.
  const double kx = teng_scene_x(kup);
  const int h0 = teng_error_count();
  CHECK(teng_scene_set_pos(kup, kx + 3, 5, 0) == 0 && teng_scene_rotate(kup, 0, 10, 0) == 0);
  CHECK(teng_scene_set_pos(9999, 0, 0, 0) == 0);
  CHECK(teng_error_count() == h0 + 3);
  CHECK(std::fabs(teng_scene_x(kup) - kx) < 0.5); // fizik tasiyor; isinlanmadi
  // Yeniden yukleme: yazarin yeri.
  CHECK(teng_scene_unload() == 1 && teng_scene_load(blob) == 1);
  run_frames(1);
  const bool geri = duvara_carpar(duvar, x + 1.5, z);
  std::printf("    [bilgi] sahne tasi: once uzun %d yan %d; tasininca eski %d yeni %d; 90 derece uzun %d yan %d; 45+45 uzun %d yan %d; "
              "yeniden yukleme %d (x %.2f)\n",
              once_uzun, once_yan, eski, yeni, r_uzun, r_yan, g_uzun, g_yan, geri, teng_scene_x(duvar));
  CHECK(geri && std::fabs(teng_scene_x(duvar) - x) < 1e-4);
  teng_shutdown();
}

// Kopru varligini gizle: CIZILMEZ ama govdesi fizikte kalir (oyunda fizik kutusu
// gizlenir, ustune yuzlu karakter konur). Cizim sayisi bir azalir, isin hala
// govdeye carpar; geri gosterince cizim doner. POZITIF KONTROL: gizlemeden once
// cizim sayisi ve isin isabeti olculur (azalma kurulumdan gelmiyor).
// --- A8: sahne animatoru koprude (betikten tetik / parametre / durum) ---------------------------------------------------------
// Gecici sahne: karakter_kup.gltf + tetikli animator (bekle --zipla--> vur --bitince--> bekle) + animatorsuz ikinci varlik. Kapi:
// sahne yuklenince animator bekle'de; teng_scene_animator_trigger -> sonraki adimda 'vur'; sayi parametresi yazilir.
// KONTROL: olmayan tetik, tetige sayi yazmak, animatorsuz varlik -> 0 + HATA sayaci artar (sessiz basari degil).
ENGINE_TEST(bridge_scene_animator_tetik_param_durum) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  static SystemArena arena;
  if (arena.capacity() == 0) arena.reserve(64u << 20, "sahne_animator");
  char dir[512], yol[768], blob[768];
  if (!tmp_mkdir(dir, sizeof dir, "kopru_sahne_anim")) { CHECK(false); return; }
  {
    char kaynak[768];
    std::snprintf(kaynak, sizeof kaynak, "%s/karakter_kup.gltf", assets_dir());
    std::snprintf(yol, sizeof yol, "%s/kup.gltf", dir);
    std::FILE *f = std::fopen(kaynak, "rb"), *g2 = std::fopen(yol, "wb");
    static char b[1 << 16];
    size_t n;
    while (f && g2 && (n = std::fread(b, 1, sizeof b, f)) > 0) std::fwrite(b, 1, n, g2);
    if (f) std::fclose(f);
    if (g2) std::fclose(g2);
    if (!f) { skip("tests/assets/karakter_kup.gltf yok"); return; }
    std::snprintf(yol, sizeof yol, "%s/kup.animator", dir);
    std::FILE *a = std::fopen(yol, "wb");
    if (!a) { CHECK(false); return; }
    std::fputs("tulpar-animator 1\nparam zipla tetik tus 1\nparam ofke sayi 0\ndurum bekle klip bekle dongu\ndurum vur klip saldiri tek\n"
               "olay vur 0.1 darbe\ngecis herhangi vur sure 0.1 tetik zipla\ngecis vur bekle sure 0.1 bitince\nbaslangic bekle\n", a);
    std::fclose(a);
  }
  static content::SceneDesc desc;
  static const content::SceneDesc kBos{};   // `desc = SceneDesc{}` yigitta ~470 KB gecici: Clang -Wframe-larger-than (macOS CI)
  desc = kBos;
  std::snprintf(desc.assets[0], sizeof desc.assets[0], "kup.gltf");
  desc.asset_count = 1;
  for (int k = 0; k < 2; k++) {
    content::SceneEntity e;
    std::snprintf(e.name, sizeof e.name, k == 0 ? "kahraman" : "heykel");
    e.components = content::kSceneModel | content::kSceneAnim;
    e.asset = 0;
    e.pos = Vec3{k * 3.0f, 0, 0};
    if (k == 0) std::snprintf(e.anim_ctrl, sizeof e.anim_ctrl, "kup.animator");
    desc.entities[desc.entity_count++] = e;
  }
  std::snprintf(blob, sizeof blob, "%s/sahne.sahneb", dir);
  content::SceneError serr{};
  if (!content::scene_blob_save(arena, desc, blob, &serr)) { std::printf("    [bilgi] sahne: %s\n", serr.msg); CHECK(false); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("sahne animator", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  CHECK(teng_scene_load(blob) == 1);
  const int kahraman = teng_scene_find("kahraman"), heykel = teng_scene_find("heykel");
  CHECK(kahraman >= 0 && heykel >= 0);
  if (kahraman < 0 || heykel < 0) { teng_shutdown(); return; }
  run_frames(2);
  char once[32];
  std::snprintf(once, sizeof once, "%s", teng_scene_animator_state(kahraman));
  CHECK(!std::strcmp(once, "bekle") && teng_scene_animator_state(heykel)[0] == 0);
  CHECK(teng_scene_animator_trigger(kahraman, "zipla") == 1);
  run_frames(2);
  char sonra[32];
  std::snprintf(sonra, sizeof sonra, "%s", teng_scene_animator_state(kahraman));
  CHECK(!std::strcmp(sonra, "vur"));
  CHECK(teng_scene_animator_param(kahraman, "ofke", 2.0) == 1);
  const int hata0 = teng_error_count();
  CHECK(teng_scene_animator_trigger(kahraman, "yok") == 0);
  CHECK(teng_scene_animator_param(kahraman, "zipla", 1.0) == 0);
  CHECK(teng_scene_animator_trigger(heykel, "zipla") == 0);
  const int hata1 = teng_error_count();
  std::printf("    [bilgi] sahne animatoru: %s -> tetik -> %s; red edilen 3 cagri %d HATA\n", once, sonra, hata1 - hata0);
  CHECK(hata1 - hata0 == 3);
  // A8c KODSUZ TUS: `param zipla tetik tus 1` — betik cagrisi olmadan 1 tusu (penceresizde teng_key_test_press) 'vur'a gecirir.
  // KONTROL: 'bekle'ye donduktan sonra tussuz kareler durumu degistirmez; bilinmeyen tus adi HATA.
  int dondu = 0;
  for (int k = 0; k < 600 && !dondu; k++) { run_frames(1); dondu = !std::strcmp(teng_scene_animator_state(kahraman), "bekle"); }
  CHECK(dondu);
  // 3b: sahne animatoru OLAYI betige (eng_scene_animator_event): 'vur' fazi 0.1'i gecti -> "darbe" bir kez, sonra bos.
  char olay1[32];
  std::snprintf(olay1, sizeof olay1, "%s", teng_scene_animator_event(kahraman));
  const char *olay2 = teng_scene_animator_event(kahraman);
  std::printf("    [bilgi] sahne animator olayi: '%s' sonra '%s'; animatorsuz '%s'\n", olay1, olay2, teng_scene_animator_event(heykel));
  CHECK(!std::strcmp(olay1, "darbe") && olay2[0] == 0 && teng_scene_animator_event(heykel)[0] == 0);
  run_frames(5);
  CHECK(!std::strcmp(teng_scene_animator_state(kahraman), "bekle"));   // KONTROL: tussuz
  teng_key_test_press("1");
  run_frames(3);
  char tusla[32];
  std::snprintf(tusla, sizeof tusla, "%s", teng_scene_animator_state(kahraman));
  const int hata2 = teng_error_count();
  teng_key_test_press("YOKTUS");
  std::printf("    [bilgi] kodsuz tus 1: bekle -> %s; bilinmeyen tus %d HATA\n", tusla, teng_error_count() - hata2);
  CHECK(!std::strcmp(tusla, "vur") && teng_error_count() - hata2 == 1);
  teng_shutdown();
}

ENGINE_TEST(bridge_entity_hide_skips_draw_keeps_body) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("varlik gizle", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  const int kutu = teng_spawn_box(0, 1, 0, 0.5, 0.5, 0.5, 0, 0x2080ffff);
  run_frames(2);
  const int c0 = teng_draw_count();
  const double d0 = teng_raycast(0, 6, 0, 0, -1, 0, 20, 0);
  const int r0 = teng_ray_id();
  teng_set_visible(kutu, 0);
  run_frames(2);
  const int c1 = teng_draw_count();
  const double d1 = teng_raycast(0, 6, 0, 0, -1, 0, 20, 0);
  const int r1 = teng_ray_id();
  const int v1 = teng_visible(kutu);
  teng_set_visible(kutu, 1);
  run_frames(2);
  const int c2 = teng_draw_count();
  std::printf("    [bilgi] varlik gizle: cizim %d -> %d -> %d, isin %.2f m (#%d) gizliyken %.2f m (#%d)\n", c0, c1, c2, d0, r0, d1, r1);
  CHECK(r0 == kutu && d0 > 0);       // pozitif kontrol
  CHECK(c1 == c0 - 1 && v1 == 0);    // cizilmedi
  CHECK(r1 == kutu && std::fabs(d1 - d0) < 1e-4); // govde yerinde
  CHECK(c2 == c0 && teng_visible(kutu) == 1);
  teng_shutdown();
}

// Cizilen boy (eng_drawn_height): oyunun gorunurluk kapisi bununla olcer. Hikaye modunda
// boss gorseli 0.1 x boy olcekle kurulup HIC buyutulmuyordu (20 kat kucuk, sahada yalniz can
// cubugu; Tuzaklar 8df). Iskeletli + klipli model (yukleme sonrasi kalici kopya yolundan,
// Tuzaklar 8dd) olcek 2.0'da sinir kutusu x 2 boyunda; olcek 0.1'de 20 kat kisa (POZITIF
// KONTROL: olcek gercekten olculuyor, sabit donmuyor); gizlenince 0; olu id HATA + 0.
ENGINE_TEST(bridge_drawn_height_follows_scale_and_visibility) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("cizilen boy", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  char skin[768];
  std::snprintf(skin, sizeof skin, "%s/skin_tube.gltf", assets_dir());
  const int m = teng_load_model(skin);
  CHECK(m >= 0);
  const int e0 = teng_error_count();
  const int a = teng_spawn_model(m, 0, 0, 0, 2.0, 0xFFFFFFFF);
  teng_set_anim(a, 0, 1.0, 1);
  const int kutu = teng_spawn_box(2, 1, 0, 0.5, 0.75, 0.5, 0, 0x2080ffff);
  teng_camera(0, 1.2, 5.0, 0.5, 1.0, 0);
  run_frames(2);
  const double h_tam = teng_drawn_height(a);
  const double h_kutu = teng_drawn_height(kutu);
  teng_set_scale(a, 0.1);
  run_frames(1);
  const double h_kucuk = teng_drawn_height(a);
  teng_set_visible(a, 0);
  const double h_gizli = teng_drawn_height(a);
  teng_set_visible(a, 1);
  teng_despawn(a);
  const double h_olu = teng_drawn_height(a);
  std::printf("    [bilgi] cizilen boy: model x2.0 %.3f m, x0.1 %.3f m (oran %.3f), gizli %.3f, kutu %.2f m, olu id %.1f\n",
              h_tam, h_kucuk, h_tam > 0 ? h_kucuk / h_tam : -1.0, h_gizli, h_kutu, h_olu);
  CHECK(h_tam > 0.1);
  CHECK(std::fabs(h_kucuk / h_tam - 0.05) < 1e-3);   // pozitif kontrol: olcek olculuyor
  CHECK(h_gizli == 0.0);
  CHECK(std::fabs(h_kutu - 1.5) < 1e-4);
  CHECK(h_olu == 0.0 && teng_error_count() == e0 + 1);
  teng_shutdown();
}

// teng_local_day (yerel_gun, Kup-Kure gunluk gorevleri A9): motor kurulmadan calisir ve platformun
// yerel takvim gunuyle ayni (dilim davranisi platform_local_day_follows_timezone'da olculur).
ENGINE_TEST(bridge_local_day_matches_platform) {
  const int a = teng_local_day();
  const int b = (int)platform::local_day_index(-1);
  CHECK(a == b || a + 1 == b);   // gece yarisi tam arada gecerse bir gun ileri
  CHECK(a > 20000);              // 2024 sonrasi (duvar saati gercekten okunuyor)
}

// --- teng_physics_reset (fizik_sifirla; A6 2026-10-18, Tuzaklar 8dg) — KOPRU yarisi -------------
// physics_reset_world_makes_history_irrelevant sim::Physics'i olcer; bu kapi koprunun sozlesmesini
// olcer (A13 incelemesi, 2026-10-19: koprude testi yoktu). Iddia: (1) govdeli canli varlik varken ve
// kare icindeyken REDDEDER (0 + HATA, hicbir sey degismez); (2) kabul edince bir sonraki "bolum"
// ayni surecte gecmis oynanmis olsa da taze oturumla BIT-TAM ayni sonucu verir. Pozitif kontrol:
// ret yollari hata sayacini gercekten artiriyor (kabul yolu artirmiyor) ve ayni gecmis
// SIFIRLAMASIZ kosulunca bolum farkli cikiyor (kapi gecmise bagliligi gercekten goruyor). Olculdu
// (RTX 5080 makinesi / Linux x86_64, 2026-10-19): taze ve gecmis+sifirla top (2.777236 0.390445
// 1.562242), 20 temas; sifirlamasiz (2.829632 0.396390 1.438198), 23 temas.
namespace {
struct SifirIz {
  double x = 0, y = 0, z = 0;
  uint64_t h = 0;
  int carp = 0;
};
SifirIz sifir_bolumu() {
  SifirIz iz{};
  int ids[9];
  int n = 0;
  ids[n++] = teng_spawn_ground(20, 0xffffffff);
  const int top = teng_spawn_sphere(0.3, 3.0, 0.1, 0.4, 1, 0xff0000ff);
  ids[n++] = top;
  for (int i = 0; i < 7; i++)
    ids[n++] = teng_spawn_box((double)(i % 3) * 0.3, 1.0 + (double)i * 1.05, (double)(i % 2) * 0.2, 0.3, 0.3, 0.3, 1, 0x00ff00ff);
  teng_set_velocity(top, 1.5, 0, 0.25);
  uint64_t h = 1469598103934665603ull;
  for (int k = 0; k < 120; k++) {
    run_frames(1);
    const int c = teng_collision_count();
    iz.carp += c;
    // Varlik id'si nesil etiketli ve gecmise bagli (yuva/nesil): ozete BOLUM ICI sira girer.
    // Kare ici sira SIRALANARAK (N2b, 2026-10-23): ham teng_collision_* sorgusu Jolt geri cagrimlarinin
    // is parcacigi sirasini verir (yalniz betik kancalari siralanir, bound_dispatch). Ham sirayi ozetlemek
    // kapiyi DALGALI yapiyordu: tam koşumda ve "bridge_physics" suzgecinde bir kez dustu (konum ve temas
    // sayisi esit, yalniz sira farkli), tek basina gecti.
    int cift[64];
    int cn = 0;
    for (int i = 0; i < c && cn < 64; i++) {
      const int a = teng_collision_a(i), b = teng_collision_b(i);
      int ia = -1, ib = -1;
      for (int j = 0; j < n; j++) { if (ids[j] == a) ia = j; if (ids[j] == b) ib = j; }
      cift[cn++] = ia < ib ? ia * 16 + ib : ib * 16 + ia;
    }
    std::sort(cift, cift + cn);
    for (int i = 0; i < cn; i++) h = (h ^ (uint64_t)(uint32_t)(cift[i] + 17)) * 1099511628211ull;
  }
  for (int i = 1; i < n; i++) {
    double p[3] = {teng_x(ids[i]), teng_y(ids[i]), teng_z(ids[i])};
    uint64_t b[3];
    std::memcpy(b, p, sizeof b);
    for (uint64_t v : b) h = (h ^ v) * 1099511628211ull;
  }
  iz.x = teng_x(top);
  iz.y = teng_y(top);
  iz.z = teng_z(top);
  iz.h = h;
  for (int i = 0; i < n; i++) teng_despawn(ids[i]);
  return iz;
}
// Gecmis: 30 kutu kurulur, 20 kare, karisik sirayla silinir.
void sifir_gecmisi() {
  int ids[30];
  for (int i = 0; i < 30; i++) ids[i] = teng_spawn_box((double)(i % 6), 2.0 + (double)(i / 6), 0, 0.3, 0.3, 0.3, 1, 0x0000ffff);
  run_frames(20);
  for (int i = 1; i < 30; i += 2) teng_despawn(ids[i]);
  for (int i = 28; i >= 0; i -= 2) teng_despawn(ids[i]);
}
} // namespace

ENGINE_TEST(bridge_physics_reset_refuses_live_bodies_and_restores_fresh_world) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("fizik sifirlama (taze)", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  const SifirIz taze = sifir_bolumu();
  teng_shutdown();

  teng_set_headless(100000, nullptr);
  CHECK(teng_init("fizik sifirlama (gecmis + sifirla)", kW, kH));
  sifir_gecmisi();
  const int e0 = teng_error_count();
  const int canli = teng_spawn_box(0, 3, 0, 0.3, 0.3, 0.3, 1, 0xffffffff);
  const int ret_canli = teng_physics_reset();
  const int e1 = teng_error_count();
  teng_despawn(canli);
  teng_frame_begin();
  const int ret_kare = teng_physics_reset();
  teng_frame_end();
  const int e2 = teng_error_count();
  const int kabul = teng_physics_reset();
  const int e3 = teng_error_count();
  const SifirIz sif = sifir_bolumu();
  teng_shutdown();

  teng_set_headless(100000, nullptr);
  CHECK(teng_init("fizik sifirlama (gecmis, sifirlamasiz kontrol)", kW, kH));
  sifir_gecmisi();
  const SifirIz ham = sifir_bolumu();
  teng_shutdown();

  std::printf("    [bilgi] fizik_sifirla: taze top (%.6f %.6f %.6f) ozet %016llx carp %d | gecmis+sifirla (%.6f %.6f %.6f) %016llx %d | "
              "gecmis, sifirlamasiz (%.6f %.6f %.6f) %016llx %d | ret canli/kare %d/%d, kabul %d, hata +%d/+%d/+%d\n",
              taze.x, taze.y, taze.z, (unsigned long long)taze.h, taze.carp, sif.x, sif.y, sif.z, (unsigned long long)sif.h, sif.carp, ham.x,
              ham.y, ham.z, (unsigned long long)ham.h, ham.carp, ret_canli, ret_kare, kabul, e1 - e0, e2 - e1, e3 - e2);
  CHECK(ret_canli == 0 && e1 == e0 + 1); // govdeli varlik canli: ret + HATA
  CHECK(ret_kare == 0 && e2 == e1 + 1);  // kare icinde: ret + HATA
  CHECK(kabul == 1 && e3 == e2);         // bos dunya, kare disi: kabul, hata yok
  CHECK(taze.carp > 0);                  // bolum gercekten temas uretiyor (ozet bos degil)
  CHECK(sif.x == taze.x && sif.y == taze.y && sif.z == taze.z && sif.h == taze.h && sif.carp == taze.carp);
  CHECK(ham.h != taze.h); // pozitif kontrol: sifirlamasiz gecmis bolumu gercekten degistiriyor
}

// teng_image_load yol anahtari (A13 incelemesi, 2026-10-19): yuva yolu 128 bayttı ve kesiliyordu —
// ayni 127+ karakterlik yol her cagrida yeni yuva aliyordu (olculdu: TMPDIR scratchpad'de
// bridge_ui_image_draws_srgb_png_like_rect "ayni yol ayni tutamac" DUSTU, kisa TMPDIR'de gecti).
// Kapi: ~200 karakterlik yol ("/." tekrari) ayni tutamaci verir — eski 128 baytlik yuvayi asar ama
// Windows'un MAX_PATH'inin (260) altinda kalir: CI Windows'ta 306 baytlik yol dosya acmada
// dusuyordu (2026-10-30, "resim yuklenemedi"), yani kapi yolu degil isletim sistemini olcuyordu. Yuvaya
// sigmayan yol HATA + -1 (sessiz kesme yok). Pozitif kontrol: ayni dosyanin KISA yolu farkli
// anahtar -> farkli tutamac (karsilastirma gercekten yolu olcuyor).
ENGINE_TEST(bridge_image_long_path_dedups_and_rejects_overflow) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("uzun resim yolu", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  char dir[512], kisa[600];
  static char uzun[1400], asiri[1400];
  CHECK(tmp_mkdir(dir, sizeof dir, "uzun_yol"));
  std::snprintf(kisa, sizeof kisa, "%s/a.png", dir);
  uint8_t rgba[2 * 2 * 4];
  for (int i = 0; i < 16; i++) rgba[i] = (uint8_t)(i * 16);
  CHECK(png_yaz(kisa, 2, 2, rgba));
  int n = std::snprintf(uzun, sizeof uzun, "%s", dir);
  while (n < 200) n += std::snprintf(uzun + n, sizeof uzun - (size_t)n, "/.");
  std::snprintf(uzun + n, sizeof uzun - (size_t)n, "/a.png");
  n = std::snprintf(asiri, sizeof asiri, "%s", dir);
  while (n < 700) n += std::snprintf(asiri + n, sizeof asiri - (size_t)n, "/.");
  std::snprintf(asiri + n, sizeof asiri - (size_t)n, "/a.png");
  const int e0 = teng_error_count();
  const int a = teng_image_load(uzun);
  const int b = teng_image_load(uzun);
  const int k = teng_image_load(kisa);
  const int e1 = teng_error_count();
  const int x = teng_image_load(asiri);
  const int e2 = teng_error_count();
  std::printf("    [bilgi] uzun yol %u bayt -> %d/%d, kisa yol -> %d, %u bayt -> %d (hata +%d)\n", (unsigned)std::strlen(uzun), a, b, k,
              (unsigned)std::strlen(asiri), x, e2 - e1);
  CHECK(a >= 0 && b == a);         // ayni uzun yol ayni tutamac
  CHECK(k >= 0 && k != a);         // pozitif kontrol: farkli yol dizgisi farkli anahtar
  CHECK(e1 == e0);
  CHECK(x == -1 && e2 == e1 + 1);  // sigmayan yol: HATA + -1, kesilip yuklenmez
  teng_shutdown();
}

// --- 3B ses koprude (2026-11-04) -------------------------------------------------
// eng_audio_play_3d / position / listener / 3d. Olcu: NULL arka uc, son blogun kanal
// tepeleri. (1) elle dinleyici orijinde -Z'ye bakarken +X'teki ses SAGDA (sag tepe >=
// 3x sol), (2) eng_audio_position ile -X'e tasinan ses SOLDA, (3) dinleyici KAMERAYI
// izlerken (bakis 0 verilince) kamera +X'e bakar, ayni ses (-X) artik ARKADA: iki
// kanal yakin (panlama on/arka ayirmaz), (4) HRTF acikken (eng_audio_3d hrtf) 3 kHz
// tonda yine sag/sol dogru, (5) gecersiz mesafe HATA + false. KONTROL: duz (3B olmayan) ses iki
// kanalda ESIT. Kapanis satiri sayar.
ENGINE_TEST(bridge_audio_3d_direction_follows_listener) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  setenv("TULPAR_ENGINE_AUDIO_NULL", "1", 1);
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("3b ses", kW, kH)) { unsetenv("TULPAR_ENGINE_AUDIO_NULL"); skip("Vulkan cihazi/kurulum yok"); return; }
  CHECK(teng_audio_open(0, 0) == 1);
  const int ton = teng_audio_tone(300, 2.0);
  auto kare = [] { teng_frame_begin(); teng_frame_end(); };
  // OLCUM SES IS PARCACIGININ ILERLEMESINE BAGLI (2026-11-22): eskiden 60 ms uyku + kare + 60 ms uykuydu; macOS CI'da (PR #157,
  // koşum 45044002433) dinleyici kameraya baglandiktan sonra okunan tepe bir onceki durumla BIREBIR ayniydi (sol 0.0600 sag 0.0000):
  // ses is parcacigi yeni dinleyiciyi karistirmadan bayat blok okunmustu. Artik kare (dinleyici/konum guncellemesi) sonrasi geri cagirma
  // sayaci en az 3 blok ilerleyene kadar beklenir (en cok 2 s); okunan son blok guncellemeden SONRA karistirilmis olur.
  auto olc = [&](double *l, double *r) {
    kare();
    const long long c0 = teng_debug_audio_callbacks();
    for (int i = 0; i < 200 && teng_debug_audio_callbacks() < c0 + 3; i++) platform::thread_sleep_us(10000);
    CHECK(teng_debug_audio_callbacks() >= c0 + 3);   // ses is parcacigi gercekten ilerledi (yoksa olcum bayat)
    *l = teng_debug_audio_peak_channel(0);
    *r = teng_debug_audio_peak_channel(1);
  };
  double l = 0, r = 0;
  // KONTROL: duz ses ortada
  int v = teng_audio_play(ton, 0.3, 1);
  olc(&l, &r);
  std::printf("    [bilgi] duz ses: sol %.4f sag %.4f\n", l, r);
  CHECK(l > 0.05 && std::fabs(l - r) < 1e-4);
  teng_audio_stop(v);
  teng_audio_listener(0, 0, 0, 0, 0, -1);
  CHECK(teng_audio_3d(1.0, 100.0, 0) == 1);
  v = teng_audio_play_3d(ton, 5, 0, 0, 0.6, 1);
  CHECK(v > 0);
  olc(&l, &r);
  std::printf("    [bilgi] 3B +X: sol %.4f sag %.4f\n", l, r);
  CHECK(r > 0.02 && r > 3.0 * l);
  teng_audio_position(v, -5, 0, 0);
  olc(&l, &r);
  std::printf("    [bilgi] 3B -X (tasindi): sol %.4f sag %.4f\n", l, r);
  CHECK(l > 0.02 && l > 3.0 * r);
  // Kamerayi izle: kamera orijinden +X'e baksin -> -X'teki ses ARKADA.
  teng_audio_listener(0, 0, 0, 0, 0, 0);
  teng_camera(0, 0, 0, 10, 0, 0);
  olc(&l, &r);
  std::printf("    [bilgi] kamera +X'e bakiyor, ses -X (arkada): sol %.4f sag %.4f\n", l, r);
  CHECK(l > 0.01 && std::fabs(l - r) / (l > r ? l : r) < 0.15);
  teng_audio_stop(v);
  // HRTF
  teng_audio_listener(0, 0, 0, 0, 0, -1);
  CHECK(teng_audio_3d(1.0, 100.0, 1) == 1);
  // HRTF'de duzey farki (ILD) frekansa bagli: 300 Hz'de kafa golgesi kucuk (olculdu:
  // sag/sol 1.7x — fiziksel olarak dogru), 3 kHz'de belirgin.
  const int ton_tiz = teng_audio_tone(3000, 2.0);
  v = teng_audio_play_3d(ton_tiz, 5, 0, 0, 0.6, 1);
  olc(&l, &r);
  std::printf("    [bilgi] HRTF +X (3 kHz): sol %.4f sag %.4f\n", l, r);
  CHECK(r > 0.02 && r > 2.0 * l);
  teng_audio_stop(v);
  const int e0 = teng_error_count();
  CHECK(teng_audio_3d(5.0, 2.0, 0) == 0);
  CHECK(teng_error_count() == e0 + 1);
  kapanis_yakala();
  unsetenv("TULPAR_ENGINE_AUDIO_NULL");
  CHECK(std::strstr(g_kapanis_log, "kapanis (3B ses): 2 cal (HRTF), dinleyici elle") != nullptr);
}

// --- Gorunen sanal cubuk + haric alan + basili tut koprude (Geri bildirim #31) ---
// Olcu: kapanis satiri (cubugun cizildigi kare, haric alanda baslayan parmak) +
// eng_stick_* donusleri. KONTROL: cubuk gorunur DEGILKEN ayni surukleme 0 karede cizilir.
ENGINE_TEST(bridge_stick_visible_exclude_hold) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("cubuk", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  const int e0 = teng_error_count();
  auto kare = [] { teng_frame_begin(); teng_frame_end(); };
  // KONTROL: gorunmezken 3 kare surukleme
  teng_debug_touch(1, 40, (double)kH * 0.5, 1); kare();
  teng_debug_touch(1, 70, (double)kH * 0.5, 1); kare(); kare();
  teng_debug_touch(1, 70, (double)kH * 0.5, 0); kare();
  teng_stick_visible(1);
  teng_debug_touch(2, 40, (double)kH * 0.5, 1); kare();
  teng_debug_touch(2, 80, (double)kH * 0.5 - 20, 1); kare();
  const double sx = teng_stick_x();
  kare();
  teng_debug_touch(2, 80, (double)kH * 0.5 - 20, 0); kare();
  // Haric alan: sag altta dugme
  CHECK(teng_stick_exclude(0, kW - 80, kH - 60, 80, 60) == 1);
  teng_debug_touch(3, kW - 40, kH - 30, 1); kare();
  const int bas_haric = teng_stick_pressed();
  teng_debug_touch(3, kW - 40, kH - 30, 0); kare();
  const int eylem_haric = teng_stick_action();
  // Basili tut
  teng_stick_hold(1);
  teng_debug_touch(4, kW - 120, 40, 1); kare();
  const int b1 = teng_stick_pressed(), a1 = teng_stick_action();
  kare();
  const int b2 = teng_stick_pressed(), a2 = teng_stick_action();
  teng_debug_touch(4, kW - 120, 40, 0); kare();
  const int a3 = teng_stick_action();
  std::printf("    [bilgi] cubuk x %.2f; haric alan: basis %d eylem %d; basili tut: kare1 basis %d eylem %d, kare2 basis %d eylem %d, birakinca %d\n",
              sx, bas_haric, eylem_haric, b1, a1, b2, a2, a3);
  CHECK(sx > 0.2);
  CHECK(bas_haric == 0 && eylem_haric == 0);
  CHECK(b1 == 1 && a1 == 1 && b2 == 0 && a2 == 1 && a3 == 0);
  CHECK(teng_stick_exclude(8, 0, 0, 1, 1) == 0); // sinir disi
  CHECK(teng_error_count() == e0 + 1);
  kapanis_yakala();
  // Gorunmezken (4 kare) 0, gorunurken 3 kare surukleme (birakis karesi cizmez).
  CHECK(std::strstr(g_kapanis_log, "cubuk: haric alanda baslayan 1 parmak, 3 karede cizildi, eylem basili-tut") != nullptr);
}

// --- Sahnenin KAMERA ve SES bilesenleri oyuna geliyor (blob v10, EDITOR-UYGULAMA-PLANI U9) --------
// EDITOR-DURUM matrisi: Kamera "editorde calisir, oyunda kaybolur", Ses "hicbir yerde ses calmaz".
// Olcu: sahne yuklenince ILK kamera uygulanir (goz varligin konumu, aci bilesenden); dongulu 3B ses
// kendiliginden baslar; eng_scene_camera_use ikinci kameraya gecer; eng_scene_sound_play tek seferlik
// sesi calar; bosaltma sahnenin dongulu sesini durdurur. KONTROLLER: kamera bileseni olmayan varliga
// camera_use HATA + 0; ses cihazi KAPALIYKEN yuklenen sahne ses calmaz (sayi 0) ve kamerasiz sahne
// varsayilan kamerayi degistirmez.
ENGINE_TEST(bridge_scene_camera_and_audio_components) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  setenv("TULPAR_ENGINE_AUDIO_NULL", "1", 1);
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("kamera ses", kW, kH)) { unsetenv("TULPAR_ENGINE_AUDIO_NULL"); skip("Vulkan cihazi/kurulum yok"); return; }
  static SystemArena sarena;
  if (sarena.capacity() == 0) sarena.reserve(16u << 20, "bridge_kamera_ses");
  char dir[512], wav[600], sblob[600], sblob2[600];
  CHECK(tmp_mkdir(dir, sizeof dir, "kamera_ses"));
  std::snprintf(wav, sizeof wav, "%s/dongu.wav", dir);
  std::snprintf(sblob, sizeof sblob, "%s/sahne.sahneb", dir);
  std::snprintf(sblob2, sizeof sblob2, "%s/kamerasiz.sahneb", dir);
  CHECK(wav_yaz(wav, 1, 48000, 48000, 0.5f, 330.0f));
  static content::SceneDesc sd;
  content::scene_desc_reset(sd);
  content::SceneEntity e{};
  std::snprintf(e.name, sizeof e.name, "kam_a");
  e.components = content::kSceneCamera;
  e.pos = Vec3{1, 2, 9};
  e.cam_fov = 70.0f; e.cam_near = 0.5f; e.cam_far = 80.0f;
  CHECK(sd.insert_entity(0, e));
  std::snprintf(e.name, sizeof e.name, "kam_b");
  e.pos = Vec3{5, 1, 0};
  e.cam_fov = 40.0f;
  CHECK(sd.insert_entity(1, e));
  content::SceneEntity a{};
  std::snprintf(a.name, sizeof a.name, "selale");
  a.components = content::kSceneAudio;
  std::snprintf(a.audio_clip, sizeof a.audio_clip, "dongu.wav");
  a.audio_volume = 0.5f; a.audio_loop = true; a.audio_spatial = true;
  CHECK(sd.insert_entity(2, a));
  std::snprintf(a.name, sizeof a.name, "zil");
  a.audio_loop = false; a.audio_spatial = false;
  a.audio_pitch = 1.5f; // S1: perde blob'dan karistiriciya (selale 1: komut gonderilmez)
  CHECK(sd.insert_entity(3, a));
  content::SceneError se{};
  CHECK(content::scene_blob_save(sarena, sd, sblob, &se));
  // KONTROL sahnesi: ayni, kamerasiz ve sessiz.
  static content::SceneDesc sd2;
  content::scene_desc_reset(sd2);
  content::SceneEntity z{};
  std::snprintf(z.name, sizeof z.name, "bos");
  CHECK(sd2.insert_entity(0, z));
  CHECK(content::scene_blob_save(sarena, sd2, sblob2, &se));

  // (1) Ses KAPALI: kamera uygulanir, ses calmaz.
  teng_camera(0, 8, 14, 0, 0, 0);
  CHECK(teng_scene_load(sblob) == 1);
  const double kx = teng_camera_x(), ky = teng_camera_y(), kz = teng_camera_z(), fov = teng_camera_fov_get();
  CHECK(std::fabs(kx - 1) < 1e-4 && std::fabs(ky - 2) < 1e-4 && std::fabs(kz - 9) < 1e-4 && std::fabs(fov - 70.0) < 1e-3);
  teng_scene_unload();
  // (2) Ses ACIK.
  CHECK(teng_audio_open(0, 0) == 1);
  CHECK(teng_scene_load(sblob) == 1);
  run_frames(3);
  platform::thread_sleep_us(120000);
  const int calan_yuk = teng_audio_playing();
  const int e0 = teng_error_count();
  CHECK(teng_scene_camera_use(teng_scene_find("kam_b")) == 1);
  const double bx = teng_camera_x(), bfov = teng_camera_fov_get();
  CHECK(teng_scene_camera_use(teng_scene_find("selale")) == 0); // KONTROL: kamera bileseni yok
  const int e1 = teng_error_count();
  const int ses = teng_scene_sound_play(teng_scene_find("zil"));
  // S1: sahnedeki perde koprunun karistiriciya gonderdigi perde (KONTROL: perdesi 1 olan bir ses 1 doner, olu id 0).
  const double zil_perde = teng_debug_audio_pitch(ses);
  const int ton = teng_audio_beep(440.0, 0.3, 0.1);
  const double ton_perde = teng_debug_audio_pitch(ton);
  const int ep0 = teng_error_count();
  teng_audio_pitch(ton, 9.0); // kenetlenir: 4, HATA
  const double kenet = teng_debug_audio_pitch(ton);
  teng_audio_pitch(ton, 0.5);
  const double yarim = teng_debug_audio_pitch(ton);
  const int ep1 = teng_error_count();
  std::printf("    [bilgi] perde: zil %.2f, ton %.2f -> 9 istendi %.2f -> %.2f; hata %d -> %d\n", zil_perde, ton_perde, kenet, yarim, ep0, ep1);
  CHECK(zil_perde == 1.5 && ton_perde == 1.0 && kenet == 4.0 && yarim == 0.5 && ep1 == ep0 + 1);
  CHECK(teng_debug_audio_pitch(0) == 0.0 && teng_debug_audio_pitch(ses + 256) == 0.0);
  teng_audio_stop(ton);
  platform::thread_sleep_us(120000);
  const int calan_iki = teng_audio_playing();
  teng_scene_unload();
  run_frames(2);
  platform::thread_sleep_us(150000);
  const int calan_sonra = teng_audio_playing();
  // (3) KONTROL: kamerasiz sahne kamerayi degistirmez.
  teng_camera(3, 3, 3, 0, 0, 0);
  CHECK(teng_scene_load(sblob2) == 1);
  const double cx = teng_camera_x();
  teng_scene_unload();
  std::printf("    [bilgi] kamera: yukleme (%.2f %.2f %.2f) %.1f derece; kam_b x %.2f %.1f derece; kamerasiz sahnede x %.2f\n", kx, ky, kz, fov,
              bx, bfov, cx);
  std::printf("    [bilgi] ses: yuklemede %d calan (dongulu 3B), zil id %d -> %d calan, bosaltmadan sonra %d; hata %d -> %d\n", calan_yuk, ses,
              calan_iki, calan_sonra, e0, e1);
  CHECK(std::fabs(bx - 5) < 1e-4 && std::fabs(bfov - 40.0) < 1e-3);
  CHECK(calan_yuk == 1 && ses > 0 && calan_iki == 2);
  CHECK(calan_sonra < calan_iki && e1 == e0 + 1);
  CHECK(std::fabs(cx - 3) < 1e-6);
  teng_audio_close();
  teng_shutdown();
  unsetenv("TULPAR_ENGINE_AUDIO_NULL");
  std::remove(wav); std::remove(sblob); std::remove(sblob2); rmdir(dir);
}

// Gomulu kip kare suresi: 60 Hz bandinda dt TAM 1/60 olur, boylece fizik her karede tam bir adim atar. Olculen hata
// (2026-11-12): kare suresi 16-18 ms oynarken karelerin %16'sinda 0, %16'sinda 2 fizik adimi vardi ("kasa kasa").
// Burada AYNI kosulu sentetik jitterle kuruyoruz (mutlak 60 Hz programi + her kareye +-1.5 ms sapma, belirlenimli).
ENGINE_TEST(bridge_embed_dt_snap_makes_every_frame_one_physics_step_with_control) {
  using tulpar::engine::bridge::embed_dt_snap;
  using tulpar::engine::bridge::kEmbedDt;
  auto olc = [&](bool sabitle, uint32_t *sifir, uint32_t *cift, uint32_t *toplam_tik) {
    tulpar::engine::sim::TickClock clk;
    uint32_t z = 0, c = 0;
    uint32_t rng = 12345u;
    double onceki = 0.0;
    const int kKare = 3000;
    for (int k = 1; k <= kKare; k++) {
      rng = rng * 1664525u + 1013904223u;
      const double sapma = ((double)(rng >> 8) / 16777216.0 * 2.0 - 1.0) * 0.0015; // +-1.5 ms
      const double t = k * (1.0 / 60.0) + sapma;                                       // mutlak program: ortalama 60 Hz
      float dt = (float)(t - onceki);
      onceki = t;
      if (sabitle) dt = embed_dt_snap(dt);
      const uint32_t n = clk.advance((double)dt, 1.0, false);
      if (n == 0) z++;
      else if (n > 1) c++;
    }
    *sifir = z; *cift = c; *toplam_tik = (uint32_t)clk.ticks;
  };
  uint32_t z0, c0, t0, z1, c1, t1;
  olc(false, &z0, &c0, &t0);
  olc(true, &z1, &c1, &t1);
  std::printf("    [bilgi] 3000 kare, +-1.5 ms jitter: ham dt -> donuk %u, cift %u | sabitlenmis -> donuk %u, cift %u (tik %u / %u)\n", z0, c0, z1, c1, t0, t1);
  CHECK(z0 > 100 && c0 > 100);            // KONTROL: sabitleme olmadan sorun GERCEKTEN var (olcum yontemi hatayi gosteriyor)
  CHECK(z1 == 0 && c1 == 0);              // sabitlenince her karede tam 1 adim
  CHECK(t1 == 3000);                      // ve sim saati kaymadi: 3000 kare = 3000 tik
  // Band disi oldugu gibi gecer: gercek takilma yakalama icin, yavas kare 60 Hz sayilmaz, cok kisa kare de
  CHECK(embed_dt_snap(0.050f) == 0.050f && embed_dt_snap(0.025f) == 0.025f && embed_dt_snap(0.004f) == 0.004f);
  CHECK(embed_dt_snap(0.0161f) == kEmbedDt && embed_dt_snap(0.0176f) == kEmbedDt && embed_dt_snap(0.0200f) == kEmbedDt);
}

// --- F3 (2026-12-04): resim DONDURME / PIVOT / AYNA ---------------------------------------------------------------------
// 32x32 PNG: R = x*8, G = y*8 -> ceyrek, pikselin (R>=128, G>=128) cifti ile taninir. Iddialar (piksel, penceresiz):
//  1) aci 0 + ayna 0 (ve 360) = teng_image BAYT BAYT; ayna 1 = UV'si takasli teng_image_uv BAYT BAYT; hucre_rot 0 = hucre.
//  2) 90 derece merkez etrafinda SAAT YONU: sol ust ceyrek sag uste gider; KONTROL -90 sol alta goturur.
//  3) ayna 1 / 2 / 3: sol ustte sag ust / sol alt / sag alt ceyrek.
//  4) pivot (0,0) + 90: resim kutunun SOLUNA doner (kutunun kendi yeri bos).
//  5) 45: kutunun kosesi bos, kutunun disinda kalan baklava ucu dolu.
//  6) SIRA: harmanli A dikdortgeninin dondurulmemis kutuya degmeyen ama DONMUS sekle degen yerinde opak donmus resim ustte
//     (opak one alma donmus sinir kutusunu kullanmali; eski kutuyla resim one alinir, A ustune biner). Atlas gruplama ayni.
//  7) Kirpma: kutuyu kismen asan donmus resim kesilmeden cizilir ve teng_ui_clip_stat(2) sayar; tamamen disarisi cizilmez.
//  8) Hatalar: NaN aci, ayna 4, izgarasiz hucre_rot — HATA, cizim yok.
ENGINE_TEST(bridge_ui_image_rotate_pivot_flip) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("resim dondur", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  const int e0 = teng_error_count();
  char dir[512], yol[600];
  CHECK(tmp_mkdir(dir, sizeof dir, "resim_dondur"));
  std::snprintf(yol, sizeof yol, "%s/ceyrek.png", dir);
  static uint8_t rgba[32 * 32 * 4];
  for (int y = 0; y < 32; y++)
    for (int x = 0; x < 32; x++) {
      uint8_t *p = rgba + (y * 32 + x) * 4;
      p[0] = (uint8_t)(x * 8); p[1] = (uint8_t)(y * 8); p[2] = 40; p[3] = 255;
    }
  CHECK(png_yaz(yol, 32, 32, rgba));
  const int r = teng_image_load(yol);
  CHECK(r >= 0);
  static uint8_t a[kW * kH * 3], bb[kW * kH * 3];
  uint32_t w = 0, h = 0;
  const int64_t kZemin = 0x000000FF, kBeyaz = 0xFFFFFFFF;
  auto ayni = [&](const uint8_t *p, const uint8_t *q) { return std::memcmp(p, q, (size_t)kW * kH * 3) == 0; };
  auto px = [&](const uint8_t *p, int x, int y) { return p + ((size_t)y * kW + (size_t)x) * 3; };
  // Ceyrek: 0 sol ust, 1 sag ust, 2 sol alt, 3 sag alt; -1 zemin (siyah).
  auto ceyrek = [&](const uint8_t *p, int x, int y) {
    const uint8_t *c = px(p, x, y);
    if (c[0] < 8 && c[1] < 8 && c[2] < 8) return -1;
    return (c[0] >= 128 ? 1 : 0) + (c[1] >= 128 ? 2 : 0);
  };
  // Kutu (100,60) 64x64, merkez (132,92); ceyrek merkezleri.
  auto dort = [&](const uint8_t *p, int *q) { q[0] = ceyrek(p, 116, 76); q[1] = ceyrek(p, 148, 76); q[2] = ceyrek(p, 116, 108); q[3] = ceyrek(p, 148, 108); };
  auto kare = [&](const char *ad, uint8_t *out, auto &&ciz) {
    teng_frame_begin();
    teng_rect(0, 0, kW, kH, kZemin);
    ciz();
    teng_frame_end();
    ekran_al(ad, out, &w, &h);
  };
  // 1) Aci 0 = eski yol.
  kare("d_duz", a, [&] { teng_image(r, 100, 60, 64, 64, kBeyaz); });
  CHECK(w == kW);
  kare("d_sifir", bb, [&] { teng_image_rot(r, 100, 60, 64, 64, 0.0, 0.5, 0.5, 0, kBeyaz); });
  const bool sifir_ayni = ayni(a, bb);
  kare("d_360", bb, [&] { teng_image_rot(r, 100, 60, 64, 64, 360.0, 0.5, 0.5, 0, kBeyaz); });
  const bool tam_tur_ayni = ayni(a, bb);
  int q[4];
  dort(a, q);
  CHECK(q[0] == 0 && q[1] == 1 && q[2] == 2 && q[3] == 3); // olcum ceyrekleri gercekten ayiriyor
  // 2) 90 / -90.
  kare("d_90", bb, [&] { teng_image_rot(r, 100, 60, 64, 64, 90.0, 0.5, 0.5, 0, kBeyaz); });
  int q90[4];
  dort(bb, q90);
  kare("d_m90", bb, [&] { teng_image_rot(r, 100, 60, 64, 64, -90.0, 0.5, 0.5, 0, kBeyaz); });
  int qm90[4];
  dort(bb, qm90);
  // Saat yonu: sol ust(0) -> sag ust, sag ust(1) -> sag alt, sag alt(3) -> sol alt, sol alt(2) -> sol ust.
  CHECK(q90[1] == 0 && q90[3] == 1 && q90[2] == 3 && q90[0] == 2);
  CHECK(qm90[2] == 0 && qm90[0] == 1 && qm90[1] == 3 && qm90[3] == 2); // KONTROL: ters yon baska yere
  // 3) Ayna.
  int qa[3][4];
  for (int f = 1; f <= 3; f++) {
    kare("d_ayna", bb, [&] { teng_image_rot(r, 100, 60, 64, 64, 0.0, 0.5, 0.5, f, kBeyaz); });
    dort(bb, qa[f - 1]);
    if (f == 1) {
      static uint8_t c[kW * kH * 3];
      kare("d_ayna_uv", c, [&] { teng_image_uv(r, 100, 60, 64, 64, 1.0, 0.0, 0.0, 1.0, kBeyaz); });
      CHECK(ayni(bb, c));
    }
  }
  CHECK(qa[0][0] == 1 && qa[0][1] == 0 && qa[1][0] == 2 && qa[1][2] == 0 && qa[2][0] == 3 && qa[2][3] == 0);
  // 4) Pivot sol ust kose + 90: kutu x 36..100'e doner; kutunun kendi merkezi zemin.
  kare("d_pivot", bb, [&] { teng_image_rot(r, 100, 60, 64, 64, 90.0, 0.0, 0.0, 0, kBeyaz); });
  const int pv_sol = ceyrek(bb, 84, 76), pv_kutu = ceyrek(bb, 132, 92), pv_sol_alt = ceyrek(bb, 52, 108);
  CHECK(pv_sol == 0 && pv_kutu == -1 && pv_sol_alt == 3);
  // 5) 45: kutu kosesi bos, kutu disindaki baklava ucu dolu, merkez dolu.
  kare("d_45", bb, [&] { teng_image_rot(r, 100, 60, 64, 64, 45.0, 0.5, 0.5, 0, kBeyaz); });
  const int k45_kose = ceyrek(bb, 102, 62), k45_uc = ceyrek(bb, 92, 92), k45_merkez = ceyrek(bb, 132, 92);
  CHECK(k45_kose == -1 && k45_uc >= 0 && k45_merkez >= 0);
  // 6) Sira. Ref: yalniz donmus resim; A (harmanli kirmizi, dondurulmemis kutunun SOLUNDA) once, resim sonra.
  static uint8_t ref[kW * kH * 3], yalniz_a[kW * kH * 3];
  kare("d_sira_ref", ref, [&] { teng_image_rot(r, 100, 60, 64, 64, 45.0, 0.5, 0.5, 0, kBeyaz); });
  kare("d_sira", bb, [&] { teng_rect(80, 88, 20, 8, 0xFF000080); teng_image_rot(r, 100, 60, 64, 64, 45.0, 0.5, 0.5, 0, kBeyaz); });
  kare("d_sira_a", yalniz_a, [&] { teng_rect(80, 88, 20, 8, 0xFF000080); });
  const bool opak_ustte = !std::memcmp(px(bb, 95, 92), px(ref, 95, 92), 3);
  const bool a_gorunur = std::memcmp(px(yalniz_a, 95, 92), px(ref, 95, 92), 3) != 0; // KONTROL: A orada bir sey ciziyor
  // Atlas gruplama: hepsi harmanli (resim alfasi < 255); uzak bir font dortgeni (A) once, sonra resim, sonra C. Dogru sira: C resmin USTUNDE.
  kare("d_grup_ref", ref, [&] { teng_image_rot(r, 100, 60, 64, 64, 45.0, 0.5, 0.5, 0, 0xFFFFFFF0); teng_rect(80, 88, 20, 8, 0xFF000080); });
  kare("d_grup", bb, [&] {
    teng_rect(5, 5, 10, 10, 0x00FF0080);
    teng_image_rot(r, 100, 60, 64, 64, 45.0, 0.5, 0.5, 0, 0xFFFFFFF0);
    teng_rect(80, 88, 20, 8, 0xFF000080);
  });
  const bool grup_sirasi = !std::memcmp(px(bb, 95, 92), px(ref, 95, 92), 3);
  std::printf("    [bilgi] dondur: 0/360 ayni %d/%d, 90 %d%d%d%d, -90 %d%d%d%d, pivot %d/%d/%d, 45 kose %d uc %d | sira: opak ustte %d (A gorunur %d), grup %d\n",
              sifir_ayni, tam_tur_ayni, q90[0], q90[1], q90[2], q90[3], qm90[0], qm90[1], qm90[2], qm90[3], pv_sol, pv_kutu, pv_sol_alt, k45_kose,
              k45_uc, opak_ustte, a_gorunur, grup_sirasi);
  CHECK(sifir_ayni && tam_tur_ayni);
  CHECK(opak_ustte && a_gorunur && grup_sirasi);
  // Hucre: aci 0 = teng_image_cell; ayna 1 = UV'si takasli hucre.
  CHECK(teng_image_grid(r, 16, 16, 0) == 4);
  kare("d_hucre", a, [&] { teng_image_cell(r, 1, 20, 100, 64, 64, kBeyaz); });
  kare("d_hucre_rot", bb, [&] { teng_image_cell_rot(r, 1, 20, 100, 64, 64, 0.0, 0.5, 0.5, 0, kBeyaz); });
  CHECK(ayni(a, bb));
  kare("d_hucre_ayna", a, [&] { teng_image_uv(r, 20, 100, 64, 64, 1.0, 0.0, 0.5, 0.5, kBeyaz); });
  kare("d_hucre_rot_ayna", bb, [&] { teng_image_cell_rot(r, 1, 20, 100, 64, 64, 0.0, 0.5, 0.5, 1, kBeyaz); });
  CHECK(ayni(a, bb));
  CHECK(teng_error_count() == e0);
  // 7) Kirpma: kutu = dondurulmemis kutu; 45 derecelik resim kutuyu kismen asar -> kesilmeden cizilir + sayilir.
  kare("d_kirp", bb, [&] {
    teng_ui_clip(100, 60, 64, 64);
    teng_image_rot(r, 100, 60, 64, 64, 45.0, 0.5, 0.5, 0, kBeyaz);   // kismen asar
    teng_image_rot(r, 120, 80, 20, 20, 30.0, 0.5, 0.5, 0, kBeyaz);   // tamamen icinde
    teng_image_rot(r, 250, 120, 20, 20, 30.0, 0.5, 0.5, 0, kBeyaz);  // tamamen disarida
    teng_ui_clip_end();
  });
  const int c_tasan = teng_ui_clip_stat(2), c_disari = teng_ui_clip_stat(0);
  const int k_uc = ceyrek(bb, 92, 92), k_disari = ceyrek(bb, 260, 130);
  std::printf("    [bilgi] kirpma: kismen asan donmus %d (kesilmeden, kutu disi uc %d), tamamen disarida %d (piksel %d)\n", c_tasan, k_uc, c_disari, k_disari);
  CHECK(c_tasan == 1 && c_disari == 1 && k_uc >= 0 && k_disari == -1);
  CHECK(teng_error_count() == e0);
  // 8) Hatalar.
  teng_frame_begin();
  teng_image_rot(r, 0, 0, 10, 10, std::nan(""), 0.5, 0.5, 0, kBeyaz);
  teng_image_rot(r, 0, 0, 10, 10, 10.0, 0.5, 0.5, 4, kBeyaz);
  teng_frame_end();
  const int r2 = teng_image_load(yol); // ayni yol ayni tutamac (izgara var) -> izgarasiz resim icin ikinci dosya
  CHECK(r2 == r);
  char yol2[600];
  std::snprintf(yol2, sizeof yol2, "%s/izgarasiz.png", dir);
  CHECK(png_yaz(yol2, 32, 32, rgba));
  const int r3 = teng_image_load(yol2);
  CHECK(r3 >= 0);
  teng_frame_begin();
  teng_image_cell_rot(r3, 0, 0, 0, 10, 10, 10.0, 0.5, 0.5, 0, kBeyaz);
  teng_frame_end();
  CHECK(teng_error_count() == e0 + 3);
  kapanis_yakala();
  CHECK(std::strstr(g_kapanis_log, "donmus") != nullptr && std::strstr(g_kapanis_log, "aynali") != nullptr);
  std::remove(yol); std::remove(yol2); rmdir(dir);
}

// --- F2 (2026-12-04): kure / kutu SUPURME koprude ---------------------------------------------------------------------
// physics_sphere_and_box_cast_sweep_known_geometry ile ayni geometri, teng_* uzerinden: sonuc teng_ray_* okuyucularinda,
// id kopru varligi. KONTROLLER: isin ayni araliktan gecer (supurme kalinligi olcuyor), skip_id tasi atlar, tetik yok
// sayilir, gecersiz girdi HATA + sonuc alanlari sifirlanir (onceki isabet okunmaz).
ENGINE_TEST(bridge_sphere_box_cast_sweep) {
  rhi::VkApi api;
  if (!rhi::vk_api_load(api)) { skip("Vulkan loader yok"); return; }
  teng_log_level(1);
  teng_set_headless(100000, nullptr);
  if (!teng_init("supurme", kW, kH)) { skip("Vulkan cihazi/kurulum yok"); return; }
  const int e0 = teng_error_count();
  const int zem = teng_spawn_box(0, -0.5, 0, 10, 0.5, 10, 0, 0x404040);
  const int sol = teng_spawn_box(-1, 2, 5, 0.5, 2, 0.5, 0, 0x808080);
  const int sag = teng_spawn_box(1, 2, 5, 0.5, 2, 0.5, 0, 0x808080);
  const int tas = teng_spawn_box(3, 0.5, 0, 0.5, 0.5, 0.5, 0, 0x806040);
  const int tet = teng_spawn_trigger_box(-3, 1, 0, 1, 1, 1);
  CHECK(zem && sol && sag && tas && tet);
  teng_frame_begin(); teng_frame_end();
  const double d = teng_sphere_cast(0, 5, 0, 0, -1, 0, 0.5, 20, 0);
  CHECK(std::fabs(d - 4.5) < 0.01 && teng_ray_id() == zem && teng_ray_ny() > 0.99 && std::fabs(teng_ray_y()) < 0.01);
  const double isin = teng_raycast(0, 2, 0, 0, 0, 1, 10, 0);
  const double ince = teng_sphere_cast(0, 2, 0, 0, 0, 1, 0.3, 10, 0);
  const double kalin = teng_sphere_cast(0, 2, 0, 0, 0, 1, 0.7, 10, 0);
  const int kalin_id = teng_ray_id();
  const double kutu_duz = teng_box_cast(0, 2, 0, 0, 0, 1, 0.48, 0.3, 0.3, 0.0, 10, 0);
  const double kutu_45 = teng_box_cast(0, 2, 0, 0, 0, 1, 0.48, 0.3, 0.3, 45.0, 10, 0);
  const int kutu_id = teng_ray_id();
  const double t_ust = teng_sphere_cast(3, 5, 0, 0, -1, 0, 0.25, 20, 0);
  const int t_ust_id = teng_ray_id();
  const double t_atla = teng_sphere_cast(3, 5, 0, 0, -1, 0, 0.25, 20, tas);
  const int t_atla_id = teng_ray_id();
  const double tetik = teng_sphere_cast(-3, 5, 0, 0, -1, 0, 0.25, 20, 0);
  const int tetik_id = teng_ray_id();
  std::printf("    [bilgi] kopru supurme: zemin %.4f | aralik: isin %.2f, r0.3 %.2f, r0.7 %.4f (#%d) | kutu duz %.2f, 45 %.3f (#%d) | tas %.3f (#%d), "
              "atla %.3f (#%d) | tetik ustu %.3f (#%d)\n", d, isin, ince, kalin, kalin_id, kutu_duz, kutu_45, kutu_id, t_ust, t_ust_id, t_atla, t_atla_id,
              tetik, tetik_id);
  CHECK(isin < 0 && ince < 0 && std::fabs(kalin - 4.0101) < 0.01 && (kalin_id == sol || kalin_id == sag));
  CHECK(kutu_duz < 0 && kutu_45 > 3.5 && kutu_45 < 4.5 && (kutu_id == sol || kutu_id == sag));
  CHECK(std::fabs(t_ust - 3.75) < 0.01 && t_ust_id == tas && std::fabs(t_atla - 4.75) < 0.01 && t_atla_id == zem);
  CHECK(std::fabs(tetik - 4.75) < 0.01 && tetik_id == zem);
  CHECK(teng_error_count() == e0);
  // Gecersiz girdi: HATA, -1, onceki isabet silinir.
  CHECK(teng_sphere_cast(0, 5, 0, 0, -1, 0, 0.0, 20, 0) < 0 && teng_ray_id() == 0 && teng_ray_scene() == -1);
  CHECK(teng_sphere_cast(0, 5, 0, 0, 0, 0, 0.5, 20, 0) < 0);
  CHECK(teng_sphere_cast(0, 5, 0, 0, -1, 0, 0.5, 0, 0) < 0);
  CHECK(teng_box_cast(0, 5, 0, 0, -1, 0, 0.5, -1, 0.5, 0, 20, 0) < 0);
  CHECK(teng_box_cast(0, 5, 0, 0, -1, 0, 0.5, 0.5, 0.5, std::nan(""), 20, 0) < 0);
  CHECK(teng_error_count() == e0 + 5);
  kapanis_yakala();
  // Kapanis: yalniz dogrulamadan gecen sorgular sayilir (8 gecerli, 6 isabet; 5 gecersiz sayilmaz).
  CHECK(std::strstr(g_kapanis_log, "8 supurme (kure/kutu), 6 isabet") != nullptr);
}
