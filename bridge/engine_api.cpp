// L6 BRIDGE — teng_* C ABI'sinin uygulamasi. Tek global baglam; her cagri
// loglanir (seviye 3), durum degisiklikleri seviye 2, kurulum/rapor seviye 1,
// hata her zaman. Son 64 log satiri halkada tutulur ve shutdown'da hata varsa
// (ya da cokme isleyicisinden) dokulur: "nerede patladi" sorusunun cevabi
// halkanin son satiri + son API cagrisidir.
// ENGINE_SOURCE_DIR varsayilani BASLIKLARDAN ONCE kurulur: platform/paths.hpp
// icindeki asset_path() sarmalayicisi bu makroyu DAHIL EDILDIGI YERDE
// genisletir, yani tanim include'lardan sonra gelseydi bu derleme birimi
// varsayilani kaybederdi (sessizce "." kalirdi).
#ifndef ENGINE_SOURCE_DIR
#define ENGINE_SOURCE_DIR "engine"
#endif

#include "bridge/engine_api.h"
#include "bridge/embed_dt.hpp"

#include "platform/fs.hpp"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <new>

#include "app/virtual_stick.hpp"
#include "audio/clip.hpp"
#include "audio/device.hpp"
#include "audio/mixer.hpp"
#include "bridge/android_lifecycle.hpp" // BackKeySample (geri tusu ornegi)
#include "bridge/bridge_host.hpp"
#include "content/device_tier.hpp"
#include "content/font.hpp"
#include "content/text_shape.hpp"
#include "content/gltf.hpp"
#include "content/mesh_import.hpp"
#include "content/morph.hpp"
#include "content/morph_pool.hpp"
#include "sim/animator.hpp"
#include "content/image.hpp"
#include "content/scene_blob.hpp"
#include "content/scene_runtime.hpp"
#include "core/jobs/job_system.hpp"
#include "core/memory/alloc_gate.hpp"
#include "core/memory/arena.hpp"
#include "core/profiler/profiler.hpp"
#include "platform/crash.hpp"
#include "platform/game_channel.hpp"
#include "platform/memory.hpp" // os_resident_bytes (teng_rss_kb)
#include "platform/http.hpp"  // teng_http_* (WoE M1a)
#include "platform/net.hpp"    // teng_net_* (UDP, N2a)
#include "platform/paths.hpp"
#include "platform/thread.hpp"
#include "platform/time.hpp"
#include "renderer/renderer.hpp"
#include "rhi/device.hpp"
#include "rhi/offscreen.hpp"
#include "rhi/swapchain.hpp"
#include "sim/physics.hpp"
#include "sim/lockstep.hpp"
#include "sim/schedule.hpp"

using namespace tulpar::engine;

namespace {
void net_kapanis(); // dosya sonunda (ag, teng_net_*); teng_shutdown cagirir
void http_kapanis(); // dosya sonunda (teng_http_*, WoE M1a); teng_shutdown cagirir
void ls_kapanis();  // dosya sonunda (kilit adim, teng_ls_*)
constexpr float kBridgePi = 3.14159265358979f;
constexpr uint32_t kMaxEntities = 4096;
// Model tavani: oyun 10 sus modeli + 30 iskeletli birlik karakteri (2 taraf x 5 cag x
// 3 tur, tools/kup_kure_karakter.py) = 40 yukluyor (2026-10-08). 16'da 17. model
// "kapasite dolu" HATA'si verip -1 donuyordu. 64 -> 128 (2026-10-09, hikaye modu
// M4): kampanya 30 caglı + 10 cagsiz sinif + 2 kahraman + 5 NPC + 5 boss + 3 Kirik +
// 10 prop + 10 sus = 77 model yukler (TASARIM §14). Model basina bedel kapanis
// satirinda: dizi yuku (sizeof Model + UploadedModel) + yuklemenin arena payi.
constexpr uint32_t kMaxModels = 128;
// Model yukleme arenasi (bkz. Bridge::model_tmp). Oyunun en buyugu ~1.5 MB kullaniyor
// (k_boss_pasa, 294 KB glTF; 2026-10-13); sigmayan model eski yoldan yuklenir.
constexpr size_t kModelTmpBytes = size_t(32) << 20;
// Renderer havuzlari (RendererConfig varsayilani 64/64): her ISKELETSIZ glTF mesh'i
// LOD0 + 2 ayrik LOD = 3 mesh tutamaci, her iskeletli mesh 1, her goruntu 1 doku.
// Oyun + 30 karakter: ~70 mesh, ~35 doku — 64 mesh'te upload_model dusuyordu.
// Havuz yalniz tutamac dizisi (Mesh/Texture kaydi), GPU bellegi kullanildikca.
constexpr uint32_t kRenderMaxMeshes = 512;   // 2026-11-30: oyunun cag cevreleri (morph yarilari) + cag kaleleri 256yi asiyordu
// 128 -> 256 (2026-12-01): Kupler ile Kureler arayuz turunda (dolap kostumleri + hikaye panelleri + cag
// cevreleri + HUD atlasi) 128 doldu; panel ve cevre modeli yuklenemiyordu. Mesh havuzu gibi yalniz tutamac dizisi.
constexpr uint32_t kRenderMaxTextures = 256;
// Ses klibi tavani (dosya + sentetik ton + muzik yuvasi). 32 -> 128 (2026-10-09, M3):
// hikaye modu ~88 klip (bugunku 23 + 40 SFX + 18 hece + 5 tek seferlik muzik + 2
// muzik yuvasi, TASARIM §14). Yuva basina statik ~150 B; asil bedel PCM (arena).
constexpr uint32_t kMaxClips = 128;
constexpr uint32_t kMaxVoices = 32; // audio::Mixer::kVoices ile ayni
constexpr uint32_t kMaxHud = 4096; // WoE (2026-11-08): yonetim oyununun karti/kiyas satirlari 1024'e yaklasiyordu (9 dilim = 9 komut)
constexpr uint32_t kMaxOverlap = 64;   // kure sorgusu sonuc tavani (sabit dizi, 0 ayirma)
constexpr uint32_t kMaxNavPoints = 32; // navmesh duz yolunun kose sayisi tavani
constexpr uint32_t kHudTextBytes = 64 << 10;
constexpr uint32_t kLogRing = 64;
constexpr float kCamNear = 0.1f, kCamFar = 300.0f; // projeksiyon (render_frame) + ekran isini (cam_frame) ORTAK
constexpr uint32_t kMaxUiIds = 64;     // kare basina widget (sabit dizi, kare ici ayirma yok)
constexpr uint32_t kMaxSaveKeys = 64;  // kalici kayit anahtari
constexpr uint32_t kSaveKeyLen = 48;
constexpr uint32_t kSaveValLen = 112;
constexpr uint32_t kWatchInterval = 6; // sahne dosyasi kac karede bir sorulur (headless: 0.1 s)
constexpr uint32_t kLogLine = 240;  // halka satiri (cokme/rapor dokumu); daha uzunu "..." ile biter
// Basilan (stdout / Android logcat) satir. 2026-11-02'ye kadar basilan satir da kLogLine'di ve SESSIZCE
// kesiliyordu: oyunun mac sonu ag ozeti 277 bayttı, "kopma=" logcat'e hic gelmedi, cihaz denemesi eksik
// alani okuyamadi. Artik 1024; onu da asan satir " ...[kesildi +N bayt]" ile biter ve SAYILIR
// (teng_log_truncated).
constexpr uint32_t kLogOut = 1024;
// Kodla uretilen varliga baglanabilen betik sayisi (sabit havuz, init'te; A2).
// Dolunca teng_script_attach HATA verir ve reddi sayar — sessiz buyume yok.
constexpr uint32_t kMaxBoundScripts = 512;
constexpr uint32_t kScriptBaseLen = 96; // taban ad tamponu ("davranis/kovala.tpr" -> "kovala")

// ---------------------------------------------------------------------------
// Log: seviye + halka. Her satir "[engine_bridge] k<kare> <seviye> <mesaj>".
// ---------------------------------------------------------------------------
struct Log {
  int level = 1;
  char ring[kLogRing][kLogLine];
  uint32_t ring_n = 0, ring_head = 0;
  uint32_t errors = 0, warnings = 0;
  uint32_t truncated = 0;  // kLogOut'u asip kesilen basilan satir
  const char *last_call = "-";
  uint32_t frame = 0;
};
Log g_log;
uint64_t g_hook_allocs = 0; // betik kancalari icindeki operator new (motorun kare ici sayimindan DUSULUR)
// GPU bolumu (acquire, begin_frame fence beklemesi, kayit + gonderim + sunum /
// offscreen okuma, swapchain esitleme) icindeki operator new. Motorun CPU
// sayimindan DUSULUR, ayri kovada raporlanir: SURUCU de C++ ve ayni operator
// new'u cagirir. Olculdu (CI, 2026-10-07): MoltenVK (macOS) kare basina ~20,
// lavapipe (Linux) yeni bir cizim durumunun ilk kaydinda yuzlerce (LLVM ile boru
// hatti derlemesi); NVIDIA (RTX 5080) 0. Ayirmadan sayilsaydi "motor kare
// icinde ayiriyor" denirdi ve sebep motorda aranirdi.
uint64_t g_gpu_allocs = 0;
struct GpuScope {
  uint64_t a0;
  GpuScope() : a0(AllocGate::thread_allocations()) {}
  ~GpuScope() { g_gpu_allocs += AllocGate::thread_allocations() - a0; }
};

// Teshis raporu (asagida "teshis raporu"): oturumun ilk HATA'sinda rapor dosyasi
// yazilir (oyun sonra oldurulse bile iz kalsin). Kurulmadiysa nullptr.
void (*g_rapor_hata_kancasi)() = nullptr;
void rapor_kapanis(uint32_t oturum_hata); // teng_shutdown: oturumda HATA varsa raporu son haliyle yazar
void blog(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void blog(int level, const char *fmt, ...) {
  char line[kLogOut];
  const char *tag = level == 0 ? "HATA" : level == 1 ? "bilgi" : level == 2 ? "ayrinti" : "iz";
  int n = std::snprintf(line, sizeof line, "[engine_bridge] k%u %s ", g_log.frame, tag);
  va_list ap;
  va_start(ap, fmt);
  const int m = std::vsnprintf(line + n, sizeof line - (size_t)n, fmt, ap);
  va_end(ap);
  if (m >= 0 && (size_t)n + (size_t)m >= sizeof line) {
    // Kesildi: sonu isaretle ki okuyan eksik alani "yok" sanmasin; say.
    char son[48];
    const int k = std::snprintf(son, sizeof son, " ...[kesildi +%u bayt]", (unsigned)((size_t)n + (size_t)m + 1 - sizeof line));
    std::memcpy(line + sizeof line - 1 - (size_t)k, son, (size_t)k + 1);
    g_log.truncated++;
  }
  // Halka: her seviyede kaydet (sessiz kipte bile cokme dokumu icin). Satir kisa; uzunu "..." ile biter.
  std::memcpy(g_log.ring[g_log.ring_head], line, kLogLine);
  g_log.ring[g_log.ring_head][kLogLine - 1] = 0;
  if (std::strlen(line) >= kLogLine) std::memcpy(&g_log.ring[g_log.ring_head][kLogLine - 4], "...", 4);
  g_log.ring_head = (g_log.ring_head + 1) % kLogRing;
  if (g_log.ring_n < kLogRing) g_log.ring_n++;
  if (level == 0) g_log.errors++;
  if (level <= g_log.level || level == 0) { std::fputs(line, stdout); std::fputc('\n', stdout); std::fflush(stdout); }
  if (level == 0 && g_rapor_hata_kancasi) g_rapor_hata_kancasi();
}
#define BERR(...) blog(0, __VA_ARGS__)
#define BINFO(...) blog(1, __VA_ARGS__)
#define BDBG(...) blog(2, __VA_ARGS__)
#define BTRACE(...) do { if (g_log.level >= 3) blog(3, __VA_ARGS__); } while (0)
#define CALL(name) do { g_log.last_call = name; BTRACE("%s", name); } while (0)
#define CALLF(name, ...) do { g_log.last_call = name; BTRACE(name " " __VA_ARGS__); } while (0)

void dump_ring(const char *why) {
  std::printf("[engine_bridge] --- log halkasi (%s; son cagri %s; hata %u) ---\n", why, g_log.last_call, g_log.errors);
  for (uint32_t i = 0; i < g_log.ring_n; i++) {
    const uint32_t idx = (g_log.ring_head + kLogRing - g_log.ring_n + i) % kLogRing;
    std::printf("  %s\n", g_log.ring[idx]);
  }
  std::fflush(stdout);
}

// ---------------------------------------------------------------------------
// Kalici kayit (anahtar-deger). Bridge'in DISINDA yasar: ayarlar teng_init'ten
// ONCE okunur (parlama gibi seyler init oncesi kurulur) ve teng_shutdown'dan
// sonra da yazilabilir. Sabit dizi, ayirma yok.
// ---------------------------------------------------------------------------
struct SaveStore {
  bool loaded = false, dirty = false;
  char path[512] = {0};
  char keys[kMaxSaveKeys][kSaveKeyLen] = {};
  char vals[kMaxSaveKeys][kSaveValLen] = {};
  uint32_t n = 0, writes = 0, bad_lines = 0;
};
SaveStore g_save;

const char *save_path(void) {
  if (!g_save.path[0]) {
    const char *e = std::getenv("TULPAR_ENGINE_SAVE");
    // Varsayilan: calisma dizini. Android'de calisma dizini APK cikarma
    // kokudur (uygulamanin dahili dizini) — orasi yazilabilir.
    std::snprintf(g_save.path, sizeof g_save.path, "%s", e && *e ? e : "tulpar_kayit.txt");
  }
  return g_save.path;
}
int32_t save_find(const char *key) {
  if (!key) return -1;
  for (uint32_t i = 0; i < g_save.n; i++) if (std::strcmp(g_save.keys[i], key) == 0) return (int32_t)i;
  return -1;
}
bool save_key_ok(const char *key, const char *fn) {
  if (!key || !key[0]) { BERR("%s: anahtar bos", fn); return false; }
  if (std::strlen(key) >= kSaveKeyLen) { BERR("%s: anahtar cok uzun (%u bayt siniri): \"%s\"", fn, kSaveKeyLen - 1, key); return false; }
  for (const char *p = key; *p; p++)
    if (*p == '=' || *p == '\n' || *p == '\r') { BERR("%s: anahtar '=' ya da satir sonu iceremez: \"%s\"", fn, key); return false; }
  return true;
}
bool save_put(const char *key, const char *val, const char *fn) {
  if (!save_key_ok(key, fn)) return false;
  if (!val) val = "";
  if (std::strlen(val) >= kSaveValLen) { BERR("%s: \"%s\" degeri cok uzun (%u bayt siniri)", fn, key, kSaveValLen - 1); return false; }
  for (const char *p = val; *p; p++)
    if (*p == '\n' || *p == '\r') { BERR("%s: \"%s\" degeri satir sonu iceremez", fn, key); return false; }
  int32_t i = save_find(key);
  if (i < 0) {
    if (g_save.n >= kMaxSaveKeys) { BERR("%s: kayit kapasitesi dolu (%u anahtar), \"%s\" yazilmadi", fn, kMaxSaveKeys, key); return false; }
    i = (int32_t)g_save.n++;
    std::snprintf(g_save.keys[i], kSaveKeyLen, "%s", key);
  }
  std::snprintf(g_save.vals[i], kSaveValLen, "%s", val);
  g_save.dirty = true;
  return true;
}
// 1: dosya okundu, 0: dosya yok (yeni kayit). Bozuk SATIR sessizce gecilmez:
// hata loglanir (sayac artar) ve saglam satirlar yine yuklenir.
int save_read_file(const char *path) {
  g_save.n = 0;
  g_save.loaded = true;
  g_save.dirty = false;
  std::FILE *f = std::fopen(path, "rb");
  if (!f) { BINFO("kayit dosyasi yok, bos kayitla baslandi: %s", path); return 0; }
  char line[kSaveKeyLen + kSaveValLen + 8];
  uint32_t ln = 0, bad = 0, ok = 0;
  while (std::fgets(line, sizeof line, f)) {
    ln++;
    size_t L = std::strlen(line);
    while (L && (line[L - 1] == '\n' || line[L - 1] == '\r')) line[--L] = 0;
    if (L == 0 || line[0] == '#') continue;
    char *eq = std::strchr(line, '=');
    if (!eq || eq == line) { BERR("kayit dosyasi bozuk satir %u (\"anahtar=deger\" bekleniyordu): %s:%u \"%s\"", ln, path, ln, line); bad++; continue; }
    *eq = 0;
    if (std::strlen(line) >= kSaveKeyLen || std::strlen(eq + 1) >= kSaveValLen) {
      BERR("kayit dosyasi satir %u cok uzun (anahtar %u / deger %u bayt siniri): %s", ln, kSaveKeyLen - 1, kSaveValLen - 1, path);
      bad++;
      continue;
    }
    if (g_save.n >= kMaxSaveKeys) { BERR("kayit kapasitesi dolu (%u anahtar): %s satir %u ve sonrasi atlandi", kMaxSaveKeys, path, ln); bad++; break; }
    std::snprintf(g_save.keys[g_save.n], kSaveKeyLen, "%s", line);
    std::snprintf(g_save.vals[g_save.n], kSaveValLen, "%s", eq + 1);
    g_save.n++;
    ok++;
  }
  std::fclose(f);
  g_save.bad_lines += bad;
  g_save.dirty = false;
  BINFO("kayit okundu: %s — %u anahtar, %u bozuk satir", path, ok, bad);
  return 1;
}
void save_ensure(void) {
  if (!g_save.loaded) save_read_file(save_path());
}

// ---------------------------------------------------------------------------
// Varlik tablosu: nesil etiketli id ((nesil<<16)|yuva), 0 gecersiz.
// ---------------------------------------------------------------------------
enum class Kind : uint8_t { Empty = 0, Box, Sphere, Ground, Model, Light, Character };
const char *kind_name(Kind k) {
  switch (k) {
  case Kind::Box: return "kutu";
  case Kind::Sphere: return "kure";
  case Kind::Ground: return "zemin";
  case Kind::Model: return "model";
  case Kind::Light: return "isik";
  case Kind::Character: return "karakter";
  default: return "bos";
  }
}
struct Ent {
  uint16_t gen = 1;
  bool alive = false;
  Kind kind = Kind::Empty;
  bool dynamic = false;
  // Kinematik govde (Geri bildirim #11): iter, carpisir, kuvvetten etkilenmez.
  // kin_pending: teng_kinematic_move'un hedefi bir sonraki sim adimlarina
  // dagitilacak; kin_moving: son adimda MoveKinematic hizi verildi (hedef
  // gelmeyen ilk adimda sifirlanir, yoksa govde kaymaya devam ederdi).
  bool kinematic = false, kin_pending = false, kin_moving = false;
  Vec3 kin_target{0, 0, 0};
  // Tetik hacmi (eng_trigger_*): gorunmez, carpisma tepkisi yok, yakinlik
  // sorgularinda hedef degil. Kind yine Box/Sphere — sekil bilgisi ayni.
  bool sensor = false;
  // Carpisma grubu (teng_collision_group, 0 = varsayilan). Govdeyle DEGIL
  // varlikla tutulur: dinamik govde isinlanirken yeniden kurulur (Jolt kimligi
  // degisir) ve make_body grubu yeni govdeye yeniden yazar.
  uint8_t cgroup = 0;
  bool rot_lock = false; // teng_lock_rotation (yeniden kurulan govdeye de yazilir)
  // teng_set_visible(id, 0): CIZILMEZ (govdesi fizikte kalir: carpisir, isin gorur).
  // Ornek: fizik govdesi kutu/kure, gorunen ise ustune konan iskeletli karakter.
  bool hidden = false;
  // Kodla baglanan betigin havuz indisi (-1 = yok; kilitleri asagida, dying /
  // bitir_running). BURADA, ilk onbellek satirinda: kare ici `guncelle`
  // dagitimi her bagli varlik icin alive + gen + bound okur, uc alan ayni
  // satirda olsun (Huawei P20 Pro'da soguk satir ~100-200 ns, Geri bildirim #14).
  int16_t bound = -1;
  // Karakter denetleyicisi (Kind::Character): sanal kapsul, sim'in
  // CharacterVirtual'i. `body` ic govdedir (tetik + isin icin) ve SAHIBI
  // karakterdir — dogrudan phys.remove EDILMEZ, remove_character ile gider.
  sim::CharacterId ch{};
  float height = 1.8f;
  Vec3 pos{0, 0, 0}, half{0.5f, 0.5f, 0.5f}, color{1, 1, 1};
  float radius = 0.5f, scale = 1.0f, yaw_deg = 0;
  bool mirror = false;   // teng_set_mirror: model yerel X'te aynali cizilir (yaw ve fizik ayni)
  float intensity = 1, light_radius = 5;
  int32_t asset = -1;
  sim::BodyId body;
  // Animasyon (yalniz Kind::Model): klip < 0 = statik cizim.
  int32_t morph = -1;      // A5: Bridge::morphs indeksi (-1 = morph yok; ilk teng_morph_weight'te yuva alinir)
  int32_t animator = -1;   // A3: Bridge::anim_rts indeksi (animatör varsa klip/geçiş alanlarını GEÇERSİZ kılar)
  int32_t anim_clip = -1;
  float anim_speed = 1.0f, anim_time = 0.0f;
  bool anim_loop = true;
  // A2 gecis (teng_anim_crossfade): onceki klip fade suresince ağirlikla karistirilir; bitince prev = -1.
  int32_t anim_prev_clip = -1;
  float anim_prev_speed = 1.0f, anim_prev_time = 0.0f;
  bool anim_prev_loop = true;
  float anim_fade = 0.0f, anim_fade_dur = 0.0f;
  // Kodla baglanan betik (teng_script_attach): Bridge::bound havuzunda indis
  // (`bound`, yukarida), -1 = betik yok. Iki kilit, ikisi de `_bitir`in YENIDEN GIRISI icin:
  //   dying        teng_despawn bitir'i cagirirken: kanca icinden ayni varliga
  //                `sil` erken doner (distaki sil tamamlar, cift serbest yok),
  //                `betik_ata` reddedilir (olmekte olan varliga baslat yok).
  //   bitir_running  bu varligin bitir'i kosuyor (coz / yeniden bagla /
  //                kapanis): `betik_ata` reddedilir — yoksa bitir icinden
  //                baglanan betik, distaki islem bitince sahipsiz kalirdi.
  bool dying = false, bitir_running = false;
};
struct HudCmd {
  uint8_t kind; // 0 rect, 1 text, 2 resim (M1: text_off = resim yuvasi, u0..v1 doku koordinati), 3 kirpma ac (x,y,w,h), 4 kirpma kapat
  float x, y, w, h, scale;
  uint32_t rgba;
  uint32_t text_off;
  float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
  float rot = 0, px = 0, py = 0; // F3 (yalniz resim): radyan, saat yonu; donme merkezi ekran pikseli
};
// Arayuz RESMI (M1, 2026-10-09): PNG/JPG -> sRGB doku (mip yok) + malzeme; HUD'da
// HudCmd tur 2 olarak kuyruklanir, flush'ta ui_set_atlas(malzeme) + ui_quad. Renderer
// degismedi (ui_quad zaten dortgen basina malzeme tasiyor). Sabit yuva (A2): 32 idi, WoE (2026-11-08)
// portre atlaslari + bina seviye arka planlari ile 20'yi gecti -> 96 (renderer doku havuzu 256, sahneyle ortak).
constexpr uint32_t kMaxImages = 96;

// ---------------------------------------------------------------------------
// Anlik-kip arayuz durumu: isaretci + "hangi widget basili". Widget DEGERLERI
// burada DEGIL betikte yasar (checkbox/slider yeni degeri dondurur), o yuzden
// kare basina tutulan tek sey kimlik listesi (yinelenen etiket yakalanir).
// ---------------------------------------------------------------------------
struct Ui {
  bool begun = false;
  uint32_t begun_frame = 0xFFFFFFFFu;
  float px = -1000, py = -1000;
  bool down = false, prev_down = false, pressed = false, released = false;
  bool enabled = true, touch_pointer = false;
  uint32_t hot = 0, active = 0;
  uint32_t clicks = 0, widgets = 0, injects = 0;
  // Yazi sigdirma (Geri bildirim #15): etiket kutuya yukseklikten gelen olcekle
  // sigmadiginda once KUCULTULUR, en az olcekte de sigmazsa "..." ile KIRPILIR.
  // Sayaclar CIZIM basina (her kare); ilk kirpma UYARI olarak bir kez loglanir.
  uint32_t text_shrunk = 0, text_clipped = 0;
  bool clip_warned = false;
  uint32_t ids[kMaxUiIds] = {};
  uint32_t id_n = 0;
  bool inject = false;
  float inj_x = 0, inj_y = 0;
  // GIRDI KILIDI (F6, 2026-11-02). (1) Gorulmeyen basis: isaretci son ORNEKLENEN kareden beri
  // basiliysa (oyun o karelerde eng_ui_begin'i cagirmadi: acilis, yukleme, kilitli ekran) ilk
  // ornekte "yeni basis" DEGILDIR — eskiden prev_down bayat kaldigi icin kilit acilinca parmagin
  // altindaki dugme etkinlesip birakista tikliyordu. (2) click_once: karede ilk tiklama tuketir;
  // ayni karede ekran degisip yeni ekran cizilince ayni tiklama ikinci dugmeye gitmez (#29).
  uint32_t sample_frame = 0xFFFFFFFFu;
  bool click_once = false, consumed = false;
  uint32_t stale_presses = 0, once_blocked = 0;
  // Tema: paketlenmis 0xRRGGBBAA. Dugme/iz renkleri panelden turetilir (ui_shade).
  int64_t c_panel = ((int64_t)18 << 24) | ((int64_t)20 << 16) | ((int64_t)26 << 8) | 225;
  int64_t c_text = ((int64_t)236 << 24) | ((int64_t)239 << 16) | ((int64_t)243 << 8) | 255;
  int64_t c_accent = ((int64_t)64 << 24) | ((int64_t)200 << 16) | ((int64_t)128 << 8) | 255;
};

struct Bridge {
  bool inited = false, running = false, headless = false, have_window = false, in_frame = false;
  // Ucgen/piksel (Faz 9, renderer/geom_density.hpp): kapanista basilir —
  // telefonda TBDR binning butcesinin CPU tahmini (Mali'de zaman damgasi yok).
  uint64_t geom_frames = 0;
  double geom_tpp_sum = 0;
  float geom_tpp_max = 0;
  uint32_t geom_micro_max = 0, geom_micro_frames = 0;
  uint64_t geom_tris_max = 0;
  // Kapanis raporunun "hata N, uyari N"si BU oturumun sayisi olmali: g_log
  // surec boyu yasar (teng_error_count surec toplamini verir, testler fark
  // olcer), Bridge her oturumda sifirlanir. Ayni surecte ikinci oturumda rapor
  // onceki oturumlarin toplamini basiyordu — Huawei P20 Pro'da (2026-10-07)
  // pencere gelmeyen 5 oturumun raporu "uyari 1, 2, 3, 4, 5" dedi.
  uint32_t oturum_hata0 = 0, oturum_uyari0 = 0;
  uint32_t headless_frames = 0;
  char out_ppm[512] = {0};
  char err[256] = {0};
  char title[128] = {0};
  uint32_t width = 1280, height = 720, fb_w = 0, fb_h = 0;
  Vec3 gravity{0, -9.81f, 0};
  bool bloom = false;
  float bloom_threshold = 1.0f, bloom_intensity = 0.6f;
  // motor
  SystemArena sys;
  FrameArena frame_arena;
  JobSystem jobs;
  Profiler prof;
  rhi::VkApi api;
  rhi::Device dev;
  rhi::Swapchain swap;
  rhi::OffscreenTarget *off = nullptr;
  rhi::OffscreenConfig oc;
  rhi::OffscreenResult ores;
  renderer::Renderer ren;
  sim::Physics phys;
  sim::FixedStep fs;
  uint32_t kin_count = 0;         // canli kinematik varlik (0 ise adim dongusu onlari taramaz)
  uint64_t teleports_inplace = 0; // teng_set_pos: sabit/kinematik govde YERINDE (yeniden kurulmadan)
  uint64_t teleports_rebuilt = 0; // teng_set_pos: dinamik govde yeniden kuruldu
  uint32_t phys_pauses = 0, phys_paused_frames = 0; // teng_physics_pause (kapanis raporu)
  // Elle sim adimi (teng_physics_steps, N2b ag 1v1): aciksa frame_end kare suresine DEGIL kuyruga bakar;
  // kare basina TAM istenen adim. Kilit adimli ag oyununda iki esin "k oyun tik'i, sonra k fizik adimi"
  // dizisi kare suresinden bagimsiz ayni olsun diye (oyun hibrit sim'i fizikten okuyor, TASARIM §10.6).
  bool phys_manual = false;
  uint32_t phys_manual_queue = 0, phys_manual_steps = 0, phys_manual_clipped = 0;
  uint32_t phys_resets = 0;                            // teng_physics_reset (kapanis raporu)
  // Tek biriktirici (teng_sim_fixed, F6 2026-11-04): aciksa karenin tik sayisi sim::TickClock'tan,
  // ILK teng_sim_ticks cagrisinda (yoksa frame_end'de) hesaplanir — oyun ayni karede zaman olcegini
  // degistirip sonra sorarsa yeni olcek gecerli. frame_end TAM o kadar fizik adimi atar.
  bool sim_fixed = false, sim_n_ready = false;
  uint32_t sim_n = 0;
  sim::TickClock clock;
  double scale_d = 1.0;     // teng_time_scale'in double hali (oyunun olcegiyle bit-tam; fs.time_scale float)
  float step_default = 1.0f / 60.0f;
  // --- Kare ici C++ ayirma (Geri bildirim #13) -----------------------------
  // AllocGate'in operator new sayaci (core/memory/alloc_gate_override.cpp).
  // Tulpar oyununda override eklenti paketinin yapistiricisiyla gelir
  // (libengine_tulpar.a); engine_tests/editor/demo kendileri baglar. Bagli
  // degilse sayac hic artmaz: kurulumda bir yoklama (::operator new) olcer ve
  // rapor "OLCULMEDI" der — sessiz "0" yok.
  bool alloc_on = false;
  uint64_t alloc_motor_acc = 0;     // bu karede motorun KENDI ayirmasi (frame_begin + frame_end, kancalar haric)
  uint64_t alloc_frame_mark = 0;    // onceki frame_begin anindaki toplam (tum kare = betik kodu dahil)
  uint32_t alloc_last_motor = 0;    // son KAPANMIS karenin motor ayirmasi (teng_frame_allocs)
  uint64_t alloc_motor_sum = 0, alloc_motor_max = 0, alloc_hook_sum = 0, alloc_all_sum = 0, alloc_all_max = 0;
  uint32_t alloc_motor_frames = 0;  // kararli karelerde (6..) motor ayirmasi > 0 olan kare sayisi
  uint32_t alloc_all_max_frame = 0, alloc_all_frames = 0; // tum kare tepesinin karesi; tum kare > 0 olan kare sayisi
  uint64_t alloc_hook_acc = 0;      // bu karede betik kancalarinin ayirmasi
  uint64_t alloc_gpu_acc = 0, alloc_gpu_sum = 0, alloc_gpu_max = 0; // GPU bolumu (surucu dahil), g_gpu_allocs
  // POZITIF KONTROL (TULPAR_ENGINE_ALLOC_KONTROL=N): frame_end her kare N kez
  // ::operator new + delete yapar — kapinin motor ayirmasini GORDUGUNU gosterir.
  uint32_t alloc_kontrol = 0;
  content::Font font;
  bool font_ok = false;
  char font_path[512] = {};
  // G8 SDF METIN: buyutulmus HUD metni (olcek >= kSdfTextMinScale: baslik, skor) bitmap atlasin buyutulmesiyle
  // BULANIK cizilirdi. Ayni yazi tipinin SDF atlasi init'te kurulur, o metinler SDF boru hattiyla cizilir
  // (content_sdf_atlas_is_sharper_when_magnified: 8x'te kenar 0,12 px / bitmap 1,91 px). Normal boy bitmap'te kalir.
  // TULPAR_ENGINE_SDF_TEXT=0 kapatir (pozitif kontrol).
  content::Font font_sdf;
  bool font_sdf_ok = false;
  bool sdf_reason_warned = false;
  uint64_t sdf_text_draws = 0;
  float sdf_build_ms = 0;
  content::SdfCacheResult sdf_cache = content::SdfCacheResult::Off;
  // SHAPING'LI FONT (2026-11-25, KOPRU §metin): oyunun ceviri tablosu teng_text_table_add ile toplanir,
  // teng_text_table_load o metinlerin gliflerinden ShapedFont kurar (Arapca bitisik bicim, sagdan sola sira). HUD
  // metninin BUTUN glifleri bu atlastaysa shaping'le cizilir, degilse kod noktasi fontuna (font) duser.
  content::ShapedFont shaped;
  bool shaped_ok = false;
  static constexpr uint32_t kTextTableBytes = 64u << 10, kTextTableMax = 512;
  char text_table[kTextTableBytes];
  uint32_t text_table_bytes = 0, text_table_n = 0;
  uint32_t text_table_off[kTextTableMax];
  uint64_t shaped_draws = 0, shaped_fallbacks = 0;
  bridge::BridgeHost host;
  bool host_open = false;
  bool surface_stale = false;   // yuzey guncel pencerenin degil: kare basinda yenilenir (Tuzaklar 8fj)
  uint32_t surface_retries = 0; // ust uste dusen yenileme
  uint32_t skipped_run = 0;     // acquire dustugu icin ust uste atlanan kare
  // mesh'ler
  renderer::MeshHandle cube, sphere, plane;
  renderer::MaterialHandle ground_mat;
  content::Model models[kMaxModels];
  content::UploadedModel ups[kMaxModels];
  uint32_t model_count = 0;
  uint32_t model_rejected = 0;     // tavan dolu: reddedilen yukleme (sessiz degil, kapanista basilir)
  uint64_t model_arena_bytes = 0;  // modellerin sistem arenasindan aldigi toplam (kalici kopya)
  // Yukleme arenasi (yayin adimi 3, 2026-10-13): glTF + upload once BURAYA, sonra
  // content::model_compact cizim/poz icin gerekeni b.sys'e kopyalar ve bu arena geri
  // sarilir. Piksel/vertex/ham klip izleri kalici arenaya hic girmez. Ilk yuklemede
  // b.sys'ten oyulur (sayfalari yalniz en buyuk modelin kadari dokunulur).
  Arena model_tmp;
  bool model_tmp_ok = false;
  uint64_t model_tmp_bytes = 0;    // gecici arenada kalan (birakilan) toplam: piksel + vertex + ham iz
  uint32_t model_tmp_fallback = 0; // gecici arenaya sigmadi: eski yoldan (dogrudan b.sys) yuklendi
  // sahne blob
  content::SceneRuntime srt;
  bool scene_ok = false;
  char scene_dir[1024] = {0};
  uint32_t scene_loads = 0; // bolum gecisi: her yukleme kaynak ayirir (arena + GPU)
  uint32_t scene_mats_created = 0, scene_mats_reused = 0; // sahne malzeme havuzu (Tuzaklar 8dc)
  // --- betik yasam dongusu ---------------------------------------------
  // Kancalar YUKLEME aninda cozuluyor, kare icinde DEGIL: `has` bir sembol
  // aramasi ve onu 60 Hz ile yapmak hem pahali hem gereksiz (ikili degismiyor).
  // Cozum sonucu varlik basina saklaniyor.
  // YERLESIM: kare icinde okunan alanlar (bayraklar, arite, isaretciler)
  // ONDE, yalniz cozumde ve logda okunan ad (`base`, 96 bayt) SONDA. Eskiden
  // ad ondeydi ve bir cagri uc onbellek satirina dokunuyordu (Geri bildirim #14).
  struct ScriptHook {
    bool guncelle = false;
    bool bitir = false;
    bool carpisma = false;
    // Tetik: BOLGENIN betigi (tetik_*) ve bolgeye giren varligin betigi
    // (bolge_*) ayri adlar. Tek ad olsaydi "ben mi girdim, bana mi girildi"
    // sorusunu her betik kendisi cozmek zorunda kalirdi.
    bool tetik_girdi = false, tetik_cikti = false;
    bool bolge_girdi = false, bolge_cikti = false;
    // HIZLI YOL (VM `resolve`/`invoke` veriyorsa): kanca turu basina cozulmus
    // giris noktasi ve aritesi. Kare icindeki cagri bunlarla yapilir — ad
    // kurma (snprintf), hash ve ayirma YOK. `vm`: cozen VM; kurulu VM
    // degismisse isaretci ona verilmez, cagri adla gider (eski yolun davranisi).
    int8_t arity[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    void *fn[8] = {};
    const TengScriptVm *vm = nullptr;
    char base[kScriptBaseLen] = {0}; // "davranis/kovala.tpr" -> "kovala"
  };
  ScriptHook script[content::kSceneMaxEntities];
  bool script_any = false;
  // Carpisma dagitimi butun halkayi tarar; hic kancasi olmayan bir oyun bu
  // taramayi HIC yapmasin diye ayri bayrak. (`script_any` yetmez: yalniz
  // `guncelle` kullanan bir oyunda da acik olurdu.)
  bool script_carpisma_any = false;
  bool script_tetik_any = false; // tetik_* ya da bolge_* kancasi olan en az bir varlik
  // --- nesne ozellikleri (E4) ---------------------------------------------
  // Varlik basina ARALIK blob'un ozellik tablosunda. Tablo (varlik, ad) ile
  // sirali (scene_blob_open olcuyor), yani bir varligin kayitlari ardisik ve
  // aralik YUKLEMEDE tek geciste kurulur — `baslat` kancalarindan ONCE, cunku
  // ozellik okumanin beklenen yeri tam orasi. Sabit dizi (A2): 256 varlik x 16
  // = 4096 kayit < 65536, u16 yeter. Sorgu yalniz aralik icinde tarar.
  uint16_t prop_first[content::kSceneMaxEntities] = {};
  uint16_t prop_n[content::kSceneMaxEntities] = {};
  double prop_pt[3] = {0, 0, 0}; // son teng_scene_prop_point sonucu ("hesapla sonra oku")
  // Bu karenin tetik olaylari, SIRALI (adim, sensor, diger, cikis-once). Hem
  // kancalar hem eng_trigger_* sorgulari BURADAN okur: iki yol ayni sirayi
  // gorsun. Bir sonraki teng_frame_end'e kadar gecerli (carpisma halkasi gibi).
  static constexpr uint32_t kMaxTrigger = 256;
  uint32_t phys_max_characters = 16; // karakter havuzu (init'te sabit, A2)
  sim::SensorEvent tetik[kMaxTrigger];
  uint32_t tetik_n = 0;
  uint32_t script_calls = 0;
  uint32_t script_missing = 0;
  // --- KODLA baglanan betikler (teng_script_attach) ----------------------
  // Sahne tablosundan AYRI: sahne tablosu sahne yuklemesiyle kurulup
  // bosaltmayla kapaniyor, bunlar ise kopru varliginin omrune bagli (sahne
  // gecisinden etkilenmez). Havuz sirasi ONEMSIZ: kancalar varlik YUVA
  // sirasiyla dagitilir (Ent::bound bu havuza isaret eder).
  struct BoundScript {
    int32_t slot = -1; // Ent yuvasi; -1 = havuz girdisi bos
    // Dagitim SIRASINDA (bir kancanin icinden) kurulan baglanti o karenin
    // kalan kancalarini GORMEZ: olaylar baglanmadan ONCE olustu. Kare sonu
    // temizlenir. Oyun kodundan (kare icinde) kurulan baglanti ise ayni
    // karenin teng_frame_end'inde her seyi gorur — olaylar ondan SONRA olusur.
    bool defer = false;
    ScriptHook h; // slot/defer ile ayni ilk satirda: bayraklar + arite + isaretciler
  };
  BoundScript bound[kMaxBoundScripts];
  uint32_t bound_n = 0, bound_peak = 0;
  bool bound_guncelle_any = false, bound_carpisma_any = false, bound_tetik_any = false;
  bool bound_deferred = false;
  // KARE ICI `guncelle` DAGITIM LISTELERI (Geri bildirim #14). Eskiden dagitim
  // butun varlik yuvalarini (ent_high x 100 baytlik Ent) ve butun sahne
  // varliklarini taradi; bagli olmayan her yuva bir soguk onbellek satiriydi.
  // Olculdu (Huawei P20 Pro, Mali-G72, 2026-10-07; 497 varlik, 30'u bagli):
  // kanca asamasi kare basina ~86 us, bunun ~80'i bu tarama — ayni kosum
  // masaustunde 1 us. Listeler YUVA / SAHNE sirasiyla (cagri sirasi eskisiyle
  // ayni, belirlenimli). `bound_dirty` bagla/coz aninda kurulur; liste kanca
  // asamasinin BASINDA yeniden kurulur, asama surerken degil: kanca icinden
  // baglanan zaten `defer`, cozulen/silinen ise cagri aninda dogrulanir.
  uint16_t bound_gunc[kMaxBoundScripts] = {};
  uint32_t bound_gunc_n = 0;
  bool bound_dirty = false;
  uint16_t scene_gunc[content::kSceneMaxEntities] = {};
  uint32_t scene_gunc_n = 0;
  bool script_dispatching = false; // teng_frame_end kanca asamalari suruyor
  bool closing = false;            // teng_shutdown bitir'leri: yeni baglanti yok
  uint32_t bound_attaches = 0, bound_calls = 0, bound_rejected = 0;
  // Kanca dagitiminin DUVAR SAATI (teng_frame_end'in kanca asamalari, kanca
  // govdeleri dahil) ve o surede yapilan cagri. Tracy'siz olcu: bos govdeli
  // kancalarla ns/cagri dogrudan dagitim maliyetidir. Kapanista basilir.
  // `hook_frames`: asamanin kostugu kare. Cagri basina sayi, kare basina SABIT
  // bedeli de (listeler, carpisma halkasi, onbellek) cagrilara boler; seyrek
  // cagrili oyunda "cagri basina" sisik gorunur (Geri bildirim #14: telefonda
  // kare basina 4 cagri, 6.6 us/cagri). Kare basina sure ikisini ayirir.
  uint64_t hook_ns = 0, hook_timed_calls = 0, hook_frames = 0;
  uint32_t hook_fast = 0, hook_slow = 0; // cozulen kanca: hizli yol / ad yolu (kapanis raporu)
  // --- govde -> varlik eslemesi (O(1)) ------------------------------------
  // Jolt govde INDEKSI -> kopru yuvasi / sahne dizini. Tablo init'te
  // fizigin govde tavani kadar arenadan (A2); `v` tam kimlik (indeks + sira
  // numarasi): indeks yeniden kullanilinca bayat girdi reddedilir. Her govde
  // kurma/silme noktasi (make_body, karakter, free_slot, isinla, sahne
  // yukle/bosalt, kapanis) tabloyu gunceller. Eskiden olay basina dogrusal
  // tarama vardi: ent_high (<= 4096) / betik havuzu (512) / sahne varliklari.
  struct BodyMapEntry {
    uint32_t v = 0xFFFFFFFFu;
    int32_t slot = -1;  // kopru yuvasi (Ent), -1 = kopru govdesi degil
    int32_t scene = -1; // sahne dizini, -1 = sahne govdesi degil
  };
  BodyMapEntry *bmap = nullptr;
  uint32_t bmap_n = 0;
  bool bmap_audit = false; // TULPAR_ENGINE_GOVDE_DENETIM=1
  uint32_t bmap_checks = 0, bmap_mismatch = 0, bmap_miss_set = 0;
  // animasyon: tek calisma alani (yaklasik 46 KB), kare icinde ayirma yok
  content::PoseScratch pose_scratch;
  uint32_t last_posed = 0; // son karede pozla cizilen model sayisi
  // ses (cihaz betigin istegiyle acilir; acilmazsa oyun sessiz devam eder)
  audio::Mixer mixer;
  audio::AudioDevice audio_dev;
  bool audio_ok = false;
  bool audio_null = false;
  bool shadow_avail = false;   // kurulumda golge kaynagi kuruldu mu (teng_shadows acabilir mi)
  uint32_t shadow_toggles = 0; // teng_shadows durum degisimi (kapanista sayilir)
  uint32_t audio_off_reports = 0; // kapali cihazda cagri: ilk N tanesi HATA, sonrasi ayrinti (log selini onler)
  uint32_t audio_plays = 0;
  float audio_master = 1.0f;
  bool stick_visible = false; // eng_stick_visible: cubuk tabani + topuzu ciz
  uint32_t stick_drawn_frames = 0;
  // 3B ses: sonraki play_3d'lerin ayari + dinleyici (varsayilan: kamera).
  float a3_min = 1.0f, a3_max = 60.0f;
  bool a3_hrtf = false, listener_manual = false;
  audio::Listener listener{};
  uint32_t audio_plays_3d = 0;
  int limiter_node = -1; // teng_audio_limiter: ana yol DSP dugumu (-1 yok)
  char audio_desc[192] = {0};
  // Klip PCM bicimi (yayin adimi 3, 2026-10-13): varsayilan S16 = F32'nin yarisi;
  // 16 bit WAV'da kayipsiz (bkz. audio/mixer.hpp). TULPAR_ENGINE_AUDIO_F32=1 eski
  // bicim (A/B ve kapinin pozitif kontrolu). Ses acilirken okunur.
  audio::SampleFormat clip_fmt = audio::SampleFormat::S16;
  uint64_t clip_pcm_bytes = 0; // dosyadan yuklenen kliplerin PCM bedeli (muzik yuvasi haric)
  struct ClipSlot {
    audio::Clip clip;
    bool tone = false;
    float hz = 0, secs = 0;
    char name[128] = {0};
  };
  ClipSlot clips[kMaxClips];
  uint32_t clip_count = 0;
  // MUZIK YUVALARI (M3b, 2026-10-09): her dongu muzigi kendi klibi olursa arena
  // parca basina ~23 MB buyur ve geri verilmez (11 dongu ~250 MB, TASARIM §14). Iki
  // sabit tampon ses acilirken (A2: kapasite init'te) ayrilir; parca yuvaya cozulur,
  // yuvanin klip tutamaci sabittir. Yazmadan once o klibi calan sesler durdurulur ve
  // karistiricinin en az bir callback'i beklenir (callback tamponu okuyor olabilir).
  // Yuva SAYISI ve SURESI init secenegi (teng_music_slots, ses acilmadan once;
  // 2026-10-26, karar 12): varsayilan 2 x 64 s (eski davranis). Muzik yuvasi
  // kullanmayan oyun 0 verir: ses acilisinda arenadan tampon hic alinmaz.
  static constexpr uint32_t kMusicSlotsMax = 2;
  static constexpr uint32_t kMusicSlotSecMax = 600;
  uint32_t music_slots = 2, music_slot_sec = 64;
  struct MusicSlot {
    void *buf = nullptr;       // clip_fmt'e gore float ya da int16_t
    audio::SampleFormat fmt = audio::SampleFormat::F32;
    uint32_t cap_frames = 0, channels = 0;
    int clip = -1;             // clips[] dizini (ilk kullanimda alinir)
    uint32_t loads = 0, rejects = 0, waits = 0, wait_timeouts = 0;
    char path[128] = {0};
  };
  MusicSlot music[kMusicSlotsMax];
  struct VoiceSlot { uint32_t id = 0; float gain = 1.0f; int clip = -1; float pitch = 1.0f; }; // pitch: son istenen perde (S1; teng_debug_audio_pitch) // clip: muzik yuvasi yazilmadan once calanlari bulmak icin (M3b)
  VoiceSlot voices[kMaxVoices];
  // varliklar
  Ent ents[kMaxEntities];
  uint32_t ent_high = 0, ent_alive = 0;
  // A3 animator havuzlari: tanim (dosya basina, modele baglanmis klip indeksleri) ve varlik basina calisma durumu. Dolunca REDDEDILIR ve sayilir.
  struct AnimDefSlot { sim::AnimatorDef def; char path[128] = {0}; int32_t asset = -1; bool used = false; };
  struct AnimRtSlot { sim::AnimatorRt rt; int32_t def = -1; bool used = false; };
  static constexpr uint32_t kAnimDefs = 8, kAnimRts = 256;
  AnimDefSlot anim_defs[kAnimDefs];
  AnimRtSlot anim_rts[kAnimRts];
  uint32_t anim_rejected = 0;
  // A5 morph havuzu: varlik basina KOPYA mesh'ler (renderer dinamik mesh: kare basina ayri tampon) + agirliklar. Yuva modele baglanir; ayni modelde
  // yeniden kullanilir, baska modelde YANAR (mesh tutamaci geri verilmez) ve sayilir. Dolunca morph REDDEDILIR (varlik taban sekille cizilir) ve sayilir.
  static constexpr uint32_t kMorphSlots = 16, kMorphSlotMeshes = 16;
  struct MorphSlot {
    bool used = false, created = false, dirty = false;
    int32_t asset = -1;
    float w[content::kModelMaxMorph] = {};
    renderer::MeshHandle meshes[kMorphSlotMeshes];   // asset'in mesh i'sine karsilik; morph'suzlar modelin ortak tutamaci
    content::UploadedModel up;                       // draw_model'e verilen kopya (meshes -> yukaridaki dizi)
  };
  MorphSlot morphs[kMorphSlots];
  uint32_t morph_rejected = 0, morph_burned = 0, morph_updates = 0;
  // kamera / dunya
  Vec3 cam_eye{0, 8, 14}, cam_target{0, 0, 0};
  // Dikey gorus acisi (radyan). Varsayilan pi/3.5 (~51.4 derece) — 2026-10-07'ye kadar
  // render_frame'de SABITTI ve oyun izdusumu kurmak icin onu KOPYALIYORDU (Geri bildirim #12).
  float cam_fov = kBridgePi / 3.5f;
  // Yakin/uzak kirpma: varsayilan kCamNear/kCamFar; sahnenin KAMERA bileseni (blob v10) degistirir.
  float cam_near = kCamNear, cam_far = kCamFar;
  // Sahnenin SES bilesenleri (blob v10): ses tablosu kaydi basina klip + bu sahnenin baslattigi
  // dongulu ses (bosaltmada durdurulur; 3B olanlar her kare varligin konumunu izler).
  int16_t scene_clip[content::kSceneMaxEntities] = {};
  int32_t scene_voice[content::kSceneMaxEntities] = {};
  bool cam_mirror = false; // teng_camera_mirror: sahne yatay aynali (renderer view'a S(-1,1,1)); ekran isini / dunya->ekran ayni aynada
  Vec3 sray_o{0, 0, 0}, sray_d{0, 0, -1}; // son teng_screen_ray (hesapla-sonra-oku)
  Vec2 wind_v{0, 0};                       // son teng_wind (H5)
  bool particle_full_warned = false;       // G3: havuz dolu uyarisi sahne basina bir kez
  float scr_x = 0, scr_y = 0;             // son teng_world_to_screen
  Vec3 sun_dir{0.5f, 1.0f, 0.35f}, ambient{0.16f, 0.17f, 0.2f};
  float sun_diffuse = 0.85f;
  Vec3 shadow_center{0, 1, -1};
  float shadow_radius = 17, shadow_depth = 70;
  // zaman
  uint64_t t0_ns = 0, last_ns = 0;
  float dt = 1.0f / 60.0f;
  double time_s = 0;
  uint32_t frame = 0, tick = 0;
  float fps = 0;
  // Vulkan nesne kurma/birakma (Tuzaklar 8cd): AllocGate surucunun bellegini
  // gormez. Kare 6'dan itibaren biriken fark kapanista basilir; betik kare
  // icinde varlik/doku yaratiyorsa sifirdan buyuk olabilir (bilgi, kapi degil).
  rhi::VkObjCounts vk_prev{}, vk_steady{};
  uint64_t vk_frame_max = 0;
  // girdi
  const platform::InputState *in = nullptr;
  bool prev_keys[512] = {};
  // Geri tusu (Geri bildirim #8). Android: host'un birikimli basis sayaci kare
  // basina orneklenir (DOWN+UP ayni pompada gelse de basis kaybolmaz);
  // masaustu: Esc kenari. `back_listen`: oyun geri tusunu sordu, host'a
  // "olayi tuket, etkinligi kapatma" denildi.
  bridge::BackKeySample back_sample;
  bool back_edge = false, back_down = false, back_listen = false, back_unheard_said = false;
  uint32_t back_inject = 0, back_total = 0;
  int key_inject_pending = -1, key_inject_now = -1;   // teng_key_test_press: penceresiz dogrulamada bir karelik tus basisi
  // Arka plan (Geri bildirim #9). `app_paused` host'tan (ya da teng_debug_app_pause)
  // kare basinda; gecis aninda ses cihazi durdurulur/surdurulur. `audio_auto_paused`:
  // sesi MOTOR durdurdu (donuste yalniz onu surdurur).
  bool app_paused = false, app_pause_debug = false, app_pause_debug_on = false, audio_auto_paused = false;
  float debug_speed = 0.0f; // hata ayiklama hizli sarmasi (TULPAR_ENGINE_HIZ / debug.tulpar.hiz); 0 = yok
  uint32_t app_pauses = 0, audio_auto_pauses = 0, low_memory = 0;
  // Guvenli alan (Geri bildirim #17), teng_width/height biriminde; host'tan kare
  // basinda (ya da teng_debug_safe_insets). `safe_debug`: taklit acik.
  int32_t safe[4] = {0, 0, 0, 0};
  int32_t safe_debug[4] = {-1, -1, -1, -1};
  bool cur_keys[512] = {};
  const platform::TouchState *touch = nullptr;
  // TEST: enjekte dokunuslar (teng_debug_touch; penceresiz kapilar, M6). Aciksa kare
  // basinda host'un yerine bu okunur.
  platform::TouchState dbg_touch;
  bool dbg_touch_on = false;
  app::VirtualStick stick;
  // --- gomulu kip (editorun F5'i; platform/game_channel.hpp) ---------------
  // Oyun editorun ICINDE oynatilir: cizim offscreen (headless yolu), kare
  // kanala yazilir, girdi ve denetim kanaldan okunur. `headless` de true
  // (cizim yolu ayni), ama kullanici VAR: teng_headless 0 doner, dt gercek
  // saat, kare siniri yok.
  bool embed = false;
  platform::GameChannelChild chan;
  platform::InputState embed_in;
  platform::TouchState embed_touch;
  uint64_t embed_next_ns = 0;   // kare temposu (60 Hz): editor 60 Hz gosterir, fazlasi bosa
  uint64_t embed_timeout_ns = 5000000000ull; // editor bu kadar sessizse oyun kapanir
  uint32_t embed_published = 0, embed_pauses = 0, embed_steps = 0;
  bool embed_in_pause = false;
  bool embed_touch_on = false; // TULPAR_ENGINE_DOKUNMATIK: fare parmak 0 olsun mu (masaustu host ile ayni kural)
  // Fareyle bakis (masaustu): sag tus basiliyken yatay surukleme, piksel/kare.
  // teng_look_dx dokunmatik bakisin (sag yarim surukleme) USTUNE ekler.
  float mouse_look_dx = 0;
  double look_prev_x = 0;
  bool look_prev_ok = false;
  // hud
  HudCmd hud[kMaxHud];
  uint32_t hud_n = 0;
  struct ImageSlot {
    renderer::TextureHandle tex;
    renderer::MaterialHandle mat;
    uint32_t w = 0, h = 0;
    bool opaque = false;
    // Atlas izgarasi (teng_image_grid): hucre boyu + ic bosluk, piksel. 0 = izgara yok.
    uint32_t cell_w = 0, cell_h = 0, cell_pad = 0;
    // Ayni yol ayni tutamac: anahtar TAM yol. 128 baytti ve snprintf sessizce kesiyordu;
    // 127+ karakterlik yol (uzun TMPDIR, derin depo dizini) her cagrida YENI yuva aliyordu
    // ve 32'lik tavan doluyordu (A13 incelemesi, 2026-10-19, olculdu). Sigmayan yol REDDEDILIR.
    char path[512] = {0};
  };
  ImageSlot images[kMaxImages];
  uint32_t image_count = 0, image_rejected = 0;
  // WoE (2026-11-08): kirpma (teng_ui_clip) sayaclari — son karede tamamen kirpilan / kesilen dortgen
  uint32_t clip_last_clipped = 0, clip_last_cut = 0, clip_open = 0;
  uint32_t clip_last_rot_uncut = 0; // F3: son karede kirpma kutusunu kismen asip KESILMEDEN cizilen donmus resim
  bool clip_rot_uncut_logged = false;
  // Kare hizi siniri (teng_frame_cap): 0 kapali. Pencerede uyunur; penceresizde yalniz SAYILIR (kapi olcer).
  int frame_cap = 0;
  // Metin girisi (WoE M3): acikken yazilanlar UTF-8 olarak birikir, teng_text_input_take bosaltir.
  bool text_on = false;
  char text_buf[512] = {0};
  uint32_t text_n = 0;
  char text_out[512] = {0};
  uint32_t text_total = 0;
  uint64_t cap_last_ns = 0, cap_sleeps = 0, cap_sleep_us_total = 0;
  uint64_t image_draws = 0, image_opaque_draws = 0;
  uint64_t image_nine_calls = 0, image_cell_calls = 0; // tek FFI cagrisi -> 9 / 1 HUD komutu
  uint64_t image_rot_draws = 0, image_flip_draws = 0;   // F3: donmus / aynalanmis resim cizimi
  // Sahne karartma (Geri bildirim #16): duraklat/ayar ekraninda 3B sahneyi
  // koyultmak icin oyun tam ekran YARI SAYDAM dortgen ciziyordu; Mali'de (TBDR)
  // bu +2.57 ms/kare (P20 Pro, 2159x1080, parlama acik, 2026-10-08; compose
  // yolu +0.00 ms — B sondasi, sira karisik 3 tur). Parlama aciksa birlestirme (compose) gecisi
  // her pikseli ZATEN okuyor: karartma oradaki poz carpanina biner, bedelsiz;
  // arayuz o gecisten SONRA cizildigi icin karartilmaz. Parlama kapaliysa yedek
  // yol: tek tam ekran harmanli dortgen (oyunun yaptigiyla ayni bedel), sayilir.
  float scene_dim = 1.0f;
  uint32_t dim_frames_compose = 0, dim_frames_quad = 0;
  // Oyunun kendi tam ekran harmanli katmanlari (renderer ui_stats, yedek dortgen haric).
  uint32_t fsb_frames = 0, fsb_max = 0;
  bool fsb_hinted = false;
  bool font_missing_warned = false; // fontta olmayan kod noktasi bir kez UYARI (Geri bildirim #20)
  char hud_text[kHudTextBytes];
  uint32_t hud_text_n = 0;
  // sorgular: son isin testi + son kure sorgusu (sabit diziler, kare ici ayirma yok)
  float ray_dist = -1;
  Vec3 ray_point{0, 0, 0}, ray_normal{0, 0, 0};
  int ray_id = 0, ray_scene = -1;
  uint64_t sweep_calls = 0, sweep_hits = 0; // F2: kure/kutu supurme sorgulari (kapanista)
  uint32_t trigger_warn_frame = 0xFFFFFFFFu;
  uint32_t collision_warn_frame = 0xFFFFFFFFu; // tasma uyarisi kare basina bir kez
  struct OverlapHit { int id; float dist; };
  OverlapHit ovl[kMaxOverlap];
  uint32_t ovl_n = 0;
  // navmesh: sahne blob'undaki bake'in runtime yuzu (bake YOK, yalniz sorgu)
  content::SceneNav nav;
  bool nav_ok = false;
  Vec3 nav_pts[kMaxNavPoints];
  uint32_t nav_n = 0;
  bool nav_partial = false;
  Vec3 nav_near{};        // son teng_nav_nearest sonucu
  bool nav_near_ok = false;
  float nav_ray_t = 1.0f; // son teng_nav_raycast parametresi (engel yoksa 1)
  // anlik-kip arayuz
  Ui ui;
  // sahne sicak yeniden yukleme (editorde "Derle" -> oyun kendini yeniler)
  bool scene_watch = false, reloading = false, scene_reloaded = false;
  char watch_path[1024] = {0};
  int64_t watch_mtime = 0, watch_size = 0;       // en son YUKLENEN halin damgasi
  int64_t pend_mtime = 0, pend_size = 0;         // degisim goruldu, yazim bitisi bekleniyor
  bool watch_pending = false;
  uint32_t watch_last_frame = 0, scene_reloads = 0;
  // istatistik
  uint32_t last_draws = 0, last_lights = 0;
};
Bridge *g = nullptr; // teng_init'te statik depodan kurulur (buyuk nesne; yigina sigmaz)

// G8 SDF metin. 32 px atlas + 8 px pay: 1,5x'ten itibaren bitmap buyutmesi gozle bulaniklasiyor, SDF kenari 8x'te bile
// ~0,1 px (content_sdf_atlas_is_sharper_when_magnified). Esik altinda bitmap: 1x'te SDF'in kazanci yok, ince glifte
// kenar hafif kalinlasir.
constexpr float kSdfTextPx = 32.0f;
constexpr uint32_t kSdfTextPad = 8;
constexpr float kSdfTextMinScale = 1.5f;
static bool hud_text_sdf(const Bridge &b, float scale) { return b.font_sdf_ok && scale >= kSdfTextMinScale; }
static uint32_t font_missing(const Bridge &b) { return b.font.missing_count() + (b.font_sdf_ok ? b.font_sdf.missing_count() : 0u); }
static uint32_t font_first_missing(const Bridge &b) {
  return b.font.missing_count() ? b.font.first_missing() : (b.font_sdf_ok ? b.font_sdf.first_missing() : 0u);
}
alignas(16) unsigned char g_storage[sizeof(Bridge)];
// Son kapanista cihaz yikilmadan HEMEN once canli havuzsuz Vulkan nesnesi
// (teng_vk_live). Bridge'in DISINDA: kapanis Bridge'i sifirliyor (Tuzaklar 8ct).
int g_vk_live_last = -1;
// Havuzsuz Vulkan nesnesi: kurma - birakma cagrisi. Komut tamponu ve
// descriptor set havuzuyla ORTUK birakilir (sayac `released`i gormez), sayilmaz.
int vk_live_of(const rhi::VkObjCounts &c) {
  long long n = 0;
  for (uint32_t k = 0; k < rhi::kVkObjCount; k++) {
    if (k == (uint32_t)rhi::VkObj::CommandBuffer || k == (uint32_t)rhi::VkObj::DescriptorSet) continue;
    n += (long long)c.created[k] - (long long)c.released[k];
  }
  return (int)n;
}

struct RecordCtx { renderer::Renderer *r; };
void record_cb(VkCommandBuffer cb, void *user) {
  auto *c = static_cast<RecordCtx *>(user);
  c->r->record(cb);
  c->r->ui_record(cb);
}
void shadow_cb(VkCommandBuffer cb, void *user) { static_cast<RecordCtx *>(user)->r->record_shadow(cb); }

Vec3 color_of(int64_t c) { // 0xRRGGBBAA -> sRGB 0..1
  return {(float)((c >> 24) & 0xFF) / 255.0f, (float)((c >> 16) & 0xFF) / 255.0f, (float)((c >> 8) & 0xFF) / 255.0f};
}
uint32_t rgba_of(int64_t c) {
  return renderer::Renderer::rgba((uint8_t)((c >> 24) & 0xFF), (uint8_t)((c >> 16) & 0xFF), (uint8_t)((c >> 8) & 0xFF), (uint8_t)(c & 0xFF));
}
// A5: (teng_morph_weight ve morph klibi) yuva alma — aciklama teng_morph_weight ustunde.
static Bridge::MorphSlot *morph_acquire(Bridge &b, Ent &e, const char *who) {
  if (e.morph >= 0 && (uint32_t)e.morph < Bridge::kMorphSlots) return &b.morphs[e.morph];
  const content::Model &mdl = b.models[e.asset];
  if (mdl.mesh_count > Bridge::kMorphSlotMeshes) { b.morph_rejected++; BERR("%s: model %d %u mesh'li (en cok %u)", who, e.asset, mdl.mesh_count, Bridge::kMorphSlotMeshes); return nullptr; }
  int pick = -1;
  for (uint32_t i = 0; i < Bridge::kMorphSlots && pick < 0; i++) if (!b.morphs[i].used && b.morphs[i].created && b.morphs[i].asset == e.asset) pick = (int)i;
  for (uint32_t i = 0; i < Bridge::kMorphSlots && pick < 0; i++) if (!b.morphs[i].used && !b.morphs[i].created) pick = (int)i;
  for (uint32_t i = 0; i < Bridge::kMorphSlots && pick < 0; i++)
    if (!b.morphs[i].used) { pick = (int)i; b.morph_burned++; b.morphs[i].created = false; }   // baska modelin meshleri: geri verilemez, yanar (sayilir)
  if (pick < 0) { b.morph_rejected++; BERR("%s: morph havuzu dolu (%u yuva)", who, Bridge::kMorphSlots); return nullptr; }
  Bridge::MorphSlot &ms = b.morphs[pick];
  if (!ms.created) {
    for (uint32_t i = 0; i < mdl.mesh_count; i++) {
      const content::ModelMesh &mm = mdl.meshes[i];
      ms.meshes[i] = b.ups[e.asset].meshes[i];
      if (mm.morph_count && mm.verts && mm.indices) {
        const renderer::MeshHandle h = mm.skin >= 0 && mm.skin_verts   // iskeletli+morph: eklem/agirlikli kopya, draw_skinned ile cizilir
                                           ? b.ren.create_dynamic_skinned_mesh(mm.skin_verts, mm.vertex_count, mm.indices, mm.index_count)
                                           : b.ren.create_dynamic_mesh(mm.verts, mm.vertex_count, mm.indices, mm.index_count);
        if (!h.valid()) { b.morph_rejected++; b.morph_burned++; BERR("%s: dinamik mesh olusturulamadi (mesh havuzu dolu?)", who); return nullptr; }
        ms.meshes[i] = h;
      }
    }
    ms.up = b.ups[e.asset];
    ms.up.meshes = ms.meshes;
    ms.created = true;
    ms.asset = e.asset;
  }
  ms.used = true; ms.dirty = true;
  for (uint32_t t = 0; t < content::kModelMaxMorph; t++) ms.w[t] = 0.0f;
  e.morph = pick;
  return &ms;
}
// A5: morph yuvasini sahnede uygula: taban + sum(w*delta) -> kopya mesh'in bu karenin tamponuna. Normaller TABAN kalir (hedef normal farki yuklenmez).
// clip >= 0: klibin `weights` izi olan mesh'te izin agirliklari teng_morph_weight'inkini EZER (klip calarken yuz klibin); izi olmayan mesh'te elle verilen kalir.
static void morph_apply(Bridge &b, const content::Model &mdl, Bridge::MorphSlot &ms, const content::PoseMixEntry *me = nullptr, uint32_t mn = 0) {
  static renderer::Vertex vv[content::kModelMaxMorphVerts];
  static renderer::SkinnedVertex sv[content::kModelMaxMorphVerts];
  static Vec3 base[content::kModelMaxMorphVerts], outp[content::kModelMaxMorphVerts], basen[content::kModelMaxMorphVerts];
  for (uint32_t i = 0; i < mdl.mesh_count && i < Bridge::kMorphSlotMeshes; i++) {
    const content::ModelMesh &mm = mdl.meshes[i];
    if (!mm.morph_count || !mm.morph_deltas || !mm.verts) continue;
    for (uint32_t v = 0; v < mm.vertex_count; v++) { vv[v] = mm.verts[v]; base[v] = mm.verts[v].pos; }
    float w[content::kModelMaxMorph];
    for (uint32_t t = 0; t < content::kModelMaxMorph; t++) w[t] = ms.w[t];
    if (mn) {   // A5: karisim listesi (animator / gecis / tek klip) bu mesh'i suruyorsa elle verileni EZER
      float cw[content::kModelMaxMorph];
      const uint32_t n = content::model_mix_morph_weights(mdl, me, mn, i, cw);
      for (uint32_t t = 0; t < n; t++) w[t] = cw[t];
    }
    content::blend_morph_targets(base, mm.vertex_count, mm.morph_deltas, w, mm.morph_count, outp);
    for (uint32_t v = 0; v < mm.vertex_count; v++) vv[v].pos = outp[v];
    if (mm.morph_normal_deltas) {   // A5: hedef normal farki varsa normaller de karilir (yoksa taban normal kalir)
      for (uint32_t v = 0; v < mm.vertex_count; v++) basen[v] = mm.verts[v].nrm;
      content::blend_morph_normals(basen, mm.vertex_count, mm.morph_normal_deltas, w, mm.morph_count, outp);
      for (uint32_t v = 0; v < mm.vertex_count; v++) vv[v].nrm = outp[v];
    }
    if (mm.skin >= 0 && mm.skin_verts) {   // iskeletli: ayni karisim BIND uzayinda, eklem/agirlik tabandan
      for (uint32_t v = 0; v < mm.vertex_count; v++) { sv[v] = mm.skin_verts[v]; sv[v].pos = vv[v].pos; sv[v].nrm = vv[v].nrm; }
      if (b.ren.update_dynamic_skinned_mesh(ms.meshes[i], sv, mm.vertex_count)) b.morph_updates++;
    } else if (b.ren.update_dynamic_mesh(ms.meshes[i], vv, mm.vertex_count)) b.morph_updates++;
  }
}

// A5: varligin bu karedeki morph'u. Klibin `weights` izi morph'lu bir mesh'i suruyorsa yuva ilk karede alinir ve her kare karilir; yalniz elle
// agirlik varsa degistigi karede. Donus: cizimde kullanilacak UploadedModel (morph yoksa modelin ortagi). Uc cizim yolu (animator, klip,
// statik) ayni kopya mesh'i kullanir — iskeletli+morph'ta poz GPU'da, sekil CPU'da.
// A5: varligin bu karedeki karisim listesi (morph icin): animator > A2 gecisi (iki klip, smoothstep) > tek klip. Poz yollariyla AYNI kaynak.
static uint32_t morph_karisim(Bridge &b, const Ent &e, const content::Model &mdl, content::PoseMixEntry *me) {
  if (e.animator >= 0 && (uint32_t)e.animator < Bridge::kAnimRts && b.anim_rts[e.animator].used) {
    const Bridge::AnimRtSlot &rs = b.anim_rts[e.animator];
    float dur[64] = {};
    const uint32_t nc = mdl.clip_count < 64 ? mdl.clip_count : 64;
    for (uint32_t c = 0; c < nc; c++) dur[c] = mdl.clips[c].duration;
    sim::AnimatorPose ap;
    sim::animator_pose(b.anim_defs[rs.def].def, rs.rt, dur, nc, &ap);
    uint32_t n = 0;
    for (uint32_t k = 0; k < ap.n; k++) if (ap.e[k].clip >= 0) me[n++] = {(uint32_t)ap.e[k].clip, ap.e[k].time, ap.e[k].weight};
    return n;
  }
  if (e.anim_clip < 0 || (uint32_t)e.anim_clip >= mdl.clip_count) return 0;
  if (e.anim_prev_clip >= 0 && (uint32_t)e.anim_prev_clip < mdl.clip_count && e.anim_fade_dur > 0.0f) {
    const float x = e.anim_fade / e.anim_fade_dur;
    const float w = x <= 0.0f ? 0.0f : x >= 1.0f ? 1.0f : x * x * (3.0f - 2.0f * x);
    me[0] = {(uint32_t)e.anim_prev_clip, e.anim_prev_time, 1.0f - w};
    me[1] = {(uint32_t)e.anim_clip, e.anim_time, w};
    return 2;
  }
  me[0] = {(uint32_t)e.anim_clip, e.anim_time, 1.0f};
  return 1;
}

static const content::UploadedModel *morph_kare(Bridge &b, Ent &e, const content::Model &mdl) {
  content::PoseMixEntry me[sim::kAnimMaxEntries];
  const uint32_t mn = morph_karisim(b, e, mdl, me);
  bool klip_morph = false;   // listedeki bir klip morph'u YUKLENMIS bir mesh'i suruyor mu (yoksa yuva bosuna alinmasin)
  for (uint32_t k = 0; k < mn && !klip_morph; k++) klip_morph = mdl.clips[me[k].clip].morph_track_count > 0;
  if (klip_morph) {
    bool var = false;
    for (uint32_t k = 0; k < mdl.mesh_count && !var; k++) var = mdl.meshes[k].morph_count > 0;
    klip_morph = var;
  }
  if (klip_morph && e.morph < 0) morph_acquire(b, e, "morph klibi");
  if (e.morph < 0 || (uint32_t)e.morph >= Bridge::kMorphSlots || !b.morphs[e.morph].used) return &b.ups[e.asset];
  Bridge::MorphSlot &ms = b.morphs[e.morph];
  if (klip_morph) { morph_apply(b, mdl, ms, me, mn); ms.dirty = true; }   // sonraki karede klip durursa elle agirliga doner
  else if (ms.dirty) { morph_apply(b, mdl, ms); ms.dirty = false; }
  return &ms.up;
}

bool ready(const char *fn) {
  if (g && g->inited) return true;
  BERR("%s: motor kurulmadan cagrildi (once eng_init)", fn);
  return false;
}
int32_t slot_of(int id, const char *fn) {
  if (!g || id <= 0) { if (id != 0) BERR("%s: gecersiz id %d", fn, id); return -1; }
  const uint32_t slot = (uint32_t)id & 0xFFFFu, gen = (uint32_t)id >> 16;
  if (slot >= kMaxEntities || !g->ents[slot].alive || g->ents[slot].gen != gen) {
    BERR("%s: id %d olu ya da yanlis nesil (yuva %u nesil %u, mevcut %s nesil %u)", fn, id, slot, gen,
         slot < kMaxEntities && g->ents[slot].alive ? "canli" : "olu", slot < kMaxEntities ? (unsigned)g->ents[slot].gen : 0u);
    return -1;
  }
  return (int32_t)slot;
}
int make_id(uint32_t slot) { return (int)(((uint32_t)g->ents[slot].gen << 16) | slot); }
// Bagli betik bayraklari + `guncelle` listesi: dagitim dongulerinin kosup
// kosmayacagi ve kimi cagiracagi. Bagla/coz yalniz `bound_dirty` kurar; havuz
// taramasi (<= kMaxBoundScripts) kanca asamasinin basinda, degisiklik olan
// karede BIR KEZ. Eskiden her bagla/coz'da tarardi: 30 parcalik bir enkaz
// sacilmasi 30 tam havuz taramasiydi.
void bound_refresh(Bridge &b) { b.bound_dirty = true; }
void bound_prepare(Bridge &b) {
  if (!b.bound_dirty) return;
  b.bound_dirty = false;
  b.bound_guncelle_any = b.bound_carpisma_any = b.bound_tetik_any = false;
  b.bound_gunc_n = 0;
  for (uint32_t k = 0; k < kMaxBoundScripts; k++) {
    const Bridge::BoundScript &s = b.bound[k];
    if (s.slot < 0) continue;
    if (s.h.guncelle) {
      b.bound_guncelle_any = true;
      b.bound_gunc[b.bound_gunc_n++] = (uint16_t)s.slot;
    }
    if (s.h.carpisma) b.bound_carpisma_any = true;
    if (s.h.tetik_girdi || s.h.tetik_cikti || s.h.bolge_girdi || s.h.bolge_cikti) b.bound_tetik_any = true;
  }
  // YUVA sirasi: eski tam tarama dongusunun sirasi (sozlesme, belirlenimli).
  std::sort(b.bound_gunc, b.bound_gunc + b.bound_gunc_n);
}
// Baglantiyi havuzdan dusur — `_bitir` CAGIRMADAN. Bitir'i cagiran yollar
// (coz / sil / yeniden bagla / kapanis) bunu ONCE yapar ki kanca icinden
// ayni varliga yapilan cagri ikinci bir bitir tetiklemesin.
void bound_release(Bridge &b, uint32_t slot) {
  Ent &e = b.ents[slot];
  if (e.bound < 0) return;
  b.bound[e.bound] = Bridge::BoundScript{};
  e.bound = -1;
  if (b.bound_n) b.bound_n--;
  bound_refresh(b);
}
// --- govde eslemesi bakimi (Bridge::bmap) ----------------------------------
// Govde KURAN ve SILEN her yol bunlari cagirir. Unutulan bir `put` esleme
// sorgusunu "yok"a dusurur, unutulan bir `drop` ise zararsizdir (girdi tam
// kimligi tasir; indeks yeni govdeye gecince sira numarasi tutmaz). Denetim
// kipi (TULPAR_ENGINE_GOVDE_DENETIM=1) ilkini dogrusal taramayla yakalar.
void bmap_put(sim::BodyId body, int32_t slot, int32_t scene) {
  if (!g || !g->bmap || !body.valid()) return;
  const uint32_t i = g->phys.body_index(body);
  if (i >= g->bmap_n) {
    // Olmamali: Jolt indeksi max_bodies'in altinda. Olursa sorgu "yok" der.
    g->bmap_miss_set++;
    BERR("govde eslemesi: govde %08x indeksi %u tablo disi (%u) — esleme YOK", body.v, i, g->bmap_n);
    return;
  }
  Bridge::BodyMapEntry &m = g->bmap[i];
  // Ayni govde birden cok sahne varliginda: ILK varlik kazanir (dogrusal
  // taramanin dondurdugu). Yukleme varliklari artan sirada yazar.
  if (scene >= 0 && m.v == body.v && m.scene >= 0) return;
  m.v = body.v;
  m.slot = slot;
  m.scene = scene;
}
void bmap_drop(sim::BodyId body) {
  if (!g || !g->bmap || !body.valid()) return;
  const uint32_t i = g->phys.body_index(body);
  if (i >= g->bmap_n) return;
  if (g->bmap[i].v == body.v) g->bmap[i] = Bridge::BodyMapEntry{};
}
// Sahne govdeleri: srt.spawn'dan SONRA (entity_body ancak o zaman gecerli),
// srt.despawn'dan ONCE.
void bmap_scene(bool put) {
  if (!g || !g->scene_ok) return;
  const uint32_t n = g->srt.view().h->entity_count;
  for (uint32_t i = 0; i < n; i++) {
    const sim::BodyId sb = g->srt.entity_body(i);
    if (!sb.valid()) continue;
    if (put) bmap_put(sb, -1, (int32_t)i);
    else bmap_drop(sb);
  }
}
int alloc_slot(Kind k) {
  for (uint32_t i = 0; i < kMaxEntities; i++) {
    Ent &e = g->ents[i];
    if (e.alive) continue;
    const uint16_t gen = e.gen;
    e = Ent{};
    e.gen = (uint16_t)(gen == 0 ? 1 : gen);
    e.alive = true;
    e.kind = k;
    if (i + 1 > g->ent_high) g->ent_high = i + 1;
    g->ent_alive++;
    return (int)i;
  }
  BERR("varlik kapasitesi dolu (%u)", kMaxEntities);
  return -1;
}
void free_slot(uint32_t slot) {
  Ent &e = g->ents[slot];
  // Baglanti burada SESSIZCE duser: bitir'i teng_despawn zaten cagirdi (baska
  // yol bagli bir varligi serbest birakmiyor; uretim hatasinda baglanti yok).
  bound_release(*g, slot);
  e.dying = false;
  e.bitir_running = false;
  bmap_drop(e.body); // karakterde ic govde: remove_character onu da kaldirir
  if (e.kind == Kind::Character) g->phys.remove_character(e.ch); // ic govdeyi de o kaldirir
  else if (e.body.valid()) g->phys.remove(e.body);
  if (e.kinematic && g->kin_count) g->kin_count--;
  if (e.animator >= 0 && (uint32_t)e.animator < Bridge::kAnimRts) g->anim_rts[e.animator].used = false;   // A3: animator calisma yuvasi geri
  e.animator = -1;
  if (e.morph >= 0 && (uint32_t)e.morph < Bridge::kMorphSlots) g->morphs[e.morph].used = false;   // A5: morph yuvasi geri (meshler ayni modelde yeniden kullanilir)
  e.morph = -1;
  e.ch = sim::CharacterId{};
  e.alive = false;
  e.body = sim::BodyId{};
  e.gen = (uint16_t)(e.gen + 1 == 0 ? 1 : e.gen + 1);
  if (g->ent_alive) g->ent_alive--;
}
Quat yaw_quat(float yaw_deg) { return Quat::axis_angle({0, 1, 0}, yaw_deg * kBridgePi / 180.0f); }
bool make_body(Ent &e, const char *fn) {
  if (e.sensor && e.kind == Kind::Box) e.body = g->phys.add_sensor_box(e.half, e.pos, yaw_quat(e.yaw_deg));
  else if (e.sensor && e.kind == Kind::Sphere) e.body = g->phys.add_sensor_sphere(e.radius, e.pos);
  else if (e.kinematic && e.kind == Kind::Box) e.body = g->phys.add_kinematic_box(e.half, e.pos, yaw_quat(e.yaw_deg));
  else if (e.kinematic && e.kind == Kind::Sphere) e.body = g->phys.add_kinematic_sphere(e.radius, e.pos);
  else if (e.kind == Kind::Box || e.kind == Kind::Ground) e.body = g->phys.add_box(e.half, e.pos, yaw_quat(e.yaw_deg), e.dynamic);
  else if (e.kind == Kind::Sphere) e.body = g->phys.add_sphere(e.radius, e.pos, e.dynamic);
  else return true;
  if (!e.body.valid()) { BERR("%s: fizik govdesi kurulamadi (%s @ %.2f %.2f %.2f)", fn, kind_name(e.kind), e.pos.x, e.pos.y, e.pos.z); return false; }
  if (e.cgroup) g->phys.set_collision_group(e.body, e.cgroup);
  if (e.rot_lock && e.dynamic) g->phys.lock_rotation(e.body, true);
  bmap_put(e.body, (int32_t)(&e - g->ents), -1);
  return true;
}
// Karakterde konum AYAK TABANI (Jolt CharacterVirtual sozlesmesi), govde merkezi degil.
Vec3 ent_pos(const Ent &e) {
  if (e.kind == Kind::Character) return g->phys.character_position(e.ch);
  return e.body.valid() && (e.dynamic || e.kinematic) ? g->phys.position(e.body) : e.pos;
}
// Ses cihazi kapaliyken gelen cagri: ILK 3 tanesi HATA, sonrasi ayrinti.
// Neden: oyun her atista ses calar; cihaz yoksa her kare HATA basmak hem logu
// hem hata sayacini doldurur ve gercek hatalari gizler. Kapali oldugu yine
// loglanir (ilk satirlar) ve kapanis raporunda gorunur.
bool audio_live(const char *fn) {
  if (!g || !g->inited) { BERR("%s: motor kurulmadan cagrildi (once eng_init)", fn); return false; }
  if (g->audio_ok) return true;
  g->audio_off_reports++;
  if (g->audio_off_reports <= 3) BERR("%s: ses cihazi kapali (eng_audio_open yok ya da acilamadi) — cagri yok sayildi", fn);
  else BDBG("%s: ses kapali, cagri yok sayildi (%u. kez)", fn, g->audio_off_reports);
  return false;
}
Mat4 ent_matrix(const Ent &e) {
  if (e.kind == Kind::Character) { // cizim merkezi: ayak + yarim boy
    const Vec3 p = g->phys.character_position(e.ch);
    return Mat4::translate({p.x, p.y + e.height * 0.5f * e.scale, p.z}) * to_mat4(yaw_quat(e.yaw_deg));
  }
  if (e.body.valid() && (e.dynamic || e.kinematic)) return Mat4::translate(g->phys.position(e.body)) * to_mat4(g->phys.rotation(e.body));
  return Mat4::translate(e.pos) * to_mat4(yaw_quat(e.yaw_deg));
}

// UV kure: rings x segs, yaricap 0.5 (kup ile ayni olcek sozlesmesi).
uint32_t build_sphere(renderer::Vertex *v, uint32_t *idx, uint32_t rings, uint32_t segs) {
  uint32_t nv = 0;
  for (uint32_t r = 0; r <= rings; r++) {
    const float phi = kBridgePi * (float)r / (float)rings;
    for (uint32_t s = 0; s <= segs; s++) {
      const float th = 2.0f * kBridgePi * (float)s / (float)segs;
      const Vec3 n = {std::sin(phi) * std::cos(th), std::cos(phi), std::sin(phi) * std::sin(th)};
      v[nv].pos = n * 0.5f;
      v[nv].nrm = n;
      v[nv].uv = {(float)s / (float)segs, (float)r / (float)rings};
      nv++;
    }
  }
  uint32_t ni = 0;
  for (uint32_t r = 0; r < rings; r++)
    for (uint32_t s = 0; s < segs; s++) {
      const uint32_t a = r * (segs + 1) + s, b = a + segs + 1;
      idx[ni++] = a; idx[ni++] = a + 1; idx[ni++] = b;
      idx[ni++] = a + 1; idx[ni++] = b + 1; idx[ni++] = b;
    }
  return ni;
}

int key_code(const char *name) {
  if (!name || !*name) return -1;
  char u[16];
  size_t n = 0;
  for (; name[n] && n < sizeof u - 1; n++) u[n] = (char)((name[n] >= 'a' && name[n] <= 'z') ? name[n] - 32 : name[n]);
  u[n] = 0;
  if (n == 1) {
    if (u[0] >= 'A' && u[0] <= 'Z') return u[0];
    if (u[0] >= '0' && u[0] <= '9') return u[0];
  }
  struct { const char *n; int c; } k[] = {{"SPACE", 32}, {"ESC", 256}, {"ESCAPE", 256}, {"BACK", 256}, {"GERI", 256}, {"ENTER", 257}, {"TAB", 258}, {"BACKSPACE", 259},
                                          {"RIGHT", 262}, {"LEFT", 263}, {"DOWN", 264}, {"UP", 265}, {"SHIFT", 340}, {"LSHIFT", 340},
                                          {"RSHIFT", 344}, {"CTRL", 341}, {"LCTRL", 341}, {"RCTRL", 345}, {"ALT", 342}, {"LALT", 342}};
  for (const auto &e : k) if (std::strcmp(u, e.n) == 0) return e.c;
  return -1;
}

// Arka plan gecisi. Ses akisi arka planda `started` kaliyordu (P20 Pro, 2026-10-07:
// `dumpsys audio` oyunun AAudio oyuncusunu ana ekranda `state:started` gosterdi;
// oyun ana seviyeyi 0 yaparak gecici cozum uyguluyordu). Sessiz akis da pil
// harcar ve ses odagini tutar: cihaz DURDURULUR, donuste SURDURULUR.
void app_pause_transition(Bridge &b, bool p) {
  b.app_paused = p;
  if (p) {
    b.app_pauses++;
    if (b.audio_ok && !b.audio_dev.paused()) {
      if (b.audio_dev.pause()) {
        b.audio_auto_paused = true;
        b.audio_auto_pauses++;
        BINFO("uygulama arka planda: ses cihazi durduruldu (kare %u)", b.frame);
      } else BERR("uygulama arka planda: ses cihazi durdurulamadi (%s)", b.audio_dev.last_error());
    } else BINFO("uygulama arka planda (kare %u)%s", b.frame, b.audio_ok ? "" : " — ses kapali");
  } else {
    if (b.audio_auto_paused) {
      b.audio_auto_paused = false;
      if (b.audio_ok && b.audio_dev.resume()) BINFO("uygulama on planda: ses cihazi surduruldu (kare %u)", b.frame);
      else if (b.audio_ok) BERR("uygulama on planda: ses cihazi surdurulemedi (%s)", b.audio_dev.last_error());
    } else BINFO("uygulama on planda (kare %u)", b.frame);
  }
}

// Gomulu kip, kare basi: tempo, duraklatma, durdurma, editorun sagligi.
// Donus: bu kare duraklatmadaki TEK ADIM mi (dt bir kare sayilir).
//
// Duraklatma oyunun KENDI dongusunu durdurur: kare_basla() donmez. Betik,
// fizik, zaman, animasyon — hepsi ayni yerde durur, cunku hepsi bu karenin
// icinde. Beklerken durdurma ve editorun olumu yine denetlenir (bekleyen
// oyun editor kapaninca asili kalmasin).
bool embed_frame_wait(Bridge &b) {
  constexpr uint64_t kFrameNs = 16666667ull;
  uint64_t now = platform::now_ns();
  if (b.embed_next_ns > now) platform::thread_sleep_us((uint32_t)((b.embed_next_ns - now) / 1000u));
  now = platform::now_ns();
  b.embed_next_ns = (b.embed_next_ns + kFrameNs > now) ? b.embed_next_ns + kFrameNs : now + kFrameNs;
  bool step = false;
  if (b.chan.paused() && !b.chan.stop_requested()) {
    if (!b.embed_in_pause) { // gecis: tek adimlar yeni bir duraklatma sayilmaz
      b.embed_in_pause = true;
      b.embed_pauses++;
      b.chan.set_state(platform::GameChildState::Paused);
      BINFO("gomulu: duraklatildi (kare %u)", b.frame);
    }
    while (b.chan.paused() && !b.chan.stop_requested() && b.chan.host_alive(platform::now_ns(), b.embed_timeout_ns)) {
      if (b.chan.take_step()) { step = true; b.embed_steps++; break; }
      b.chan.beat();
      platform::thread_sleep_us(4000);
    }
    if (!b.chan.paused()) {
      b.embed_in_pause = false;
      b.chan.set_state(platform::GameChildState::Running);
      BINFO("gomulu: devam (kare %u)", b.frame);
    }
    // Duraklamada gecen sure dt'ye girmesin (fizik bir anda bosalmasin).
    b.last_ns = platform::now_ns();
    b.embed_next_ns = b.last_ns + kFrameNs;
  }
  if (b.chan.stop_requested()) {
    if (b.running) BINFO("gomulu: editor durdurdu (kare %u)", b.frame);
    b.running = false;
  } else if (!b.chan.host_alive(platform::now_ns(), b.embed_timeout_ns)) {
    if (b.running) {
      blog(1, "UYARI gomulu: editor %.1f s'dir sessiz (kapandi ya da dondu) -> oyun kapaniyor (kare %u)", b.embed_timeout_ns / 1e9, b.frame);
      g_log.warnings++;
    }
    b.running = false;
  }
  b.chan.beat();
  return step;
}

// Kameranin ekran cercevesi: render_frame'in projeksiyonuyla AYNI kaynak (fov,
// gorunen en-boy, look_at tabani). Ekran koordinati = teng_width/teng_height
// pikseli = dokunma/fare koordinati (sol ust 0,0; y asagi). Android'in
// on-dondurmesi clip uzayinda uygulanir, mantiksal koordinati degistirmez; ic
// cozunurluk olcegi de (render scale) yalniz 3B hedefi olcekler.
struct CamFrame {
  Vec3 eye, f, r, u;
  float tan_half, aspect, w, h;
};
bool cam_frame(const Bridge &b, CamFrame *c) {
  const uint32_t vis_w = b.headless ? b.fb_w : b.swap.logical_extent().width;
  const uint32_t vis_h = b.headless ? b.fb_h : b.swap.logical_extent().height;
  if (!vis_w || !vis_h) return false;
  c->eye = b.cam_eye;
  c->f = normalize(b.cam_target - b.cam_eye);
  c->r = normalize(cross(c->f, Vec3{0, 1, 0}));
  c->u = cross(c->r, c->f);
  // Yatay ayna (teng_camera_mirror): ekranin SAGI dunyanin solu. Renderer
  // ayni aynayi view'a uygular; isin ve izdusum buradan, TEK yerden aynalanir.
  if (b.cam_mirror) c->r = c->r * -1.0f;
  c->tan_half = std::tan(b.cam_fov * 0.5f);
  c->w = (float)vis_w;
  c->h = (float)vis_h;
  c->aspect = c->w / c->h;
  return true;
}

void render_frame() {
  Bridge &b = *g;
  // En-boy orani GORUNEN yonden; Android on-dondurmede goruntu fiziksel olarak
  // 90 derece donuk gelir ve projeksiyon clip uzayinda dondurulmezse sahne yan
  // yatar (HUD dogru gorunur, cunku ui_begin donusu zaten aliyor) — Tuzaklar 8ab.
  const uint32_t vis_w = b.headless ? b.fb_w : b.swap.logical_extent().width;
  const uint32_t vis_h_px = b.headless ? b.fb_h : b.swap.logical_extent().height;
  const float aspect = (float)vis_w / (float)(vis_h_px ? vis_h_px : 1);
  Mat4 proj = Mat4::perspective(b.cam_fov, aspect, b.cam_near, b.cam_far); // ekran isini ayni degerleri kullanir (cam_frame)
  if (!b.headless && b.swap.rotation_radians() != 0.0f)
    proj = Mat4::rotate({0, 0, 1}, b.swap.rotation_radians()) * proj;
  b.ren.set_camera(Mat4::look_at(b.cam_eye, b.cam_target, {0, 1, 0}), proj);
  // Dinleyici kamerayi izler (elle verilmediyse): 3B ses ekranda gorulen yonden gelsin.
  if (b.audio_ok && !b.listener_manual) {
    const Vec3 f = b.cam_target - b.cam_eye;
    if (length(f) > 1e-6f) {
      b.listener.pos = b.cam_eye;
      b.listener.forward = normalize(f);
      b.listener.up = {0, 1, 0};
      b.mixer.set_listener(b.listener);
    }
  }
  // Sahnenin dongulu 3B sesleri varligi izler (hareketli varlikta ses de yurur).
  if (b.audio_ok && b.scene_ok) {
    const content::SceneBlobView &sv = b.srt.view();
    for (uint32_t k = 0; k < sv.h->audio_count; k++) {
      if (b.scene_voice[k] <= 0 || !(sv.audios[k].flags & content::kSceneBlobAudioSpatial)) continue;
      const Mat4 m = b.srt.entity_matrix(sv.audios[k].entity, &b.phys);
      b.mixer.set_voice_position(audio::VoiceHandle{(uint32_t)b.scene_voice[k]}, Vec3{m.m[3][0], m.m[3][1], m.m[3][2]});
    }
  }
  b.ren.set_light(normalize(b.sun_dir), b.ambient, b.sun_diffuse);
  b.ren.set_shadow_volume(b.shadow_center, b.shadow_radius, b.shadow_depth);
  // Yakin golge kademeleri kameranin BAKTIGI yerde toplanir (oyuncu orada).
  // Golge hacmi (en dis kademe) yine sahnenin tamami.
  b.ren.set_shadow_focus(b.cam_target);
  b.ren.clear_point_lights();
  // Kare yuvasi swapchain'den (fence beklenmis yuva) — Tuzaklar 8l: once acquire, sonra begin_frame.
  rhi::FrameContext fc;
  bool acquired = true;
  {
    const GpuScope gs;
    if (!b.headless) acquired = b.swap.acquire(&fc);
  }
  if (!acquired) {
    // Yeniden kurma TEK YERDEN: teng_frame_begin'deki sync_size. OUT_OF_DATE
    // bayragi kalir ve sonraki karenin basinda oradan islenir — cizim ile
    // hedef olcusu ayni karede ayrismasin.
    BDBG("swapchain acquire basarisiz (kare %u, VkResult %d), kare atlandi; sonraki kare basinda yeniden kurulacak", b.frame, (int)b.swap.last_failure());
    // Bos ekran SESSIZ olmasin: ayni durum surerse bir kez HATA.
    if (++b.skipped_run == 60) BERR("60 karedir ekrana cizilemiyor (son VkResult %d, kare %u)", (int)b.swap.last_failure(), b.frame);
    b.hud_n = 0; b.hud_text_n = 0;
    return;
  }
  b.skipped_run = 0;
  {
    const GpuScope gs; // kare yuvasinin fence beklemesi
    b.ren.begin_frame(b.headless ? 0 : fc.frame_index);
  }
  // LOD gorus derinligiyle (ekranin x'inden bagimsiz, Tuzaklar 8cy): kare basina bir kez.
  content::ModelLod view_lod;
  view_lod.set_view(b.cam_eye, b.cam_target, b.cam_fov);
  if (b.scene_ok) b.srt.draw(b.ren, b.cam_eye, (float)b.time_s, &b.phys, view_lod.camera_forward, view_lod.depth_scale);
  uint32_t drawn = 0, lights = 0;
  b.last_posed = 0;
  for (uint32_t i = 0; i < b.ent_high; i++) {
    Ent &e = b.ents[i];
    if (!e.alive || e.sensor) continue; // tetik hacmi GORUNMEZ (oyun isterse ustune kendisi kutu cizer)
    if (e.hidden) continue;             // teng_set_visible(id, 0)
    switch (e.kind) {
    case Kind::Box: b.ren.draw(b.cube, ent_matrix(e) * Mat4::scale(e.half * 2.0f * e.scale), e.color); drawn++; break;
    case Kind::Sphere: { const float d = e.radius * 2.0f * e.scale; b.ren.draw(b.sphere, ent_matrix(e) * Mat4::scale({d, d, d}), e.color); drawn++; break; }
    // Kapsul mesh'i yok: kure mesh'i (2r, boy, 2r) olceklenir — ayni kusatma, yuvarlak uclar.
    case Kind::Character: { const float d = e.radius * 2.0f * e.scale; b.ren.draw(b.sphere, ent_matrix(e) * Mat4::scale({d, e.height * e.scale, d}), e.color); drawn++; break; }
    case Kind::Ground: b.ren.draw(b.plane, b.ground_mat, Mat4::translate({e.pos.x, e.pos.y + e.half.y, e.pos.z}) * Mat4::scale({e.half.x * 2, 1, e.half.z * 2}), e.color); drawn++; break;
    case Kind::Model:
      if (e.asset >= 0 && (uint32_t)e.asset < b.model_count) {
        const content::Model &mdl = b.models[e.asset];
        const Mat4 m = ent_matrix(e) * Mat4::scale({e.mirror ? -e.scale : e.scale, e.scale, e.scale});
        const content::UploadedModel *upm = morph_kare(b, e, mdl);   // A5: morph kopyasi (yoksa modelin ortagi)
        bool posed = false;
        if (e.animator >= 0 && (uint32_t)e.animator < Bridge::kAnimRts && b.anim_rts[e.animator].used) {   // A3: animator cikisi
          const Bridge::AnimRtSlot &rs = b.anim_rts[e.animator];
          float dur[64] = {};
          const uint32_t nc = mdl.clip_count < 64 ? mdl.clip_count : 64;
          for (uint32_t c = 0; c < nc; c++) dur[c] = mdl.clips[c].duration;
          sim::AnimatorPose ap;
          sim::animator_pose(b.anim_defs[rs.def].def, rs.rt, dur, nc, &ap);
          content::PoseMixEntry me[sim::kAnimMaxEntries];
          for (uint32_t k = 0; k < ap.n; k++) me[k] = {(uint32_t)(ap.e[k].clip < 0 ? 0 : ap.e[k].clip), ap.e[k].time, ap.e[k].weight};
          content::ModelPose pose;
          const sim::AnimatorDef &adef = b.anim_defs[rs.def].def;
          const bool kilit = adef.states[rs.rt.cur].root_motion || (rs.rt.prev >= 0 && adef.states[rs.rt.prev].root_motion);   // A4: kok hareketi varliga aktarilir
          if (ap.n && content::model_pose_mix(mdl, me, ap.n, b.pose_scratch, &pose, kilit)) {
            content::draw_model(b.ren, mdl, *upm, m, e.color, &view_lod, nullptr, &pose);
            posed = true;
            b.last_posed++;
          }
        }
        if (!posed)
        // Klip atanmissa poz her kare degerlendirilir (iskeletli cizim);
        // atanmamissa statik + LOD. Degerlendirme basarisizsa klip kapatilir
        // ki hata her karede tekrar etmesin.
        // A5: yalniz morph izli (iskeletsiz) klip poz yoluna girmez; agirliklari asagida morph yuvasina uygulanir.
        if (e.anim_clip >= 0 && (uint32_t)e.anim_clip < mdl.clip_count && mdl.clips[e.anim_clip].skin >= 0) {
          content::ModelPose pose;
          bool ok;
          if (e.anim_prev_clip >= 0 && e.anim_fade_dur > 0.0f) {
            // A2: gecis suruyor. w yumusatilir (smoothstep): baslangic ve bitis hizi 0, ani sicrama yok. Farkli iskeletli
            // iki klipte (model_pose_blend false) yalniz yeni klibe dusulur.
            const float x = e.anim_fade / e.anim_fade_dur;
            const float w = x <= 0.0f ? 0.0f : x >= 1.0f ? 1.0f : x * x * (3.0f - 2.0f * x);
            ok = content::model_pose_blend(mdl, (uint32_t)e.anim_prev_clip, e.anim_prev_time, (uint32_t)e.anim_clip, e.anim_time, w,
                                           b.pose_scratch, &pose) ||
                 content::model_pose_evaluate(mdl, (uint32_t)e.anim_clip, e.anim_time, b.pose_scratch, &pose);
          } else {
            ok = content::model_pose_evaluate(mdl, (uint32_t)e.anim_clip, e.anim_time, b.pose_scratch, &pose);
          }
          if (ok) {
            content::draw_model(b.ren, mdl, *upm, m, e.color, &view_lod, nullptr, &pose);
            posed = true;
            b.last_posed++;
          } else {
            BERR("model varligi yuva %u: klip %d degerlendirilemedi, animasyon kapatildi", i, e.anim_clip);
            e.anim_clip = -1;
          }
        }
        if (!posed) {
          content::draw_model(b.ren, mdl, *upm, m, e.color, e.morph >= 0 ? nullptr : &view_lod);
        }
        drawn++;
      }
      break;
    case Kind::Light: {
      renderer::PointLight pl; pl.pos = e.pos; pl.color = e.color; pl.intensity = e.intensity; pl.radius = e.light_radius;
      if (b.ren.add_point_light(pl)) lights++;
      break;
    }
    default: break;
    }
  }
  // HUD: betigin bu karede kuyrukladigi komutlar.
  b.ren.ui_begin((float)vis_w, (float)vis_h_px, b.headless ? 0.0f : b.swap.rotation_radians());
  if (b.font_ok) b.ren.ui_set_atlas(b.font.atlas());
  // Sahne karartma: compose varsa poz carpani (bedelsiz), yoksa yedek dortgen
  // oyunun arayuzunun ALTINA (ilk dortgen).
  const bool post_on = b.ren.post().enabled;
  if (post_on) b.ren.set_exposure(b.scene_dim);
  uint32_t own_fsb = 0;
  if (b.scene_dim < 1.0f) {
    if (post_on) b.dim_frames_compose++;
    else {
      const uint32_t a = (uint32_t)((1.0f - b.scene_dim) * 255.0f + 0.5f);
      b.ren.ui_rect(0, 0, (float)vis_w, (float)vis_h_px, renderer::Renderer::rgba(0, 0, 0, (uint8_t)a)); // siyah, alfa a
      b.dim_frames_quad++;
      own_fsb = 1;
    }
  }
  // Gorunen sanal cubuk (Geri bildirim #31): oyunun arayuzunun ALTINDA. Daire
  // yatay seritlerle (ui_rect; ayri boru hatti/doku yok): taban yari saydam,
  // topuz cubugun sapmasi kadar kaymis.
  if (b.stick_visible && b.stick.move_active) {
    auto daire = [&](float cx, float cy, float r, uint32_t rgba) {
      const int n = 24;
      for (int k = 0; k < n; k++) {
        const float y0 = -r + 2.0f * r * (float)k / (float)n, y1 = -r + 2.0f * r * (float)(k + 1) / (float)n;
        const float ym = 0.5f * (y0 + y1);
        const float hw = std::sqrt(r * r - ym * ym > 0 ? r * r - ym * ym : 0.0f);
        b.ren.ui_rect(cx - hw, cy + y0, 2.0f * hw, y1 - y0, rgba);
      }
    };
    const float R = b.stick.stick_radius_px;
    const Vec2 o = b.stick.stick_origin;
    daire(o.x, o.y, R, renderer::Renderer::rgba(255, 255, 255, 40));
    daire(o.x + b.stick.move.x * R, o.y - b.stick.move.y * R, R * 0.38f, renderer::Renderer::rgba(255, 255, 255, 120));
    b.stick_drawn_frames++;
  }
  // Kirpma yigini (teng_ui_clip): ic ice kutular kesisir; kare sonunda acik kalan kirpma kapatilir (HATA sayilir).
  float clip_st[8][4];
  uint32_t clip_n = 0;
  for (uint32_t i = 0; i < b.hud_n; i++) {
    const HudCmd &c = b.hud[i];
    if (c.kind == 3) {
      float x0 = c.x, y0 = c.y, x1 = c.x + c.w, y1 = c.y + c.h;
      if (clip_n > 0) {
        const float *u = clip_st[clip_n - 1];
        if (u[0] > x0) x0 = u[0];
        if (u[1] > y0) y0 = u[1];
        if (u[2] < x1) x1 = u[2];
        if (u[3] < y1) y1 = u[3];
      }
      if (clip_n < 8) { clip_st[clip_n][0] = x0; clip_st[clip_n][1] = y0; clip_st[clip_n][2] = x1; clip_st[clip_n][3] = y1; clip_n++; }
      b.ren.ui_clip(x0, y0, x1 - x0, y1 - y0);
      continue;
    }
    if (c.kind == 4) {
      if (clip_n > 0) clip_n--;
      if (clip_n > 0) b.ren.ui_clip(clip_st[clip_n - 1][0], clip_st[clip_n - 1][1], clip_st[clip_n - 1][2] - clip_st[clip_n - 1][0], clip_st[clip_n - 1][3] - clip_st[clip_n - 1][1]);
      else b.ren.ui_clip_off();
      continue;
    }
    if (c.kind == 0) b.ren.ui_rect(c.x, c.y, c.w, c.h, c.rgba);
    else if (c.kind == 2) {
      // Resim: kendi malzemesiyle tek dortgen, sonra atlas FONTA geri doner (ui_rect
      // atlasin beyaz texelini, metin glifleri ornekler). Opak resim + opak renk
      // harmanlamasiz yola (TBDR'de tam ekran panel bedava; Geri bildirim #16).
      const Bridge::ImageSlot &im = b.images[c.text_off];
      b.ren.ui_set_atlas(im.mat);
      if (c.rot != 0.0f) { // F3: donmus resim (aci 0 asagidaki eski yoldan, bayt bayt ayni)
        b.ren.ui_quad_rot(c.x, c.y, c.w, c.h, c.u0, c.v0, c.u1, c.v1, c.rgba, c.rot, c.px, c.py, im.opaque);
        if (im.opaque && (c.rgba >> 24) == 255u) b.image_opaque_draws++;
        b.image_rot_draws++;
      } else if (im.opaque) { b.ren.ui_quad_opaque(c.x, c.y, c.w, c.h, c.u0, c.v0, c.u1, c.v1, c.rgba); if ((c.rgba >> 24) == 255u) b.image_opaque_draws++; }
      else b.ren.ui_quad(c.x, c.y, c.w, c.h, c.u0, c.v0, c.u1, c.v1, c.rgba);
      b.image_draws++;
      b.ren.ui_set_atlas(b.font_ok ? b.font.atlas() : renderer::MaterialHandle{});
    } else if (b.shaped_ok && b.shaped.draw_covered(b.ren, c.x, c.y, b.hud_text + c.text_off, c.rgba, c.scale)) {
      b.shaped_draws++;
      b.ren.ui_set_atlas(b.font_ok ? b.font.atlas() : renderer::MaterialHandle{}); // ui_rect fontun beyaz texel'ini ister
    } else if (b.font_ok) {
      if (b.shaped_ok) b.shaped_fallbacks++;
      if (hud_text_sdf(b, c.scale)) {
        b.ren.ui_set_atlas(b.font_sdf.atlas());
        b.ren.ui_set_sdf(true);
        b.font_sdf.draw(b.ren, c.x, c.y, b.hud_text + c.text_off, c.rgba, c.scale * b.font.height() / b.font_sdf.height());
        b.ren.ui_set_sdf(false);
        b.ren.ui_set_atlas(b.font.atlas());
        b.sdf_text_draws++;
      } else b.font.draw(b.ren, c.x, c.y, b.hud_text + c.text_off, c.rgba, c.scale);
    }
  }
  if (clip_n > 0) { BERR("teng_ui_clip: kare sonunda %u kirpma acik kaldi (teng_ui_clip_end eksik)", clip_n); }
  b.ren.ui_clip_off();
  b.clip_open = 0;
  b.clip_last_clipped = b.ren.ui_stats().clipped;
  b.clip_last_cut = b.ren.ui_stats().clip_cut;
  b.clip_last_rot_uncut = b.ren.ui_stats().clip_rot_uncut;
  if (b.clip_last_rot_uncut && !b.clip_rot_uncut_logged) { // oturumda bir kez: her kare yazmak gunlugu bogardi; sayac teng_ui_clip_stat(2)
    BINFO("teng_image_rot: dondurulmus resim kirpma kutusunu (teng_ui_clip) kismen asiyor — kesilemez, kesilmeden cizildi "
          "(%u dortgen; tamamen disaridaki cizilmez). Sayac: teng_ui_clip_stat(2)", b.clip_last_rot_uncut);
    b.clip_rot_uncut_logged = true;
  }
  b.hud_n = 0; b.hud_text_n = 0;
  {
    const uint32_t f = b.ren.ui_stats().fullscreen_blended, oyun = f > own_fsb ? f - own_fsb : 0;
    if (oyun) {
      b.fsb_frames++;
      if (oyun > b.fsb_max) b.fsb_max = oyun;
      if (!b.fsb_hinted) {
        b.fsb_hinted = true;
        BINFO("arayuz: tam ekrani kaplayan YARI SAYDAM katman (kare %u) — TBDR'de (Mali/Adreno) butun tile'lari doldurur, P20 Pro'da +2.6 ms "
              "olculdu; sahneyi karartmak icin eng_scene_dim (parlama acikken bedava) kullan",
              b.frame);
      }
    }
  }
  // Fontta olmayan kod noktasi '?' cizildi (Geri bildirim #20): ILK seferde UYARI. Iki atlas (bitmap + SDF) TEK sayac.
  if (b.font_ok && font_missing(b) && !b.font_missing_warned) {
    b.font_missing_warned = true;
    blog(1, "UYARI font: U+%04X fontta yok, '?' cizildi (kapsam: ASCII, Latin-1, Turkce, U+2010..U+2026; content/font.hpp)", font_first_missing(b));
    g_log.warnings++;
  }
  // SDF istendi ama boru hatti kurulamadi: metin bitmap boru hattiyla SDF atlasini ornekler (sisman). Bir kez soyle.
  if (b.font_sdf_ok && !b.sdf_reason_warned && b.ren.ui_stats().sdf_reason[0]) {
    b.sdf_reason_warned = true;
    blog(1, "UYARI font SDF: %s — buyuk metin dogru cizilmiyor", b.ren.ui_stats().sdf_reason);
    g_log.warnings++;
  }
  b.last_draws = drawn; b.last_lights = lights + b.srt.stats().lights;
  // G5: sis acikken arka plan sis rengi (editorle ayni kural). Post yolunda (parlama acik) renderer HDR hedefini
  // kendisi boyar; burada cagiranin gecisi: pencerede swapchain, penceresizde offscreen temizligi.
  {
    const renderer::Renderer::FogParams &fg = b.ren.fog();
    const bool sis = fg.mode != renderer::Renderer::FogMode::Off;
    if (b.headless) {
      const rhi::OffscreenConfig kOc{};
      for (int k = 0; k < 3; k++) {
        const float c = (&fg.color.x)[k];
        b.oc.clear[k] = sis ? (uint8_t)std::lround(std::fmin(std::fmax(c, 0.0f), 1.0f) * 255.0f) : kOc.clear[k];
      }
    } else if (sis) {
      b.swap.set_clear_color(fg.color.x, fg.color.y, fg.color.z);
    } else {
      b.swap.set_clear_color(rhi::Swapchain::kDefaultClear[0], rhi::Swapchain::kDefaultClear[1], rhi::Swapchain::kDefaultClear[2]);
    }
  }
  RecordCtx rc{&b.ren};
  const GpuScope gs; // kayit + gonderim + sunum / offscreen okuma (surucu)
  if (b.headless) {
    if (!rhi::offscreen_render_custom(b.off, b.oc, record_cb, &rc, &b.ores, shadow_cb)) BERR("offscreen kare: %s", b.ores.error);
  } else {
    b.ren.record_shadow(fc.cmd); // kendi pass'i: ana pass BASLAMADAN once
    b.swap.begin_render_pass(fc);
    b.ren.record(fc.cmd);
    b.ren.ui_record(fc.cmd);
    b.swap.end_frame(fc);
    // needs_recreate bayragi burada TUKETILMEZ: sonraki karenin basindaki
    // sync_size tek karar noktasidir (yukariya bak).
  }
}
// para (asagida, kayit bolumunden sonra): kare basi saat + oturum sifirlama
void para_tick(float dt);
void para_reset(void);
} // namespace

// ===========================================================================
extern "C" {

// Sahne dosyasi izleyicisi (sicak yeniden yukleme) ve dosya damgasi; govdeleri
// dosyanin sonunda (teng_scene_load/unload'i cagirdiklari icin).
static void scene_watch_tick(void);
static bool file_stamp_pub(const char *path, int64_t *mtime, int64_t *size);

void teng_log_level(int level) { g_log.level = level < 0 ? 0 : level > 3 ? 3 : level; BINFO("log seviyesi %d", g_log.level); }
void teng_log(const char *msg) { blog(1, "[tpr] %s", msg ? msg : ""); }
const char *teng_last_error(void) { return g ? g->err : ""; }
int teng_error_count(void) { return (int)g_log.errors; }
int teng_warning_count(void) { return (int)g_log.warnings; }
int teng_log_truncated(void) { return (int)g_log.truncated; }
// Gomulu kipte cizim headless yolundan gider ama OYUNCU VAR: oyunlar bunu
// "otopilot" diye okuyor (engine_karakter.tpr), editorde otopilot oynamasin.
int teng_headless(void) { return g && g->headless && !g->embed ? 1 : 0; }
void teng_set_headless(int frames, const char *out_ppm) {
  if (!g) g = new (g_storage) Bridge();
  g->headless = frames > 0;
  g->headless_frames = frames > 0 ? (uint32_t)frames : 0;
  if (out_ppm) std::snprintf(g->out_ppm, sizeof g->out_ppm, "%s", out_ppm);
  BINFO("headless ayarlandi: %d kare, cikti %s", frames, out_ppm ? out_ppm : "-");
}
void teng_gravity(double gx, double gy, double gz) {
  if (!g) g = new (g_storage) Bridge();
  g->gravity = {(float)gx, (float)gy, (float)gz};
  BDBG("yercekimi (%.2f %.2f %.2f)%s", gx, gy, gz, g->inited ? " — init sonrasi: yeni govdelerde de eski degeri kullanir (Jolt dunyasi kuruldu)" : "");
}

void teng_bloom(int enable, double threshold, double intensity) {
  CALLF("teng_bloom", "%d esik %.2f yogunluk %.2f", enable, threshold, intensity);
  if (!g) g = new (g_storage) Bridge();
  g->bloom = enable != 0;
  g->bloom_threshold = (float)threshold;
  g->bloom_intensity = (float)intensity;
  if (g->inited) { // kare icinde: yalniz esik/yogunluk (boru hatti yeniden kurulmaz)
    g->ren.set_bloom(g->bloom_threshold, g->bloom ? g->bloom_intensity : 0.0f);
    BDBG("parlama guncellendi: esik %.2f yogunluk %.2f (acma/kapama init oncesi)", threshold, intensity);
  } else BDBG("parlama %s: esik %.2f yogunluk %.2f", enable ? "acik" : "kapali", threshold, intensity);
}
int teng_bloom_on(void) { return g && g->inited && g->ren.post().enabled ? 1 : 0; }
void teng_scene_dim(double f) {
  CALLF("teng_scene_dim", "%.3f", f);
  if (!g) g = new (g_storage) Bridge();
  if (!(f >= 0.0) || f > 1.0) { BERR("teng_scene_dim: carpan 0..1 olmali (%.3f), kirpildi", f); f = f > 1.0 ? 1.0 : 0.0; }
  g->scene_dim = (float)f;
}
int teng_ui_fullscreen_blends(void) { return g ? (int)g->fsb_frames : 0; }
double teng_render_scale(double scale) {
  CALLF("teng_render_scale", "%.3f", scale);
  if (!ready("teng_render_scale")) return 1.0;
  Bridge &b = *g;
  if (!(scale > 0.0) || scale > 1.0) {
    BERR("teng_render_scale: olcek (0, 1] araliginda olmali (%.3f); degismedi", scale);
    return b.ren.temporal().render_scale;
  }
  b.ren.set_render_scale((float)scale); // [0.5, 1] araligina kenetler
  const renderer::TemporalInfo t = b.ren.temporal();
  if (!b.ren.post().enabled) {
    // Sessiz 1.0 olmasin: oyun "cozunurluk dusurdum" sanip ayni bedeli oderdi.
    blog(1, "UYARI teng_render_scale(%.2f): ic hedef yok (%s) — olcek 1.0; parlamayi eng_init'ten once ac", scale, t.scale_disabled_reason);
    g_log.warnings++;
    return 1.0;
  }
  BINFO("ic cozunurluk olcegi %.2f%s: sahne %ux%u, hedef %ux%u", t.render_scale, std::fabs((double)t.render_scale - scale) > 1e-4 ? " (kenetlendi)" : "",
        t.scaled_width, t.scaled_height, b.fb_w, b.fb_h);
  return t.render_scale;
}

int teng_shadows(int on) {
  CALLF("teng_shadows", "%d", on);
  if (!ready("teng_shadows")) return 0;
  Bridge &b = *g;
  if (on && !b.shadow_avail) {
    blog(1, "UYARI teng_shadows(1): golge kaynagi kurulumda yok (%s) — kapali kaliyor", b.ren.shadow().disabled_reason);
    g_log.warnings++;
    return 0;
  }
  const bool once = b.ren.shadow().enabled;
  b.ren.set_shadows_enabled(on != 0);
  const bool simdi = b.ren.shadow().enabled;
  if (once != simdi) { b.shadow_toggles++; BINFO("golge %s", simdi ? "acildi" : "kapatildi"); }
  return simdi ? 1 : 0;
}

// Yuzey + swapchain'i GUNCEL pencereye yeniden kur (pencere degisti ya da yuzey
// oldu). Eski yuzey ONCE birakilir: Android'de ayni ANativeWindow'a ikinci
// VkSurface VK_ERROR_NATIVE_WINDOW_IN_USE verir. false: kurulamadi — cagiran
// sonraki karede yeniden dener (pencere tam o anda yine gidiyor olabilir).
static bool yuzey_yenile(Bridge &b, uint32_t fw, uint32_t fh) {
  b.dev.api().vkDeviceWaitIdle(b.dev.handle());
  b.swap.shutdown();
  b.dev.replace_surface(VK_NULL_HANDLE);
  VkSurfaceKHR ns = VK_NULL_HANDLE;
  if (!b.host.create_surface(b.host.user, b.api, b.dev.instance(), &ns)) return false;
  b.dev.replace_surface(ns);
  return b.swap.init(b.dev, b.sys, ns, fw, fh);
}

// Kurulumun ortasinda pencereyi bekle. Yuzey yaratildiktan sonra cihaz kurulurken
// (~yuzlerce ms) Android pencereyi yeniden yaratabilir; olay BURADA, tek seferlik
// gelir. Sonucu atmak = olu yuzeye swapchain = oturum boyu bos ekran, hata satiri
// bile yok (Tuzaklar 8fj). Donus false: cikis istendi ya da pencere gelmedi.
static bool kurulumda_pencere_bekle(Bridge &b, VkSurfaceKHR *surface, uint32_t *fw, uint32_t *fh, const char **neden) {
  constexpr uint64_t kSabirNs = 10000000000ull; // on planda 10 sn (bridge_host_open ile ayni)
  uint64_t t0 = platform::now_ns();
  bool gitti = false;
  for (;;) {
    switch (b.host.poll(b.host.user, fw, fh)) {
    case bridge::HostPoll::Quit: *neden = "kurulum sirasinda cikis istendi"; return false;
    case bridge::HostPoll::Run:
      if (*fw && *fh) return true;
      break;
    case bridge::HostPoll::WindowChanged:
      BINFO("pencere KURULUM SIRASINDA yeniden yaratildi: yuzey yenileniyor");
      b.dev.replace_surface(VK_NULL_HANDLE);
      *surface = VK_NULL_HANDLE;
      if (!b.host.create_surface(b.host.user, b.api, b.dev.instance(), surface)) { *neden = "Vulkan yuzeyi yeniden olusturulamadi"; return false; }
      b.dev.replace_surface(*surface);
      if (*fw && *fh) return true;
      break;
    case bridge::HostPoll::NoWindow: break;
    }
    if (!gitti) { gitti = true; BINFO("pencere kurulum sirasinda gitti ya da olcusu 0: bekleniyor"); }
    // Oyuncu acilirken ana ekrana dondu: arka planda gecen sure sayilmaz.
    if (b.host.system && b.host.system(b.host.user)->paused) t0 = platform::now_ns();
    if (platform::now_ns() - t0 > kSabirNs) { *neden = "pencere kurulum sirasinda kayboldu (10 sn)"; return false; }
    platform::thread_sleep_us(2000);
  }
}

// YARIM KURULUMUN GERI ALINMASI (Tuzaklar 8cq). teng_init'in arena rezervinden
// sonraki HER basarisiz cikisi buradan gecer: o ana kadar kurulan ne varsa
// ters sirada (teng_shutdown'un sirasi) birakilir — worker thread'leri, GPU
// nesneleri, pencere, Vulkan yukleyicisi, profiler ve 512 MB arena.
//
// NEDEN (olculdu 2026-10-02, CI windows-latest: vulkan-1.dll var, ICD yok):
// vkCreateInstance VK_ERROR_INCOMPATIBLE_DRIVER ile dusuyordu ve o noktadaki
// `return 0` acilmis yukleyiciyi, rezerv edilmis arenayi ve CALISAN 3 worker'i
// oldugu gibi birakiyordu; teng_shutdown ise `!inited` gorup hemen donuyordu.
// Ayni surecte her yeni deneme hepsini YENIDEN aliyordu. Pozitif kontrol
// (tests/test_bridge.cpp, duzeltmesiz kod, RTX 5080 / Linux, 16 cekirdek,
// 2026-10-05): 8 dusen kurulum -> sanal +5316 MB, thread +120, RSS +33,8 MB.
//
// Her alt sistemin shutdown'u kurulmamis halde guvenli (kendi bayragina
// bakar: running_, impl_, dev_, api_), bu yuzden hangi asamada dusuldugu
// burada AYRISTIRILMAZ — hepsi cagrilir. Donus 0: `return init_geri_al(...)`.
int init_geri_al(Bridge &b, const char *asama) {
  if (!b.err[0]) std::snprintf(b.err, sizeof b.err, "%s", asama);
  // teng_shutdown ile AYNI sira: once is sistemi susar (Jolt'un uyarlayicisi
  // kuyruga ciplak Job* itiyor), sonra fizik / renderer / hedefler / cihaz.
  b.jobs.shutdown();
  b.phys.shutdown();
  b.bmap = nullptr;
  b.bmap_n = 0;
  b.font_ok = false;
  b.ren.shutdown();
  if (b.off) { rhi::offscreen_destroy(b.off); b.off = nullptr; }
  b.swap.shutdown();
  b.dev.shutdown();
  if (b.host_open) { bridge::bridge_host_close(&b.host); b.host_open = false; }
  // Yukleyici de kapanir. Basarili yolda acik kalir (teng_shutdown dokunmaz;
  // bir sonraki vk_api_load ayni kutuphaneyi bulur), basarisiz yolda surec
  // "motor hic acilmamis" haline donmeli — Windows CI'da sizan parcalardan
  // biri tam da buydu.
  rhi::vk_api_unload(b.api);
  b.prof.shutdown();                       // dizileri arenada; arena gidiyor
  b.frame_arena.init(nullptr, 0, "frame"); // sys'ten carve edilmisti
  const size_t arena_mb = b.sys.capacity() >> 20;
  b.sys.release();
  if (b.embed) { b.chan.close(); b.embed = false; } // editor "cikti" gorsun
  b.fb_w = b.fb_h = 0;
  BINFO("kurulum geri alindi (%s): arena %zu MB, is parcaciklari, yukleyici birakildi — surec kurulum oncesi haline dondu", asama, arena_mb);
  return 0;
}

static bool (*g_test_host_open)(bridge::BridgeHost *) = nullptr; // bridge_host_test_open
static void apply_time_scale(Bridge &b, double scale);
int teng_init(const char *title, int width, int height) {
  if (!g) g = new (g_storage) Bridge();
  Bridge &b = *g;
  CALLF("teng_init", "\"%s\" %dx%d", title ? title : "", width, height);
  if (b.inited) { BERR("teng_init iki kez cagrildi"); return 0; }
  b.err[0] = 0; // bu denemenin hatasi (onceki dusen denemenin metni kalmasin)
  b.oturum_hata0 = g_log.errors;
  b.oturum_uyari0 = g_log.warnings;
  {
    // Yoklama: operator new bu ikilide SAYILIYOR mu. Dogrudan ::operator new
    // cagrisi (new ifadesi degil) — derleyici bir new/delete ciftini eleyebilir,
    // fonksiyon cagrisini eleyemez.
    const uint64_t a0 = AllocGate::total_allocations();
    void *p = ::operator new(16);
    ::operator delete(p);
    b.alloc_on = AllocGate::total_allocations() > a0;
  }
  if (const char *ak = std::getenv("TULPAR_ENGINE_ALLOC_KONTROL"); ak && *ak) {
    b.alloc_kontrol = (uint32_t)std::atoi(ak);
    if (b.alloc_kontrol) { blog(1, "UYARI kare ici ayirma POZITIF KONTROLU acik: frame_end her kare %u ayirma yapar (TULPAR_ENGINE_ALLOC_KONTROL)", b.alloc_kontrol); g_log.warnings++; }
  }
  if (const char *lv = std::getenv("TULPAR_ENGINE_LOG")) g_log.level = std::atoi(lv);
  // Masaustu karsiligi: TULPAR_ENGINE_HIZ=<1..8> (gelistirme makinesi; Android'de
  // yalniz debug APK'da debug.tulpar.hiz). Kurulumdan SONRA uygulanir (asagida).
  const char *hiz_env = std::getenv("TULPAR_ENGINE_HIZ");
  if (const char *hf = std::getenv("TULPAR_ENGINE_HEADLESS"); hf && *hf && !b.headless) { b.headless = true; b.headless_frames = (uint32_t)std::atoi(hf); if (b.headless_frames == 0) b.headless_frames = 60; }
  if (const char *op = std::getenv("TULPAR_ENGINE_OUT"); op && *op && !b.out_ppm[0]) std::snprintf(b.out_ppm, sizeof b.out_ppm, "%s", op);
  std::snprintf(b.title, sizeof b.title, "%s", title ? title : "Tulpar");
  b.width = width > 0 ? (uint32_t)width : 1280;
  b.height = height > 0 ? (uint32_t)height : 720;
  // Gomulu kip: editor kanali acti ve adini verdi. Baglanamazsak PENCEREYE
  // DUSMUYORUZ: editor goruntunun kendi sekmesine gelmesini bekliyor; ayri bir
  // pencere acilsa "F5 ne yapti" sorusu cevapsiz kalirdi. Hata editorun
  // Konsol'una oyunun ciktisindan duser.
  if (const char *gm = std::getenv(platform::kGameChannelEnv); gm && *gm) {
    char cerr[256] = {0};
    if (!b.chan.attach(gm, cerr, sizeof cerr)) {
      BERR("gomulu kip: %s", cerr);
      std::snprintf(b.err, sizeof b.err, "gomulu kanal: %s", cerr);
      return 0;
    }
    b.embed = true;
    b.headless = true;
    b.headless_frames = 0;
    if (const char *dk = std::getenv("TULPAR_ENGINE_DOKUNMATIK"); dk && *dk && dk[0] != '0') b.embed_touch_on = true;
    if (const char *to = std::getenv("TULPAR_ENGINE_GOMULU_ZAMAN_ASIMI_MS"); to && *to && std::atoi(to) > 0)
      b.embed_timeout_ns = (uint64_t)std::atoi(to) * 1000000ull;
    BINFO("gomulu kip: kanal %s, kare %ux%u (oyunun istedigi %ux%u yerine editorun Oyun sekmesi), editor %.1f s susarsa kapanir", gm,
          b.chan.width(), b.chan.height(), b.width, b.height, b.embed_timeout_ns / 1e9);
    b.width = b.chan.width();
    b.height = b.chan.height();
  }
  BINFO("kurulum: \"%s\" %ux%u, log seviyesi %d, kip %s%s", b.title, b.width, b.height, g_log.level,
        b.embed ? "gomulu (editor)" : b.headless ? "headless" : "pencere", b.headless ? "" : " (TULPAR_ENGINE_HEADLESS=N ile pencersiz)");
  platform::CrashConfig cc;
  cc.report_dir = ".";
  cc.build_id = "tulpar_engine_bridge";
  platform::crash_reporter_install(cc);

  if (!b.sys.reserve(512u << 20, "tulpar_engine")) { BERR("arena ayrilamadi (512 MB rezerv)"); return init_geri_al(b, "arena ayrilamadi (512 MB rezerv)"); }
  b.sys.carve(b.frame_arena, 8u << 20, "frame");
  if (!b.jobs.init(b.sys, JobSystemConfig{})) { BERR("job sistemi kurulamadi"); return init_geri_al(b, "job sistemi kurulamadi"); }
  ProfilerConfig pc;
  pc.frame_capacity = 600;
  pc.zone_capacity = 8192;
  b.prof.init(b.sys, pc);
  BDBG("arena 512 MB, job worker %u, profiler 600 kare", b.jobs.worker_count());

  if (!rhi::vk_api_load(b.api)) { BERR("Vulkan yukleyici yok (libvulkan bulunamadi)"); std::snprintf(b.err, sizeof b.err, "Vulkan loader yok"); return init_geri_al(b, "Vulkan loader yok"); }
  BDBG("Vulkan yukleyici acildi");
  // Pencere (host) — acilamazsa headless'a dus (loglayarak), betik yine calissin.
  if (!b.headless) {
    char herr[256] = {0};
    if (g_test_host_open ? g_test_host_open(&b.host) : bridge::bridge_host_open(&b.host, b.title, b.width, b.height, herr, sizeof herr)) {
      b.host_open = true;
      BINFO("pencere acildi: %ux%u", b.width, b.height);
      // Host ayni etkinlikte onceki oturumlardan basis sayaci tasiyor: o basislar
      // bu oturumun ilk karesinde "geri basildi" diye gorunmesin.
      if (b.host.system) b.back_sample.seen = b.host.system(b.host.user)->back_presses;
    }
    else {
      blog(1, "UYARI pencere acilamadi (%s) -> headless kipe dusuldu (60 kare). Gorsel istiyorsan DISPLAY/Wayland ortamini kontrol et", herr);
      g_log.warnings++;
      b.headless = true;
      b.headless_frames = 60;
    }
  }
  rhi::DeviceConfig dc;
  // VRS (Faz 3, 2026-11-04): TULPAR_ENGINE_VRS=2|4 sahne golgelendirmesini NxN
  // parcada yapar (cihaz verirse; vermezse kapanis degil BILGI satiri). Deneme
  // anahtari: oyunun ayari degil, cihaz olcumu icin (varsayilan kapali).
  const char *vrs_env = std::getenv("TULPAR_ENGINE_VRS");
  const uint32_t vrs_istek = (vrs_env && *vrs_env) ? (uint32_t)std::atoi(vrs_env) : 1;
  dc.fragment_shading_rate = vrs_istek > 1;
  dc.validation = std::getenv("TULPAR_ENGINE_VK_VALIDATION") != nullptr;
  dc.best_practices = dc.validation;
  if (!b.headless) {
    uint32_t n = 0;
    dc.instance_extensions = b.host.instance_extensions(b.host.user, &n);
    dc.instance_extension_count = n;
    BDBG("instance uzantilari: %u", n);
  }
  if (!b.dev.init_instance(b.api, dc)) { BERR("Vulkan instance: %s", b.dev.last_error()); std::snprintf(b.err, sizeof b.err, "%s", b.dev.last_error()); return init_geri_al(b, "Vulkan instance"); }
  VkSurfaceKHR surface = VK_NULL_HANDLE;
  if (!b.headless && !b.host.create_surface(b.host.user, b.api, b.dev.instance(), &surface)) { BERR("Vulkan yuzeyi olusturulamadi"); return init_geri_al(b, "Vulkan yuzeyi olusturulamadi"); }
  if (!b.dev.init_device(surface)) { BERR("Vulkan cihazi: %s", b.dev.last_error()); std::snprintf(b.err, sizeof b.err, "%s", b.dev.last_error()); return init_geri_al(b, "Vulkan cihazi"); }
  BINFO("GPU: %s (Vulkan %u.%u)%s", b.dev.caps().device_name, VK_API_VERSION_MAJOR(b.dev.caps().api_version), VK_API_VERSION_MINOR(b.dev.caps().api_version),
        dc.validation ? " dogrulama katmani ACIK" : "");
  VkRenderPass rp = VK_NULL_HANDLE;
  uint32_t image_count = 2;
  if (b.headless) {
    b.oc.width = b.width; b.oc.height = b.height; b.oc.srgb = true;
    b.off = rhi::offscreen_create(b.dev, b.sys, b.oc, &b.ores);
    if (!b.off) { BERR("offscreen hedef: %s", b.ores.error); return init_geri_al(b, "offscreen hedef kurulamadi"); }
    rp = rhi::offscreen_render_pass(b.off);
    b.fb_w = b.width; b.fb_h = b.height;
    BDBG("offscreen hedef %ux%u sRGB, %u kare", b.width, b.height, b.headless_frames);
  } else {
    uint32_t fw = 0, fh = 0;
    const char *neden = "";
    if (!kurulumda_pencere_bekle(b, &surface, &fw, &fh, &neden)) { BERR("%s", neden); return init_geri_al(b, neden); }
    if (!b.swap.init(b.dev, b.sys, surface, fw, fh)) { BERR("swapchain kurulamadi (%ux%u)", fw, fh); return init_geri_al(b, "swapchain kurulamadi"); }
    rp = b.swap.render_pass();
    image_count = b.swap.image_count();
    b.fb_w = b.swap.extent().width; b.fb_h = b.swap.extent().height;
    BINFO("swapchain %ux%u, %u goruntu, gorunen %ux%u, on-dondurme %.0f derece", b.fb_w, b.fb_h, image_count, b.swap.logical_extent().width,
          b.swap.logical_extent().height, b.swap.rotation_radians() * 180.0f / kBridgePi);
  }
  renderer::RendererConfig rc;
  rc.srgb_target = b.headless ? true : b.swap.srgb_output();
  rc.max_meshes = kRenderMaxMeshes;
  rc.max_textures = kRenderMaxTextures;
  // Parlama: ic HDR hedefi kare olcusunde kurulur (yeniden boyutlandirma init
  // ister; pencere buyurse birlestirme gerilir — bugunku sinir, logda soylenir).
  if (const char *bl = std::getenv("TULPAR_ENGINE_BLOOM"); bl && *bl && bl[0] != '0') b.bloom = true;
  if (b.bloom) {
    rc.post = true;
    rc.post_width = b.fb_w;
    rc.post_height = b.fb_h;
    rc.bloom_threshold = b.bloom_threshold;
    rc.bloom_intensity = b.bloom_intensity;
    // Ic hedefin temizleme rengi, post KAPALIYKEN kullanilan hedef rengiyle
    // AYNI olmali; yoksa parlamayi acinca gokyuzu simsiyah oluyor (ilk
    // olcumde 112 bin piksel farkin buyuk kismi buydu, parlama degil).
    rc.post_clear = b.headless ? Vec3{10.0f / 255.0f, 20.0f / 255.0f, 30.0f / 255.0f} // OffscreenConfig::clear
                               : Vec3{0.05f, 0.06f, 0.09f};                            // Swapchain temizligi
  }
  rc.shading_rate = vrs_istek;
  if (!b.ren.init(b.dev, b.sys, rp, rc)) { BERR("renderer kurulamadi"); return init_geri_al(b, "renderer kurulamadi"); }
  if (vrs_istek > 1) {
    const renderer::Renderer::VrsInfo vi = b.ren.vrs();
    if (vi.active > 1) BINFO("VRS acik: sahne golgelendirmesi %ux%u parcada (TULPAR_ENGINE_VRS)", vi.active, vi.active);
    else BINFO("VRS istendi (%u) ama KAPALI: %s", vi.requested, vi.reason);
  }
  if (b.bloom) {
    const renderer::PostInfo pi = b.ren.post();
    if (pi.enabled) {
      BINFO("parlama acik: %ux%u HDR (bicim %d), %u mip, %u gecis, %llu bayt ic hedef", pi.width, pi.height, (int)pi.hdr_format,
            pi.bloom_mips, pi.pass_count, (unsigned long long)pi.target_bytes);
    } else { BERR("parlama istendi ama acilmadi: %s", pi.disabled_reason); b.bloom = false; }
  }
  b.ren.set_render_size(b.fb_w, b.fb_h);
  {
    renderer::ShadowInfo sh = b.ren.shadow();
    BDBG("renderer hazir: golge %s %ux%u, hedef %s", sh.enabled ? "acik" : "KAPALI", sh.size, sh.size, rc.srgb_target ? "sRGB" : "UNORM");
  }
  // Yerlesik mesh'ler
  {
    renderer::Vertex v[24];
    uint32_t idx[36];
    uint32_t n = renderer::Renderer::cube(v, idx);
    b.cube = b.ren.create_mesh(v, 24, idx, n);
    n = renderer::Renderer::plane(v, idx, 10.0f);
    b.plane = b.ren.create_mesh(v, 4, idx, n);
    static renderer::Vertex sv[(16 + 1) * (24 + 1)];
    static uint32_t si[16 * 24 * 6];
    const uint32_t ni = build_sphere(sv, si, 16, 24);
    b.sphere = b.ren.create_mesh(sv, (16 + 1) * (24 + 1), si, ni);
    static uint8_t px[64 * 64 * 4];
    for (uint32_t y = 0; y < 64; y++)
      for (uint32_t x = 0; x < 64; x++) {
        const bool on = ((x / 32) + (y / 32)) % 2 == 0;
        const uint8_t gcol = on ? 205 : 150;
        uint8_t *p = px + (y * 64 + x) * 4;
        p[0] = gcol; p[1] = gcol; p[2] = (uint8_t)(gcol + 8); p[3] = 255;
      }
    b.ground_mat = b.ren.create_material(b.ren.create_texture(px, 64, 64, true), {1, 1, 1});
    BDBG("mesh: kup, duzlem, kure (%u ucgen)", ni / 3);
  }
  // Fizik
  {
    sim::PhysicsConfig pcfg;
    pcfg.jobs = &b.jobs;
    pcfg.max_sensor_events = Bridge::kMaxTrigger; // sirali tampon ayni boyda: kirpma yok
    pcfg.max_characters = b.phys_max_characters;
    pcfg.gravity = b.gravity;
    if (!b.phys.init(b.sys, pcfg)) { BERR("fizik (Jolt) kurulamadi"); return init_geri_al(b, "fizik (Jolt) kurulamadi"); }
    BDBG("fizik hazir: yercekimi (%.2f %.2f %.2f), sabit adim %.4f s", b.gravity.x, b.gravity.y, b.gravity.z, b.fs.step_s);
    // Govde -> varlik eslemesi: fizigin govde tavani kadar, BIR KEZ (A2).
    b.bmap_n = b.phys.max_bodies();
    b.bmap = b.sys.alloc_array<Bridge::BodyMapEntry>(b.bmap_n);
    if (!b.bmap) { BERR("govde eslemesi ayrilamadi (%u girdi)", b.bmap_n); return init_geri_al(b, "govde eslemesi ayrilamadi"); }
    for (uint32_t i = 0; i < b.bmap_n; i++) b.bmap[i] = Bridge::BodyMapEntry{};
    b.bmap_checks = b.bmap_mismatch = b.bmap_miss_set = 0;
    if (const char *gd = std::getenv("TULPAR_ENGINE_GOVDE_DENETIM"); gd && *gd && gd[0] != '0') b.bmap_audit = true;
    if (b.bmap_audit)
      BINFO("govde eslemesi DENETIMI acik (TULPAR_ENGINE_GOVDE_DENETIM): her sorgu dogrusal taramayla karsilastiriliyor, %u girdi", b.bmap_n);
  }
  // Font (HUD): aday listesi sirayla denenir, HER deneme loglanir — "metin
  // cikmiyor" sikayetinin cevabi logdadir. Android'de APK varligi olmayabilir,
  // sistem fontlari (Roboto/DroidSans) yedek.
  {
    const float vis_h = b.headless ? (float)b.fb_h : (float)b.swap.logical_extent().height;
    const float ui_px = vis_h / 1080.0f * 28.0f;
    const char *adir = std::getenv("TULPAR_ENGINE_ASSETS");
    const char *font_env = std::getenv("TULPAR_ENGINE_FONT");
    char cands[10][1024];
    uint32_t nc = 0;
    if (font_env && *font_env) std::snprintf(cands[nc++], sizeof cands[0], "%s", font_env);
    // Oyunun KENDI yazi tipi (istege bagli): <oyun>/assets/fonts/oyun.ttf. Masaustunde cwd oyunun koku,
    // Android'de APK varligi. Yoksa asagidaki motor fontu (DejaVuSans). NEDEN (2026-12-01): bir oyunun
    // arayuzu kalin bir yazi tipi istedi; motorun tek fontu degistirilmeden oyun basina secilebilsin.
    std::snprintf(cands[nc++], sizeof cands[0], "assets/fonts/oyun.ttf");
    platform::asset_path(cands[nc], sizeof cands[0], "assets/fonts/oyun.ttf"); nc++;
    if (adir && *adir) {
      std::snprintf(cands[nc++], sizeof cands[0], "%s/DejaVuSans.ttf", adir);
      std::snprintf(cands[nc++], sizeof cands[0], "%s/fonts/DejaVuSans.ttf", adir);
    }
    // Eklenti paketinin KENDI fontu (<paket>/assets/fonts, CMake ve
    // tools/package.sh koyar): ilk iki TULPAR_EXT_PATH girdisi. NEDEN (olculdu
    // 2026-10-02): paketten calisan editorun F5 oyunu fontu yalniz
    // ENGINE_SOURCE_DIR'den (DERLEYEN makinenin kaynak agaci) buluyordu —
    // oyun ikilisi tulpar'in gecici dizininde, cwd proje koku, ikisinde de
    // font yok. Kurulu pakette HUD metni sessizce cizilmezdi. Editor
    // TULPAR_EXT_PATH'i her zaman verir; `--ext` ile elle derleyen ise vermez
    // (o yol TULPAR_ENGINE_FONT / TULPAR_ENGINE_ASSETS ister, OKUBENI).
    if (const char *ep = std::getenv("TULPAR_EXT_PATH"); ep && *ep) {
#if defined(_WIN32)
      const char ayrac = ';';
#else
      const char ayrac = ':';
#endif
      for (int k = 0; k < 2 && *ep; k++) {
        const char *son = std::strchr(ep, ayrac);
        const int uz = son ? (int)(son - ep) : (int)std::strlen(ep);
        if (uz > 0) std::snprintf(cands[nc++], sizeof cands[0], "%.*s/assets/fonts/DejaVuSans.ttf", uz, ep);
        if (!son) break;
        ep = son + 1;
      }
    }
    platform::asset_path(cands[nc], sizeof cands[0], "assets/fonts/DejaVuSans.ttf"); nc++;
    std::snprintf(cands[nc++], sizeof cands[0], "/system/fonts/Roboto-Regular.ttf"); // Android
    std::snprintf(cands[nc++], sizeof cands[0], "/system/fonts/DroidSans.ttf");      // eski Android
    for (uint32_t i = 0; i < nc && !b.font_ok; i++) {
      b.font_ok = b.font.load(b.sys, b.ren, cands[i], ui_px > 12 ? ui_px : 12);
      if (b.font_ok) std::snprintf(b.font_path, sizeof b.font_path, "%s", cands[i]);
      BDBG("font adayi %u/%u: %s -> %s", i + 1, nc, cands[i], b.font_ok ? "YUKLENDI" : "yok");
    }
    if (b.font_ok) BINFO("font: %.0f px (HUD metni acik)", b.font.height());
    // G8: SDF atlasi INIT'TE (kare icinde arenadan ayirmak yasak; teng_text_table_load ile ayni kural).
    if (b.font_ok) {
      const char *se = std::getenv("TULPAR_ENGINE_SDF_TEXT");
      if (se && se[0] == '0') BINFO("font SDF: KAPALI (TULPAR_ENGINE_SDF_TEXT=0) — buyuk metin bitmap'ten buyutulur");
      else {
        // Onbellek PSO onbelleginin dizininde (ayni kok: $XDG_CACHE_HOME / ~/.cache / Android TMPDIR); PSO onbellegi
        // kapaliysa atlas her acilista kurulur.
        char sdf_dir[1024] = {0};
        if (const char *pp = b.dev.pso_cache_path(); pp && *pp) {
          std::snprintf(sdf_dir, sizeof sdf_dir, "%s", pp);
          char *bol = std::strrchr(sdf_dir, '/');
          if (char *ters = std::strrchr(sdf_dir, '\\'); ters && (!bol || ters > bol)) bol = ters; // Windows yolu
          if (bol) *bol = 0; else sdf_dir[0] = 0;
        }
        const uint64_t t0 = platform::now_ns();
        b.font_sdf_ok = b.font_sdf.load_sdf(b.sys, b.ren, b.font_path, kSdfTextPx, 1024, kSdfTextPad, sdf_dir, &b.sdf_cache);
        b.sdf_build_ms = (float)((double)(platform::now_ns() - t0) / 1e6);
        if (!b.font_sdf_ok) {
          blog(1, "UYARI font SDF atlasi kurulamadi (%s): buyuk metin bitmap'ten buyutulur (bulanik)", b.font_path);
          g_log.warnings++;
        } else {
          BINFO("font SDF: %.0f px atlas %.1f ms (%s; olcek >= %.1f metin SDF'le)", b.font_sdf.height(), b.sdf_build_ms,
                content::sdf_cache_result_name(b.sdf_cache), kSdfTextMinScale);
          if (b.sdf_cache == content::SdfCacheResult::NotSaved) {
            blog(1, "UYARI font SDF: atlas onbellege yazilamadi (%s) — her acilista yeniden kurulur", sdf_dir);
            g_log.warnings++;
          }
        }
      }
    }
    else { blog(1, "UYARI font bulunamadi (%u aday denendi): eng_text cizmez, eng_rect calisir (TULPAR_ENGINE_FONT ile yol ver)", nc); g_log.warnings++; }
  }
  b.cam_eye = {0, 8, 14}; b.cam_target = {0, 0, 0};
  b.cam_near = kCamNear; b.cam_far = kCamFar;
  b.cam_mirror = false;
  b.t0_ns = b.last_ns = platform::now_ns();
  rhi::vk_counters_read(b.dev.handle(), &b.vk_prev);
  b.inited = true;
  b.running = true;
  if (b.embed) b.chan.set_state(platform::GameChildState::Running);
  b.shadow_avail = b.ren.shadow().enabled;
  BINFO("motor hazir (%s, %s)", b.embed ? "gomulu" : b.headless ? "headless" : "pencere", b.dev.caps().device_name);
  if (hiz_env && *hiz_env) {
    double k = std::atof(hiz_env);
    k = k < 1.0 ? 1.0 : (k > 8.0 ? 8.0 : k);
    apply_time_scale(b, k);
    b.debug_speed = (float)k;
    BINFO("HATA AYIKLAMA HIZI x%.1f (TULPAR_ENGINE_HIZ) — kare basina en cok %u sim adimi", k, b.fs.max_ticks_per_frame);
  }
  {
    // PSO onbellegi GORUNUR olmali: sessizce kapali kaldigi bir platformda
    // (Android'de XDG_CACHE_HOME/HOME/TMPDIR uculu tanimsizdir) hicbir sey
    // kizarmaz, yalnizca her acilista butun boru hatlari yeniden kurulur.
    // Yolun ve isabetin loglanmasi, cihazda tek bakista dogrulanmasini saglar.
    // KURULUM BITER BITMEZ DISKE YAZ — kapanisi bekleme.
    // Sebep olculdu (2026-09-16, emulator): Android'de uygulamalar TEMIZ
    // KAPANMAZ; sistem sureci oldurur, `Device::shutdown` cogu zaman hic
    // kosmaz. Yazma yalnizca kapanista olsaydi onbellek, en cok ihtiyac duyan
    // platformda ASLA olusmazdi — ve bunu hicbir sey kizartmazdi, cunku oyun
    // yine calisir, sadece her acilista butun boru hatlarini yeniden kurar.
    // Bu noktada on isinma bitmis, yani bilinen butun varyantlar zaten kurulu.
    if (!b.dev.pso().stats().loaded && b.dev.pso().stats().created > 0) b.dev.pso().save();
    const rhi::PsoCacheStats ps = b.dev.pso().stats();
    const char *yol = b.dev.pso_cache_path();
    BINFO("pso onbellegi: %s — %s (%u boru hatti %.1f ms'de kuruldu, diske yazilan %llu B)",
          (yol && *yol) ? yol : "KAPALI (yazilabilir dizin bulunamadi)",
          ps.loaded ? "diskten YUKLENDI" : rhi::pso_reject_str(ps.reject), ps.created, ps.create_ns / 1e6,
          (unsigned long long)ps.saved_bytes);
  }
  return 1;
}

int teng_running(void) {
  if (!g || !g->inited) return 0;
  return g->running ? 1 : 0;
}
void teng_close(void) { CALL("teng_close"); if (g) { g->running = false; BINFO("kapatma istendi (kare %u)", g->frame); } }

// Motorun KENDI kare ici ayirmasi: kopru giris noktasinin govdesi boyunca CAGIRAN
// is parcacigindaki operator new (AllocGate::thread_allocations), ayni surede
// kanca (Tulpar betigi) ve GPU/surucu bolumu icinde olanlar haric. Global sayac
// "tum kare" kovasinda (surucunun arka plan is parcaciklari dahil).
struct AllocScope {
  uint64_t a0, h0, gp0;
  AllocScope() : a0(AllocGate::thread_allocations()), h0(g_hook_allocs), gp0(g_gpu_allocs) {}
  ~AllocScope() {
    if (!g) return;
    const uint64_t hooks = g_hook_allocs - h0, gpu = g_gpu_allocs - gp0;
    g->alloc_hook_acc += hooks;
    g->alloc_gpu_acc += gpu;
    g->alloc_motor_acc += (AllocGate::thread_allocations() - a0) - hooks - gpu;
  }
};
// Onceki kareyi kapat (frame_begin basinda ve kapanista). Kararli kareler 6..
// (vk nesne raporuyla ayni pencere: ilk karelerde PSO/tampon kurulumu olur).
static void alloc_frame_close(Bridge &b) {
  const uint64_t now = AllocGate::total_allocations();
  const uint64_t all = b.alloc_frame_mark ? now - b.alloc_frame_mark : 0;
  b.alloc_frame_mark = now;
  b.alloc_last_motor = (uint32_t)(b.alloc_motor_acc > 0xFFFFFFFFull ? 0xFFFFFFFFull : b.alloc_motor_acc);
  if (b.frame > 6) { // kapanan karenin numarasi b.frame - 1 >= 6 ("kare 6..")
    b.alloc_motor_sum += b.alloc_motor_acc;
    b.alloc_hook_sum += b.alloc_hook_acc;
    b.alloc_gpu_sum += b.alloc_gpu_acc;
    if (b.alloc_gpu_acc > b.alloc_gpu_max) b.alloc_gpu_max = b.alloc_gpu_acc;
    b.alloc_all_sum += all;
    if (b.alloc_motor_acc > b.alloc_motor_max) b.alloc_motor_max = b.alloc_motor_acc;
    if (all > b.alloc_all_max) { b.alloc_all_max = all; b.alloc_all_max_frame = b.frame - 1; } // log oneki (kNNN) ile ayni numara
    if (all) b.alloc_all_frames++;
    if (b.alloc_motor_acc) b.alloc_motor_frames++;
  }
  b.alloc_motor_acc = 0;
  b.alloc_hook_acc = 0;
  b.alloc_gpu_acc = 0;
}

} // extern "C"
namespace {
void text_put(Bridge &b, uint32_t cp) {
  char u[4];
  uint32_t n = 0;
  if (cp < 0x80) { u[0] = (char)cp; n = 1; }
  else if (cp < 0x800) { u[0] = (char)(0xC0 | (cp >> 6)); u[1] = (char)(0x80 | (cp & 0x3F)); n = 2; }
  else if (cp < 0x10000) { u[0] = (char)(0xE0 | (cp >> 12)); u[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); u[2] = (char)(0x80 | (cp & 0x3F)); n = 3; }
  else { u[0] = (char)(0xF0 | (cp >> 18)); u[1] = (char)(0x80 | ((cp >> 12) & 0x3F)); u[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); u[3] = (char)(0x80 | (cp & 0x3F)); n = 4; }
  if (b.text_n + n >= sizeof b.text_buf) return;   // tasma: karakter dusurulur (okuyan her kare bosaltir)
  for (uint32_t i = 0; i < n; i++) b.text_buf[b.text_n++] = u[i];
  b.text_buf[b.text_n] = 0;
  b.text_total++;
}
// Kare basinda: host'un kuyrugu (Android) ya da pencere girdisi (masaustu: char + silme/enter kenari)
void text_collect(Bridge &b) {
  if (b.host.text_chars) {
    uint32_t cps[64];
    const uint32_t n = b.host.text_chars(b.host.user, cps, 64);
    for (uint32_t i = 0; i < n; i++) text_put(b, cps[i]);
    return;
  }
  if (!b.in) return;
  for (uint32_t i = 0; i < b.in->char_count; i++) text_put(b, b.in->chars[i]);
  // GLFW: 259 BACKSPACE, 257 ENTER, 335 KP_ENTER (char geri cagrisi bunlari vermez)
  if (b.cur_keys[259] && !b.prev_keys[259]) text_put(b, 8);
  if ((b.cur_keys[257] && !b.prev_keys[257]) || (b.cur_keys[335] && !b.prev_keys[335])) text_put(b, 10);
}
} // namespace
extern "C" {
int teng_frame_begin(void) {
  if (!ready("teng_frame_begin")) return 0;
  Bridge &b = *g;
  alloc_frame_close(b);
  const AllocScope alloc_scope;
  g_log.last_call = "teng_frame_begin";
  if (b.in_frame) { BERR("teng_frame_begin: onceki kare teng_frame_end ile kapanmadi (kare %u)", b.frame); }
  b.in_frame = true;
  bool embed_step = false;
  if (b.embed) embed_step = embed_frame_wait(b);
  if (b.frame_cap > 0 && !b.embed) {
    // Kare hizi siniri: bir onceki kare basindan bu yana hedef sureden az gectiyse kalan kadar uyu.
    const uint64_t hedef = 1000000000ull / (uint64_t)b.frame_cap;
    const uint64_t t0 = platform::now_ns();
    if (b.cap_last_ns && t0 - b.cap_last_ns < hedef) {
      const uint64_t kalan_us = (hedef - (t0 - b.cap_last_ns)) / 1000ull;
      b.cap_sleeps++;
      b.cap_sleep_us_total += kalan_us;
      if (!b.headless) platform::thread_sleep_us((uint32_t)kalan_us);
    }
    b.cap_last_ns = b.headless ? t0 : platform::now_ns();
  }
  const uint64_t now = platform::now_ns();
  b.dt = (float)((now - b.last_ns) / 1e9);
  b.last_ns = now;
  if (b.dt > 0.25f) b.dt = 0.25f;
  if (b.embed && !embed_step) b.dt = bridge::embed_dt_snap(b.dt); // kare-kare dagilim: bridge/embed_dt.hpp (kullanici "kasa kasa")
  if (b.headless && !b.embed) b.dt = 1.0f / 60.0f;
  if (embed_step) b.dt = 1.0f / 60.0f; // duraklatmada tek adim: gecen gercek sure degil, BIR kare
  b.time_s += b.dt;
  b.sim_n_ready = false;
  para_tick(b.dt); // reklam / satin alma saati: gercek kare suresi (zaman olcegi uygulanmaz)
  b.prof.begin_frame();
  b.frame_arena.begin_frame();
  b.have_window = b.headless;
  if (!b.headless) {
    uint32_t fw = 0, fh = 0;
    switch (b.host.poll(b.host.user, &fw, &fh)) {
    case bridge::HostPoll::Quit: b.running = false; BINFO("host kapatma istedi (kare %u)", b.frame); break;
    case bridge::HostPoll::NoWindow: b.have_window = false; break;
    case bridge::HostPoll::WindowChanged:
      BINFO("pencere yeniden yaratildi: swapchain + yuzey yeniden (kare %u)", b.frame);
      b.surface_stale = true;
      b.have_window = fw && fh;
      break;
    case bridge::HostPoll::Run: b.have_window = fw && fh; break;
    }
    if (b.have_window) { b.fb_w = fw; b.fb_h = fh; }
    // Yuzey olaysiz da olebilir (acquire/present SURFACE_LOST): ayni yenileme.
    if (b.swap.surface_lost() && !b.surface_stale) {
      blog(1, "UYARI Vulkan yuzeyi kayboldu (VK_ERROR_SURFACE_LOST_KHR, kare %u): yeniden kuruluyor", b.frame);
      g_log.warnings++;
      b.surface_stale = true;
    }
    if (b.surface_stale && b.have_window && b.running) {
      // Pencere tam bu anda yine gidiyor olabilir: tek dususte oyun kapanmaz, her
      // kare yeniden denenir. Kare hizi 60 iken ~5 sn; sonra pes edilir (SESLI).
      constexpr uint32_t kDeneme = 300;
      if (yuzey_yenile(b, fw, fh)) {
        if (b.surface_retries) BINFO("yuzey %u. denemede kuruldu (kare %u)", b.surface_retries + 1, b.frame);
        b.surface_stale = false;
        b.surface_retries = 0;
        b.ren.set_render_size(b.swap.extent().width, b.swap.extent().height);
      } else {
        b.have_window = false; // bu kare cizilmez
        if (b.surface_retries++ == 0) {
          blog(1, "UYARI yuzey/swapchain yeniden kurulamadi (kare %u, VkResult %d): sonraki karelerde yeniden denenecek", b.frame, (int)b.swap.last_failure());
          g_log.warnings++;
        } else if (b.surface_retries >= kDeneme) {
          BERR("yuzey %u denemede kurulamadi (VkResult %d): oyun kapaniyor", b.surface_retries, (int)b.swap.last_failure());
          b.running = false;
        }
        platform::thread_sleep_us(16000); // cizim yok, vsync de yok: bosa donme
      }
    }
    // --- PENCERE OLCUSU -> SWAPCHAIN, KAYITTAN ONCE --------------------------
    // Tam ekran / yeniden boyutlandirma BURADA yakalanir. Yalniz OUT_OF_DATE
    // beklemek tasinabilir degil: Wayland'de yuzey olcusunu uygulama surer ve
    // OUT_OF_DATE HIC gelmez — swapchain eski olcude kalir, kompozitor gerer
    // ("tam ekran olmuyor, icerik ayni oranda buyuyor"). Karar ve X11/Wayland
    // ayrimi: rhi/swapchain.hpp ResizeAction.
    bool resized = false;
    {
      const GpuScope gs; // swapchain olcu esitlemesi (surucu)
      resized = b.running && b.have_window && b.swap.sync_size(b.fb_w, b.fb_h);
    }
    if (resized) {
      b.ren.set_render_size(b.swap.extent().width, b.swap.extent().height);
      BINFO("swapchain %ux%u (%s)", b.swap.extent().width, b.swap.extent().height, b.swap.last_resize_reason());
      // Parlama (post) ic HDR hedefi KURULUMDA olculendi ve kare icinde
      // degismez (renderer.hpp post_width/post_height). Pencere buyurse sahne
      // o cozunurlukten olceklenir — sessiz kalmasin diye bir kez yazilir.
      const renderer::PostInfo pi = b.ren.post();
      if (pi.enabled && (pi.width != b.swap.extent().width || pi.height != b.swap.extent().height))
        BINFO("parlama ic hedefi %ux%u sabit: sahne bu cozunurlukten olceklenir (kurulumda belirlenir)", pi.width, pi.height);
    }
    b.in = b.host.input ? b.host.input(b.host.user) : nullptr;
    b.touch = b.host.touch ? b.host.touch(b.host.user) : nullptr;
    if (b.in) { std::memcpy(b.prev_keys, b.cur_keys, sizeof b.cur_keys); std::memcpy(b.cur_keys, b.in->key_down, sizeof b.cur_keys); }
    if (b.touch) b.stick.update(*b.touch, now);
    if (b.text_on) text_collect(b);
  } else if (b.embed) {
    // Girdi editorden: Oyun sekmesi odaktayken editorun penceresinin tuslari,
    // fare KARE pikselinde. Fare -> parmak 0 (masaustu host ile ayni kural).
    b.chan.read_input(b.embed_in);
    b.in = &b.embed_in;
    // Fare parmak 0 YALNIZ istenince (masaustu host ile ayni kural, desktop_host.cpp).
    b.touch = nullptr;
    if (b.embed_touch_on) {
      platform::TouchState &t = b.embed_touch;
      t.width = (float)b.fb_w; t.height = (float)b.fb_h;
      t.time_ns = now;
      const bool down = b.embed_in.mouse_down[0];
      if (down && !t.find(0)) t.begin(0, (float)b.embed_in.mouse_x, (float)b.embed_in.mouse_y);
      else if (down) t.move(0, (float)b.embed_in.mouse_x, (float)b.embed_in.mouse_y);
      else t.end(0);
      b.touch = &t;
      b.stick.update(*b.touch, now);
    }
    std::memcpy(b.prev_keys, b.cur_keys, sizeof b.cur_keys);
    std::memcpy(b.cur_keys, b.in->key_down, sizeof b.cur_keys);
  }
  if (b.dbg_touch_on) { b.touch = &b.dbg_touch; b.stick.update(b.dbg_touch, now); }
  b.key_inject_now = b.key_inject_pending;   // enjekte tus BU karede basili + yeni basildi sayilir
  b.key_inject_pending = -1;
  // --- yasam dongusu: arka plan -> ses durur, on plan -> surer -------------
  {
    bool p = false;
    if (b.app_pause_debug) p = b.app_pause_debug_on;
    else if (!b.headless && b.host.system) {
      const bridge::HostSystem *sy = b.host.system(b.host.user);
      p = sy->paused;
      b.low_memory = sy->low_memory;
    }
    if (p != b.app_paused) app_pause_transition(b, p);
    // Hata ayiklama hizli sarma (yalniz debug APK'da host doldurur): degisince
    // zaman olcegi olur ve BIR kez loglanir. 1..8 disi kirpilir.
    if (!b.headless && b.host.system) {
      const float hz = b.host.system(b.host.user)->debug_speed;
      if (hz > 0.0f && hz != b.debug_speed) {
        b.debug_speed = hz;
        const double k = hz < 1.0f ? 1.0 : (hz > 8.0f ? 8.0 : (double)hz);
        apply_time_scale(b, k);
        BINFO("HATA AYIKLAMA HIZI x%.1f (debug.tulpar.hiz; yalniz hata ayiklanabilir APK) — kare basina en cok %u sim adimi",
              k, b.fs.max_ticks_per_frame);
      }
    }
    // Guvenli alan: host pencere pikselinde verir, oyun mantiksal boyu
    // (teng_width/height) kullanir — swapchain olcusu pencereden farkliysa olcekle.
    int32_t s[4] = {0, 0, 0, 0};
    if (b.safe_debug[0] >= 0) {
      for (int k = 0; k < 4; k++) s[k] = b.safe_debug[k];
    } else if (!b.headless && b.host.system) {
      const bridge::HostSystem *sy = b.host.system(b.host.user);
      const uint32_t lw = b.swap.logical_extent().width, lh = b.swap.logical_extent().height;
      const float fx = sy->inset_w && lw ? (float)lw / (float)sy->inset_w : 1.0f;
      const float fy = sy->inset_h && lh ? (float)lh / (float)sy->inset_h : 1.0f;
      s[0] = (int32_t)(sy->inset_l * fx + 0.5f); s[2] = (int32_t)(sy->inset_r * fx + 0.5f);
      s[1] = (int32_t)(sy->inset_t * fy + 0.5f); s[3] = (int32_t)(sy->inset_b * fy + 0.5f);
    }
    if (s[0] != b.safe[0] || s[1] != b.safe[1] || s[2] != b.safe[2] || s[3] != b.safe[3]) {
      for (int k = 0; k < 4; k++) b.safe[k] = s[k];
      BINFO("guvenli alan: sol %d ust %d sag %d alt %d piksel (ekran %dx%d)", s[0], s[1], s[2], s[3], teng_width(), teng_height());
    }
  }
  // --- geri tusu: Android host'u sayar, masaustunde Esc -------------------
  b.back_edge = false;
  b.back_down = false;
  if (!b.headless && b.host.system) {
    const bridge::HostSystem *sy = b.host.system(b.host.user);
    b.back_edge = b.back_sample.sample(sy->back_presses);
    b.back_down = sy->back_down;
  } else if (b.in) {
    b.back_edge = b.cur_keys[256] && !b.prev_keys[256];
    b.back_down = b.cur_keys[256];
  }
  if (b.back_inject) { b.back_inject--; b.back_edge = true; }
  if (b.back_edge) {
    b.back_total++;
    // Oyun sormadi: Android'de sistem etkinligi kapatiyor (eski davranis). Bir
    // kez soylenir — "geri neden oyunu kapatti" sorusunun cevabi bu satir.
    if (!b.back_listen && b.host.back_to_game && !b.back_unheard_said) {
      b.back_unheard_said = true;
      BINFO("geri tusu basildi, oyun dinlemiyor (eng_back_pressed / tus \"ESC\" sorulmadi): sistem etkinligi kapatir");
    }
  }
  // Fareyle bakis: sag tus basiliyken yatay surukleme. Tus birakikken de konum
  // izlenir, yoksa basildigi karede "son konumdan buraya" sicrama bakis olurdu.
  b.mouse_look_dx = 0;
  if (b.in) {
    if (b.in->mouse_down[1] && b.look_prev_ok) b.mouse_look_dx = (float)(b.in->mouse_x - b.look_prev_x);
    b.look_prev_x = b.in->mouse_x;
    b.look_prev_ok = true;
  }
  BTRACE("kare %u basladi dt=%.4f pencere=%d dokunus=%u", b.frame, b.dt, (int)b.have_window, b.touch ? b.touch->count : 0u);
  return b.have_window ? 1 : 0;
}

// Betik VM'i Bridge'in DISINDA duruyor ve sebebi siralama: dil tarafi onu
// `teng_tulpar_init` icinde (bridge/tulpar_kopru.cpp), `teng_init`ten ONCE kuruyor — o anda Bridge
// (`g`) henuz YOK. Icinde saklansaydi kurulum sessizce kaybolurdu ve butun
// kancalar hic cozulmezdi (olculdu: ilk yazimda tam bu oldu).
static const TengScriptVm *g_svm = nullptr;
// g_svm teng_set_script_vm_v2 ile mi kuruldu: yalniz o zaman resolve/invoke
// alanlari VAR sayilir (eski setter'la gelen yapi 2 alanli olabilir).
static bool g_svm_v2 = false;

// --- Betik yasam dongusu ---------------------------------------------------
// Yol -> taban ad: "davranis/kovala.tpr" -> "kovala". Fonksiyon adlari bu
// tabandan turuyor (`kovala_baslat`, `kovala_guncelle`, ...). SOZLESME bu ve
// tek yerde duruyor; iki yerde olsaydi biri degisip oteki kalirdi.
static void script_base_name(const char *path, char *out, size_t cap) {
  out[0] = 0;
  if (!path || !*path) return;
  const char *b = path;
  for (const char *p = path; *p; p++)
    if (*p == '/' || *p == '\\') b = p + 1;
  size_t n = 0;
  while (b[n] && b[n] != '.' && n + 1 < cap) { out[n] = b[n]; n++; }
  out[n] = 0;
}
// "<taban>_<kanca>" kur. Tampon tasarsa bos doner (cagiran YOK sayar).
static bool script_fn_name(const char *base, const char *hook, char *out, size_t cap) {
  const int n = std::snprintf(out, cap, "%s_%s", base, hook);
  return n > 0 && (size_t)n < cap;
}
// Kanca turleri: ScriptHook::fn/arity dizini. Ad sirasi SOZLESME (kanca adi
// "<taban>_<ad>"); ekleme sona.
enum HookKind : int {
  kHookBaslat = 0,
  kHookGuncelle,
  kHookBitir,
  kHookCarpisma,
  kHookTetikGirdi,
  kHookTetikCikti,
  kHookBolgeGirdi,
  kHookBolgeCikti,
  kHookKinds
};
static const char *const kHookName[kHookKinds] = {"baslat", "guncelle", "bitir", "carpisma", "tetik_girdi", "tetik_cikti", "bolge_girdi", "bolge_cikti"};
static_assert(kHookKinds == (int)(sizeof(Bridge::ScriptHook::fn) / sizeof(void *)), "ScriptHook::fn kanca turu sayisi kadar");
static bool svm_fast(const TengScriptVm *vm) { return vm && g_svm_v2 && vm->resolve && vm->invoke; }
// Tek kanca turunu coz. Hizli yol: VM'in `resolve`u (isaretci + arite
// saklanir); eski yol: `has`. Arite 8'i asiyorsa kanca YOK sayilir ve bu
// HATA: dinamik cagrinin tavani 8 ve fazlasini gecirmek cagrilanin cop
// isaretci okumasi demek (eski yol da 8'de kesiyordu — sessizce).
static bool script_lookup(Bridge &b, Bridge::ScriptHook &h, int k) {
  h.fn[k] = nullptr;
  h.arity[k] = -1;
  const TengScriptVm *vm = g_svm;
  if (!vm) return false;
  char fn[160];
  if (!script_fn_name(h.base, kHookName[k], fn, sizeof fn)) return false;
  if (svm_fast(vm)) {
    int ar = -1;
    void *p = vm->resolve(fn, &ar);
    if (!p) return false;
    if (ar > 8) {
      BERR("betik kancasi %s %d parametreli: dinamik cagri tavani 8 — kanca YOK sayildi", fn, ar);
      return false;
    }
    h.fn[k] = p;
    h.arity[k] = (int8_t)ar;
    b.hook_fast++;
    return true;
  }
  if (!vm->has || vm->has(fn) == 0) return false;
  b.hook_slow++;
  return true;
}
// Kanca CAGRISI. Isaretci ve arite YEREL kopyaya alinir: kanca icinden havuz /
// tablo degisebilir (bound_unbind_fire ile ayni kural) ve `h` o anda baska bir
// seyi gosterebilir. Kurulu VM kancayi cozen VM degilse isaretci ona verilmez:
// ad yolu (eski davranis).
static bool hook_invoke_raw(const Bridge::ScriptHook &h, int k, const double *args, int argc);
static bool hook_invoke(const Bridge::ScriptHook &h, int k, const double *args, int argc) {
  const uint64_t a0 = AllocGate::thread_allocations();
  const bool r = hook_invoke_raw(h, k, args, argc);
  g_hook_allocs += AllocGate::thread_allocations() - a0;
  return r;
}
static bool hook_invoke_raw(const Bridge::ScriptHook &h, int k, const double *args, int argc) {
  const TengScriptVm *vm = g_svm;
  if (!vm) return false;
  void *fn = h.fn[k];
  const int ar = h.arity[k];
  if (fn && h.vm == vm && g_svm_v2 && vm->invoke) return vm->invoke(fn, ar, args, argc) != 0;
  if (!vm->call) return false;
  char name[160];
  if (!script_fn_name(h.base, kHookName[k], name, sizeof name)) return false; // ad once kurulur: cagri tabloyu degistirse de ad sabit
  return vm->call(name, args, argc) != 0;
}
static void script_call(Bridge &b, const Bridge::ScriptHook &h, int k, const double *args, int argc) {
  if (hook_invoke(h, k, args, argc)) b.script_calls++;
}
// Kancalari COZ: `h.base` dolu olmali. Donus: `_baslat` var mi (bool olarak
// saklanmiyor: yalniz bir kez, cozum aninda cagriliyor; isaretcisi fn[]'de).
// Sahne yuklemesi ve kodla baglama AYNI cozumu kullanir — iki kopya olsaydi
// biri yeni bir kanca alip oteki almazdi ve "sahnede calisiyor, kodda
// calismiyor" diye aranirdi. Sicak yukleme de buradan gecer (bosalt -> yukle):
// isaretciler surec boyunca sabit, yeniden cozum ayni sonucu verir.
static bool script_resolve(Bridge &b, Bridge::ScriptHook &h) {
  h.vm = g_svm;
  const bool baslat = script_lookup(b, h, kHookBaslat);
  h.guncelle = script_lookup(b, h, kHookGuncelle);
  h.bitir = script_lookup(b, h, kHookBitir);
  h.carpisma = script_lookup(b, h, kHookCarpisma);
  h.tetik_girdi = script_lookup(b, h, kHookTetikGirdi);
  h.tetik_cikti = script_lookup(b, h, kHookTetikCikti);
  h.bolge_girdi = script_lookup(b, h, kHookBolgeGirdi);
  h.bolge_cikti = script_lookup(b, h, kHookBolgeCikti);
  return baslat;
}
static int scene_idx_of_body(sim::BodyId b); // asagida; carpisma eslemesi icin
static int ent_id_of_body(sim::BodyId b);    // asagida; tetige giren KOPRU varligi

// --- Kodla baglanan betikler: dagitim --------------------------------------
// Sayac sahneninkinden AYRI: sahne sayaci her yuklemede sifirlaniyor, bunlar
// varligin omrune bagli ve sahne gecisini asiyor.
static void bound_call(Bridge &b, const Bridge::ScriptHook &h, int k, const double *args, int argc) {
  if (hook_invoke(h, k, args, argc)) b.bound_calls++;
}
// Baglantiyi COZ, sonra `_bitir(id)`. Sira bilerek boyle: kanca icinden ayni
// varliga `betik_kaldir` / `sil` gelirse baglanti coktan yok, ikinci bitir
// kosmaz. Varlik bitir boyunca CANLI (konum, hiz, ad sorgulanabilir).
static void bound_unbind_fire(Bridge &b, uint32_t slot, const char *why) {
  Ent &e = b.ents[slot];
  if (e.bound < 0) return;
  // KOPYA: bound_release havuz girdisini siliyor (ad + cozulmus isaretciler).
  const Bridge::ScriptHook h = b.bound[e.bound].h;
  const bool bitir = h.bitir;
  const int id = make_id(slot);
  const uint16_t gen = e.gen;
  bound_release(b, slot);
  BDBG("betik \"%s\" #%d'den cozuldu (%s)%s", h.base, id, why, bitir ? "" : " — _bitir yok");
  if (!bitir) return;
  e.bitir_running = true;
  const double a[1] = {(double)id};
  bound_call(b, h, kHookBitir, a, 1);
  // Kanca varligi silmis (ve yuva yeniden kullanilmis) olabilir: yalniz ayni
  // nesildeyse kilidi kaldir.
  if (b.ents[slot].gen == gen) b.ents[slot].bitir_running = false;
}
static int bound_slot_of_body(Bridge &b, sim::BodyId body); // asagida (govde eslemesi)
// Tek bir tetik olayini kodla baglanan betiklere dagit: once BOLGENIN betigi,
// sonra GIRENIN (sahne kancalariyla ayni sira). Girenin yuvasi bolge kancasindan
// SONRA aranir: bolge kancasi gireni silmis olabilir.
static void bound_fire_tetik(Bridge &b, const sim::SensorEvent &e) {
  const int zs = bound_slot_of_body(b, e.sensor);
  if (zs >= 0) {
    const Bridge::BoundScript &bs = b.bound[b.ents[zs].bound];
    if (!bs.defer && (e.enter ? bs.h.tetik_girdi : bs.h.tetik_cikti)) {
      const double a[3] = {(double)make_id((uint32_t)zs), (double)ent_id_of_body(e.other), (double)scene_idx_of_body(e.other)};
      bound_call(b, bs.h, e.enter ? kHookTetikGirdi : kHookTetikCikti, a, 3);
    }
  }
  const int os = bound_slot_of_body(b, e.other);
  if (os >= 0) {
    const Bridge::BoundScript &bs = b.bound[b.ents[os].bound];
    if (!bs.defer && (e.enter ? bs.h.bolge_girdi : bs.h.bolge_cikti)) {
      const double a[3] = {(double)make_id((uint32_t)os), (double)ent_id_of_body(e.sensor), (double)scene_idx_of_body(e.sensor)};
      bound_call(b, bs.h, e.enter ? kHookBolgeGirdi : kHookBolgeCikti, a, 3);
    }
  }
}
// Carpisma kancalari. Halkanin SIRASI belirlenimli DEGIL: Jolt temaslari is
// parcaciklarindan yaziyor (fetch_add), iki kosum ayni olaylari farkli sirada
// verebilir (Tuzaklar 8cc). Bu yuzden cagrilar once toplanir, (yuva, karsi
// govde, nokta, siddet) ile SIRALANIR, sonra yapilir. `olay` yine HALKA indisi:
// betik ayrintiyi `carpisma_nx(olay)` ile okur.
struct BoundHit {
  int32_t slot;
  uint32_t k;
  uint32_t other;
  float px, py, pz, speed;
};
static void bound_fire_carpisma(Bridge &b) {
  // Halka tavaninin (PhysicsConfig::max_contact_events, 256) 2 kati: olay
  // basina en cok iki taraf. Sabit dizi, kare ici ayirma yok.
  static BoundHit hits[2 * 256];
  constexpr uint32_t kCap = sizeof hits / sizeof hits[0];
  const uint32_t n = b.phys.contact_count();
  uint32_t m = 0, lost = 0;
  for (uint32_t k = 0; k < n; k++) {
    const sim::ContactEvent e = b.phys.contact(k);
    for (int side = 0; side < 2; side++) {
      const sim::BodyId me = side ? e.b : e.a, other = side ? e.a : e.b;
      const int s = bound_slot_of_body(b, me);
      if (s < 0 || b.bound[b.ents[s].bound].defer || !b.bound[b.ents[s].bound].h.carpisma) continue;
      if (m >= kCap) { lost++; continue; }
      hits[m++] = BoundHit{s, k, other.v, e.point.x, e.point.y, e.point.z, e.speed};
    }
  }
  if (lost) BERR("betik carpisma: %u kanca cagrisi tavani (%u) asti, DUSTU", lost, kCap);
  std::sort(hits, hits + m, [](const BoundHit &x, const BoundHit &y) {
    if (x.slot != y.slot) return x.slot < y.slot;
    if (x.other != y.other) return x.other < y.other;
    if (x.px != y.px) return x.px < y.px;
    if (x.py != y.py) return x.py < y.py;
    if (x.pz != y.pz) return x.pz < y.pz;
    if (x.speed != y.speed) return x.speed < y.speed;
    return x.k < y.k; // icerigi AYNI iki olay: hangisi once gelse betik ayni seyi gorur
  });
  for (uint32_t i = 0; i < m; i++) {
    const BoundHit &h = hits[i];
    // Onceki bir kanca bu varligi silmis / betigini degistirmis olabilir.
    const Ent &e = b.ents[h.slot];
    if (!e.alive || e.bound < 0) continue;
    const Bridge::BoundScript &bs = b.bound[e.bound];
    if (bs.defer || !bs.h.carpisma) continue;
    sim::BodyId other{};
    other.v = h.other;
    const double a[8] = {(double)make_id((uint32_t)h.slot), (double)ent_id_of_body(other), (double)h.k, h.px, h.py, h.pz, (double)h.speed,
                         (double)scene_idx_of_body(other)};
    bound_call(b, bs.h, kHookCarpisma, a, 8);
  }
}
// `guncelle`: YUVA sirasi. Dongu sirasinda silinen varlik atlanir, kurulan
// (ya da betigi degisen) varlik `defer` ile bir sonraki kareye kalir. Liste
// asamanin basinda kuruldu (bound_prepare); kanca icinden degisen her sey
// burada, cagri aninda dogrulanir — eski tam taramanin kosullarinin AYNISI.
static void bound_fire_guncelle(Bridge &b) {
  // Hizli yolun kosullari dongu DISINDA bir kez; cagri basina yalniz `g_svm`
  // yeniden okunur (kanca icinden VM degisirse hook_invoke'un ad yolu).
  const TengScriptVm *vm = g_svm;
  int (*const inv)(void *, int, const double *, int) = svm_fast(vm) ? vm->invoke : nullptr;
  for (uint32_t j = 0; j < b.bound_gunc_n; j++) {
    const uint32_t i = b.bound_gunc[j];
    const Ent &e = b.ents[i];
    if (!e.alive || e.bound < 0) continue;
    const Bridge::BoundScript &bs = b.bound[e.bound];
    if (bs.defer || !bs.h.guncelle) continue;
    const double a[2] = {(double)(int)(((uint32_t)e.gen << 16) | i), b.dt}; // make_id(i)
    void *fn = bs.h.fn[kHookGuncelle];
    if (inv && fn && bs.h.vm == vm && g_svm == vm) {
      if (inv(fn, bs.h.arity[kHookGuncelle], a, 2)) b.bound_calls++;
    } else {
      bound_call(b, bs.h, kHookGuncelle, a, 2);
    }
  }
}
// Kapanis: butun baglantilara `_bitir`, YUVA sirasiyla. Yeni baglanti
// reddedilir (closing): kapanista baslayan betigin bitir'i hic gelmezdi.
static void bound_fire_all_bitir(Bridge &b, const char *why) {
  b.closing = true;
  uint32_t n = 0;
  for (uint32_t i = 0; i < b.ent_high && b.bound_n; i++) {
    if (!b.ents[i].alive || b.ents[i].bound < 0) continue;
    bound_unbind_fire(b, i, why);
    n++;
  }
  if (n) BINFO("betik: kodla baglanan %u varlikta baglanti kapandi (%s)", n, why);
}

// `bitir`i butun kancali varliklara dagit, sonra tabloyu KAPAT.
// Kapatmak sart: bu fonksiyon iki yerden cagriliyor (bosaltma ve kapanis) ve
// ikisi ust uste gelebilir. Kapatilmasaydi ikinci cagri `bitir`i IKINCI KEZ
// calistirirdi — betik tarafinda "iki kez oldum" olarak gorunur ve sebebi
// motor icinde aranirdi.
static void script_fire_bitir(Bridge &b, const char *why) {
  if (!b.script_any) return;
  uint32_t n = 0;
  for (uint32_t i = 0; i < content::kSceneMaxEntities; i++) {
    if (!b.script[i].bitir) continue;
    const double a[1] = {(double)i};
    script_call(b, b.script[i], kHookBitir, a, 1);
    n++;
  }
  for (uint32_t i = 0; i < content::kSceneMaxEntities; i++) b.script[i] = Bridge::ScriptHook{};
  b.scene_gunc_n = 0;
  b.script_any = false;
  b.script_carpisma_any = false;
  b.script_tetik_any = false;
  if (n) BINFO("betik: %u varlikta `bitir` calisti (%s)", n, why);
}

// Tek bir carpisma olayini tek bir betige ilet.
// Imza: <taban>_carpisma(id, diger, olay, x, y, z, hiz) — 7 arguman.
// `diger` = karsi tarafin sahne indisi, kopru varligi ya da sahne disi govde
// ise -1. Yuzey normali BILEREK yok: 7 + 3 = 10 ve dinamik cagrinin tavani 8.
// Yerine halka indisi (`olay`) gidiyor; betik ayrintiyi ayni kare icinde
// `eng_carpisma_nx(olay)` ... ile okur — halka bir SONRAKI karenin sim
// adimlarina kadar duruyor (bkz. teng_frame_end'deki temizleme notu).
static void script_fire_carpisma(Bridge &b, int me, int other, uint32_t ev, const sim::ContactEvent &e) {
  const double a[7] = {(double)me, (double)other, (double)ev, e.point.x, e.point.y, e.point.z, (double)e.speed};
  script_call(b, b.script[me], kHookCarpisma, a, 7);
}

// Kinematik hedefleri bu karenin kalan `left` adimina esit dagit: her adimda
// govdeyi kalan yolun 1/left'ine goturen hiz (MoveKinematic). Son adim tam
// hedefe varir. Hedef gelmeyen ilk adimda hiz sifirlanir (durur).
// Tek biriktirici: bu karenin tik sayisi (karede bir kez hesaplanir, sonra ayni deger).
static uint32_t sim_fixed_ticks(Bridge &b) {
  if (b.sim_n_ready) return b.sim_n;
  b.sim_n_ready = true;
  if (b.fs.pending_steps > 0) { // editor "bir kare ilerle": duraklatmayi deler, tek tik
    b.fs.pending_steps--;
    b.clock.ticks++;
    b.sim_n = 1;
  } else {
    const uint32_t d0 = b.clock.drop_frames;
    b.sim_n = b.clock.advance((double)b.dt, b.scale_d, b.fs.paused);
    if (b.clock.drop_frames != d0)
      BDBG("kare %u: tek biriktirici tavani %u, tik atildi (toplam %llu, dt %.3f)", b.frame, b.clock.frame_cap(b.scale_d),
           (unsigned long long)b.clock.dropped, b.dt);
  }
  return b.sim_n;
}

static void kinematic_tick(Bridge &b, uint32_t left) {
  for (uint32_t i = 0; i < b.ent_high; i++) {
    Ent &e = b.ents[i];
    if (!e.alive || !e.kinematic || !e.body.valid()) continue;
    if (e.kin_pending) {
      const Vec3 p = b.phys.position(e.body);
      const Vec3 to = p + (e.kin_target - p) * (1.0f / (float)left);
      b.phys.move_kinematic(e.body, to, yaw_quat(e.yaw_deg), b.fs.step_s);
      e.kin_moving = true;
    } else if (e.kin_moving) {
      b.phys.set_linear_velocity(e.body, {0, 0, 0});
      e.kin_moving = false;
    }
  }
}

void teng_frame_end(void) {
  if (!ready("teng_frame_end")) return;
  Bridge &b = *g;
  const AllocScope alloc_scope;
  g_log.last_call = "teng_frame_end";
  if (!b.in_frame) BERR("teng_frame_end: teng_frame_begin cagrilmadan (kare %u)", b.frame);
  b.in_frame = false;
  {
    ENGINE_ZONE("sim");
    uint32_t ticks = 0;
    if (b.sim_fixed && !b.phys_manual) {
      ticks = sim_fixed_ticks(b); // tek biriktirici: oyunun kostugu tik sayisi kadar
      b.fs.tick += ticks;
    } else if (!b.phys_manual) {
      ticks = b.fs.advance(b.dt); // duraklatma / zaman olcegi burada (sim::FixedStep)
    } else if (!b.fs.paused) {    // elle kip: kuyruk (duraklatma kuyrugu DONDURUR, atmaz)
      ticks = b.phys_manual_queue;
      b.phys_manual_queue = 0;
      b.fs.tick += ticks;
      b.phys_manual_steps += ticks;
    }
    if (b.fs.paused && !ticks) b.phys_paused_frames++;
    // Carpisma halkasi ADIMLARDAN HEMEN ONCE temizlenir, kare basinda DEGIL.
    // Sira onemli ve bir kez yanlis kuruldu: fizik `teng_frame_end` icinde
    // adimlaniyor, yani olaylar ONCEKI karenin sonunda olusuyor; kare basinda
    // temizlemek onlari oyun okumadan siliyordu (olculdu: Tulpar tarafi
    // "0 carpisma" goruyordu, C++ kapisi ise olaylari goruyordu — ayni kodun
    // iki ucu farkli cevap veriyordu).
    // Buradaki temizlik, olaylarin "son adimda olusanlar" olmasini saglar ve
    // oyun onlari SONRAKI kare boyunca istedigi anda okuyabilir.
    b.phys.clear_contacts();
    // A8c: sahne animatorlerinin TUSLU tetikleri (`param selam tetik tus E`): bu karede basilan tus tetigi verir — betik gerekmez.
    // Ayni ad kumesi teng_key_pressed ile (key_code). Kare basina bir kez, adimlardan once (tetik ilk adimda tuketilir).
    if (b.scene_ok && (b.in || b.key_inject_now >= 0) && b.srt.animators().keyed())
      b.srt.animators().keys([](void *u, const char *ad) {
        const Bridge &bb = *static_cast<const Bridge *>(u);
        const int c = key_code(ad);
        return c >= 0 && (c == bb.key_inject_now || (bb.in && bb.cur_keys[c] && !bb.prev_keys[c]));
      }, &b);
    for (uint32_t t = 0; t < ticks; t++) {
      if (b.kin_count) kinematic_tick(b, ticks - t);
      b.phys.step(b.fs.step_s, 1);
      // Sahne parcacik yayicilari SIM ADIMIYLA (sabit adim, kare dt'si degil):
      // ayni sahne + ayni tick sayisi her cihazda ayni parcacik dizisi.
      // Geri bildirim #3: kopru bunu HIC cagirmiyordu -- `.sahne`deki yayicilar
      // derlenmis oyunda hic dogmuyordu (editorde doguyordu).
      if (b.scene_ok) b.srt.update(b.fs.step_s, &b.phys);
      b.tick++;
    }
    if (b.kin_count && ticks)
      for (uint32_t i = 0; i < b.ent_high; i++) b.ents[i].kin_pending = false; // hedefe varildi (son adim tam hedefe)
    if (ticks == b.fs.max_ticks_per_frame) BDBG("kare %u: sim %u tick ile kirpildi (dt %.3f)", b.frame, ticks, b.dt);
  }
  {
    // TETIK olaylari her kare SIRALANIR — kanca olsun olmasin, cunku
    // eng_trigger_* sorgulari da buradan okur. Jolt geri cagrimlari is
    // parcaciklarindan BELIRSIZ sirada gelir; (adim, sensor, diger, cikis-once)
    // ile siralanmis tampon, ayni sahnenin her kosumda ayni sirayi gormesini
    // sagliyor. Ayni adimda bir cift hem girip hem cikamaz; adimlar arasi sira
    // kronolojik kalir.
    uint32_t n = b.phys.sensor_event_count();
    if (n > Bridge::kMaxTrigger) n = Bridge::kMaxTrigger; // halka ayni boyda kuruldu; buraya gelmez
    for (uint32_t k = 0; k < n; k++) b.tetik[k] = b.phys.sensor_event(k);
    std::sort(b.tetik, b.tetik + n, [](const sim::SensorEvent &x, const sim::SensorEvent &y) {
      if (x.step != y.step) return x.step < y.step;
      if (x.sensor.v != y.sensor.v) return x.sensor.v < y.sensor.v;
      if (x.other.v != y.other.v) return x.other.v < y.other.v;
      return (int)x.enter < (int)y.enter;
    });
    b.tetik_n = n;
    if (b.phys.sensor_overflow() && b.frame != b.trigger_warn_frame) {
      b.trigger_warn_frame = b.frame;
      BERR("tetik: %u olay DUSTU (halka %u yuva) — ayni karede cok fazla giris/cikis", b.phys.sensor_overflow(), Bridge::kMaxTrigger);
    }
  }
  // Kanca asamalari: tetik -> carpisma -> guncelle. Her asamada ONCE sahne
  // kancalari (degismedi), SONRA kodla baglanan betikler. Bu surede kurulan
  // baglanti `defer` ile isaretlenir ve o karenin kalanini gormez.
  bound_prepare(b);
  b.script_dispatching = true;
  const bool kanca_var = b.script_any || b.bound_n;
  const uint64_t kanca_t0 = kanca_var ? platform::now_ns() : 0;
  const uint64_t kanca_c0 = (uint64_t)b.script_calls + b.bound_calls;
  const bool sahne_tetik = b.script_tetik_any && b.scene_ok;
  if (sahne_tetik || b.bound_tetik_any) {
    // Kancalar: carpismadan ve guncelle'den ONCE (olay bu karenin adimlarinda).
    ENGINE_ZONE("betik");
    for (uint32_t k = 0; k < b.tetik_n; k++) {
      const sim::SensorEvent &e = b.tetik[k];
      if (sahne_tetik) {
        const int bolge = scene_idx_of_body(e.sensor), diger = scene_idx_of_body(e.other);
        // Bolgenin betigi: <ad>_tetik_girdi(id, diger, kopru). `diger` sahne
        // indisi ya da -1; `kopru` koprunun urettigi varligin id'si ya da 0 —
        // oyuncu cogu oyunda sahnede degil, kodla uretiliyor.
        if (bolge >= 0 && (e.enter ? b.script[bolge].tetik_girdi : b.script[bolge].tetik_cikti)) {
          const double a[3] = {(double)bolge, (double)diger, (double)ent_id_of_body(e.other)};
          script_call(b, b.script[bolge], e.enter ? kHookTetikGirdi : kHookTetikCikti, a, 3);
        }
        // Girenin betigi: <ad>_bolge_girdi(id, bolge).
        if (diger >= 0 && bolge >= 0 && (e.enter ? b.script[diger].bolge_girdi : b.script[diger].bolge_cikti)) {
          const double a[2] = {(double)diger, (double)bolge};
          script_call(b, b.script[diger], e.enter ? kHookBolgeGirdi : kHookBolgeCikti, a, 2);
        }
      }
      // Kodla baglanan: kodla uretilen tetigin betigi + tetige giren kopru
      // varliginin betigi. Bolge sahneden ya da koddan olabilir.
      if (b.bound_tetik_any) bound_fire_tetik(b, e);
    }
  }
  if (b.script_carpisma_any && b.scene_ok) {
    // Carpisma kancasi `guncelle`den ONCE: olay bu karenin sim adimlarinda
    // olustu, betik ayni karenin `guncelle`sinde ona gore davranabilsin.
    // Halka su anda DOLU — adimlardan hemen once temizlendi, adimlar doldurdu.
    //
    // Maliyet: olay basina iki `scene_idx_of_body` ve her biri sahne
    // varliklarini tariyor. Tavanlar 256 olay ve 256 varlik, yani en kotu
    // 131 072 uint32 karsilastirmasi — fizik adiminin yaninda olculemez, ama
    // bayrak kapaliyken bu dongunun kendisi de kosmuyor.
    //
    // Ayni cift bir karede BIRDEN COK olay uretebilir (temas noktasi basina,
    // sim adimi basina) ve kanca her olay icin cagrilir. Motor tekillestirmez:
    // "uc noktadan carpti" ile "uc kez carpti" farkini yalniz oyun bilir.
    ENGINE_ZONE("betik");
    const uint32_t n = b.phys.contact_count();
    for (uint32_t k = 0; k < n; k++) {
      const sim::ContactEvent e = b.phys.contact(k);
      const int ia = scene_idx_of_body(e.a), ib = scene_idx_of_body(e.b);
      // Iki taraf da betikliyse IKISI de haber alir: bir olay, iki cagri.
      if (ia >= 0 && b.script[ia].carpisma) script_fire_carpisma(b, ia, ib, k, e);
      if (ib >= 0 && b.script[ib].carpisma) script_fire_carpisma(b, ib, ia, k, e);
    }
  }
  if (b.bound_carpisma_any) {
    // Kodla baglananlar: SIRALI ayri dongu (halka sirasi belirlenimli degil).
    ENGINE_ZONE("betik");
    bound_fire_carpisma(b);
  }
  if (b.script_any && b.scene_ok) {
    // `guncelle` SIM ADIMLARINDAN SONRA: betigin okudugu konum ve hiz, o
    // karenin fizik sonucu olsun. Once cagirmak betige BIR KARE ESKI durumu
    // gosterirdi ve "kovalama neden geriden geliyor" diye aranirdi.
    // Liste yuklemede kuruldu (sahne sirasi); kanca icinden bosaltma ya da
    // yeniden yukleme olursa her girdi yine dogrulanir.
    ENGINE_ZONE("betik");
    const content::SceneBlobView &v = b.srt.view();
    for (uint32_t j = 0; j < b.scene_gunc_n && b.scene_ok; j++) {
      const uint32_t i = b.scene_gunc[j];
      if (i >= v.h->entity_count || !b.script[i].guncelle) continue;
      const double a[2] = {(double)i, b.dt};
      script_call(b, b.script[i], kHookGuncelle, a, 2);
    }
  }
  if (b.bound_guncelle_any) {
    ENGINE_ZONE("betik");
    bound_fire_guncelle(b);
  }
  b.script_dispatching = false;
  if (kanca_var) {
    b.hook_ns += platform::now_ns() - kanca_t0;
    b.hook_frames++;
    // script_calls sahne yuklemesinde sifirlanir: kanca icinden yeniden yukleme
    // sayaci geri sarabilir, o kare olcuye girmez (negatif fark).
    const uint64_t c1 = (uint64_t)b.script_calls + b.bound_calls;
    if (c1 >= kanca_c0) b.hook_timed_calls += c1 - kanca_c0;
  }
  if (b.bound_deferred) {
    for (uint32_t k = 0; k < kMaxBoundScripts; k++) b.bound[k].defer = false;
    b.bound_deferred = false;
  }
  {
    // Animasyon zamani kare basina BIR kez ilerler — cizim yapilmasa da (arka
    // planda gecen kareler animasyonu duraklatmasin, sim ile ayni kural).
    ENGINE_ZONE("anim");
    for (uint32_t i = 0; i < b.ent_high; i++) {
      Ent &e = b.ents[i];
      if (!e.alive || e.kind != Kind::Model) continue;
      if (e.animator >= 0 && e.asset >= 0 && (uint32_t)e.asset < b.model_count) {      // A3: animator klip/gecis alanlarini ezer
        const content::Model &am = b.models[e.asset];
        float dur[64] = {};
        const uint32_t nc = am.clip_count < 64 ? am.clip_count : 64;
        for (uint32_t c = 0; c < nc; c++) dur[c] = am.clips[c].duration;
        Bridge::AnimRtSlot &rs = b.anim_rts[e.animator];
        if (rs.used && rs.def >= 0) {
          const sim::AnimatorDef &ad = b.anim_defs[rs.def].def;
          const bool kok = ad.states[rs.rt.cur].root_motion && !e.dynamic;   // A4: dinamik govdede kok hareketi YOK (fizik sahibi)
          sim::AnimatorPose once, sonra;
          if (kok) sim::animator_pose(ad, rs.rt, dur, nc, &once);
          sim::animator_update(ad, &rs.rt, b.dt, dur, nc);
          if (kok) {
            sim::animator_pose(ad, rs.rt, dur, nc, &sonra);
            // Girdi basina klibin KENDI ilerlemesi (donguyu saran adimda sondan basa ek): agirlikli toplam = yerel yatay hareket.
            // Sahne varliklariyla AYNI islev (content::animator_root_delta).
            float kd[2];
            content::animator_root_delta(am, once, sonra, b.pose_scratch, kd);
            const float dx = kd[0], dz = kd[1];
            if (dx != 0.0f || dz != 0.0f) {
              const float yr = e.yaw_deg * kBridgePi / 180.0f, cy = std::cos(yr), sy = std::sin(yr);
              const float wx = (dx * cy + dz * sy) * e.scale, wz = (-dx * sy + dz * cy) * e.scale;   // yaw: +Y etrafinda
              teng_set_pos(make_id(i), e.pos.x + wx, e.pos.y, e.pos.z + wz);
            }
          }
        }
        continue;
      }
      if (e.anim_clip < 0) continue;
      if (e.asset < 0 || (uint32_t)e.asset >= b.model_count) continue;
      const content::Model &mdl = b.models[e.asset];
      if ((uint32_t)e.anim_clip >= mdl.clip_count) continue;
      const float dur = mdl.clips[e.anim_clip].duration;
      e.anim_time += b.dt * e.anim_speed;
      if (dur <= 0) { e.anim_time = 0; continue; }
      if (e.anim_loop) {
        while (e.anim_time >= dur) e.anim_time -= dur;
        while (e.anim_time < 0) e.anim_time += dur;
      } else if (e.anim_time > dur) e.anim_time = dur;
      else if (e.anim_time < 0) e.anim_time = 0;
      if (e.anim_prev_clip >= 0) {                       // A2: onceki klip de ilerler; sure dolunca gecis biter
        if ((uint32_t)e.anim_prev_clip >= mdl.clip_count) { e.anim_prev_clip = -1; continue; }
        const float pd = mdl.clips[e.anim_prev_clip].duration;
        e.anim_prev_time += b.dt * e.anim_prev_speed;
        if (pd <= 0) e.anim_prev_time = 0;
        else if (e.anim_prev_loop) { while (e.anim_prev_time >= pd) e.anim_prev_time -= pd; while (e.anim_prev_time < 0) e.anim_prev_time += pd; }
        else if (e.anim_prev_time > pd) e.anim_prev_time = pd;
        else if (e.anim_prev_time < 0) e.anim_prev_time = 0;
        e.anim_fade += b.dt;
        if (e.anim_fade >= e.anim_fade_dur) e.anim_prev_clip = -1;
      }
    }
  }
  if (b.have_window) {
    ENGINE_ZONE("render");
    render_frame();
    // Gomulu: kare kanala. Okunan pikseller offscreen'in (sRGB kodlu RGBA8,
    // ekrandaki gibi); editor bayti bayt gosterir. Basarisiz kare YAZILMAZ —
    // editor bir onceki kareyi gostermeye devam eder, hata logda.
    if (b.embed && b.ores.ok && b.ores.pixels) {
      std::memcpy(b.chan.frame_slot(), b.ores.pixels, (size_t)b.oc.width * b.oc.height * 4u);
      b.chan.publish(b.frame);
      b.embed_published++;
    }
  } else { b.hud_n = 0; b.hud_text_n = 0; }
  for (uint32_t k = 0; k < b.alloc_kontrol; k++) { void *p = ::operator new(64); ::operator delete(p); } // pozitif kontrol (motor sayilir)
  b.prof.end_frame();
  b.frame++;
  g_log.frame = b.frame;
  {
    rhi::VkObjCounts now{};
    {
      const GpuScope gs;
      rhi::vk_counters_read(b.dev.handle(), &now);
    }
    const rhi::VkObjCounts d = rhi::vk_obj_counts_diff(now, b.vk_prev);
    b.vk_prev = now;
    if (b.frame > 5) {
      if (d.total_created() > b.vk_frame_max) b.vk_frame_max = d.total_created();
      for (uint32_t k = 0; k < rhi::kVkObjCount; k++) {
        b.vk_steady.created[k] += d.created[k];
        b.vk_steady.released[k] += d.released[k];
      }
    }
  }
  {
    const renderer::GeomDensity &g = b.ren.stats().geom;
    if (g.draws) {
      const float t = g.tri_per_px();
      b.geom_frames++;
      b.geom_tpp_sum += t;
      if (t > b.geom_tpp_max) b.geom_tpp_max = t;
      if (g.micro > b.geom_micro_max) b.geom_micro_max = g.micro;
      if (g.micro) b.geom_micro_frames++;
      if (g.tris > b.geom_tris_max) b.geom_tris_max = g.tris;
    }
  }
  // Sahne dosyasi izleyicisi: kare CIZILDIKTEN sonra (sahne kaynaklari kare
  // ortasinda degismesin).
  scene_watch_tick();
  if (b.frame % 120 == 0) {
    static uint64_t scratch[1200]; // profiler sozlesmesi: kare kapasitesinin 2 KATI (ilk yari ornek, ikinci yari siralama)
    const FrameStats st = b.prof.frame_stats(Span<uint64_t>(scratch, 1200), 120);
    b.fps = st.p50_ns > 0 ? (float)(1e9 / (double)st.p50_ns) : 0.0f;
    BDBG("kare %u | p50 %.2f ms p99 %.2f ms | cizim %u | isik %u | varlik %u | govde %u | tick %u", b.frame, st.p50_ns / 1e6, st.p99_ns / 1e6,
         b.ren.stats().draws, b.last_lights, b.ent_alive, b.phys.stats().bodies, b.tick);
  }
  if (b.headless && !b.embed && b.frame >= b.headless_frames) {
    b.running = false;
    BINFO("headless: %u kare tamamlandi", b.frame);
    if (b.out_ppm[0]) {
      if (rhi::write_ppm(b.out_ppm, b.ores.pixels, b.oc.width, b.oc.height)) BINFO("goruntu yazildi: %s", b.out_ppm);
      else BERR("goruntu yazilamadi: %s", b.out_ppm);
    }
  }
}

void teng_shutdown(void) {
  CALL("teng_shutdown");
  net_kapanis(); // ag motor kurulmadan da acik olabilir: once, kosulsuz (KOPRU §11)
  http_kapanis();
  ls_kapanis();
  if (!g) return;
  Bridge &b = *g;
  // Kurulmamis motor: yapilacak bir sey YOK — dusen bir teng_init kendi
  // aldiklarini init_geri_al ile zaten birakti (Tuzaklar 8cq), yani burada
  // toplanacak yarim kurulum kalmaz.
  if (!b.inited) { BDBG("shutdown: kurulmamis motor, atlandi"); return; }
  // Betiklere `bitir`, YIKIM SIRASINDAN once: is sistemi, fizik ve cihaz hala
  // ayakta, yani kanca icinden motoru cagirmak guvenli. Asagi alinsaydi
  // (jobs.shutdown()'dan sonra) kanca icindeki bir sorgu cop okurdu.
  // `teng_scene_unload` buradan CAGRILMIYOR — kapanis sahneyi kendi
  // sirasiyla (b.srt.despawn) bosaltiyor, iki yol da ayni tabloyu kapatiyor.
  if (b.scene_ok) script_fire_bitir(b, "kapanis");
  // Kodla baglanan betikler de ayni gerekceyle burada (yuva sirasiyla): bitir
  // icinden konum/govde sorgusu hala gecerli.
  bound_fire_all_bitir(b, "kapanis");
  if (b.hook_fast || b.hook_slow)
    BINFO("kapanis (betik cozumu): %u kanca isaretciyle (hizli yol), %u kanca adla (eski yol)", b.hook_fast, b.hook_slow);
  if (b.bmap_audit || b.bmap_miss_set)
    BINFO("kapanis (govde eslemesi): %u sorgu denetlendi, %u uyusmazlik, %u tablo disi indeks", b.bmap_checks, b.bmap_mismatch, b.bmap_miss_set);
  if (b.hook_timed_calls)
    BINFO("kapanis (betik dagitimi): kare icinde %llu kanca cagrisi, %.2f ms, cagri basina %.1f ns (kanca govdeleri dahil); "
          "asama %llu kare, kare basina %.2f us",
          (unsigned long long)b.hook_timed_calls, b.hook_ns / 1e6, (double)b.hook_ns / (double)b.hook_timed_calls,
          (unsigned long long)b.hook_frames, b.hook_frames ? (double)b.hook_ns / 1e3 / (double)b.hook_frames : 0.0);
  if (b.app_pauses || b.low_memory)
    BINFO("kapanis (yasam dongusu): %u kez arka plan, ses %u kez durduruldu, dusuk bellek uyarisi %u", b.app_pauses, b.audio_auto_pauses,
          b.low_memory);
  if (b.back_total || b.back_listen)
    BINFO("kapanis (geri tusu): %u basis, oyuna bagli %s", b.back_total, b.back_listen ? "evet" : "hayir (sistem kapatir)");
  if (b.bound_attaches || b.bound_rejected)
    BINFO("kapanis (betik baglama): %u baglama, %u reddedilen, %u kanca cagrisi, en cok %u bagli varlik (tavan %u)", b.bound_attaches,
          b.bound_rejected, b.bound_calls, b.bound_peak, kMaxBoundScripts);
  static uint64_t scratch[1200]; // profiler sozlesmesi: kare kapasitesinin 2 KATI (ilk yari ornek, ikinci yari siralama)
  const FrameStats st = b.prof.frame_stats(Span<uint64_t>(scratch, 1200), 0);
  BINFO("kapanis: %u kare, %.1f s, p50 %.2f ms p99 %.2f ms, varlik %u (en yuksek yuva %u), govde %u, model %u, hata %u, uyari %u",
        b.frame, b.time_s, st.p50_ns / 1e6, st.p99_ns / 1e6, b.ent_alive, b.ent_high, b.phys.stats().bodies, b.model_count,
        g_log.errors - b.oturum_hata0, g_log.warnings - b.oturum_uyari0);
  rapor_kapanis(g_log.errors - b.oturum_hata0);
  {
    const renderer::RendererStats rs = b.ren.stats();
    BINFO("kapanis (kaynak havuzu): model %u/%u, mesh %u/%u, doku %u/%u, malzeme %u", b.model_count, kMaxModels, rs.meshes,
          kRenderMaxMeshes, rs.textures, kRenderMaxTextures, rs.materials);
    BINFO("kapanis (geometri, CPU tahmini): %llu karede ortalama %.4f ucgen/px (en cok %.4f), kare basina en cok %llu ucgen; "
          "mikro ucgenli cizim (>1 ucgen/px) en cok %u/kare, %u karede >0",
          (unsigned long long)b.geom_frames, b.geom_frames ? b.geom_tpp_sum / (double)b.geom_frames : 0.0, (double)b.geom_tpp_max,
          (unsigned long long)b.geom_tris_max, b.geom_micro_max, b.geom_micro_frames);
    // Model basina bedel (M4): yuva dizisi her yuva icin sabit (Bridge icinde, kullanilsin
    // kullanilmasin), arena payi yuklenen dosyaya gore (ortalama). GPU bellegi ayri (mesh/doku).
    const uint32_t yuva_b = (uint32_t)(sizeof(content::Model) + sizeof(content::UploadedModel));
    BINFO("kapanis (model bedeli): yuva %u B x %u = %u KB sabit, arena %llu KB toplam (model basina ~%llu KB), tavan reddi %u; "
          "yukleme arenasinda birakilan %llu KB (piksel/vertex/ham iz; arena tepesi %llu KB), sigmayan %u",
          yuva_b, kMaxModels, (unsigned)((uint64_t)yuva_b * kMaxModels / 1024), (unsigned long long)(b.model_arena_bytes / 1024),
          (unsigned long long)(b.model_count ? b.model_arena_bytes / 1024 / b.model_count : 0), b.model_rejected,
          (unsigned long long)(b.model_tmp_bytes / 1024), (unsigned long long)(b.model_tmp.stats().peak / 1024), b.model_tmp_fallback);
  }
  if (b.phys_resets) BINFO("kapanis (fizik): %u sifirlama (teng_physics_reset)", b.phys_resets);
  if (b.sweep_calls) BINFO("kapanis (sorgu): %llu supurme (kure/kutu), %llu isabet", (unsigned long long)b.sweep_calls, (unsigned long long)b.sweep_hits);
  if (b.clock.ticks || b.clock.dropped)
    BINFO("kapanis (tek biriktirici): %llu tik, %llu atilan (%u karede tavan; teng_sim_fixed)", (unsigned long long)b.clock.ticks,
          (unsigned long long)b.clock.dropped, b.clock.drop_frames);
  if (b.phys_manual_steps || b.phys_manual_clipped)
    BINFO("kapanis (fizik): elle kipte %u adim, %u kirpildi (teng_physics_steps)", b.phys_manual_steps, b.phys_manual_clipped);
  if (b.phys_pauses || b.fs.time_scale != 1.0f)
    BINFO("kapanis (fizik): %u duraklatma, %u kare durakli (sim adimi atilmadi), zaman olcegi %.2f, %u sim adimi", b.phys_pauses,
          b.phys_paused_frames, (double)b.fs.time_scale, b.tick);
  if (b.teleports_inplace || b.teleports_rebuilt)
    BINFO("kapanis (isinlama): %llu yerinde (sabit/kinematik, govde KURULMADI), %llu yeniden kurma (dinamik)",
          (unsigned long long)b.teleports_inplace, (unsigned long long)b.teleports_rebuilt);
  alloc_frame_close(b);
  if (!b.alloc_on)
    BINFO("kapanis (kare ici ayirma): OLCULMEDI — operator new sayaci bu ikiliye bagli degil (core/memory/alloc_gate_override.cpp)");
  else if (b.frame > 6)
    // tum kare = oyun kodu + kare ici eng_* cagrilari (sahne/model/ses yukleme burada gorunur).
    BINFO("kapanis (kare ici ayirma, kare 6..%u): motor %llu (en cok %llu/kare, %u karede >0), betik kancasi %llu, GPU/surucu %llu (en cok %llu/kare), tum kare %llu (%u karede >0, en cok %llu k%u)",
          b.frame, (unsigned long long)b.alloc_motor_sum, (unsigned long long)b.alloc_motor_max, b.alloc_motor_frames,
          (unsigned long long)b.alloc_hook_sum, (unsigned long long)b.alloc_gpu_sum, (unsigned long long)b.alloc_gpu_max,
          (unsigned long long)b.alloc_all_sum, b.alloc_all_frames, (unsigned long long)b.alloc_all_max, b.alloc_all_max_frame);
  if (b.fsb_frames || b.dim_frames_compose || b.dim_frames_quad)
    BINFO("kapanis (arayuz katmani): %u karede tam ekran YARI SAYDAM katman (en cok %u/kare); sahne karartma %u kare compose'da (bedava), %u kare yedek dortgenle",
          b.fsb_frames, b.fsb_max, b.dim_frames_compose, b.dim_frames_quad);
  if (b.font_ok && font_missing(b))
    BINFO("kapanis (font): %u kod noktasi fontta yoktu ve '?' cizildi (ilki U+%04X)", font_missing(b), font_first_missing(b));
  if (b.font_sdf_ok) BINFO("kapanis (font SDF): %llu buyuk metin SDF'le cizildi (atlas %.1f ms)", (unsigned long long)b.sdf_text_draws, b.sdf_build_ms);
  BINFO("kapanis (ek): sahne yukleme %u, ses %s (%u cal, %u klip, %u yok sayilan cagri)", b.scene_loads,
        b.audio_ok ? b.audio_desc : "KAPALI", b.audio_plays, b.clip_count, b.audio_off_reports);
  if (b.audio_plays_3d) {
    const audio::MixerStats ms = b.mixer.stats();
    BINFO("kapanis (3B ses): %u cal (%s), dinleyici %s, HRIR degisimi %llu blok", b.audio_plays_3d,
          b.a3_hrtf ? "HRTF" : "panlama", b.listener_manual ? "elle" : "kamera", (unsigned long long)ms.hrtf_switches);
  }
  if (b.scene_loads)
    BINFO("kapanis (sahne malzemesi): %u kuruldu, %u yeniden kullanildi (havuz sahneler arasi kalici, Tuzaklar 8dc)", b.scene_mats_created,
          b.scene_mats_reused);
  if (b.image_count || b.image_rejected) { // eskiden yalniz ilk satiri koruyordu (girinti yaniltici): resimsiz oyun da ikinciyi basardi
    BINFO("kapanis (resim): 9 dilim %llu cagri, atlas hucresi %llu cagri, donmus %llu, aynali %llu cizim",
          (unsigned long long)b.image_nine_calls, (unsigned long long)b.image_cell_calls, (unsigned long long)b.image_rot_draws,
          (unsigned long long)b.image_flip_draws);
    BINFO("kapanis (resim): %u/%u resim, %llu cizim (%llu opak yoldan), tavan reddi %u", b.image_count, kMaxImages,
          (unsigned long long)b.image_draws, (unsigned long long)b.image_opaque_draws, b.image_rejected);
  }
  if (b.music[0].buf || b.music[1].buf)
    BINFO("kapanis (muzik yuvasi): %u yuva x %u s (%u MB %s), yukleme %u/%u, uzun red %u/%u, bekleme %u/%u (zaman asimi %u)",
          b.music_slots, b.music_slot_sec,
          (unsigned)((uint64_t)b.music[0].cap_frames * b.music[0].channels * (b.music[0].fmt == audio::SampleFormat::S16 ? 2 : 4) *
                         b.music_slots >> 20),
          b.music[0].fmt == audio::SampleFormat::S16 ? "s16" : "f32", b.music[0].loads,
          b.music[1].loads, b.music[0].rejects, b.music[1].rejects, b.music[0].waits, b.music[1].waits,
          b.music[0].wait_timeouts + b.music[1].wait_timeouts);
  if (b.clip_pcm_bytes)
    BINFO("kapanis (ses klibi): %u klip, PCM %llu KB (%s)", b.clip_count, (unsigned long long)(b.clip_pcm_bytes >> 10),
          b.clip_fmt == audio::SampleFormat::S16 ? "s16" : "f32");
  if (b.ui.text_shrunk || b.ui.text_clipped)
    BINFO("kapanis (arayuz yazisi): %u cizimde etiket kutuya sigsin diye kucultuldu, %u cizimde \"...\" ile kirpildi", b.ui.text_shrunk,
          b.ui.text_clipped);
  BINFO("kapanis (arayuz girdisi): gorulmeyen basis %u (tiklamadi), click_once engeli %u; cubuk: haric alanda baslayan %u parmak, %u karede cizildi%s",
        b.ui.stale_presses, b.ui.once_blocked, b.stick.excluded_touches, b.stick_drawn_frames, b.stick.hold_action ? ", eylem basili-tut" : "");
  BINFO("kapanis (arayuz/kayit): %u ui etkinlestirme (%u enjekte), sicak yukleme %u, kayit %s (%u anahtar, %u yazma, %u bozuk satir)", b.ui.clicks,
        b.ui.injects, b.scene_reloads, g_save.loaded ? g_save.path : "acilmadi", g_save.n, g_save.writes, g_save.bad_lines);
  {
    // Surucu bellegi AllocGate'e gorunmez; bu satir onun gorunur hali (Tuzaklar 8cd).
    char kinds[512];
    uint32_t kn = 0;
    kinds[0] = 0;
    for (uint32_t k = 0; k < rhi::kVkObjCount && kn + 64 < sizeof kinds; k++)
      if (b.vk_steady.created[k] || b.vk_steady.released[k])
        kn += (uint32_t)std::snprintf(kinds + kn, sizeof kinds - kn, " %s +%llu/-%llu", rhi::vk_obj_name((rhi::VkObj)k),
                                      (unsigned long long)b.vk_steady.created[k], (unsigned long long)b.vk_steady.released[k]);
    BINFO("kapanis (vk nesne, kare 6..%u): %llu kurma (kare basina en cok %llu)%s", b.frame,
          (unsigned long long)b.vk_steady.total_created(), (unsigned long long)b.vk_frame_max, kinds);
  }
  // Kirli ayar kaybolmasin: betik eng_save_write cagirmayi unutsa bile kapanista yazilir.
  if (g_save.dirty) { BINFO("kayit kirli: kapanista diske yaziliyor"); teng_save_write(); }
  // Ses ONCE kapanir: cihaz thread'i klip orneklerini arenadan okuyor.
  if (b.audio_ok) { b.mixer.stop_all(); b.audio_dev.shutdown(); b.audio_ok = false; BINFO("ses kapatildi (%u cal, %u klip)", b.audio_plays, b.clip_count); }
  b.dev.api().vkDeviceWaitIdle(b.dev.handle());
  // IS SISTEMI ONCE SUSTURULUR — alt sistemlerden ONCE.
  //
  // Eskiden en SONDA kapaniyordu: fizik, renderer ve cihaz yikilirken worker
  // thread'leri HALA CALISIYORDU. Jolt'un is uyarlayicisi (FiberJoltJobs)
  // bizim kuyruga CIPLAK Job* itiyor; `delete impl_->jobs` o havuzu yok
  // ediyor. Bir worker o sirada elinde eski bir girdi tutuyorsa cop bir
  // isaretciyi cagiriyor.
  //
  // Olculdu (CI macOS/arm64, 2026-09-16): `thread: tulpar-job`, SIGSEGV,
  // fault_addr 0x8bc94512aa864210 (null degil — COP). Yigin izi iki cerceve,
  // cunku fiber yigini cozucuyu kesiyor. Dort kosumun ikisinde dustu: yaris.
  //
  // `jobs.shutdown()` worker'lari JOIN eder ve hicbir fiber'in park halinde
  // kalmadigini ENGINE_ASSERT ile dogrular. Ondan sonrasi tek thread'lidir,
  // yani bu sinif tamamen kapanir. Kapanis yolunda is URETEN kimse yok
  // (yikim yalniz Vulkan/arena nesnesi serbest birakiyor).
  b.jobs.shutdown();
  b.nav.shutdown();
  b.nav_ok = false;
  if (b.scene_ok) { bmap_scene(false); b.srt.despawn(b.phys); }
  for (uint32_t i = 0; i < b.ent_high; i++) {
    Ent &e = b.ents[i];
    if (!e.alive) continue;
    bmap_drop(e.body);
    // Karakterin ic govdesi KARAKTERIN: once govdeyi silmek, phys.shutdown
    // karakteri yok ederken ayni govdeyi ikinci kez silmeye calisirdi.
    if (e.kind == Kind::Character) b.phys.remove_character(e.ch);
    else if (e.body.valid()) b.phys.remove(e.body);
  }
  b.phys.shutdown();
  b.ren.shutdown();
  // Yok edilen her tutamac SIFIRLANIR: ayni surecte sonradan dusen bir
  // teng_init'in init_geri_al'i (Tuzaklar 8cq) bu alanlara bakar. Eskiden
  // b.off ve host_open kapanistan sonra bayat kaliyordu; geri alma yok edilmis
  // cihaz uzerinde offscreen hedefini IKINCI kez yok ediyordu (vkDeviceWaitIdle
  // + vkDestroy* olu VkDevice'ta). Olculdu CI windows-latest SwiftShader
  // 2026-10-05: tam engine_tests bridge_failed_init_without_loader_* icinde
  // SIGSEGV (basarili bridge_runs_a_scripted_game_headless oturumundan sonra);
  // Linux lavapipe / RTX 5080'de ayni tanimsiz davranis sessiz gecti.
  if (b.off) { rhi::offscreen_destroy(b.off); b.off = nullptr; }
  if (!b.headless) b.swap.shutdown();
  {
    // Renderer + hedefler + swapchain yikildi: canli kalan yalniz cihazin
    // kendi nesneleri. Oturumdan oturuma DEGISMEMELI (teng_vk_live).
    rhi::VkObjCounts c{};
    if (rhi::vk_counters_read(b.dev.handle(), &c)) {
      g_vk_live_last = vk_live_of(c);
      BINFO("kapanis (vk oturum): %llu kurma, cihaz yikilmadan once canli %d havuzsuz nesne", (unsigned long long)c.total_created(),
            g_vk_live_last);
    }
  }
  b.dev.shutdown();
  if (b.host_open) { bridge::bridge_host_close(&b.host); b.host_open = false; }
  if (b.embed) {
    BINFO("gomulu kip kapandi: %u kare yayimlandi, %u duraklatma, %u tek adim", b.embed_published, b.embed_pauses, b.embed_steps);
    b.chan.close(); // durum "cikti": editor sureci beklerken bunu gorur
    b.embed = false;
  }
  if (g_log.errors) dump_ring("kapanista hata vardi");

  // OTURUMUN GERI KALANI BIRAKILIR VE BRIDGE SIFIRLANIR (Tuzaklar 8ct).
  // Eskiden burada `inited = false` deyip donuyorduk: 512 MB arena rezervi,
  // profiler dizileri ve Bridge'in BUTUN alanlari (varliklar, sahne, betik
  // havuzlari, modeller, klipler, kare/zaman sayaclari) oldugu gibi kaliyordu.
  // Ayni surecte ikinci teng_init eskisinin ustune ikinci bir arena rezerv
  // ediyor (sanal +512 MB / oturum) ve bayat tablolarla kuruluyordu — CI
  // macOS'ta (2026-10-05) ikinci oturum SIGSEGV; kapanis raporu onceki
  // oturumun sayaclarini basiyordu.
  // Kapanistan sonra Bridge "hic kurulmamis" haliyle AYNI: kurulum oncesi
  // ayarlar (eng_bloom, eng_set_headless, eng_gravity, kamera, tema) yeni
  // oturuma TASINMAZ, kurulumdan once yeniden verilir. Korunanlar:
  //   * Vulkan yukleyicisi (b.api): basarili yolda acik kalir (init_geri_al
  //     notu) — bir sonraki vk_api_load ayni kutuphaneyi bulur.
  //   * Varlik nesilleri: bir onceki oturumun id'si yeni oturumdaki ayni
  //     yuvanin varligina DENK GELMESIN (olu id hata loglar, sozlesme). Kapanista
  //     canli olan yuvanin nesli bir artirilir (sil'in yaptigi gibi).
  b.prof.shutdown();                       // dizileri arenada
  b.frame_arena.init(nullptr, 0, "frame"); // sys'ten carve edilmisti
  const size_t arena_mb = b.sys.capacity() >> 20;
  b.sys.release();
  static uint16_t gens[kMaxEntities];
  const uint32_t high = b.ent_high;
  for (uint32_t i = 0; i < high; i++) {
    const uint16_t gn = b.ents[i].alive ? (uint16_t)(b.ents[i].gen + 1) : b.ents[i].gen;
    gens[i] = gn == 0 ? 1 : gn;
  }
  const rhi::VkApi api = b.api;
  const uint32_t frames = b.frame;
  b.~Bridge();
  g = new (g_storage) Bridge();
  g->api = api;
  for (uint32_t i = 0; i < high; i++) g->ents[i].gen = gens[i];
  BINFO("kapanis tamam: %u kare, arena %zu MB birakildi, kopru durumu sifirlandi (ayni surecte yeniden teng_init kurulabilir)", frames, arena_mb);
  // Log satirlarinin kare oneki (`k<kare>`) Bridge'in DISINDA (g_log) ve
  // yalniz kare sonunda esitleniyordu: ayni surecteki ikinci oturumun kurulum
  // satirlari onceki oturumun son karesini basiyordu (`k60 bilgi kurulum`).
  // Olculdu: Android emulatoru (API 31 x86_64, SwiftShader Vulkan),
  // 2026-10-06 — ayni PID'de uc etkinlik, ikinci ve ucuncu kurulum `k60`.
  // Hata/uyari sayaclari BILEREK sifirlanmiyor: kapanistan SONRA
  // teng_error_count() okunuyor (test_game_channel), sifirlamak o olcumu
  // bos birakirdi — surec boyunca birikirler (KOPRU.md §3).
  g_log.frame = 0;
  para_reset(); // reklam/satin alma durumu da oturuma ait (izin hostun, korunur)
}

double teng_dt(void) { return g ? g->dt : 0.0; }
// --- kare ici ayirma (Geri bildirim #13) -------------------------------------
int teng_alloc_gate_on(void) { return g && g->alloc_on ? 1 : 0; }
double teng_alloc_count(void) { return (double)AllocGate::total_allocations(); }
int teng_frame_allocs(void) { return g ? (int)(g->alloc_last_motor > 0x7FFFFFFFu ? 0x7FFFFFFFu : g->alloc_last_motor) : 0; }
double teng_frame_allocs_total(void) { return g ? (double)g->alloc_motor_sum : 0.0; }
double teng_time(void) { return g ? g->time_s : 0.0; }
int teng_frame(void) { return g ? (int)g->frame : 0; }
double teng_fps(void) { return g ? g->fps : 0.0; }

// --- fizik duraklatma / zaman olcegi (Geri bildirim #10) ---------------------
void teng_physics_pause(int paused) {
  CALLF("teng_physics_pause", "%d", paused);
  if (!g) g = new (g_storage) Bridge();
  const bool p = paused != 0;
  if (p == g->fs.paused) return;
  g->fs.paused = p;
  if (p) g->phys_pauses++;
  BDBG("fizik %s (kare %u, sim adimi %u)", p ? "DURAKLATILDI" : "devam ediyor", g->frame, g->tick);
}
int teng_physics_paused(void) { return g && g->fs.paused ? 1 : 0; }
// Elle sim adimi (N2b, 2026-10-23). steps >= 0: elle kip acilir ve SONRAKI frame_end'de TAM o kadar
// adim atilir (kare suresi ve zaman olcegi okunmaz; birden cok cagri toplanir, kare basina tavan 64,
// asan kirpilir + HATA + sayilir). steps < 0: normal kipe doner, birikim 0'dan (sicrama yok).
// Duraklatma elle kipte de gecerli: kuyruk durur, devamda atilir.
int teng_physics_steps(int steps) {
  CALLF("teng_physics_steps", "%d", steps);
  if (!g) g = new (g_storage) Bridge();
  Bridge &b = *g;
  if (steps < 0) {
    if (b.phys_manual) BDBG("fizik elle kip KAPANDI (kare %u, elle adim %u)", b.frame, b.phys_manual_steps);
    b.phys_manual = false;
    b.phys_manual_queue = 0;
    b.fs.accumulator = 0.0f;
    return 1;
  }
  if (!b.phys_manual) BDBG("fizik elle kip ACILDI (kare %u, sim adimi %u)", b.frame, b.tick);
  b.phys_manual = true;
  uint32_t q = b.phys_manual_queue + (uint32_t)steps;
  if (q > 64u) {
    b.phys_manual_clipped += q - 64u;
    BERR("teng_physics_steps: kare basina en cok 64 adim (%u istendi), kirpildi", q);
    q = 64u;
  }
  b.phys_manual_queue = q;
  return 1;
}
int teng_physics_manual(void) { return g && g->phys_manual ? 1 : 0; }
// Tek biriktirici (F6, 2026-11-04). hz > 0: oyun tik'i ve fizik ayni sayactan (sim::TickClock);
// fizik adimi 1/hz olur, birikim 0'dan baslar (her cagri sifirlar: bolum basi). max_steps olcek 1'de
// kare basina tavan (olcekle ceil(olcek)'e cikar, en cok 64). hz <= 0: kapanir, FixedStep'e donulur.
// Elle kip (teng_physics_steps) acikken o kazanir: bu karede 0 tik, birikim ilerlemez.
int teng_sim_fixed(int hz, int max_steps) {
  CALLF("teng_sim_fixed", "%d, %d", hz, max_steps);
  if (!g) g = new (g_storage) Bridge();
  Bridge &b = *g;
  if (hz <= 0) {
    if (b.sim_fixed) BDBG("tek biriktirici KAPANDI (kare %u, %llu tik, %llu atilan)", b.frame, (unsigned long long)b.clock.ticks,
                          (unsigned long long)b.clock.dropped);
    b.sim_fixed = false;
    b.fs.step_s = b.step_default;
    b.fs.accumulator = 0.0f;
    return 1;
  }
  if (hz > 1000 || max_steps < 1 || max_steps > 64) {
    BERR("teng_sim_fixed: hz 1..1000, max_steps 1..64 olmali (%d, %d)", hz, max_steps);
    return 0;
  }
  // Karenin tik sayisi zaten okunduysa o deger bu kare icin gecerli kalir (fizik o kadar adim atar);
  // sifirlama sonraki kareden itibaren.
  if (!b.sim_fixed) BDBG("tek biriktirici ACILDI: %d Hz, tavan %d (kare %u)", hz, max_steps, b.frame);
  b.sim_fixed = true;
  b.clock.hz = (double)hz;
  b.clock.cap = (uint32_t)max_steps;
  b.clock.reset();
  b.fs.step_s = 1.0f / (float)hz;
  return 1;
}
int teng_sim_ticks(void) {
  if (!g || !g->sim_fixed) { BERR("teng_sim_ticks: tek biriktirici kapali — once teng_sim_fixed"); return 0; }
  Bridge &b = *g;
  if (!b.in_frame) { BERR("teng_sim_ticks: kare disinda (kare %u)", b.frame); return 0; }
  if (b.phys_manual) return 0;
  return (int)sim_fixed_ticks(b);
}
int teng_sim_dropped(void) { return g ? (int)g->clock.dropped : 0; }
// Fizik dunyasini ve sabit adim birikimini sifirdan kur (A6, 2026-10-18).
// Bolum gecisinde "her bolum ayni durumdan baslar" sozlesmesinin motor yarisi:
// Jolt govde kimlikleri (indeks + sira no) ve FixedStep birikimi gecmise
// bagliydi; kopru carpisma/tetik olaylarini govde kimligine gore siraladigi ve
// agir cekimin artigi birikimde kaldigi icin ayni bolum, onceki bolumler
// oynanmis mi diye farkli sonuc veriyordu (Tuzaklar 8dg). Kosul: sahne bosaltilmis
// ve govdeli/karakterli canli varlik YOK — varsa hicbir sey degismez, HATA + 0.
// Korunan: zaman olcegi, duraklatma bayragi, carpisma grubu tablosu, yercekimi,
// varlik nesilleri (eski id'ler olu kalir). Kare DISINDA cagrilir (Jolt ayirir).
int teng_physics_reset(void) {
  CALL("teng_physics_reset");
  if (!ready("teng_physics_reset")) return 0;
  Bridge &b = *g;
  if (b.in_frame) { BERR("teng_physics_reset: kare icinde cagrildi (kare %u) — kare_bitir'den sonra cagir", b.frame); return 0; }
  if (b.scene_ok) { BERR("teng_physics_reset: sahne yuklu — once eng_scene_unload"); return 0; }
  uint32_t govdeli = 0, ilk = 0xFFFFFFFFu;
  for (uint32_t i = 0; i < b.ent_high; i++) {
    const Ent &e = b.ents[i];
    if (!e.alive || !(e.body.valid() || e.kind == Kind::Character)) continue;
    if (ilk == 0xFFFFFFFFu) ilk = i;
    govdeli++;
  }
  if (govdeli) { BERR("teng_physics_reset: %u govdeli varlik canli (ilki #%d) — once sil", govdeli, make_id(ilk)); return 0; }
  if (!b.phys.reset_world()) { BERR("teng_physics_reset: fizikte %u govde kaldi (kopru disi?) — sifirlanmadi", b.phys.stats().bodies); return 0; }
  b.fs.accumulator = 0.0f;
  b.fs.pending_steps = 0;
  b.clock.reset(); // tek biriktirici de (F6)
  b.tetik_n = 0;
  if (b.bmap)
    for (uint32_t i = 0; i < b.bmap_n; i++) b.bmap[i] = Bridge::BodyMapEntry{};
  b.phys_resets++;
  BINFO("fizik sifirlandi (%u. kez): Jolt dunyasi yeniden kuruldu, sabit adim birikimi 0 (sim adimi %u)", b.phys_resets, b.tick);
  return 1;
}
// Kare basina en cok sim adimi: olcekle birlikte (4x'e kadar 4; ustunde
// ceil(olcek)+1). Buyuk adim YOK: hizlanma kare basina DAHA COK sabit adim
// demek (sim::FixedStep: olcek kare suresine uygulanir, adima degil).
static void apply_time_scale(Bridge &b, double scale) {
  b.fs.time_scale = (float)scale;
  b.scale_d = scale;
  b.fs.max_ticks_per_frame = scale > 4.0 ? (uint32_t)std::ceil(scale) + 1u : 4u;
}
void teng_time_scale(double scale) {
  CALLF("teng_time_scale", "%.3f", scale);
  if (!g) g = new (g_storage) Bridge();
  if (!(scale >= 0.0) || scale > 8.0) {
    BERR("teng_time_scale: olcek 0..8 olmali (%.3f), kirpildi", scale);
    scale = scale > 8.0 ? 8.0 : 0.0;
  }
  apply_time_scale(*g, scale);
}
double teng_time_scale_get(void) { return g ? (double)g->fs.time_scale : 1.0; }
int teng_sim_tick(void) { return g ? (int)g->tick : 0; }
int teng_width(void) { return g ? (int)(g->headless ? g->fb_w : g->swap.logical_extent().width) : 0; }
int teng_height(void) { return g ? (int)(g->headless ? g->fb_h : g->swap.logical_extent().height) : 0; }
const char *teng_gpu_name(void) { return g && g->inited ? g->dev.caps().device_name : ""; }
int teng_screenshot(const char *path) {
  CALLF("teng_screenshot", "%s", path ? path : "");
  if (!ready("teng_screenshot") || !path) return 0;
  if (!g->headless) { BERR("teng_screenshot yalniz headless kipte (offscreen piksel okunur)"); return 0; }
  if (g->frame == 0) { BERR("teng_screenshot: henuz kare cizilmedi"); return 0; }
  const bool ok = rhi::write_ppm(path, g->ores.pixels, g->oc.width, g->oc.height);
  if (ok) BINFO("ekran goruntusu: %s (%ux%u)", path, g->oc.width, g->oc.height); else BERR("ekran goruntusu yazilamadi: %s", path);
  return ok ? 1 : 0;
}

// --- dunya / kamera ---------------------------------------------------------
void teng_sun(double dx, double dy, double dz, double diffuse) {
  CALLF("teng_sun", "(%.2f %.2f %.2f) x%.2f", dx, dy, dz, diffuse);
  if (!g) g = new (g_storage) Bridge();
  g->sun_dir = {(float)dx, (float)dy, (float)dz}; g->sun_diffuse = (float)diffuse;
  BDBG("gunes (%.2f %.2f %.2f) x%.2f", dx, dy, dz, diffuse);
}
void teng_ambient(int64_t color) {
  CALLF("teng_ambient", "%08llx", (unsigned long long)color);
  if (!g) g = new (g_storage) Bridge();
  g->ambient = color_of(color);
  BDBG("ortam isigi %08llx", (unsigned long long)color);
}
void teng_shadow_volume(double cx, double cy, double cz, double radius, double depth) {
  CALLF("teng_shadow_volume", "(%.1f %.1f %.1f) r%.1f d%.1f", cx, cy, cz, radius, depth);
  if (!g) g = new (g_storage) Bridge();
  g->shadow_center = {(float)cx, (float)cy, (float)cz}; g->shadow_radius = (float)radius; g->shadow_depth = (float)depth;
  BDBG("golge hacmi (%.1f %.1f %.1f) r%.1f d%.1f", cx, cy, cz, radius, depth);
}
void teng_camera(double ex, double ey, double ez, double tx, double ty, double tz) {
  CALLF("teng_camera", "goz (%.2f %.2f %.2f) hedef (%.2f %.2f %.2f)", ex, ey, ez, tx, ty, tz);
  if (!g) g = new (g_storage) Bridge();
  g->cam_eye = {(float)ex, (float)ey, (float)ez}; g->cam_target = {(float)tx, (float)ty, (float)tz};
  if (length_sq(g->cam_eye - g->cam_target) < 1e-6f) { BERR("teng_camera: goz ve hedef ayni nokta"); g->cam_eye.z += 1.0f; }
}
void teng_camera_orbit(double tx, double ty, double tz, double yaw, double pitch, double radius) {
  CALLF("teng_camera_orbit", "hedef (%.2f %.2f %.2f) yaw %.2f pitch %.2f r %.2f", tx, ty, tz, yaw, pitch, radius);
  if (!g) g = new (g_storage) Bridge();
  if (radius < 0.1) { BERR("teng_camera_orbit: yaricap %.2f cok kucuk, 0.1 yapildi", radius); radius = 0.1; }
  g->cam_target = {(float)tx, (float)ty, (float)tz};
  g->cam_eye = {(float)(tx + std::cos(pitch) * std::sin(yaw) * radius), (float)(ty + std::sin(pitch) * radius), (float)(tz + std::cos(pitch) * std::cos(yaw) * radius)};
}
double teng_camera_x(void) { return g ? g->cam_eye.x : 0; }
double teng_camera_y(void) { return g ? g->cam_eye.y : 0; }
double teng_camera_z(void) { return g ? g->cam_eye.z : 0; }

// --- sahne blob ---------------------------------------------------------------
// --- v10: sahnenin kamera ve ses bilesenleri (EDITOR-UYGULAMA-PLANI U9) -----------------------
namespace {
// Kamera kaydini uygula: goz varligin dunya konumu, bakis -Z, gorus acisi/kirpma kayittan. Editorun
// Oyun sekmesiyle AYNI kural (app/editor_app.cpp find_first_camera_entity).
void scene_camera_apply(Bridge &b, uint32_t k) {
  const content::SceneBlobCamera &c = b.srt.view().cameras[k];
  const Mat4 m = b.srt.entity_matrix(c.entity, &b.phys);
  Vec3 f{-m.m[2][0], -m.m[2][1], -m.m[2][2]};
  if (length_sq(f) < 1e-8f) f = Vec3{0, 0, -1};
  b.cam_eye = Vec3{m.m[3][0], m.m[3][1], m.m[3][2]};
  b.cam_target = b.cam_eye + normalize(f);
  float deg = c.fov_deg;
  if (deg < 10.0f || deg > 120.0f) {
    BERR("sahne kamerasi '%s': gorus acisi %.1f derece 10..120 disinda, kirpildi", b.srt.view().entity_name(c.entity), (double)deg);
    deg = deg < 10.0f ? 10.0f : 120.0f;
  }
  b.cam_fov = deg * kBridgePi / 180.0f;
  b.cam_near = c.znear;
  b.cam_far = c.zfar;
}
// Ses kaydinin klibi (gerekirse yukler). Donus: klip id, -1 yuklenemedi.
int scene_clip_of(Bridge &b, uint32_t k) {
  if (b.scene_clip[k] >= 0) return b.scene_clip[k];
  char yol[1100];
  std::snprintf(yol, sizeof yol, "%s/%s", b.scene_dir, b.srt.view().audio_clip(k));
  const int id = teng_audio_load(yol);
  b.scene_clip[k] = (int16_t)(id >= 0 ? id : -1);
  return id;
}
int scene_sound_start(Bridge &b, uint32_t k) {
  const content::SceneBlobAudio &a = b.srt.view().audios[k];
  const int clip = scene_clip_of(b, k);
  if (clip < 0) return 0;
  const int loop = (a.flags & content::kSceneBlobAudioLoop) ? 1 : 0;
  int id = 0;
  if (a.flags & content::kSceneBlobAudioSpatial) {
    const Mat4 m = b.srt.entity_matrix(a.entity, &b.phys);
    id = teng_audio_play_3d(clip, m.m[3][0], m.m[3][1], m.m[3][2], a.volume, loop);
  } else {
    id = teng_audio_play(clip, a.volume, loop);
  }
  // S1: sahnedeki perde. Komut cal komutundan HEMEN sonra kuyruga girer, yani ilk render blogu zaten bu perdede
  // calar (karistirici komutlari sirayla, blok basinda tuketir). Perde 1'de komut gonderilmez.
  if (id > 0 && a.pitch != 1.0f) teng_audio_pitch(id, a.pitch);
  return id;
}
} // namespace

int teng_scene_load(const char *path) {
  CALLF("teng_scene_load", "%s", path ? path : "");
  if (!ready("teng_scene_load") || !path) return 0;
  Bridge &b = *g;
  if (b.scene_ok) { BERR("teng_scene_load: sahne zaten yuklu (%s); once eng_scene_unload cagir (bolum gecisi)", path); return 0; }
  content::SceneBlobView v;
  content::SceneError err{};
  if (!content::scene_blob_load(b.sys, path, &v, &err)) { BERR("sahne blob yuklenemedi %s: %s", path, err.msg); std::snprintf(b.err, sizeof b.err, "%s", err.msg); return 0; }
  content::scene_dir_of(path, b.scene_dir, sizeof b.scene_dir);
  if (!b.srt.init(b.sys, b.ren, v, b.scene_dir)) { BERR("sahne runtime kurulamadi (%s)", path); return 0; }
  b.srt.apply_world(b.ren);
  const content::SceneWorld w = v.world();
  b.sun_dir = w.sun_dir; b.ambient = w.ambient; b.sun_diffuse = w.sun_diffuse;
  b.shadow_center = w.shadow_center; b.shadow_radius = w.shadow_radius; b.shadow_depth = w.shadow_depth;
  const uint32_t nb = b.srt.spawn(b.phys);
  b.scene_ok = true;
  bmap_scene(true); // govde -> sahne dizini (entity_body ancak spawn'dan sonra gecerli)
  b.scene_loads++;
  // Nesne ozellikleri: varlik basina aralik. Betik `baslat`lari asagida
  // cagriliyor ve ozellik okumanin yeri orasi — aralik ONLARDAN ONCE hazir
  // olmali (sonra kurulsaydi baslat her ozelligi varsayilan okurdu: sessiz).
  {
    const content::SceneBlobView &pv = b.srt.view();
    std::memset(b.prop_n, 0, sizeof b.prop_n);
    for (uint32_t k = 0; k < pv.h->prop_count; k++) {
      const uint32_t e = pv.props[k].entity; // scene_blob_open: < entity_count <= kSceneMaxEntities, sirali
      if (b.prop_n[e] == 0) b.prop_first[e] = (uint16_t)k;
      b.prop_n[e]++;
    }
    if (pv.h->prop_count) BINFO("sahne ozellikleri: %u kayit (varlik basina en cok %u; nokta DUNYA uzayinda)", pv.h->prop_count, content::kSceneMaxProps);
  }
  // v10 kamera: ILK kamera bileseni uygulanir (betigin baslat'i onu degistirebilir; baska kamera:
  // eng_scene_camera_use). Ses: cihaz aciksa klipler yuklenir, DONGULULER baslar; tek seferlikler
  // eng_scene_sound_play ile. Ikisi de betik baslat'larindan ONCE (baslat sahne kamerasini gorsun).
  {
    const content::SceneBlobView &cv = b.srt.view();
    for (uint32_t k = 0; k < content::kSceneMaxEntities; k++) { b.scene_clip[k] = -1; b.scene_voice[k] = 0; }
    if (cv.h->camera_count) {
      scene_camera_apply(b, 0);
      BINFO("sahne kamerasi: '%s' (%u kameradan ilki) — goz (%.2f %.2f %.2f), aci %.1f derece, kirpma %.2f..%.1f",
            cv.entity_name(cv.cameras[0].entity), cv.h->camera_count, (double)b.cam_eye.x, (double)b.cam_eye.y, (double)b.cam_eye.z,
            (double)cv.cameras[0].fov_deg, (double)b.cam_near, (double)b.cam_far);
    }
    if (cv.h->audio_count) {
      if (!b.audio_ok) {
        BINFO("sahne sesleri: %u kaynak var ama ses cihazi kapali (eng_audio_open yok) — CALMADI; ses acildiktan sonra "
              "eng_scene_sound_play ile calinir", cv.h->audio_count);
      } else {
        uint32_t dongu = 0, hata = 0;
        for (uint32_t k = 0; k < cv.h->audio_count; k++) {
          if (scene_clip_of(b, k) < 0) { hata++; continue; }
          if (cv.audios[k].flags & content::kSceneBlobAudioLoop) {
            b.scene_voice[k] = scene_sound_start(b, k);
            if (b.scene_voice[k] > 0) dongu++;
            else hata++;
          }
        }
        BINFO("sahne sesleri: %u kaynak, %u dongulu basladi", cv.h->audio_count, dongu);
        if (hata) BERR("sahne sesleri: %u kaynak yuklenemedi/calmadi (klip yolu sahne dizinine gore: %s)", hata, b.scene_dir);
      }
    }
  }
  if (b.scene_loads > 1)
    BDBG("bolum %u: her yukleme kaynak AYIRIR (arena + GPU doku/mesh); bolum sayisi cok artarsa kapasite dolar", b.scene_loads);
  BINFO("sahne yuklendi: %s — %u varlik, %u cizim, %u isik, %u govde (%u fizige), kaynak %u/%u, ozet %016llx", path, v.h->entity_count, v.h->draw_count,
        v.h->light_count, v.h->body_count, nb, b.srt.stats().assets_loaded, v.h->asset_count, (unsigned long long)v.hash());
  if (b.srt.stats().assets_failed) BERR("sahne: %u kaynak yuklenemedi (dizin %s)", b.srt.stats().assets_failed, b.scene_dir);
  if (b.srt.stats().animators) BINFO("sahne animatorleri: %u (hiz/dikey hareketten, kodsuz)", b.srt.stats().animators);
  {   // A8c: tuslu tetikler — bilinmeyen tus adi hic calismazdi (sessiz): yuklemede HATA
    const char *tuslar[32];
    const uint32_t tn = b.srt.animators().key_names(tuslar, 32);
    for (uint32_t i = 0; i < tn; i++)
      if (key_code(tuslar[i]) < 0) BERR("sahne animatoru: bilinmeyen tus \"%s\" (A-Z, 0-9, SPACE, ENTER, SHIFT, CTRL, ALT, TAB) — bu tetik tusla CALISMAZ", tuslar[i]);
    if (tn) BINFO("sahne animatorleri: %u tuslu tetik (kodsuz)", tn);
  }
  if (b.srt.stats().animators_failed)   // A8: baglanamayan animator varlik klibine duser — sessiz degil
    BERR("sahne: %u animator baglanamadi, son hata: %s", b.srt.stats().animators_failed, b.srt.stats().animator_error);
  if (b.srt.stats().winds_ignored)       // H5: sifir yon / siddet <= 0 / tavan asimi — ruzgar bileseni var ama etkisiz
    BERR("sahne: %u ruzgar bileseni etkisiz (sifir yon, siddet <= 0 ya da %u'ten fazla ruzgar)", b.srt.stats().winds_ignored,
         content::kWindSetMax);
  if (b.srt.stats().textures_failed)     // H4: kurulamayan malzeme dokusu varsayilan dokuyla cizilir — sessiz degil
    BERR("sahne: %u malzeme dokusu yuklenemedi, son hata: %s", b.srt.stats().textures_failed, b.srt.stats().texture_error);
  if (b.srt.stats().materials_failed)
    BERR("sahne: %u cizim kaydinin malzemesi KURULAMADI (renderer malzeme havuzu dolu?) — o varliklar CIZILMEZ (Tuzaklar 8dc)",
         b.srt.stats().materials_failed);
  b.scene_mats_created += b.srt.stats().materials_created;
  b.scene_mats_reused += b.srt.stats().materials_reused;
  b.particle_full_warned = false;
  if (v.h->particle_count) BINFO("sahne parcaciklari: %u yayici (havuz %u parcacik, sim adimiyla)", v.h->particle_count, b.srt.particles().capacity());
  if (b.srt.stats().particle_ribbons) {
    blog(1, "UYARI sahne: %u parcacik yayicisi serit (ribbon) istiyor; editor ciziyor ama derlenmis oyunda serit cizicisi YOK (parcaciklar kup)",
         b.srt.stats().particle_ribbons);
    g_log.warnings++;
  }
  if (b.srt.stats().characters || b.srt.stats().characters_failed)
    BINFO("sahne karakterleri: %u dogdu (%u varligin govde bileseni DOGURULMADI: karakter onun yerini aldi)", b.srt.stats().characters,
          b.srt.stats().char_bodies_replaced);
  if (b.srt.stats().characters_failed)
    BERR("sahne: %u karakter DOGAMADI (boy > 2*yaricap olmali; ya da karakter havuzu dolu, en cok %u)", b.srt.stats().characters_failed,
         b.phys_max_characters);
  // Navmesh: bake DERLEME aninda yapildi (engine_sahnec), burada yalniz sorgu
  // nesnesi kurulur. Bake yoksa hata degil: oyun duz yol + isin testine duser.
  // Betik `baslat`larindan ONCE (Tuzaklar 8cg): eskiden bu blok kanca
  // dongusunun SONUNDAYDI ve baslat icinde nav_var() navmesh'li sahnede de
  // false donuyordu — "navmesh yok, duz yola dus" diyen bir betik sessizce
  // yanlis dala giriyordu (olculdu 2026-09-25: baslat'ta false, yuklemeden
  // sonra true).
  b.nav_n = 0;
  b.nav_partial = false;
  b.nav_ok = b.nav.init(b.sys, v, 2048);
  if (b.nav_ok) BINFO("navmesh hazir: %u poligon, ozet %016llx (sorgu yolunda ayirma yok)", b.nav.polys(), (unsigned long long)b.nav.data_hash());
  else if (v.has_nav()) BERR("sahnede navmesh verisi var ama sorgu kurulamadi (%s) — kovalama duz yola duser", path);
  else BDBG("sahnede navmesh yok (bake edilmedi: sabit kutu govdeli yurunebilir zemin gerekir) — kovalama duz yola duser");
  // Sicak yeniden yukleme damgasi: bu dosyanin YUKLENEN hali.
  std::snprintf(b.watch_path, sizeof b.watch_path, "%s", path);
  file_stamp_pub(b.watch_path, &b.watch_mtime, &b.watch_size);
  b.watch_pending = false;
  b.watch_last_frame = b.frame;
  // --- Betik kancalarini COZ ve `baslat`i cagir --------------------------
  // YUKLEME aninda, kare icinde degil: `has` bir sembol aramasi ve ikili
  // kosum boyunca degismiyor. Eksik bir kanca BIR KEZ bildiriliyor; her
  // karede bildirmek 60 Hz'lik bir gunluk selidir ve gercek hatayi gomer.
  b.script_any = false;
  b.script_carpisma_any = false;
  b.script_tetik_any = false;
  b.script_calls = 0;
  b.script_missing = 0;
  for (uint32_t i = 0; i < v.h->entity_count && i < content::kSceneMaxEntities; i++) {
    Bridge::ScriptHook &h = b.script[i];
    h = Bridge::ScriptHook{};
    if (!(v.entities[i].components & content::kSceneScript)) continue;
    const content::SceneBlobScript *rec = nullptr;
    for (uint32_t k = 0; k < v.h->script_count; k++)
      if (v.scripts[k].entity == i) { rec = &v.scripts[k]; break; }
    if (!rec || !(rec->flags & 1u)) continue; // atanmamis ya da KAPALI
    script_base_name(v.str(rec->path), h.base, sizeof h.base);
    if (!h.base[0]) continue;
    if (!g_svm) {
      // Betik atanmis ama dil tarafi kancalari kurmamis. Sessiz kalmasi
      // "atama neden hicbir sey yapmiyor" sorusunu doguruyordu.
      BDBG("betik \"%s\" atanmis ama betik VM'i kurulu degil (eng_init'ten once teng_set_script_vm)", v.str(rec->path));
      continue;
    }
    const bool baslat = script_resolve(b, h);
    const bool tetikli = h.tetik_girdi || h.tetik_cikti || h.bolge_girdi || h.bolge_cikti;
    // tetik_* yazilmis ama varlik tetik DEGIL: kanca hic cagrilmaz. Sessiz
    // kalsaydi tasarimci "bolge neden calismiyor" diye betige bakardi.
    if ((h.tetik_girdi || h.tetik_cikti) && !(b.phys.is_sensor(b.srt.entity_body(i))))
      BERR("betik \"%s\": %s_tetik_* var ama \"%s\" bir TETIK hacmi degil (govde + tetik gerekli) — kanca cagrilmayacak", v.str(rec->path),
           h.base, v.entity_name(i));
    if (!baslat && !h.guncelle && !h.bitir && !h.carpisma && !tetikli) {
      // EN TEHLIKELI DURUM: atama var, fonksiyon YOK. AOT'ta betik ancak
      // oyunun ikilisine derlenmisse (import edilmisse) vardir; tasarimci
      // editorde atadi diye kendiliginden gelmez.
      BERR("betik kancasi YOK: \"%s\" -> %s_baslat/_guncelle/_bitir/_carpisma/_tetik_*/_bolge_* bulunamadi (oyun bu dosyayi import etti mi?)",
           v.str(rec->path), h.base);
      b.script_missing++;
      continue;
    }
    b.script_any = true;
    if (h.carpisma) b.script_carpisma_any = true;
    if (tetikli) b.script_tetik_any = true;
    if (baslat) {
      const double a[1] = {(double)i};
      script_call(b, h, kHookBaslat, a, 1);
    }
  }
  b.scene_gunc_n = 0;
  for (uint32_t i = 0; i < v.h->entity_count && i < content::kSceneMaxEntities; i++)
    if (b.script[i].guncelle) b.scene_gunc[b.scene_gunc_n++] = (uint16_t)i;
  if (b.script_any) BINFO("betik kancalari: %u cagri, %u eksik", b.script_calls, b.script_missing);

  return 1;
}
static void svm_set(const TengScriptVm *vm, bool v2, const char *fn) {
  g_svm = vm;
  g_svm_v2 = vm && v2;
  // Eski kurulum gercek bir oyunda: derleyici bu motordan ESKI bir baglamayla
  // kurulmus olabilir. Calisir (adla cagri), ama soylenmeli — bir kez.
  static bool eski_soylendi = false;
  if (vm && !v2 && !eski_soylendi) {
    eski_soylendi = true;
    BINFO("betik VM'i ESKI kurulumla geldi (teng_set_script_vm: yalniz has/call) — kancalar adla cagrilacak; oyun eski bir "
          "motor baglamasiyla mi kuruldu? Bugunku yol: kurulu tulpar + yapi/tulpar-ext (docs/KOPRU.md 2.1)");
  }
  // Kurulum sahne YUKLENMEDEN once olmali (kancalar yuklemede cozuluyor).
  // Yuklu bir sahne varsa bunu SOYLE: sessiz kalirsa atamalar calismaz ve
  // sebebi gorunmez.
  if (g && g->scene_ok) BERR("%s: sahne zaten yuklu, kancalar cozulmedi", fn);
}
void teng_set_script_vm(const TengScriptVm *vm) { svm_set(vm, false, "teng_set_script_vm"); }
void teng_set_script_vm_v2(const TengScriptVm *vm) { svm_set(vm, true, "teng_set_script_vm_v2"); }
int teng_script_hooks_active(void) { return g && g->script_any ? 1 : 0; }
int teng_script_call_count(void) { return g ? (int)g->script_calls : 0; }
int teng_script_missing_count(void) { return g ? (int)g->script_missing : 0; }

// --- KODLA uretilen varliga betik baglama -----------------------------------
// Sahne atamasinin kod ikizi; sozlesme engine_api.h'de. Reddin HER yolu HATA
// loglar ve reddi sayar: "betik atadim, dusman kipirdamiyor" sorusunun cevabi
// logda olmali, hicbir yol sessizce 0 donmez. Reddedilen cagri onceki
// baglantiya DOKUNMAZ (dogrulama baglantiyi degistirmeden once yapilir).
// 0 ailede "yok" demek (skip_id, eng_collision_a'nin "kopru varligi degil"i) ve
// slot_of onu sessiz geciyor. Sorgu (coz, ad) bu kurala uyar: kanca icinde
// `betik_adi(diger)` diger = 0 iken "" doner. BAGLAMA ise acik bir istek ve 0
// orada cogu zaman BASARISIZ bir uretimin donusudur — o yuzden HATA.
static int32_t bound_target(int id, const char *fn, bool zero_is_error) {
  if (!ready(fn)) return -1;
  if (id == 0) {
    if (zero_is_error) BERR("%s: gecersiz id 0 (varlik uretimi basarisiz mi oldu?)", fn);
    return -1;
  }
  return slot_of(id, fn);
}
int teng_script_attach(int id, const char *name) {
  CALLF("teng_script_attach", "#%d \"%s\"", id, name ? name : "");
  const int32_t s = bound_target(id, "teng_script_attach", true);
  if (s < 0) { if (g) g->bound_rejected++; return 0; }
  Bridge &b = *g;
  Ent &e = b.ents[s];
  const char *ad = name ? name : "";
  // Tabani KIRPMADAN al: script_base_name tampona sigmayani sessizce keser ve
  // kesilmis ad baska bir betigin kancalarini bulabilirdi.
  Bridge::ScriptHook h{};
  {
    const char *t = ad;
    for (const char *p = ad; *p; p++)
      if (*p == '/' || *p == '\\') t = p + 1;
    size_t n = 0;
    while (t[n] && t[n] != '.') n++;
    if (n == 0) { BERR("teng_script_attach: #%d betik adi bos (\"%s\")", id, ad); b.bound_rejected++; return 0; }
    if (n >= kScriptBaseLen) {
      BERR("teng_script_attach: #%d betik adi cok uzun (%u bayt siniri): \"%s\"", id, kScriptBaseLen - 1, ad);
      b.bound_rejected++;
      return 0;
    }
    script_base_name(ad, h.base, sizeof h.base);
  }
  if (b.closing) { BERR("teng_script_attach: kapanista betik baglanamaz (#%d \"%s\") — bitir'i hic gelmezdi", id, h.base); b.bound_rejected++; return 0; }
  if (e.dying || e.bitir_running) {
    BERR("teng_script_attach: #%d'nin %s — \"%s\" baglanmadi (bitir icinden kendine betik atanamaz)", id,
         e.dying ? "silinmesi suruyor" : "onceki betiginin bitir'i calisiyor", h.base);
    b.bound_rejected++;
    return 0;
  }
  if (!g_svm) {
    BERR("teng_script_attach: betik VM'i kurulu degil (#%d \"%s\"); uretilmis baglama eng_init'te kurar", id, h.base);
    b.bound_rejected++;
    return 0;
  }
  const bool baslat = script_resolve(b, h);
  const bool tetikli = h.tetik_girdi || h.tetik_cikti || h.bolge_girdi || h.bolge_cikti;
  if (!baslat && !h.guncelle && !h.bitir && !h.carpisma && !tetikli) {
    // Sahnedeki en tehlikeli durumun AYNISI: ad var, fonksiyon yok. AOT'ta
    // betik ancak oyunun ikilisine derlenmisse (import edilmisse) vardir.
    BERR("betik kancasi YOK: #%d \"%s\" -> %s_baslat/_guncelle/_bitir/_carpisma/_tetik_*/_bolge_* bulunamadi (oyun bu dosyayi import etti mi?)", id, ad,
         h.base);
    b.bound_rejected++;
    return 0;
  }
  if ((h.tetik_girdi || h.tetik_cikti) && !e.sensor)
    BERR("betik \"%s\": %s_tetik_* var ama #%d (%s) bir TETIK hacmi degil (eng_spawn_trigger_*) — kanca cagrilmayacak", h.base, h.base, id,
         kind_name(e.kind));
  if (e.bound < 0 && b.bound_n >= kMaxBoundScripts) {
    BERR("teng_script_attach: betik havuzu dolu (%u baglanti) — #%d \"%s\" baglanmadi", kMaxBoundScripts, id, h.base);
    b.bound_rejected++;
    return 0;
  }
  // Ikinci baglama ONCEKININ YERINI ALIR: once eskinin bitir'i, sonra yeninin
  // baslat'i ("devriye" -> "kovala" gibi durum degisimi). Ayni adla tekrar
  // baglamak da bu yoldan gecer: betik yeniden baslar.
  if (e.bound >= 0) {
    const uint16_t gen = e.gen;
    BDBG("betik degisiyor: #%d \"%s\" -> \"%s\"", id, b.bound[e.bound].h.base, h.base);
    bound_unbind_fire(b, (uint32_t)s, "yeniden baglama");
    if (!e.alive || e.gen != gen) {
      BERR("teng_script_attach: #%d onceki betiginin bitir'i icinde silindi — \"%s\" baglanmadi", id, h.base);
      b.bound_rejected++;
      return 0;
    }
  }
  uint32_t k = 0;
  while (k < kMaxBoundScripts && b.bound[k].slot >= 0) k++;
  if (k == kMaxBoundScripts) { // yalniz bitir icinden havuz dolduysa
    BERR("teng_script_attach: betik havuzu dolu (%u baglanti) — #%d \"%s\" baglanmadi", kMaxBoundScripts, id, h.base);
    b.bound_rejected++;
    return 0;
  }
  Bridge::BoundScript &bs = b.bound[k];
  bs.h = h;
  bs.slot = s;
  bs.defer = b.script_dispatching;
  if (bs.defer) b.bound_deferred = true;
  e.bound = (int16_t)k;
  b.bound_n++;
  if (b.bound_n > b.bound_peak) b.bound_peak = b.bound_n;
  b.bound_attaches++;
  bound_refresh(b);
  BDBG("betik \"%s\" -> #%d (%s) baglandi: baslat %d guncelle %d carpisma %d tetik %d bitir %d%s", h.base, id, kind_name(e.kind), (int)baslat,
       (int)h.guncelle, (int)h.carpisma, (int)tetikli, (int)h.bitir, bs.defer ? " (kanca icinden: sonraki kareden itibaren)" : "");
  if (baslat) {
    const double a[1] = {(double)id};
    bound_call(b, h, kHookBaslat, a, 1);
  }
  return 1;
}
int teng_script_detach(int id) {
  CALLF("teng_script_detach", "#%d", id);
  const int32_t s = bound_target(id, "teng_script_detach", false);
  if (s < 0) return 0;
  if (g->ents[s].bound < 0) { BDBG("teng_script_detach: #%d'e bagli betik yok", id); return 0; }
  bound_unbind_fire(*g, (uint32_t)s, "betik_kaldir");
  return 1;
}
const char *teng_script_name(int id) {
  const int32_t s = bound_target(id, "teng_script_name", false);
  if (s < 0) return "";
  const Ent &e = g->ents[s];
  return e.bound >= 0 ? g->bound[e.bound].h.base : "";
}
int teng_script_count(void) { return g ? (int)g->bound_n : 0; }

int teng_scene_count(void) { return g && g->scene_ok ? (int)g->srt.view().h->entity_count : 0; }
int teng_scene_find(const char *name) {
  CALLF("teng_scene_find", "%s", name ? name : "");
  if (!g || !g->scene_ok || !name) return -1;
  const content::SceneBlobView &v = g->srt.view();
  for (uint32_t i = 0; i < v.h->entity_count; i++) if (std::strcmp(v.entity_name(i), name) == 0) return (int)i;
  BDBG("sahnede varlik yok: \"%s\"", name);
  return -1;
}
static bool scene_idx_ok(int i, const char *fn) {
  if (!g || !g->scene_ok) { BERR("%s: sahne yuklu degil", fn); return false; }
  if (i < 0 || (uint32_t)i >= g->srt.view().h->entity_count) { BERR("%s: sahne dizini %d sinir disi (%u)", fn, i, g->srt.view().h->entity_count); return false; }
  return true;
}
double teng_scene_x(int i) { return scene_idx_ok(i, "teng_scene_x") ? g->srt.entity_matrix((uint32_t)i, &g->phys).m[3][0] : 0; }
double teng_scene_y(int i) { return scene_idx_ok(i, "teng_scene_y") ? g->srt.entity_matrix((uint32_t)i, &g->phys).m[3][1] : 0; }
double teng_scene_z(int i) { return scene_idx_ok(i, "teng_scene_z") ? g->srt.entity_matrix((uint32_t)i, &g->phys).m[3][2] : 0; }
const char *teng_scene_name(int i) { return scene_idx_ok(i, "teng_scene_name") ? g->srt.view().entity_name((uint32_t)i) : ""; }

// Varliga atanmis betik kaydi. Blob'da varliktan tabloya GERI ISARETCI yok
// (v6 tablolariyla ayni sozlesme), o yuzden tablo taraniyor. n = betikli
// varlik sayisi (<= 256) ve bu cagrinin KARE ICINDE yapilmasi beklenmiyor:
// ornek (tulpar/examples) atamalari yuklemede BIR KEZ okuyup kendi tablosunu
// kuruyor — her cagri VM'de yeni bir string ayiriyor (tm_make_str).
//
// Bileseni olmayan varlik HATA DEGIL: sessizce nullptr doner. Sinir disi
// indeks ise hatadir ve scene_idx_ok onu loglar. Ikisi ayri kalmali, yoksa
// "betigi yok" ile "boyle bir varlik yok" ayni goruntuyu verirdi.
static const content::SceneBlobScript *scene_script_rec(int i, const char *fn) {
  if (!scene_idx_ok(i, fn)) return nullptr;
  const content::SceneBlobView &v = g->srt.view();
  if (!(v.entities[i].components & content::kSceneScript)) return nullptr;
  for (uint32_t k = 0; k < v.h->script_count; k++)
    if (v.scripts[k].entity == (uint32_t)i) return &v.scripts[k];
  return nullptr;
}
const char *teng_scene_script(int i) {
  const content::SceneBlobScript *s = scene_script_rec(i, "teng_scene_script");
  return s ? g->srt.view().str(s->path) : "";
}
int teng_scene_script_enabled(int i) {
  const content::SceneBlobScript *s = scene_script_rec(i, "teng_scene_script_enabled");
  return s && (s->flags & 1u) ? 1 : 0;
}

// --- nesne ozellikleri (E4) -------------------------------------------------
// Sozlesme engine_api.h'de. Uc sonuc AYRI tutulur, cunku ikisi ayni `def`
// donusunu verir ve betik yazari farki gormeli:
//   Found    ustune yazilmis kayit (tur dogru)
//   Missing  kayit yok -> `def`, HATA DEGIL (olagan: tasarimci deger girmedi)
//   Bad      HATA (sayilir) -> `def`: sinir disi indeks, ad kurali, tur uyusmazligi
enum class PropLook { Found, Missing, Bad };
static const char *prop_type_name(uint32_t t) {
  switch (t) {
  case content::kScenePropSayi: return "sayi";
  case content::kScenePropTam: return "tam";
  case content::kScenePropBayrak: return "bayrak";
  case content::kScenePropNokta: return "nokta";
  default: return "?";
  }
}
// Indeks ONCEDEN dogrulanmis olmali (scene_idx_ok). type 0: tur sorulmaz (has).
static PropLook scene_prop_look(int i, const char *name, uint32_t type, const char *fn, const content::SceneBlobProp **out) {
  *out = nullptr;
  const content::SceneBlobView &v = g->srt.view();
  // Ad kurali blob'unkiyle AYNI (scene_prop_name_ok): kurala uymayan ad blob'da
  // BULUNAMAZ, yani cagri her zaman varsayilani dondururdu. Uzunluk once ve
  // sinirli olculur (Tulpar metni NUL'lu, ama 24 bayttan fazlasina bakmaya gerek yok).
  size_t n = 0;
  if (name)
    while (n < content::kScenePropNameLen && name[n]) n++;
  if (n >= content::kScenePropNameLen) {
    BERR("%s: sahne varligi %d: ozellik adi %u karakterden uzun (\"%.*s...\") — editor boyle bir ad yazamaz, varsayilan donuyor", fn, i,
         content::kScenePropNameLen - 1, (int)(content::kScenePropNameLen - 1), name);
    return PropLook::Bad;
  }
  if (!content::scene_prop_name_ok(name)) {
    BERR("%s: sahne varligi %d: ozellik adi gecersiz \"%s\" (yalniz a-z 0-9 _, 1..23 karakter) — hic eslesmez, varsayilan donuyor", fn, i,
         name ? name : "");
    return PropLook::Bad;
  }
  const uint32_t f = g->prop_first[i], cnt = g->prop_n[i];
  for (uint32_t k = 0; k < cnt; k++) {
    const content::SceneBlobProp &r = v.props[f + k];
    const int c = std::strcmp(r.name, name);
    if (c > 0) break; // aralik ada gore sirali: gecildi
    if (c != 0) continue;
    if (type && r.type != type) {
      BERR("%s: sahne varligi %d (\"%s\") ozelligi \"%s\" %s — %s olarak okunamaz, varsayilan donuyor", fn, i, v.entity_name((uint32_t)i), name,
           prop_type_name(r.type), prop_type_name(type));
      return PropLook::Bad;
    }
    *out = &r;
    return PropLook::Found;
  }
  return PropLook::Missing;
}
double teng_scene_prop_num(int i, const char *name, double def) {
  CALLF("teng_scene_prop_num", "%d \"%s\" %g", i, name ? name : "", def);
  if (!scene_idx_ok(i, "teng_scene_prop_num")) return def;
  const content::SceneBlobProp *r;
  return scene_prop_look(i, name, content::kScenePropSayi, "teng_scene_prop_num", &r) == PropLook::Found ? (double)r->v[0] : def;
}
int teng_scene_prop_int(int i, const char *name, int def) {
  CALLF("teng_scene_prop_int", "%d \"%s\" %d", i, name ? name : "", def);
  if (!scene_idx_ok(i, "teng_scene_prop_int")) return def;
  const content::SceneBlobProp *r;
  // v[0] tamsayi ve |v| <= 2^24: scene_blob_open olctu, (int) donusumu tam.
  return scene_prop_look(i, name, content::kScenePropTam, "teng_scene_prop_int", &r) == PropLook::Found ? (int)r->v[0] : def;
}
int teng_scene_prop_flag(int i, const char *name, int def) {
  CALLF("teng_scene_prop_flag", "%d \"%s\" %d", i, name ? name : "", def);
  if (!scene_idx_ok(i, "teng_scene_prop_flag")) return def;
  const content::SceneBlobProp *r;
  return scene_prop_look(i, name, content::kScenePropBayrak, "teng_scene_prop_flag", &r) == PropLook::Found ? (r->v[0] != 0.0f ? 1 : 0) : def;
}
int teng_scene_prop_point(int i, const char *name, double lx, double ly, double lz) {
  CALLF("teng_scene_prop_point", "%d \"%s\" (%g %g %g)", i, name ? name : "", lx, ly, lz);
  double *pt = g ? g->prop_pt : nullptr;
  if (!scene_idx_ok(i, "teng_scene_prop_point")) {
    // Varlik yok: cevrilecek bir donusum de yok (scene_prop_point_world'un
    // gecersiz indeks kurali). Varsayilan oldugu gibi.
    if (pt) { pt[0] = lx; pt[1] = ly; pt[2] = lz; }
    return 0;
  }
  const content::SceneBlobProp *r;
  if (scene_prop_look(i, name, content::kScenePropNokta, "teng_scene_prop_point", &r) == PropLook::Found) {
    pt[0] = r->v[0]; pt[1] = r->v[1]; pt[2] = r->v[2]; // blob'da zaten DUNYA
    return 1;
  }
  // Varsayilan (yok ya da HATA): varlik gecerli, yani DERLEYICININ kuraliyla
  // dunyaya cevrilir. Oyun HATA'da da calismaya devam etsin: varsayilan nokta
  // yine dogru yerde (hata sayaci artmis, logda).
  const float local[3] = {(float)lx, (float)ly, (float)lz};
  float w[3];
  g->srt.view().point_world((uint32_t)i, local, w);
  pt[0] = w[0]; pt[1] = w[1]; pt[2] = w[2];
  return 0;
}
double teng_scene_prop_px(void) { return g ? g->prop_pt[0] : 0.0; }
double teng_scene_prop_py(void) { return g ? g->prop_pt[1] : 0.0; }
double teng_scene_prop_pz(void) { return g ? g->prop_pt[2] : 0.0; }
int teng_scene_prop_has(int i, const char *name) {
  CALLF("teng_scene_prop_has", "%d \"%s\"", i, name ? name : "");
  if (!scene_idx_ok(i, "teng_scene_prop_has")) return 0;
  const content::SceneBlobProp *r;
  return scene_prop_look(i, name, 0, "teng_scene_prop_has", &r) == PropLook::Found ? 1 : 0;
}

// Sahne varligina bagli govde. Okuma tarafi govdesiz varlikta SESSIZ 0 doner
// (kopru varliklarindaki teng_vx ile ayni kural); yazma tarafi hata loglar.
static sim::BodyId scene_body(int i, const char *fn) {
  if (!scene_idx_ok(i, fn)) return sim::BodyId{};
  return g->srt.entity_body((uint32_t)i);
}
static bool scene_body_writable(int i, const char *fn, sim::BodyId *out) {
  if (!scene_idx_ok(i, fn)) return false;
  if (g->srt.entity_character((uint32_t)i).valid()) {
    BERR("%s: sahne varligi %d (\"%s\") karakter — hizi sahne_karakter_yuru verir; cagri yok sayildi", fn, i,
         g->srt.view().entity_name((uint32_t)i));
    return false;
  }
  const sim::BodyId b = g->srt.entity_body((uint32_t)i);
  if (!b.valid() || !g->srt.entity_dynamic((uint32_t)i)) {
    BERR("%s: sahne varligi %d (\"%s\") dinamik govde degil (%s) — cagri yok sayildi", fn, i, g->srt.view().entity_name((uint32_t)i),
         b.valid() ? "sabit govde" : "govdesiz");
    return false;
  }
  *out = b;
  return true;
}
// Karakterde hiz karakterden (ic govde isinlanarak tasinir, kendi hizi sifir).
static Vec3 scene_vel(int i, const char *fn) {
  if (!scene_idx_ok(i, fn)) return Vec3{0, 0, 0};
  const sim::CharacterId c = g->srt.entity_character((uint32_t)i);
  if (c.valid()) return g->phys.character_velocity(c);
  const sim::BodyId b = g->srt.entity_body((uint32_t)i);
  return b.valid() ? g->phys.linear_velocity(b) : Vec3{0, 0, 0};
}
double teng_scene_vx(int i) { return scene_vel(i, "teng_scene_vx").x; }
double teng_scene_vy(int i) { return scene_vel(i, "teng_scene_vy").y; }
double teng_scene_vz(int i) { return scene_vel(i, "teng_scene_vz").z; }
// Sahne varligini gizle/goster + ilkel bilgisi (yikilan kale: oyun kale
// parcalarinin yerine ayni boy/renkte dinamik parcalar dogurur, sonra gizler).
int teng_scene_set_visible(int i, int visible) {
  CALLF("teng_scene_set_visible", "%d %d", i, visible);
  if (!scene_idx_ok(i, "teng_scene_set_visible")) return 0;
  return g->srt.set_hidden((uint32_t)i, visible == 0, &g->phys) ? 1 : 0;
}
// v10: i varligini (kamera bileseni olmali) kamera yap. Donus 1 / 0 (kamera bileseni yok -> hata).
int teng_scene_camera_use(int i) {
  CALLF("teng_scene_camera_use", "%d", i);
  if (!scene_idx_ok(i, "teng_scene_camera_use")) return 0;
  const content::SceneBlobView &v = g->srt.view();
  for (uint32_t k = 0; k < v.h->camera_count; k++)
    if (v.cameras[k].entity == (uint32_t)i) { scene_camera_apply(*g, k); return 1; }
  BERR("teng_scene_camera_use: '%s' varliginin kamera bileseni yok", v.entity_name((uint32_t)i));
  return 0;
}
// v10: i varliginin ses bilesenini cal (bilesenin ayarlariyla: duzey, dongu, 3B). Donus: ses id (0: calmadi).
int teng_scene_sound_play(int i) {
  CALLF("teng_scene_sound_play", "%d", i);
  if (!scene_idx_ok(i, "teng_scene_sound_play")) return 0;
  if (!audio_live("teng_scene_sound_play")) return 0;
  const content::SceneBlobView &v = g->srt.view();
  for (uint32_t k = 0; k < v.h->audio_count; k++)
    if (v.audios[k].entity == (uint32_t)i) return scene_sound_start(*g, k);
  BERR("teng_scene_sound_play: '%s' varliginin ses bileseni yok", v.entity_name((uint32_t)i));
  return 0;
}
int teng_scene_visible(int i) { return scene_idx_ok(i, "teng_scene_visible") && !g->srt.hidden((uint32_t)i) ? 1 : 0; }
// Yalniz cizimi ac/kapa: govde fizikte kalir (bkz. SceneRuntime::set_undrawn).
int teng_scene_set_drawn(int i, int drawn) {
  CALLF("teng_scene_set_drawn", "%d %d", i, drawn);
  if (!scene_idx_ok(i, "teng_scene_set_drawn")) return 0;
  g->srt.set_undrawn((uint32_t)i, drawn == 0);
  return 1;
}
int teng_scene_drawn(int i) { return scene_idx_ok(i, "teng_scene_drawn") && !g->srt.undrawn((uint32_t)i) ? 1 : 0; }
// A8: sahne animatoru — betikten tetik / parametre / durum.
int teng_scene_animator_trigger(int i, const char *name) {
  CALLF("teng_scene_animator_trigger", "%d %s", i, name ? name : "");
  if (!scene_idx_ok(i, "teng_scene_animator_trigger") || !name) return 0;
  content::SceneAnimators &sa = g->srt.animators();
  if (!sa.has((uint32_t)i)) { BERR("sahne_animator_tetik: '%s' varliginin animatoru yok (Animasyon kartinda Animator olustur)", g->srt.view().entity_name((uint32_t)i)); return 0; }
  if (!sa.trigger((uint32_t)i, name)) { BERR("sahne_animator_tetik: '%s' animatorunde '%s' adli tetik yok (%s)", g->srt.view().entity_name((uint32_t)i), name, sa.path((uint32_t)i)); return 0; }
  return 1;
}
int teng_scene_animator_param(int i, const char *name, double v) {
  CALLF("teng_scene_animator_param", "%d %s %.3f", i, name ? name : "", v);
  if (!scene_idx_ok(i, "teng_scene_animator_param") || !name) return 0;
  content::SceneAnimators &sa = g->srt.animators();
  if (!sa.has((uint32_t)i)) { BERR("sahne_animator_param: '%s' varliginin animatoru yok", g->srt.view().entity_name((uint32_t)i)); return 0; }
  if (!sa.set_param((uint32_t)i, name, (float)v)) { BERR("sahne_animator_param: '%s' animatorunde '%s' adli SAYI parametresi yok", g->srt.view().entity_name((uint32_t)i), name); return 0; }
  return 1;
}
const char *teng_scene_animator_state(int i) {
  if (!scene_idx_ok(i, "teng_scene_animator_state")) return "";
  return g->srt.animators().state_name((uint32_t)i);
}
const char *teng_scene_animator_event(int i) {
  if (!scene_idx_ok(i, "teng_scene_animator_event")) return "";
  const char *ad = g->srt.animators().event_pop((uint32_t)i);
  return ad ? ad : "";
}
double teng_scene_sx(int i) { return scene_idx_ok(i, "teng_scene_sx") ? g->srt.view().entities[i].scale[0] : 0; }
double teng_scene_sy(int i) { return scene_idx_ok(i, "teng_scene_sy") ? g->srt.view().entities[i].scale[1] : 0; }
double teng_scene_sz(int i) { return scene_idx_ok(i, "teng_scene_sz") ? g->srt.view().entities[i].scale[2] : 0; }
static const content::SceneBlobDraw *scene_draw_of(int i) {
  const int32_t d = g->srt.view().entities[i].draw;
  return d >= 0 && (uint32_t)d < g->srt.view().h->draw_count ? &g->srt.view().draws[d] : nullptr;
}
int teng_scene_tint(int i) {
  if (!scene_idx_ok(i, "teng_scene_tint")) return 0;
  const content::SceneBlobDraw *d = scene_draw_of(i);
  if (!d) return 0;
  auto c = [](float v) { return (int)(v <= 0 ? 0 : v >= 1 ? 255 : v * 255.0f + 0.5f); };
  return (c(d->tint[0]) << 16) | (c(d->tint[1]) << 8) | c(d->tint[2]);
}
int teng_scene_primitive(int i) {
  if (!scene_idx_ok(i, "teng_scene_primitive")) return -1;
  const content::SceneBlobDraw *d = scene_draw_of(i);
  return d ? d->primitive : -1;
}
int teng_scene_is_dynamic(int i) { return scene_idx_ok(i, "teng_scene_is_dynamic") && g->srt.entity_dynamic((uint32_t)i) ? 1 : 0; }
// --- sahne karakterleri (kSceneCharacter) -----------------------------------------
// Editorde "Karakter Kontrolcusu" bileseni olan varlik sahne yuklenince
// karakter olarak dogar; kapsul yazar konumuna ORTALI, sahne_y(i) merkezi verir.
static sim::CharacterId scene_char(int i, const char *fn) {
  if (!scene_idx_ok(i, fn)) return sim::CharacterId{};
  const sim::CharacterId c = g->srt.entity_character((uint32_t)i);
  if (!c.valid()) BERR("%s: sahne varligi %d (\"%s\") karakter degil (bileseni yok ya da dogamadi)", fn, i, g->srt.view().entity_name((uint32_t)i));
  return c;
}
int teng_scene_is_character(int i) { return scene_idx_ok(i, "teng_scene_is_character") && g->srt.entity_character((uint32_t)i).valid() ? 1 : 0; }
void teng_scene_character_move(int i, double vx, double vz, int jump) {
  CALLF("teng_scene_character_move", "%d (%.2f %.2f) zipla %d", i, vx, vz, jump);
  const sim::CharacterId c = scene_char(i, "teng_scene_character_move");
  if (c.valid()) g->phys.set_character_input(c, {(float)vx, 0.0f, (float)vz}, jump != 0);
}
int teng_scene_character_grounded(int i) {
  const sim::CharacterId c = scene_char(i, "teng_scene_character_grounded");
  return c.valid() && g->phys.character_grounded(c) ? 1 : 0;
}
void teng_scene_character_set_jump(int i, double speed) {
  CALLF("teng_scene_character_set_jump", "%d %.2f", i, speed);
  if (speed < 0) { BERR("teng_scene_character_set_jump: hiz negatif olamaz (%.2f)", speed); return; }
  const sim::CharacterId c = scene_char(i, "teng_scene_character_set_jump");
  if (c.valid()) g->phys.set_character_jump_speed(c, (float)speed);
}
void teng_scene_set_velocity(int i, double vx, double vy, double vz) {
  CALLF("teng_scene_set_velocity", "%d (%.2f %.2f %.2f)", i, vx, vy, vz);
  sim::BodyId b;
  if (!scene_body_writable(i, "teng_scene_set_velocity", &b)) return;
  g->phys.set_linear_velocity(b, {(float)vx, (float)vy, (float)vz});
  BTRACE("sahne %d hiz (%.2f %.2f %.2f)", i, vx, vy, vz);
}
void teng_scene_impulse(int i, double ix, double iy, double iz) {
  CALLF("teng_scene_impulse", "%d (%.2f %.2f %.2f)", i, ix, iy, iz);
  sim::BodyId b;
  if (!scene_body_writable(i, "teng_scene_impulse", &b)) return;
  const Vec3 v = g->phys.linear_velocity(b);
  g->phys.set_linear_velocity(b, {v.x + (float)ix, v.y + (float)iy, v.z + (float)iz});
  BDBG("sahne %d (\"%s\") durtu (%.2f %.2f %.2f): hiz (%.2f %.2f %.2f)", i, g->srt.view().entity_name((uint32_t)i), ix, iy, iz, v.x + ix, v.y + iy,
       v.z + iz);
}
// --- sahne varligini tasi / dondur (U10 B4b) ---------------------------------------
static bool scene_pose_writable(int i, const char *fn) {
  if (!scene_idx_ok(i, fn)) return false;
  const char *ad = g->srt.view().entity_name((uint32_t)i);
  if (g->srt.entity_character((uint32_t)i).valid()) {
    BERR("%s: '%s' karakter: konumunu sahne_karakter_yuru verir", fn, ad);
    return false;
  }
  if (g->srt.entity_dynamic((uint32_t)i)) {
    BERR("%s: '%s' dinamik govdeli: onu fizik tasir (hizini sahne_hiz_ver verir; ya da govdeyi Sabit yap)", fn, ad);
    return false;
  }
  return true;
}
static int scene_pose_apply(int i, Vec3 p, Quat q, const char *fn) {
  if (g->srt.set_pose((uint32_t)i, p, q, &g->phys)) return 1;
  BERR("%s: '%s' tasinamadi (govde fizikte reddetti)", fn, g->srt.view().entity_name((uint32_t)i));
  return 0;
}
int teng_scene_set_pos(int i, double x, double y, double z) {
  CALLF("teng_scene_set_pos", "%d (%.2f %.2f %.2f)", i, x, y, z);
  if (!scene_pose_writable(i, "teng_scene_set_pos")) return 0;
  Vec3 p;
  Quat q;
  g->srt.pose((uint32_t)i, &p, &q);
  return scene_pose_apply(i, {(float)x, (float)y, (float)z}, q, "teng_scene_set_pos");
}
int teng_scene_set_rot(int i, double rx, double ry, double rz) {
  CALLF("teng_scene_set_rot", "%d (%.1f %.1f %.1f)", i, rx, ry, rz);
  if (!scene_pose_writable(i, "teng_scene_set_rot")) return 0;
  Vec3 p;
  Quat q;
  g->srt.pose((uint32_t)i, &p, &q);
  return scene_pose_apply(i, p, content::scene_euler_deg_quat({(float)rx, (float)ry, (float)rz}), "teng_scene_set_rot");
}
int teng_scene_rotate(int i, double dx, double dy, double dz) {
  CALLF("teng_scene_rotate", "%d (%.1f %.1f %.1f)", i, dx, dy, dz);
  if (!scene_pose_writable(i, "teng_scene_rotate")) return 0;
  Vec3 p;
  Quat q;
  g->srt.pose((uint32_t)i, &p, &q);
  // Dunya ekseninde: yeni = artis * eski (artis once X, sonra Y, sonra Z — set_rot'la ayni kural).
  return scene_pose_apply(i, p, content::scene_euler_deg_quat({(float)dx, (float)dy, (float)dz}) * q, "teng_scene_rotate");
}
double teng_scene_home_x(int i) { return scene_idx_ok(i, "teng_scene_home_x") ? g->srt.view().entities[i].pos[0] : 0; }
double teng_scene_home_y(int i) { return scene_idx_ok(i, "teng_scene_home_y") ? g->srt.view().entities[i].pos[1] : 0; }
double teng_scene_home_z(int i) { return scene_idx_ok(i, "teng_scene_home_z") ? g->srt.view().entities[i].pos[2] : 0; }
int teng_scene_loaded(void) { return g && g->scene_ok ? 1 : 0; }
// H5: sahne ruzgari (hesapla sonra oku). Parcaciklarin gordugu ayni an ve ayni alan (SceneRuntime::wind_at).
int teng_wind(double x, double z) {
  if (!ready("teng_wind")) return 0;
  g->wind_v = Vec2{0.0f, 0.0f};
  if (!g->scene_ok) return 0; // sahne yok: ruzgar yok (hata degil; oyun sahnesiz de calisir)
  return g->srt.wind_at((float)x, (float)z, &g->wind_v) ? 1 : 0;
}
double teng_wind_x(void) { return g ? (double)g->wind_v.x : 0.0; }
double teng_wind_z(void) { return g ? (double)g->wind_v.y : 0.0; }
// G3: betikten parcacik (gorunus sahnedeki yayicidan). Hatali cagri sessiz degil: yayicisiz varlik, sayi
// siniri, havuz dolu (sahne basina bir kez) loglanir.
static bool particle_emitter_ok(int i, const char *fn) {
  if (!scene_idx_ok(i, fn)) return false;
  if (g->srt.emitter_of((uint32_t)i) >= 0) return true;
  BERR("%s: \"%s\" varliginda parcacik bileseni yok (editorde Parcacik ekle; gorunus oradan gelir)", fn,
       g->srt.view().entity_name((uint32_t)i));
  return false;
}
static int particle_burst(int i, int count, const Vec3 *at, const char *fn) {
  if (!particle_emitter_ok(i, fn)) return 0;
  const uint32_t cap = g->srt.particles().capacity();
  if (count < 1 || (uint32_t)count > cap) {
    BERR("%s: sayi %d sinir disi (1..%u)", fn, count, cap);
    return 0;
  }
  const uint32_t n = g->srt.burst((uint32_t)i, (uint32_t)count, at, &g->phys);
  if (n < (uint32_t)count && !g->particle_full_warned) {
    g->particle_full_warned = true;
    blog(1, "UYARI %s: parcacik havuzu dolu (%u), %d istendi %u dogdu (bu sahnede bir kez soylenir)", fn, cap, count, n);
    g_log.warnings++;
  }
  return (int)n;
}
int teng_particle_burst(int i, int count) {
  CALLF("teng_particle_burst", "%d %d", i, count);
  return particle_burst(i, count, nullptr, "teng_particle_burst");
}
int teng_particle_burst_at(int i, int count, double x, double y, double z) {
  CALLF("teng_particle_burst_at", "%d %d (%.2f %.2f %.2f)", i, count, x, y, z);
  const Vec3 at{(float)x, (float)y, (float)z};
  return particle_burst(i, count, &at, "teng_particle_burst_at");
}
int teng_particle_rate(int i, double rate) {
  CALLF("teng_particle_rate", "%d %.2f", i, rate);
  if (!particle_emitter_ok(i, "teng_particle_rate")) return 0;
  if (rate != rate || rate > 100000.0) { BERR("teng_particle_rate: hiz %.2f gecersiz (<0 sahnedeki, 0..100000)", rate); return 0; }
  return g->srt.set_emit_rate((uint32_t)i, (float)rate) ? 1 : 0;
}
int teng_particle_alive(void) { return g && g->scene_ok ? (int)g->srt.particles().alive_count() : 0; }
int teng_scene_unload(void) {
  CALL("teng_scene_unload");
  if (!ready("teng_scene_unload")) return 0;
  Bridge &b = *g;
  if (!b.scene_ok) { BERR("teng_scene_unload: yuklu sahne yok"); return 0; }
  // `bitir` YIKIMDAN ONCE: betik bu cagri icinde hala sahneyi sorgulayabilsin
  // (konum, govde, komsu). despawn'dan sonra cagirmak ona BOS bir sahne
  // gosterirdi ve betik yazari "neden hep 0 okuyorum" diye arardi.
  // Sicak yukleme de buradan gecer: bitir -> yeniden yukle -> baslat.
  script_fire_bitir(b, b.reloading ? "sicak yukleme" : "sahne bosaltma");
  const uint32_t ents = b.srt.view().h->entity_count, bodies = b.srt.stats().bodies;
  // Sahnenin baslattigi dongulu sesler sahneyle gider (klipler kalir: ayni yol yeniden yuklenmez).
  for (uint32_t k = 0; k < b.srt.view().h->audio_count && k < content::kSceneMaxEntities; k++)
    if (b.scene_voice[k] > 0 && b.audio_ok) { teng_audio_stop(b.scene_voice[k]); b.scene_voice[k] = 0; }
  bmap_scene(false);
  b.srt.despawn(b.phys);
  b.nav.shutdown(); // Detour nesneleri; veri arenada kalir (bir sonraki yukleme yeni kopya alir)
  b.nav_ok = false;
  b.nav_n = 0;
  b.nav_near_ok = false;
  b.nav_ray_t = 1.0f;
  b.scene_ok = false; // cizim + sorgular durur; teng_scene_load yeniden kabul eder
  b.ren.set_fog(renderer::Renderer::FogParams{}); // G5: sis sahnenin; bos ekran / sonraki bolum sisi devralmaz
  b.tetik_n = 0;      // bu karenin tetik olaylari silinen govdeleri gosteriyordu
  std::memset(b.prop_n, 0, sizeof b.prop_n); // ozellik araliklari eski blob'u gosteriyordu
  // Betik bosalttiysa izleme hedefi de duser: bosaltilmis bir sahne, dosyasi
  // degisti diye kendiliginden GERI GELMEZ. Sicak yukleme kendi icinde bosaltir
  // (b.reloading), orada hedef korunur.
  if (!b.reloading) { b.watch_path[0] = 0; b.watch_pending = false; }
  BINFO("sahne bosaltildi: %u varlik, %u govde fizikten cikti (fizikte %u govde kaldi) — bolum gecisine hazir", ents, bodies, b.phys.stats().bodies);
  return 1;
}

// --- varliklar -----------------------------------------------------------------
int teng_spawn_box(double x, double y, double z, double hx, double hy, double hz, int dynamic, int64_t color) {
  CALLF("teng_spawn_box", "(%.2f %.2f %.2f) yarim (%.2f %.2f %.2f) %s %08llx", x, y, z, hx, hy, hz, dynamic ? "dinamik" : "sabit", (unsigned long long)color);
  if (!ready("teng_spawn_box")) return 0;
  if (hx <= 0 || hy <= 0 || hz <= 0) { BERR("teng_spawn_box: yarim kenar pozitif olmali (%.2f %.2f %.2f)", hx, hy, hz); return 0; }
  const int s = alloc_slot(Kind::Box);
  if (s < 0) return 0;
  Ent &e = g->ents[s];
  e.pos = {(float)x, (float)y, (float)z}; e.half = {(float)hx, (float)hy, (float)hz}; e.dynamic = dynamic != 0; e.color = color_of(color);
  if (!make_body(e, "teng_spawn_box")) { free_slot((uint32_t)s); return 0; }
  const int id = make_id((uint32_t)s);
  BDBG("kutu #%d yuva %d %s (%.2f %.2f %.2f)", id, s, e.dynamic ? "dinamik" : "sabit", x, y, z);
  return id;
}
int teng_spawn_sphere(double x, double y, double z, double radius, int dynamic, int64_t color) {
  CALLF("teng_spawn_sphere", "(%.2f %.2f %.2f) r%.2f %s %08llx", x, y, z, radius, dynamic ? "dinamik" : "sabit", (unsigned long long)color);
  if (!ready("teng_spawn_sphere")) return 0;
  if (radius <= 0) { BERR("teng_spawn_sphere: yaricap pozitif olmali (%.2f)", radius); return 0; }
  const int s = alloc_slot(Kind::Sphere);
  if (s < 0) return 0;
  Ent &e = g->ents[s];
  e.pos = {(float)x, (float)y, (float)z}; e.radius = (float)radius; e.dynamic = dynamic != 0; e.color = color_of(color);
  if (!make_body(e, "teng_spawn_sphere")) { free_slot((uint32_t)s); return 0; }
  const int id = make_id((uint32_t)s);
  BDBG("kure #%d yuva %d %s (%.2f %.2f %.2f) r%.2f", id, s, e.dynamic ? "dinamik" : "sabit", x, y, z, radius);
  return id;
}
// Kinematik govdeler (Geri bildirim #11): hareket ettirilir (teng_kinematic_move
// ya da teng_set_velocity), dinamikleri iter, kuvvetten/yercekiminden etkilenmez.
static int spawn_kinematic(Kind k, double x, double y, double z, Vec3 half, float radius, int64_t color, const char *fn) {
  const int s = alloc_slot(k);
  if (s < 0) return 0;
  Ent &e = g->ents[s];
  e.pos = {(float)x, (float)y, (float)z}; e.half = half; e.radius = radius; e.kinematic = true; e.color = color_of(color);
  if (!make_body(e, fn)) { free_slot((uint32_t)s); return 0; }
  g->kin_count++;
  const int id = make_id((uint32_t)s);
  BDBG("kinematik %s #%d yuva %d (%.2f %.2f %.2f)", kind_name(k), id, s, x, y, z);
  return id;
}
int teng_spawn_kinematic_box(double x, double y, double z, double hx, double hy, double hz, int64_t color) {
  CALLF("teng_spawn_kinematic_box", "(%.2f %.2f %.2f) yarim (%.2f %.2f %.2f) %08llx", x, y, z, hx, hy, hz, (unsigned long long)color);
  if (!ready("teng_spawn_kinematic_box")) return 0;
  if (hx <= 0 || hy <= 0 || hz <= 0) { BERR("teng_spawn_kinematic_box: yarim kenar pozitif olmali (%.2f %.2f %.2f)", hx, hy, hz); return 0; }
  return spawn_kinematic(Kind::Box, x, y, z, {(float)hx, (float)hy, (float)hz}, 0.5f, color, "teng_spawn_kinematic_box");
}
int teng_spawn_kinematic_sphere(double x, double y, double z, double radius, int64_t color) {
  CALLF("teng_spawn_kinematic_sphere", "(%.2f %.2f %.2f) r%.2f %08llx", x, y, z, radius, (unsigned long long)color);
  if (!ready("teng_spawn_kinematic_sphere")) return 0;
  if (radius <= 0) { BERR("teng_spawn_kinematic_sphere: yaricap pozitif olmali (%.2f)", radius); return 0; }
  return spawn_kinematic(Kind::Sphere, x, y, z, {0.5f, 0.5f, 0.5f}, (float)radius, color, "teng_spawn_kinematic_sphere");
}
// Tetik hacimleri: gorunmez, carpisma tepkisi yok; icine giren/cikan govdeler
// eng_trigger_* kuyrugunda. Sahnede tanimlanan tetiklerin kod ikizi.
int teng_spawn_trigger_box(double x, double y, double z, double hx, double hy, double hz) {
  CALLF("teng_spawn_trigger_box", "(%.2f %.2f %.2f) yarim (%.2f %.2f %.2f)", x, y, z, hx, hy, hz);
  if (!ready("teng_spawn_trigger_box")) return 0;
  if (hx <= 0 || hy <= 0 || hz <= 0) { BERR("teng_spawn_trigger_box: yarim kenar pozitif olmali (%.2f %.2f %.2f)", hx, hy, hz); return 0; }
  const int s = alloc_slot(Kind::Box);
  if (s < 0) return 0;
  Ent &e = g->ents[s];
  e.pos = {(float)x, (float)y, (float)z}; e.half = {(float)hx, (float)hy, (float)hz}; e.sensor = true;
  if (!make_body(e, "teng_spawn_trigger_box")) { free_slot((uint32_t)s); return 0; }
  const int id = make_id((uint32_t)s);
  BDBG("tetik kutu #%d yuva %d (%.2f %.2f %.2f)", id, s, x, y, z);
  return id;
}
int teng_spawn_trigger_sphere(double x, double y, double z, double radius) {
  CALLF("teng_spawn_trigger_sphere", "(%.2f %.2f %.2f) r%.2f", x, y, z, radius);
  if (!ready("teng_spawn_trigger_sphere")) return 0;
  if (radius <= 0) { BERR("teng_spawn_trigger_sphere: yaricap pozitif olmali (%.2f)", radius); return 0; }
  const int s = alloc_slot(Kind::Sphere);
  if (s < 0) return 0;
  Ent &e = g->ents[s];
  e.pos = {(float)x, (float)y, (float)z}; e.radius = (float)radius; e.sensor = true;
  if (!make_body(e, "teng_spawn_trigger_sphere")) { free_slot((uint32_t)s); return 0; }
  const int id = make_id((uint32_t)s);
  BDBG("tetik kure #%d yuva %d (%.2f %.2f %.2f) r%.2f", id, s, x, y, z, radius);
  return id;
}
// --- karakter denetleyicisi -----------------------------------------------------
// Sanal kapsul (sim::Physics CharacterVirtual): rampada kaymaz, basamak cikar
// (0.4 m), zemine yapisir; dinamik govdeleri iter (en cok 100 N). Konum AYAK
// tabani. Hiz teng_character_move ile verilir (yatay istek KALICI; durmak icin
// 0,0), dikey hiz motorun (yercekimi + zipla).
static Ent *character_of(int id, const char *fn) {
  const int32_t s = slot_of(id, fn);
  if (s < 0) return nullptr;
  Ent &e = g->ents[s];
  if (e.kind != Kind::Character) { BERR("%s: #%d karakter degil (%s)", fn, id, kind_name(e.kind)); return nullptr; }
  return &e;
}
int teng_spawn_character(double x, double y, double z, double radius, double height, int64_t color) {
  CALLF("teng_spawn_character", "(%.2f %.2f %.2f) r%.2f boy %.2f %08llx", x, y, z, radius, height, (unsigned long long)color);
  if (!ready("teng_spawn_character")) return 0;
  // Kapsul yarim-silindiri boy/2 - r; sifir ya da negatifse gecersiz (sim de reddeder).
  if (radius <= 0 || height <= 2.0 * radius) {
    BERR("teng_spawn_character: yaricap pozitif ve boy > 2*yaricap olmali (r %.2f, boy %.2f)", radius, height);
    return 0;
  }
  const int s = alloc_slot(Kind::Character);
  if (s < 0) return 0;
  Ent &e = g->ents[s];
  e.pos = {(float)x, (float)y, (float)z}; e.radius = (float)radius; e.height = (float)height; e.color = color_of(color);
  sim::CharacterConfig cc;
  cc.radius = e.radius;
  cc.height = e.height;
  cc.position = e.pos;
  e.ch = g->phys.add_character(cc);
  if (!e.ch.valid()) {
    BERR("teng_spawn_character: karakter kurulamadi (havuz dolu? en cok %u karakter)", g->phys_max_characters);
    free_slot((uint32_t)s);
    return 0;
  }
  e.body = g->phys.character_body(e.ch);
  bmap_put(e.body, s, -1); // ic govde: tetik ve isin sonuclari karakteri bulsun
  const int id = make_id((uint32_t)s);
  BDBG("karakter #%d yuva %d (%.2f %.2f %.2f) r%.2f boy %.2f", id, s, x, y, z, radius, height);
  return id;
}
void teng_character_move(int id, double vx, double vz, int jump) {
  CALLF("teng_character_move", "#%d (%.2f %.2f) zipla %d", id, vx, vz, jump);
  if (!ready("teng_character_move")) return;
  Ent *e = character_of(id, "teng_character_move");
  if (e) g->phys.set_character_input(e->ch, {(float)vx, 0.0f, (float)vz}, jump != 0);
}
int teng_character_grounded(int id) {
  if (!ready("teng_character_grounded")) return 0;
  Ent *e = character_of(id, "teng_character_grounded");
  return e && g->phys.character_grounded(e->ch) ? 1 : 0;
}
int teng_character_ground_state(int id) {
  if (!ready("teng_character_ground_state")) return 3;
  Ent *e = character_of(id, "teng_character_ground_state");
  return e ? (int)g->phys.character_ground_state(e->ch) : 3;
}
void teng_character_set_jump(int id, double speed) {
  CALLF("teng_character_set_jump", "#%d %.2f", id, speed);
  if (!ready("teng_character_set_jump")) return;
  if (speed < 0) { BERR("teng_character_set_jump: hiz negatif olamaz (%.2f)", speed); return; }
  Ent *e = character_of(id, "teng_character_set_jump");
  if (e) g->phys.set_character_jump_speed(e->ch, (float)speed);
}
int teng_spawn_ground(double half_size, int64_t color) {
  CALLF("teng_spawn_ground", "yarim %.1f %08llx", half_size, (unsigned long long)color);
  if (!ready("teng_spawn_ground")) return 0;
  if (half_size <= 0) { BERR("teng_spawn_ground: boyut pozitif olmali"); return 0; }
  const int s = alloc_slot(Kind::Ground);
  if (s < 0) return 0;
  Ent &e = g->ents[s];
  e.pos = {0, -0.5f, 0}; e.half = {(float)half_size, 0.5f, (float)half_size}; e.dynamic = false; e.color = color_of(color);
  if (!make_body(e, "teng_spawn_ground")) { free_slot((uint32_t)s); return 0; }
  const int id = make_id((uint32_t)s);
  BDBG("zemin #%d %.1fx%.1f (ust yuz y=0)", id, half_size * 2, half_size * 2);
  return id;
}
int teng_load_model(const char *path) {
  CALLF("teng_load_model", "%s", path ? path : "");
  if (!ready("teng_load_model") || !path) return -1;
  Bridge &b = *g;
  if (b.model_count >= kMaxModels) { b.model_rejected++; BERR("teng_load_model: model kapasitesi dolu (%u): %s", kMaxModels, path); return -1; }
  const uint32_t i = b.model_count;
  b.models[i] = content::Model{};
  if (!b.model_tmp_ok && b.sys.remaining() > (kModelTmpBytes + (64u << 20)))
    b.model_tmp_ok = b.sys.carve(b.model_tmp, kModelTmpBytes, "model_yukleme", OverflowPolicy::ReturnNull);
  const size_t arena0 = b.sys.used(); // oyulan yukleme arenasi model bedeline sayilmaz
  bool kompakt = false;
  if (b.model_tmp_ok) {
    // Gecici arenaya yukle + GPU'ya gonder, sonra kalici kopyayi al. Gecici arenaya
    // sigmayan (cok buyuk) model eski yoldan yuklenir ve sayilir — sessiz dusme yok.
    b.model_tmp.reset();
    static content::Model tmp_m;
    static content::UploadedModel tmp_u;
    tmp_m = content::Model{};
    const uint32_t tasma0 = b.model_tmp.stats().overflow_count;
    if (content::gltf_load(b.model_tmp, path, &tmp_m)) {
      if (!content::upload_model(b.ren, b.model_tmp, tmp_m, &tmp_u)) { b.model_tmp.reset(); BERR("model GPU'ya yuklenemedi: %s", path); return -1; }
      if (!content::model_compact(b.sys, tmp_m, &b.models[i]) || !content::uploaded_model_copy(b.sys, tmp_u, &b.ups[i])) {
        b.model_tmp.reset(); BERR("model kalici kopyasi icin arena dolu: %s", path); return -1;
      }
      b.model_tmp_bytes += b.model_tmp.used();
      kompakt = true;
    } else if (b.model_tmp.stats().overflow_count == tasma0) {
      b.model_tmp.reset(); BERR("model yuklenemedi %s: %s", path, tmp_m.error); return -1; // dosya hatasi: eski yol da yapamaz
    } else {
      b.model_tmp_fallback++;
      BINFO("model %s yukleme arenasina (%u MB) sigmadi: dogrudan kalici arenaya", path, (unsigned)(kModelTmpBytes >> 20));
    }
    b.model_tmp.reset();
  }
  if (!kompakt) {
    if (!content::gltf_load(b.sys, path, &b.models[i])) { BERR("model yuklenemedi %s: %s", path, b.models[i].error); return -1; }
    if (!content::upload_model(b.ren, b.sys, b.models[i], &b.ups[i])) { BERR("model GPU'ya yuklenemedi: %s", path); return -1; }
  }
  b.model_arena_bytes += b.sys.used() - arena0;
  b.model_count++;
  if (b.models[i].clips_dropped) BERR("model %u: %s klip tavani asildi, %u klip yuklenmedi", i, path, b.models[i].clips_dropped);
  BINFO("model %u: %s (%u mesh, %u malzeme, %u doku, %u klip)", i, path, b.ups[i].mesh_count, b.ups[i].material_count, b.ups[i].texture_count, b.models[i].clip_count);
  return (int)i;
}
// ---- P1: kodla mesh -----------------------------------------------------------------------------------------------------
// Kurucu TEK ve sabit boyutlu (ayirma yok): 4096 kose, 8192 ucgen, 32 cokgen noktasi. Tavan dolunca ekleme REDDEDILIR, loglanir ve
// teng_mesh_rejected() ile okunur (sessiz kesme yok). bitir() modeli model_yukle ile ayni havuza (kMaxModels) koyar: spawn_model ile cizilir.
namespace {
constexpr uint32_t kMeshVerts = 4096, kMeshTris = 8192, kMeshPoly = 32;
struct MeshBuilder {
  Vec3 pos[kMeshVerts];
  Vec2 uv[kMeshVerts];
  uint32_t idx[kMeshTris * 3];
  uint32_t nv = 0, nt = 0;
  float poly[kMeshPoly * 2];
  uint32_t np = 0;
  Vec3 color{0.8f, 0.8f, 0.85f};
  bool open = false;
  uint32_t rejected = 0;
} mb;
bool mesh_tri_ekle(uint32_t a, uint32_t b, uint32_t c, const char *fn) {
  if (a >= mb.nv || b >= mb.nv || c >= mb.nv) { mb.rejected++; BERR("%s: ucgen indeksi (%u,%u,%u) kose sayisini (%u) asiyor", fn, a, b, c, mb.nv); return false; }
  if (mb.nt >= kMeshTris) { mb.rejected++; BERR("%s: ucgen tavani dolu (%u)", fn, kMeshTris); return false; }
  mb.idx[mb.nt * 3] = a; mb.idx[mb.nt * 3 + 1] = b; mb.idx[mb.nt * 3 + 2] = c; mb.nt++;
  return true;
}
int mesh_kose_ekle(Vec3 p, Vec2 t, const char *fn) {
  if (mb.nv >= kMeshVerts) { mb.rejected++; BERR("%s: kose tavani dolu (%u)", fn, kMeshVerts); return -1; }
  mb.pos[mb.nv] = p; mb.uv[mb.nv] = t;
  return (int)mb.nv++;
}
} // namespace
int teng_mesh_begin(void) {
  CALLF("teng_mesh_begin", "");
  if (!ready("teng_mesh_begin")) return 0;
  mb.nv = mb.nt = mb.np = 0; mb.rejected = 0; mb.color = Vec3{0.8f, 0.8f, 0.85f}; mb.open = true;
  return 1;
}
int teng_mesh_vertex(double x, double y, double z, double u, double v) {
  CALLF("teng_mesh_vertex", "(%.2f %.2f %.2f) uv (%.2f %.2f)", x, y, z, u, v);
  if (!mb.open) { BERR("teng_mesh_vertex: once teng_mesh_begin"); return -1; }
  return mesh_kose_ekle(Vec3{(float)x, (float)y, (float)z}, Vec2{(float)u, (float)v}, "teng_mesh_vertex");
}
int teng_mesh_tri(int a, int b, int c) {
  CALLF("teng_mesh_tri", "%d %d %d", a, b, c);
  if (!mb.open) { BERR("teng_mesh_tri: once teng_mesh_begin"); return 0; }
  if (a < 0 || b < 0 || c < 0) { mb.rejected++; BERR("teng_mesh_tri: negatif indeks (%d,%d,%d)", a, b, c); return 0; }
  return mesh_tri_ekle((uint32_t)a, (uint32_t)b, (uint32_t)c, "teng_mesh_tri") ? 1 : 0;
}
void teng_mesh_color(int64_t color) {
  CALLF("teng_mesh_color", "%08llx", (unsigned long long)color);
  if (!mb.open) { BERR("teng_mesh_color: once teng_mesh_begin"); return; }
  mb.color = color_of(color);
}
int teng_mesh_vertex_count(void) { return mb.open ? (int)mb.nv : 0; }
int teng_mesh_tri_count(void) { return mb.open ? (int)mb.nt : 0; }
int teng_mesh_rejected(void) { return (int)mb.rejected; }
int teng_mesh_poly_point(double x, double z) {
  CALLF("teng_mesh_poly_point", "(%.2f %.2f)", x, z);
  if (!mb.open) { BERR("teng_mesh_poly_point: once teng_mesh_begin"); return 0; }
  if (mb.np >= kMeshPoly) { mb.rejected++; BERR("teng_mesh_poly_point: nokta tavani dolu (%u)", kMeshPoly); return (int)mb.np; }
  mb.poly[mb.np * 2] = (float)x; mb.poly[mb.np * 2 + 1] = (float)z; mb.np++;
  return (int)mb.np;
}
// Biriken noktalari (XZ) yukseklik kadar kati yapar (h <= 0: yalniz ust yuz, y=0). Ust +Y, taban -Y, yan yuzler dis normalli. Noktalari temizler.
// Donus: eklenen ucgen sayisi; 0 = gecersiz cokgen ya da tavan (hicbir sey eklenmez).
int teng_mesh_poly_extrude(double h) {
  CALLF("teng_mesh_poly_extrude", "h %.2f", h);
  if (!mb.open) { BERR("teng_mesh_poly_extrude: once teng_mesh_begin"); return 0; }
  const uint32_t n = mb.np;
  mb.np = 0;
  uint32_t tri[(kMeshPoly - 2) * 3];
  const uint32_t nt = content::polygon_triangulate_xz(mb.poly, n, tri);
  if (!nt) { mb.rejected++; BERR("teng_mesh_poly_extrude: gecersiz cokgen (%u nokta, alan ~ 0 ya da NaN)", n); return 0; }
  const float y1 = (float)(h > 0 ? h : 0);
  const bool kati = h > 0;
  const uint32_t ek_kose = n + (kati ? n + 4 * n : 0), ek_tri = nt + (kati ? nt + 2 * n : 0);
  if (mb.nv + ek_kose > kMeshVerts || mb.nt + ek_tri > kMeshTris) { mb.rejected++; BERR("teng_mesh_poly_extrude: tavan (kose %u+%u/%u, ucgen %u+%u/%u)", mb.nv, ek_kose, kMeshVerts, mb.nt, ek_tri, kMeshTris); return 0; }
  // normal +Y olacak sekilde sirala: kapaklarin sarimi yukaridan CCW; yan yuzler icin noktalarin kendisi de ayni yonde gezilmeli.
  float alan2 = 0;
  for (uint32_t i = 0; i < n; i++) { const uint32_t j = (i + 1) % n; alan2 += (mb.poly[2 * i + 1] - mb.poly[2 * j + 1]) * (mb.poly[2 * i] + mb.poly[2 * j]); }
  const uint32_t ust0 = mb.nv;
  for (uint32_t i = 0; i < n; i++) mesh_kose_ekle(Vec3{mb.poly[2 * i], y1, mb.poly[2 * i + 1]}, Vec2{mb.poly[2 * i], mb.poly[2 * i + 1]}, "cokgen");
  for (uint32_t i = 0; i < nt; i++) mesh_tri_ekle(ust0 + tri[3 * i], ust0 + tri[3 * i + 1], ust0 + tri[3 * i + 2], "cokgen");
  if (kati) {
    const uint32_t alt0 = mb.nv;
    for (uint32_t i = 0; i < n; i++) mesh_kose_ekle(Vec3{mb.poly[2 * i], 0, mb.poly[2 * i + 1]}, Vec2{mb.poly[2 * i], mb.poly[2 * i + 1]}, "cokgen");
    for (uint32_t i = 0; i < nt; i++) mesh_tri_ekle(alt0 + tri[3 * i], alt0 + tri[3 * i + 2], alt0 + tri[3 * i + 1], "cokgen");   // taban: ters sarim (-Y)
    for (uint32_t i = 0; i < n; i++) {                                                      // yan yuz: kenar basina ayri 4 kose (sert kenar)
      uint32_t a = i, b = (i + 1) % n;
      if (alan2 < 0) std::swap(a, b);                                                       // noktalar saat yonundeyse kenari ters gez
      const float ax = mb.poly[2 * a], az = mb.poly[2 * a + 1], bx = mb.poly[2 * b], bz = mb.poly[2 * b + 1];
      const float len = std::sqrt((bx - ax) * (bx - ax) + (bz - az) * (bz - az));
      const uint32_t q = mb.nv;
      mesh_kose_ekle(Vec3{ax, 0, az}, Vec2{0, 0}, "cokgen"); mesh_kose_ekle(Vec3{bx, 0, bz}, Vec2{len, 0}, "cokgen");
      mesh_kose_ekle(Vec3{bx, y1, bz}, Vec2{len, y1}, "cokgen"); mesh_kose_ekle(Vec3{ax, y1, az}, Vec2{0, y1}, "cokgen");
      mesh_tri_ekle(q, q + 1, q + 2, "cokgen"); mesh_tri_ekle(q, q + 2, q + 3, "cokgen");
    }
  }
  return (int)ek_tri;
}
// Kurulan mesh'i modele cevirip GPU'ya yukler. Donus: model tutamaci (spawn_model ile cizilir), -1 hata (bos/gecersiz/kapasite). Kurucu kapanir.
int teng_mesh_end(void) {
  CALLF("teng_mesh_end", "kose %u ucgen %u", mb.nv, mb.nt);
  if (!ready("teng_mesh_end")) return -1;
  if (!mb.open) { BERR("teng_mesh_end: once teng_mesh_begin"); return -1; }
  mb.open = false;
  Bridge &b = *g;
  if (b.model_count >= kMaxModels) { b.model_rejected++; BERR("teng_mesh_end: model kapasitesi dolu (%u)", kMaxModels); return -1; }
  const uint32_t i = b.model_count;
  b.models[i] = content::Model{};
  if (!b.model_tmp_ok && b.sys.remaining() > (kModelTmpBytes + (64u << 20)))
    b.model_tmp_ok = b.sys.carve(b.model_tmp, kModelTmpBytes, "model_yukleme", OverflowPolicy::ReturnNull);
  const size_t arena0 = b.sys.used();
  static content::Model tmp_m;
  static content::UploadedModel tmp_u;
  tmp_m = content::Model{};
  if (b.model_tmp_ok) {
    b.model_tmp.reset();
    if (!content::mesh_from_triangles(b.model_tmp, mb.pos, mb.uv, mb.nv, mb.idx, mb.nt, mb.color, &tmp_m)) { BERR("teng_mesh_end: %s", tmp_m.error); b.model_tmp.reset(); return -1; }
    if (!content::upload_model(b.ren, b.model_tmp, tmp_m, &tmp_u)) { b.model_tmp.reset(); BERR("teng_mesh_end: GPU'ya yuklenemedi"); return -1; }
    if (!content::model_compact(b.sys, tmp_m, &b.models[i]) || !content::uploaded_model_copy(b.sys, tmp_u, &b.ups[i])) { b.model_tmp.reset(); BERR("teng_mesh_end: kalici kopya icin arena dolu"); return -1; }
    b.model_tmp_bytes += b.model_tmp.used();
    b.model_tmp.reset();
  } else {
    if (!content::mesh_from_triangles(b.sys, mb.pos, mb.uv, mb.nv, mb.idx, mb.nt, mb.color, &b.models[i])) { BERR("teng_mesh_end: %s", b.models[i].error); return -1; }
    if (!content::upload_model(b.ren, b.sys, b.models[i], &b.ups[i])) { BERR("teng_mesh_end: GPU'ya yuklenemedi"); return -1; }
  }
  b.model_arena_bytes += b.sys.used() - arena0;
  b.model_count++;
  BINFO("mesh modeli %u: %u kose, %u ucgen (kodla uretildi)", i, mb.nv, mb.nt);
  return (int)i;
}
// ---- A5: morph target ---------------------------------------------------------------------------------------------------
// glTF morph hedefleri (POSITION farki) iskeletsiz mesh'te. Agirlik varlik basina; ilk teng_morph_weight varliga KOPYA mesh'ler (renderer dinamik mesh,
// kare basina tampon) verir ve model onlarla cizilir (LOD'suz). Havuz 16 yuva; dolunca varlik taban sekille kalir ve teng_morph_reddedilen sayar.
// Yuva alma (morph_acquire) render dongusunun ustunde: morph klibi (weights izi) yuvayi ilk karede kendisi alir.
int teng_model_morph_count(int asset) {
  CALLF("teng_model_morph_count", "%d", asset);
  if (!ready("teng_model_morph_count")) return 0;
  if (asset < 0 || (uint32_t)asset >= g->model_count) { BERR("teng_model_morph_count: model %d yok (%u yuklu)", asset, g->model_count); return 0; }
  uint32_t n = 0;
  const content::Model &m = g->models[asset];
  for (uint32_t i = 0; i < m.mesh_count; i++) if (m.meshes[i].morph_count > n) n = m.meshes[i].morph_count;
  return (int)n;
}
void teng_morph_weight(int id, int target, double w) {
  CALLF("teng_morph_weight", "#%d hedef %d w %.3f", id, target, w);
  if (!ready("teng_morph_weight")) return;
  const int s = slot_of(id, "teng_morph_weight");
  if (s < 0) return;
  Ent &e = g->ents[s];
  if (e.kind != Kind::Model || e.asset < 0 || (uint32_t)e.asset >= g->model_count) { BERR("teng_morph_weight: #%d bir model varligi degil", id); return; }
  const int n = teng_model_morph_count(e.asset);
  if (n == 0) { BERR("teng_morph_weight: model %d'de morph hedefi yok", e.asset); return; }
  if (target < 0 || target >= n) { BERR("teng_morph_weight: hedef %d aralik disi (modelde %d hedef)", target, n); return; }
  if (!(w == w)) { BERR("teng_morph_weight: agirlik NaN"); return; }
  Bridge::MorphSlot *ms = morph_acquire(*g, e, "teng_morph_weight");
  if (!ms) return;
  if (ms->w[target] != (float)w) { ms->w[target] = (float)w; ms->dirty = true; }
}
double teng_morph_get(int id, int target) {
  const int s = slot_of(id, "teng_morph_get");
  if (s < 0) return 0.0;
  const Ent &e = g->ents[s];
  if (e.morph < 0 || target < 0 || (uint32_t)target >= content::kModelMaxMorph) return 0.0;
  return g->morphs[e.morph].w[target];
}
int teng_morph_rejected(void) { return g ? (int)g->morph_rejected : 0; }
int teng_model_lod(int asset, double lod1, double lod2) {
  CALLF("teng_model_lod", "model %d lod1 %.2f lod2 %.2f", asset, lod1, lod2);
  if (!ready("teng_model_lod")) return 0;
  if (asset < 0 || (uint32_t)asset >= g->model_count) { BERR("teng_model_lod: model %d yok (%u yuklu)", asset, g->model_count); return 0; }
  if (!(lod1 >= 0.0) || !(lod2 >= 0.0)) { BERR("teng_model_lod: mesafe negatif ya da NaN (%.2f, %.2f)", lod1, lod2); return 0; }
  if (lod1 > 0.0 && lod2 > 0.0 && lod2 < lod1) { BERR("teng_model_lod: lod2 (%.2f) lod1'den (%.2f) kucuk", lod2, lod1); return 0; }
  g->models[asset].lod_distance1 = (float)lod1;
  g->models[asset].lod_distance2 = (float)lod2;
  return 1;
}
static content::DeviceTier kopru_tier() { return content::device_tier_classify(g && g->inited ? g->dev.caps().device_name : "", 0); }
int teng_device_tier(void) { return (int)kopru_tier(); }
int teng_skin_budget(void) { return (int)content::device_tier_profile(kopru_tier()).skinned_vertex_budget; }
int teng_skin_verts(void) { return g ? (int)g->ren.stats().skin_verts : 0; }
int teng_spawn_model(int asset, double x, double y, double z, double scale, int64_t tint) {
  CALLF("teng_spawn_model", "model %d (%.2f %.2f %.2f) x%.2f", asset, x, y, z, scale);
  if (!ready("teng_spawn_model")) return 0;
  if (asset < 0 || (uint32_t)asset >= g->model_count) { BERR("teng_spawn_model: model %d yok (%u yuklu)", asset, g->model_count); return 0; }
  const int s = alloc_slot(Kind::Model);
  if (s < 0) return 0;
  Ent &e = g->ents[s];
  e.pos = {(float)x, (float)y, (float)z}; e.asset = asset; e.scale = (float)(scale > 0 ? scale : 1.0); e.color = color_of(tint);
  const int id = make_id((uint32_t)s);
  BDBG("model varligi #%d (model %d) (%.2f %.2f %.2f)", id, asset, x, y, z);
  return id;
}
int teng_spawn_light(double x, double y, double z, int64_t color, double intensity, double radius) {
  CALLF("teng_spawn_light", "(%.2f %.2f %.2f) %08llx x%.2f r%.2f", x, y, z, (unsigned long long)color, intensity, radius);
  if (!ready("teng_spawn_light")) return 0;
  const int s = alloc_slot(Kind::Light);
  if (s < 0) return 0;
  Ent &e = g->ents[s];
  e.pos = {(float)x, (float)y, (float)z}; e.color = color_of(color); e.intensity = (float)intensity; e.light_radius = (float)(radius > 0 ? radius : 5.0);
  const int id = make_id((uint32_t)s);
  BDBG("isik #%d (%.2f %.2f %.2f) x%.2f r%.2f (renderer siniri %u)", id, x, y, z, intensity, radius, renderer::Renderer::kMaxPointLights);
  return id;
}
void teng_despawn(int id) {
  CALLF("teng_despawn", "#%d", id);
  const int32_t s = slot_of(id, "teng_despawn");
  if (s < 0) return;
  Ent &e = g->ents[s];
  // Kendi bitir'inin icinden `sil(id)`: distaki sil bitir donunce tamamlar.
  // Burada serbest birakmak distakine OLU bir yuva birakirdi (cift serbest).
  if (e.dying) { BDBG("sil #%d: zaten siliniyor (bitir icinden) — distaki sil tamamlar", id); return; }
  BDBG("sil #%d (%s)", id, kind_name(e.kind));
  if (e.bound >= 0) {
    // Bagli betige `_bitir`, YIKIMDAN ONCE: varlik bitir boyunca sorgulanabilir.
    e.dying = true;
    bound_unbind_fire(*g, (uint32_t)s, "sil");
  }
  free_slot((uint32_t)s);
}
int teng_alive(int id) {
  if (!g || id <= 0) return 0;
  const uint32_t slot = (uint32_t)id & 0xFFFFu, gen = (uint32_t)id >> 16;
  return slot < kMaxEntities && g->ents[slot].alive && g->ents[slot].gen == gen ? 1 : 0;
}
int teng_count(void) { return g ? (int)g->ent_alive : 0; }
double teng_x(int id) { const int32_t s = slot_of(id, "teng_x"); return s < 0 ? 0 : ent_pos(g->ents[s]).x; }
double teng_y(int id) { const int32_t s = slot_of(id, "teng_y"); return s < 0 ? 0 : ent_pos(g->ents[s]).y; }
double teng_z(int id) { const int32_t s = slot_of(id, "teng_z"); return s < 0 ? 0 : ent_pos(g->ents[s]).z; }
void teng_set_pos(int id, double x, double y, double z) {
  CALLF("teng_set_pos", "#%d (%.2f %.2f %.2f)", id, x, y, z);
  const int32_t s = slot_of(id, "teng_set_pos");
  if (s < 0) return;
  Ent &e = g->ents[s];
  e.pos = {(float)x, (float)y, (float)z};
  // Tetik TASINIR, yeniden kurulmaz: yeniden kurmak icerde duran her govde
  // icin sahte bir "girdi" uretirdi (olculdu: physics_sensor_move_keeps_contacts).
  if (e.sensor && e.body.valid()) { g->phys.move_sensor(e.body, e.pos, yaw_quat(e.yaw_deg)); return; }
  if (e.kind == Kind::Character) { g->phys.set_character_position(e.ch, e.pos); return; } // ayak konumu, hiz sifir
  // Sabit / kinematik govde YERINDE isinlanir (Geri bildirim #11): eskiden her
  // cagri govdeyi silip yeniden kuruyordu (sekil + govde ayirmasi, yeni kimlik).
  if (e.body.valid() && !e.dynamic && g->phys.set_transform(e.body, e.pos, yaw_quat(e.yaw_deg))) {
    e.kin_pending = false;
    e.kin_moving = false;
    g->teleports_inplace++;
    return;
  }
  if (e.body.valid()) { // DINAMIK: yeniden kurulur (hiz sifirlanir; Jolt kimligi degisir)
    g->teleports_rebuilt++;
    bmap_drop(e.body);
    g->phys.remove(e.body);
    e.body = sim::BodyId{};
    if (!make_body(e, "teng_set_pos")) BERR("teng_set_pos: govde yeniden kurulamadi #%d", id);
    else BTRACE("#%d govde yeniden kuruldu (isinlama)", id);
  }
}
void teng_set_color(int id, int64_t color) {
  CALLF("teng_set_color", "#%d %08llx", id, (unsigned long long)color);
  const int32_t s = slot_of(id, "teng_set_color");
  if (s >= 0) g->ents[s].color = color_of(color);
}
void teng_set_scale(int id, double sc) {
  CALLF("teng_set_scale", "#%d %.2f", id, sc);
  const int32_t s = slot_of(id, "teng_set_scale");
  if (s < 0) return;
  if (sc <= 0) { BERR("teng_set_scale: olcek pozitif olmali (%.2f)", sc); return; }
  g->ents[s].scale = (float)sc;
  if (g->ents[s].body.valid()) BDBG("teng_set_scale #%d: gorsel olcek degisti, fizik govdesi ayni kaldi", id);
}
void teng_set_mirror(int id, int on) {
  CALLF("teng_set_mirror", "#%d %d", id, on);
  const int32_t s = slot_of(id, "teng_set_mirror");
  if (s < 0) return;
  if (on && !g->ren.ensure_mirror_pipelines()) {
    BERR("teng_set_mirror #%d: sarimi ters boru hatlari yok (%s) — aynasiz cizilir", id, g->ren.mirror_error());
    return;
  }
  g->ents[s].mirror = on != 0;
}
void teng_set_yaw(int id, double yaw_deg) {
  CALLF("teng_set_yaw", "#%d %.1f", id, yaw_deg);
  const int32_t s = slot_of(id, "teng_set_yaw");
  if (s < 0) return;
  Ent &e = g->ents[s];
  e.yaw_deg = (float)yaw_deg;
  if (e.sensor && e.body.valid()) { g->phys.move_sensor(e.body, e.pos, yaw_quat(e.yaw_deg)); return; }
  if (e.kind == Kind::Character) return; // kapsul dik eksende simetrik: yaw yalniz cizimde
  if (e.body.valid() && !e.dynamic && !g->phys.set_transform(e.body, ent_pos(e), yaw_quat(e.yaw_deg))) {
    bmap_drop(e.body); g->phys.remove(e.body); e.body = sim::BodyId{}; make_body(e, "teng_set_yaw");
  }
}
// Karakterde hiz ic govdeden DEGIL karakterden: ic govde isinlanarak tasinir, kendi hizi hep sifir.
static Vec3 ent_vel(const Ent &e) {
  if (e.kind == Kind::Character) return g->phys.character_velocity(e.ch);
  return e.body.valid() ? g->phys.linear_velocity(e.body) : Vec3{0, 0, 0};
}
double teng_vx(int id) { const int32_t s = slot_of(id, "teng_vx"); return s < 0 ? 0 : ent_vel(g->ents[s]).x; }
double teng_vy(int id) { const int32_t s = slot_of(id, "teng_vy"); return s < 0 ? 0 : ent_vel(g->ents[s]).y; }
double teng_vz(int id) { const int32_t s = slot_of(id, "teng_vz"); return s < 0 ? 0 : ent_vel(g->ents[s]).z; }
void teng_set_velocity(int id, double vx, double vy, double vz) {
  CALLF("teng_set_velocity", "#%d (%.2f %.2f %.2f)", id, vx, vy, vz);
  const int32_t s = slot_of(id, "teng_set_velocity");
  if (s < 0) return;
  Ent &e = g->ents[s];
  if (e.kind == Kind::Character) { BERR("teng_set_velocity: #%d karakter — hizi eng_character_move verir (yatay istek + zipla)", id); return; }
  if (!e.body.valid() || !(e.dynamic || e.kinematic)) { BERR("teng_set_velocity: #%d dinamik ya da kinematik govde degil (%s)", id, kind_name(e.kind)); return; }
  // Kinematikte SABIT hiz (hareketli platform): bekleyen hedef iptal.
  if (e.kinematic) { e.kin_pending = false; e.kin_moving = false; }
  g->phys.set_linear_velocity(e.body, {(float)vx, (float)vy, (float)vz});
}
void teng_impulse(int id, double ix, double iy, double iz) {
  CALLF("teng_impulse", "#%d (%.2f %.2f %.2f)", id, ix, iy, iz);
  const int32_t s = slot_of(id, "teng_impulse");
  if (s < 0) return;
  Ent &e = g->ents[s];
  if (e.kind == Kind::Character) { BERR("teng_impulse: #%d karakter — hizi eng_character_move verir (yatay istek + zipla)", id); return; }
  if (!e.body.valid() || !e.dynamic) { BERR("teng_impulse: #%d dinamik govde degil (%s)", id, kind_name(e.kind)); return; }
  const Vec3 v = g->phys.linear_velocity(e.body);
  g->phys.set_linear_velocity(e.body, {v.x + (float)ix, v.y + (float)iy, v.z + (float)iz});
}
int teng_is_dynamic(int id) { const int32_t s = slot_of(id, "teng_is_dynamic"); return s >= 0 && g->ents[s].dynamic ? 1 : 0; }
// Carpisma gruplari (Geri bildirim #25): sim::Physics::set_collision_group /
// set_groups_collide. Grup varliga yazilir (yeniden kurulan govdeye tasinir).
int teng_collision_group(int id, int group) {
  CALLF("teng_collision_group", "#%d %d", id, group);
  const int32_t s = slot_of(id, "teng_collision_group");
  if (s < 0) return 0;
  Ent &e = g->ents[s];
  if (group < 0 || (uint32_t)group >= sim::Physics::kCollisionGroups) {
    BERR("teng_collision_group: grup %d sinir disi (0..%u)", group, sim::Physics::kCollisionGroups - 1);
    return 0;
  }
  if (e.kind == Kind::Character || !e.body.valid()) {
    BERR("teng_collision_group: #%d govdesi yok ya da karakter (%s)", id, kind_name(e.kind));
    return 0;
  }
  if (!g->phys.set_collision_group(e.body, (uint32_t)group)) { BERR("teng_collision_group: #%d grup yazilamadi", id); return 0; }
  e.cgroup = (uint8_t)group;
  return 1;
}
// Donme kilidi (Geri bildirim #26): sim::Physics::lock_rotation.
int teng_lock_rotation(int id, int lock) {
  CALLF("teng_lock_rotation", "#%d %d", id, lock);
  const int32_t s = slot_of(id, "teng_lock_rotation");
  if (s < 0) return 0;
  Ent &e = g->ents[s];
  if (!e.dynamic || !e.body.valid() || e.kind == Kind::Character) {
    BERR("teng_lock_rotation: #%d dinamik govde degil (%s)", id, kind_name(e.kind));
    return 0;
  }
  if (!g->phys.lock_rotation(e.body, lock != 0)) { BERR("teng_lock_rotation: #%d yazilamadi", id); return 0; }
  e.rot_lock = lock != 0;
  return 1;
}
int teng_rotation_locked(int id) {
  const int32_t s = slot_of(id, "teng_rotation_locked");
  return s >= 0 && g->ents[s].body.valid() && g->phys.rotation_locked(g->ents[s].body) ? 1 : 0;
}
int teng_collision_group_of(int id) {
  const int32_t s = slot_of(id, "teng_collision_group_of");
  return s < 0 ? 0 : (int)g->ents[s].cgroup;
}
int teng_collision_pair(int a, int b, int collide) {
  CALLF("teng_collision_pair", "%d %d %d", a, b, collide);
  if (!ready("teng_collision_pair")) return 0;
  const uint32_t n = sim::Physics::kCollisionGroups;
  if (a < 0 || b < 0 || (uint32_t)a >= n || (uint32_t)b >= n) { BERR("teng_collision_pair: grup %d/%d sinir disi (0..%u)", a, b, n - 1); return 0; }
  if (a == 0 && b == 0 && !collide) { BERR("teng_collision_pair: (0, 0) kapatilamaz — grupsuz govdeler hep carpisir; once bir gruba al"); return 0; }
  g->phys.set_groups_collide((uint32_t)a, (uint32_t)b, collide != 0);
  BDBG("carpisma cifti %d-%d: %s", a, b, collide ? "carpisir" : "gecer");
  return 1;
}
int teng_collision_pair_on(int a, int b) {
  if (!g || !g->inited || a < 0 || b < 0) return 1;
  return g->phys.groups_collide((uint32_t)a, (uint32_t)b) ? 1 : 0;
}
// Kopru varligini gizle/goster: gizli varlik cizilmez (isik varligiysa isigi
// da eklenmez), fizik govdesi ve diger her sey ayni kalir.
void teng_set_visible(int id, int visible) {
  CALLF("teng_set_visible", "#%d %d", id, visible);
  const int32_t s = slot_of(id, "teng_set_visible");
  if (s >= 0) g->ents[s].hidden = visible == 0;
}
int teng_visible(int id) { const int32_t s = slot_of(id, "teng_visible"); return s >= 0 && !g->ents[s].hidden ? 1 : 0; }
// Cizim yolundaki (draw_world) olcekle ayni hesap: model ent_matrix * scale(e.scale).
double teng_drawn_height(int id) {
  const int32_t s = slot_of(id, "teng_drawn_height");
  if (s < 0) return 0;
  const Ent &e = g->ents[s];
  if (e.hidden) return 0;
  switch (e.kind) {
  case Kind::Box: return e.half.y * 2.0 * e.scale;
  case Kind::Sphere: return e.radius * 2.0 * e.scale;
  case Kind::Character: return e.height * e.scale;
  case Kind::Model:
    if (e.asset < 0 || (uint32_t)e.asset >= g->model_count) return 0;
    return (double)(g->models[e.asset].bounds_max.y - g->models[e.asset].bounds_min.y) * e.scale;
  default: return 0;
  }
}
int teng_is_kinematic(int id) { const int32_t s = slot_of(id, "teng_is_kinematic"); return s >= 0 && g->ents[s].kinematic ? 1 : 0; }
void teng_kinematic_move(int id, double x, double y, double z) {
  CALLF("teng_kinematic_move", "#%d (%.2f %.2f %.2f)", id, x, y, z);
  const int32_t s = slot_of(id, "teng_kinematic_move");
  if (s < 0) return;
  Ent &e = g->ents[s];
  if (!e.kinematic || !e.body.valid()) { BERR("teng_kinematic_move: #%d kinematik govde degil (%s) — eng_spawn_kinematic_* ile uret", id, kind_name(e.kind)); return; }
  e.kin_target = {(float)x, (float)y, (float)z};
  e.pos = e.kin_target; // sorgu/cizim fizikten okur; bu yalniz son istenen yer
  e.kin_pending = true;
}
int teng_awake(int id) {
  const int32_t s = slot_of(id, "teng_awake");
  if (s < 0) return 0;
  if (g->ents[s].kind == Kind::Character) return 1; // karakter her adimda guncellenir, uyumaz
  return g->ents[s].body.valid() && g->phys.is_active(g->ents[s].body) ? 1 : 0;
}

// --- model animasyonu -------------------------------------------------------
// Klip modele aittir (glTF animasyonu), varliga ATANIR. Atanmis klip her kare
// (render_frame) degerlendirilip draw_model'e verilir; klip yoksa model statik
// cizilir. Zaman ilerlemesi teng_frame_end'de, cizimden bagimsiz.
static const content::Model *model_of(int asset, const char *fn) {
  if (!ready(fn)) return nullptr;
  if (asset < 0 || (uint32_t)asset >= g->model_count) { BERR("%s: model %d yok (%u yuklu)", fn, asset, g->model_count); return nullptr; }
  return &g->models[asset];
}
static const content::ModelClip *clip_of(int asset, int clip, const char *fn) {
  const content::Model *m = model_of(asset, fn);
  if (!m) return nullptr;
  if (clip < 0 || (uint32_t)clip >= m->clip_count) { BERR("%s: model %d'de klip %d yok (%u klip)", fn, asset, clip, m->clip_count); return nullptr; }
  return &m->clips[clip];
}
int teng_model_clip_count(int asset) {
  CALLF("teng_model_clip_count", "%d", asset);
  const content::Model *m = model_of(asset, "teng_model_clip_count");
  return m ? (int)m->clip_count : 0;
}
double teng_model_clip_duration(int asset, int clip) {
  CALLF("teng_model_clip_duration", "%d/%d", asset, clip);
  const content::ModelClip *c = clip_of(asset, clip, "teng_model_clip_duration");
  return c ? c->duration : 0.0;
}
const char *teng_model_clip_name(int asset, int clip) {
  CALLF("teng_model_clip_name", "%d/%d", asset, clip);
  const content::ModelClip *c = clip_of(asset, clip, "teng_model_clip_name");
  return c ? c->name : "";
}
void teng_set_anim(int id, int clip, double speed, int loop) {
  CALLF("teng_set_anim", "#%d klip %d hiz %.2f %s", id, clip, speed, loop ? "dongu" : "tek");
  const int32_t s = slot_of(id, "teng_set_anim");
  if (s < 0) return;
  Ent &e = g->ents[s];
  if (e.kind != Kind::Model) { BERR("teng_set_anim: #%d model degil (%s); animasyon yalniz model varliklarinda", id, kind_name(e.kind)); return; }
  if (clip < 0) {
    if (e.anim_clip >= 0) BDBG("#%d animasyon kapatildi (statik cizime dondu)", id);
    e.anim_clip = -1;
    e.anim_time = 0;
    return;
  }
  const content::Model *m = model_of(e.asset, "teng_set_anim");
  if (!m) return;
  if ((uint32_t)clip >= m->clip_count) {
    BERR("teng_set_anim: #%d icin klip %d yok (model %d'de %u klip; glTF'te animasyon var mi?)", id, clip, e.asset, m->clip_count);
    return;
  }
  e.anim_clip = clip;
  e.anim_speed = (float)speed;
  e.anim_loop = loop != 0;
  e.anim_time = 0;
  e.anim_prev_clip = -1;   // acik gecis varsa iptal (set_anim = ANINDA degisim)
  BDBG("#%d animasyon: klip %d \"%s\" %.2f s, hiz %.2f, %s", id, clip, m->clips[clip].name, m->clips[clip].duration, speed, loop ? "dongulu" : "tek sefer");
  if (speed == 0.0) BDBG("#%d animasyon hizi 0: poz ilk karede donar (kasitli mi?)", id);
}
// A2 (docs/MODEL-ANIMASYON-PLANI.md): yumusak gecis. Su an calan klip `fade_s` saniyede yenisine karisarak dolar (smoothstep).
// Calan klip yoksa ya da fade_s <= 0: set_anim gibi ANINDA. Gecisin ortasinda yeni gecis istenirse onceki HEDEF klip kaynak olur
// (kaynak pozu yakalanmaz: o anda kucuk bir sicrama olabilir; sik tetiklenen oyunlarda gecisi bitirmeden tetiklememek temiz sonuc verir).
// Iki klip farkli iskelete aitse karisim yapilamaz, yeni klibe aninda gecilir (hata degil, BDBG).
void teng_anim_crossfade(int id, int clip, double speed, int loop, double fade_s) {
  CALLF("teng_anim_crossfade", "#%d klip %d hiz %.2f %s gecis %.2f s", id, clip, speed, loop ? "dongu" : "tek", fade_s);
  const int32_t s = slot_of(id, "teng_anim_crossfade");
  if (s < 0) return;
  Ent &e = g->ents[s];
  const int32_t onceki = e.anim_clip;
  const float onceki_zaman = e.anim_time, onceki_hiz = e.anim_speed;
  const bool onceki_dongu = e.anim_loop;
  teng_set_anim(id, clip, speed, loop);                  // dogrulama + yeni klibi kurar (hata varsa clip degismez)
  if (clip < 0 || e.anim_clip != clip || onceki < 0 || !(fade_s > 0.0)) return;
  const content::Model *m = model_of(e.asset, "teng_anim_crossfade");
  if (!m || onceki >= (int32_t)m->clip_count || m->clips[onceki].skin != m->clips[clip].skin) {
    BDBG("#%d gecis yapilamadi (onceki klip yok ya da farkli iskelet): aninda degisim", id);
    return;
  }
  e.anim_prev_clip = onceki;
  e.anim_prev_time = onceki_zaman;
  e.anim_prev_speed = onceki_hiz;
  e.anim_prev_loop = onceki_dongu;
  e.anim_fade = 0.0f;
  e.anim_fade_dur = (float)fade_s;
}
// --- A3 animator -----------------------------------------------------------------------------------------------------
static const char *animator_clip_name(void *user, uint32_t c) {
  const content::Model *m = static_cast<const content::Model *>(user);
  return c < m->clip_count ? m->clips[c].name : nullptr;
}
int teng_animator_set(int id, const char *path) {
  CALLF("teng_animator_set", "#%d %s", id, path ? path : "");
  const int32_t s = slot_of(id, "teng_animator_set");
  if (s < 0 || !path) return 0;
  Ent &e = g->ents[s];
  if (e.kind != Kind::Model) { BERR("teng_animator_set: #%d model degil (%s)", id, kind_name(e.kind)); return 0; }
  const content::Model *m = model_of(e.asset, "teng_animator_set");
  if (!m) return 0;
  // tanim: ayni dosya + ayni model daha once cozuldu mu
  int32_t di = -1;
  for (uint32_t i = 0; i < Bridge::kAnimDefs; i++)
    if (g->anim_defs[i].used && g->anim_defs[i].asset == e.asset && !std::strcmp(g->anim_defs[i].path, path)) { di = (int32_t)i; break; }
  if (di < 0) {
    for (uint32_t i = 0; i < Bridge::kAnimDefs; i++) if (!g->anim_defs[i].used) { di = (int32_t)i; break; }
    if (di < 0) { g->anim_rejected++; BERR("teng_animator_set: animator tanim havuzu dolu (%u)", Bridge::kAnimDefs); return 0; }
    std::FILE *f = std::fopen(path, "rb");
    if (!f) { BERR("teng_animator_set: dosya acilamadi: %s", path); return 0; }
    static char txt[64 * 1024];
    const size_t n = std::fread(txt, 1, sizeof txt - 1, f);
    std::fclose(f);
    sim::AnimatorError er;
    Bridge::AnimDefSlot &ds = g->anim_defs[di];
    if (!sim::animator_parse(txt, n, &ds.def, &er)) { BERR("teng_animator_set: %s satir %u: %s", path, er.line, er.msg); return 0; }
    if (!sim::animator_bind(&ds.def, animator_clip_name, const_cast<content::Model *>(m), m->clip_count, &er)) { BERR("teng_animator_set: %s: %s", path, er.msg); return 0; }
    std::snprintf(ds.path, sizeof ds.path, "%s", path);
    ds.asset = e.asset;
    ds.used = true;
  }
  // calisma yuvasi (varligin kendi yuvasi varsa yeniden kullanilir)
  int32_t ri = e.animator;
  if (ri < 0) {
    for (uint32_t i = 0; i < Bridge::kAnimRts; i++) if (!g->anim_rts[i].used) { ri = (int32_t)i; break; }
    if (ri < 0) { g->anim_rejected++; BERR("teng_animator_set: animator calisma havuzu dolu (%u)", Bridge::kAnimRts); return 0; }
  }
  Bridge::AnimRtSlot &rs = g->anim_rts[ri];
  rs.used = true;
  rs.def = di;
  sim::animator_reset(g->anim_defs[di].def, &rs.rt);
  e.animator = ri;
  e.anim_clip = -1; e.anim_prev_clip = -1;
  BDBG("#%d animator: %s (%u durum, %u gecis)", id, path, g->anim_defs[di].def.state_count, g->anim_defs[di].def.trans_count);
  return 1;
}
void teng_animator_clear(int id) {
  const int32_t s = slot_of(id, "teng_animator_clear");
  if (s < 0) return;
  Ent &e = g->ents[s];
  if (e.animator >= 0 && (uint32_t)e.animator < Bridge::kAnimRts) g->anim_rts[e.animator].used = false;
  e.animator = -1;
}
static Bridge::AnimRtSlot *animator_of(int id, const char *who) {
  const int32_t s = slot_of(id, who);
  if (s < 0) return nullptr;
  const Ent &e = g->ents[s];
  if (e.animator < 0 || !g->anim_rts[e.animator].used) { BERR("%s: #%d icin animator yok (once teng_animator_set)", who, id); return nullptr; }
  return &g->anim_rts[e.animator];
}
void teng_animator_param(int id, const char *name, double v) {
  CALLF("teng_animator_param", "#%d %s = %.3f", id, name ? name : "", v);
  Bridge::AnimRtSlot *rs = animator_of(id, "teng_animator_param");
  if (!rs || !name) return;
  const sim::AnimatorDef &d = g->anim_defs[rs->def].def;
  const int32_t p = sim::animator_param_index(d, name);
  if (p < 0 || d.params[p].trigger) { BERR("teng_animator_param: '%s' sayi parametresi degil / yok", name); return; }
  sim::animator_set(d, &rs->rt, p, (float)v);
}
void teng_animator_trigger(int id, const char *name) {
  CALLF("teng_animator_trigger", "#%d %s", id, name ? name : "");
  Bridge::AnimRtSlot *rs = animator_of(id, "teng_animator_trigger");
  if (!rs || !name) return;
  const sim::AnimatorDef &d = g->anim_defs[rs->def].def;
  const int32_t p = sim::animator_param_index(d, name);
  if (p < 0 || !d.params[p].trigger) { BERR("teng_animator_trigger: '%s' tetik degil / yok", name); return; }
  sim::animator_trigger(d, &rs->rt, p);
}
const char *teng_animator_state(int id) {
  const int32_t s = slot_of(id, "teng_animator_state");
  if (s < 0) return "";
  const Ent &e = g->ents[s];
  if (e.animator < 0 || !g->anim_rts[e.animator].used) return "";
  const Bridge::AnimRtSlot &rs = g->anim_rts[e.animator];
  return g->anim_defs[rs.def].def.states[rs.rt.cur].name;
}
const char *teng_animator_event(int id) {
  const int32_t s = slot_of(id, "teng_animator_event");
  if (s < 0) return "";
  const Ent &e = g->ents[s];
  if (e.animator < 0 || !g->anim_rts[e.animator].used) return "";
  Bridge::AnimRtSlot &rs = g->anim_rts[e.animator];
  const int32_t i = sim::animator_event_pop(&rs.rt);
  return i < 0 ? "" : g->anim_defs[rs.def].def.events[i].name;
}
int teng_animator_fading(int id) {
  const int32_t s = slot_of(id, "teng_animator_fading");
  if (s < 0) return 0;
  const Ent &e = g->ents[s];
  return (e.animator >= 0 && g->anim_rts[e.animator].used && g->anim_rts[e.animator].rt.prev >= 0) ? 1 : 0;
}

int teng_anim_fading(int id) {
  const int32_t s = slot_of(id, "teng_anim_fading");
  return s < 0 ? 0 : (g->ents[s].anim_prev_clip >= 0 ? 1 : 0);
}
double teng_anim_time(int id) { const int32_t s = slot_of(id, "teng_anim_time"); return s < 0 ? 0.0 : g->ents[s].anim_time; }
int teng_anim_done(int id) {
  const int32_t s = slot_of(id, "teng_anim_done");
  if (s < 0) return 0;
  const Ent &e = g->ents[s];
  if (e.anim_clip < 0 || e.anim_loop) return 0; // dongulu klip bitmez
  const content::Model *m = model_of(e.asset, "teng_anim_done");
  if (!m || (uint32_t)e.anim_clip >= m->clip_count) return 0;
  return e.anim_time >= m->clips[e.anim_clip].duration ? 1 : 0;
}

// --- girdi ----------------------------------------------------------------------
// Tus adi ONCE dogrulanir: girdi cihazi olmadigi icin erken donersek (headless,
// Android) yanlis yazilmis bir ad sessizce hep false doner ve "tus calismiyor"
// diye saatler gider. Ad hatasi her kipte loglanir.
// Oyun geri tusunu sordu: host'a "olayi tuket" (Android'de etkinlik kapanmaz).
static void back_listen_on(Bridge &b) {
  if (b.back_listen) return;
  b.back_listen = true;
  if (b.host.back_to_game) {
    b.host.back_to_game(b.host.user, true);
    BINFO("geri tusu OYUNA baglandi: Android'de geri etkinligi kapatmaz, oyuna bildirilir (cikis: eng_close)");
  }
}
// Klavyesi olmayan host'ta (Android) Esc = sistem geri tusu: Esc'i duraklat /
// geri diye isleyen oyun telefonda degisiklik istemez.
static bool back_is_esc(int c) { return c == 256 && g && !g->in && !g->headless && g->host.system; }
int teng_key_down(const char *name) {
  const int c = key_code(name);
  if (c < 0) { BERR("teng_key_down: bilinmeyen tus adi \"%s\" (W/A/S/D, SPACE, UP.., ESC, ENTER, SHIFT, 0-9)", name ? name : ""); return 0; }
  if (back_is_esc(c)) { back_listen_on(*g); return g->back_down || g->back_edge ? 1 : 0; }
  return g && ((g->in && g->cur_keys[c]) || c == g->key_inject_now) ? 1 : 0;
}
int teng_key_pressed(const char *name) {
  const int c = key_code(name);
  if (c < 0) { BERR("teng_key_pressed: bilinmeyen tus adi \"%s\" (W/A/S/D, SPACE, UP.., ESC, ENTER, SHIFT, 0-9)", name ? name : ""); return 0; }
  if (back_is_esc(c)) { back_listen_on(*g); return g->back_edge ? 1 : 0; }
  return g && ((g->in && g->cur_keys[c] && !g->prev_keys[c]) || c == g->key_inject_now) ? 1 : 0;
}
void teng_key_test_press(const char *name) {
  CALLF("teng_key_test_press", "%s", name ? name : "");
  if (!ready("teng_key_test_press")) return;
  const int c = key_code(name);
  if (c < 0) { BERR("teng_key_test_press: bilinmeyen tus adi \"%s\"", name ? name : ""); return; }
  g->key_inject_pending = c;
  BDBG("tus %s: basis kuyruklandi, sonraki kare basili", name);
}
int teng_app_paused(void) { return g && g->app_paused ? 1 : 0; }
int teng_safe_inset_left(void) { return g ? g->safe[0] : 0; }
int teng_safe_inset_top(void) { return g ? g->safe[1] : 0; }
int teng_safe_inset_right(void) { return g ? g->safe[2] : 0; }
int teng_safe_inset_bottom(void) { return g ? g->safe[3] : 0; }
void teng_debug_safe_insets(int left, int top, int right, int bottom) {
  if (!g) return;
  const int v[4] = {left, top, right, bottom};
  const bool kapali = left < 0 && top < 0 && right < 0 && bottom < 0;
  for (int k = 0; k < 4; k++) g->safe_debug[k] = kapali ? -1 : (v[k] < 0 ? 0 : v[k]);
}
int teng_low_memory_count(void) { return g ? (int)g->low_memory : 0; }
long long teng_debug_audio_callbacks(void) { return g && g->audio_ok ? (long long)g->mixer.stats().callbacks : -1; }
double teng_debug_audio_peak_channel(int ch) {
  if (!g || !g->audio_ok) return -1.0;
  const audio::MixerStats ms = g->mixer.stats();
  return ch == 0 ? ms.peak_l : (ch == 1 ? ms.peak_r : -1.0);
}
int teng_debug_clip_channels(int clip) {
  if (!g || clip < 0 || (uint32_t)clip >= g->clip_count) return -1;
  return (int)g->clips[clip].clip.channels;
}
long long teng_debug_sys_arena_used(void) { return g ? (long long)g->sys.used() : -1; }
double teng_debug_fog(int what) {
  if (!g) return -1.0;
  const renderer::Renderer::FogParams &f = g->ren.fog();
  switch (what) {
  case 0: return (double)(uint32_t)f.mode;
  case 1: return f.density;
  case 2: return f.color.x;
  case 3: return f.color.y;
  case 4: return f.color.z;
  default: return -1.0;
  }
}
void teng_debug_app_pause(int paused) {
  if (!g) return;
  g->app_pause_debug = true;
  g->app_pause_debug_on = paused != 0;
}
int teng_back_pressed(void) {
  if (!g) return 0;
  back_listen_on(*g);
  return g->back_edge ? 1 : 0;
}
void teng_back_test_press(void) {
  CALL("teng_back_test_press");
  if (!ready("teng_back_test_press")) return;
  g->back_inject++;
  BDBG("geri: basis kuyruklandi, sonraki kare eng_back_pressed true");
}
int teng_touch_count(void) { return g && g->touch ? (int)g->touch->count : 0; }
// Parmak KIMLIGI (M6): i, basili parmaklarin sikistirilmis dizini (teng_touch_x/y ile
// ayni sira); bir parmak kalkinca obur parmaklarin DIZINI kayar ama KIMLIGI kalir —
// joystick + dugme ayni anda, ayni cihazda iki oyuncu (Masa Duellosu) bunu ister.
int teng_touch_id(int i) {
  if (!g || !g->touch) return -1;
  uint32_t k = 0;
  for (uint32_t j = 0; j < platform::TouchState::kMax; j++) if (g->touch->pts[j].down) { if ((int)k == i) return g->touch->pts[j].id; k++; }
  return -1;
}
void teng_debug_touch(int id, double x, double y, int down) {
  if (!g) return;
  platform::TouchState &t = g->dbg_touch;
  g->dbg_touch_on = true;
  t.width = (float)(g->fb_w ? g->fb_w : 1); t.height = (float)(g->fb_h ? g->fb_h : 1);
  if (!down) { t.end(id); return; }
  if (t.find(id)) t.move(id, (float)x, (float)y); else t.begin(id, (float)x, (float)y);
}
double teng_touch_x(int i) {
  if (!g || !g->touch) return 0;
  uint32_t k = 0;
  for (uint32_t j = 0; j < platform::TouchState::kMax; j++) if (g->touch->pts[j].down) { if ((int)k == i) return g->touch->pts[j].x; k++; }
  return 0;
}
double teng_touch_y(int i) {
  if (!g || !g->touch) return 0;
  uint32_t k = 0;
  for (uint32_t j = 0; j < platform::TouchState::kMax; j++) if (g->touch->pts[j].down) { if ((int)k == i) return g->touch->pts[j].y; k++; }
  return 0;
}
double teng_stick_x(void) { return g ? g->stick.move.x : 0; }
double teng_stick_y(void) { return g ? g->stick.move.y : 0; }
int teng_stick_action(void) { return g && g->stick.action ? 1 : 0; }
int teng_stick_pressed(void) { return g && g->stick.action_down ? 1 : 0; }
void teng_stick_hold(int on) {
  CALLF("teng_stick_hold", "%d", on);
  if (!ready("teng_stick_hold")) return;
  g->stick.hold_action = on != 0;
}
int teng_stick_exclude(int i, double x, double y, double w, double h) {
  CALLF("teng_stick_exclude", "%d (%.0f %.0f %.0f %.0f)", i, x, y, w, h);
  if (!ready("teng_stick_exclude")) return 0;
  if (i < 0 || i >= (int)app::VirtualStick::kMaxExclude) {
    BERR("teng_stick_exclude: alan %d sinir disi (0..%u)", i, app::VirtualStick::kMaxExclude - 1);
    return 0;
  }
  app::VirtualStick::Rect &r = g->stick.exclude[i];
  if (w <= 0 || h <= 0) r = app::VirtualStick::Rect{};
  else r = app::VirtualStick::Rect{(float)x, (float)y, (float)w, (float)h};
  return 1;
}
void teng_stick_visible(int on) {
  CALLF("teng_stick_visible", "%d", on);
  if (!ready("teng_stick_visible")) return;
  g->stick_visible = on != 0;
}
double teng_look_dx(void) { return g ? g->stick.look_delta.x + g->mouse_look_dx : 0; }
double teng_mouse_x(void) { return g && g->in ? g->in->mouse_x : 0; }
double teng_mouse_y(void) { return g && g->in ? g->in->mouse_y : 0; }
int teng_mouse_down(int button) { return g && g->in && button >= 0 && button < 3 && g->in->mouse_down[button] ? 1 : 0; }

// --- HUD -------------------------------------------------------------------------
void teng_rect(double x, double y, double w, double h, int64_t color) {
  if (!ready("teng_rect")) return;
  Bridge &b = *g;
  if (!b.in_frame) { BERR("teng_rect: kare disinda (teng_frame_begin ile teng_frame_end arasinda cagir)"); return; }
  if (b.hud_n >= kMaxHud) { if (b.hud_n == kMaxHud) { BERR("HUD komut siniri (%u) asildi, fazlasi atlandi", kMaxHud); b.hud_n++; } return; }
  b.hud[b.hud_n++] = HudCmd{0, (float)x, (float)y, (float)w, (float)h, 1.0f, rgba_of(color), 0};
}
void teng_text(const char *s, double x, double y, double scale, int64_t color) {
  if (!ready("teng_text") || !s) return;
  Bridge &b = *g;
  if (!b.in_frame) { BERR("teng_text: kare disinda (teng_frame_begin ile teng_frame_end arasinda cagir)"); return; }
  if (b.hud_n >= kMaxHud) { if (b.hud_n == kMaxHud) { BERR("HUD komut siniri (%u) asildi", kMaxHud); b.hud_n++; } return; }
  const size_t n = std::strlen(s) + 1;
  if (b.hud_text_n + n > kHudTextBytes) { BERR("HUD metin tamponu doldu (%u bayt)", kHudTextBytes); return; }
  std::memcpy(b.hud_text + b.hud_text_n, s, n);
  b.hud[b.hud_n++] = HudCmd{1, (float)x, (float)y, 0, 0, (float)(scale > 0 ? scale : 1.0), rgba_of(color), b.hud_text_n};
  b.hud_text_n += (uint32_t)n;
}
// --- Arayuz resmi (M1) ------------------------------------------------------------
int teng_image_load(const char *path) {
  CALLF("teng_image_load", "%s", path ? path : "");
  if (!ready("teng_image_load") || !path) return -1;
  Bridge &b = *g;
  for (uint32_t i = 0; i < b.image_count; i++)
    if (std::strcmp(b.images[i].path, path) == 0) { BDBG("resim %u yeniden kullanildi: %s", i, path); return (int)i; }
  if (std::strlen(path) >= sizeof b.images[0].path) {
    b.image_rejected++;
    BERR("teng_image_load: yol cok uzun (%u bayt, en cok %u): %.80s...", (unsigned)std::strlen(path), (unsigned)sizeof b.images[0].path - 1, path);
    return -1;
  }
  if (b.image_count >= kMaxImages) { b.image_rejected++; BERR("teng_image_load: resim kapasitesi dolu (%u): %s", kMaxImages, path); return -1; }
  content::ImageRgba img;
  char err[128] = {0};
  if (!content::image_load_file(path, &img, err, sizeof err)) { BERR("resim yuklenemedi %s: %s", path, err); return -1; }
  // Renk verisi: sRGB doku (ornekleme dogrusal dondurur; ui.frag tepe rengini de
  // dogrusala cevirip carpar, yani resim ile ayni renkli dikdortgen ayni tonda cikar).
  const renderer::TextureHandle t = b.ren.create_texture(img.px, img.w, img.h, /*mipmaps=*/false, /*srgb=*/true);
  const bool opak = img.opaque;
  const uint32_t w = img.w, h = img.h;
  content::image_free(img);
  if (!t.valid()) { BERR("resim GPU'ya yuklenemedi (doku havuzu %u?): %s", kRenderMaxTextures, path); return -1; }
  const renderer::MaterialHandle m = b.ren.create_material(t, {1, 1, 1});
  if (!m.valid()) { BERR("resim malzemesi kurulamadi: %s", path); return -1; }
  const uint32_t i = b.image_count++;
  Bridge::ImageSlot &s = b.images[i];
  s.tex = t; s.mat = m; s.w = w; s.h = h; s.opaque = opak;
  std::snprintf(s.path, sizeof s.path, "%s", path);
  BINFO("resim %u: %s (%ux%u, %s)", i, path, w, h, opak ? "opak" : "alfali");
  return (int)i;
}
static bool image_ok(int h, const char *fn) {
  if (!ready(fn)) return false;
  if (h < 0 || (uint32_t)h >= g->image_count) { BERR("%s: resim %d yok (%u yuklu)", fn, h, g->image_count); return false; }
  return true;
}
int teng_image_w(int h) { return image_ok(h, "teng_image_w") ? (int)g->images[h].w : 0; }
int teng_image_h(int h) { return image_ok(h, "teng_image_h") ? (int)g->images[h].h : 0; }
void teng_image_uv(int h, double x, double y, double w, double hh, double u0, double v0, double u1, double v1, int64_t color) {
  if (!image_ok(h, "teng_image_uv")) return;
  Bridge &b = *g;
  if (!b.in_frame) { BERR("teng_image: kare disinda (teng_frame_begin ile teng_frame_end arasinda cagir)"); return; }
  if (b.hud_n >= kMaxHud) { if (b.hud_n == kMaxHud) { BERR("HUD komut siniri (%u) asildi, fazlasi atlandi", kMaxHud); b.hud_n++; } return; }
  HudCmd c{2, (float)x, (float)y, (float)w, (float)hh, 1.0f, rgba_of(color), (uint32_t)h};
  c.u0 = (float)u0; c.v0 = (float)v0; c.u1 = (float)u1; c.v1 = (float)v1;
  b.hud[b.hud_n++] = c;
}
void teng_image(int h, double x, double y, double w, double hh, int64_t color) { teng_image_uv(h, x, y, w, hh, 0, 0, 1, 1, color); }

// F3 (2026-12-04): DONDURME / PIVOT / AYNA. Aci DERECE, ekranda saat yonu (y asagi); pivot kutuya goreli (0..1; 0.5,0.5 =
// merkez, 0,0 = sol ust kose — disari da verilebilir: yorunge). ayna bit maskesi: 1 yatay (sag-sol), 2 dikey (ust-alt);
// ayna donmeden ONCE resmin kendi eksenlerinde uygulanir (UV takasi). Aci 0 + ayna 0 = teng_image_uv, bayt bayt ayni.
// Sonlu olmayan aci / pivot ya da 0..3 disi ayna HATA, cizim yok (sessiz bozuk cizim degil).
static void image_rot_push(int h, const char *fn, double x, double y, double w, double hh, double u0, double v0, double u1, double v1,
                           double angle_deg, double pivot_u, double pivot_v, int flip, int64_t color) {
  if (!image_ok(h, fn)) return;
  Bridge &b = *g;
  if (!std::isfinite(angle_deg) || !std::isfinite(pivot_u) || !std::isfinite(pivot_v)) { BERR("%s: aci / pivot sonlu degil", fn); return; }
  if (flip < 0 || flip > 3) { BERR("%s: ayna %d gecersiz (0 yok, 1 yatay, 2 dikey, 3 ikisi)", fn, flip); return; }
  if (!b.in_frame) { BERR("%s: kare disinda (teng_frame_begin ile teng_frame_end arasinda cagir)", fn); return; }
  if (flip & 1) { const double t = u0; u0 = u1; u1 = t; }
  if (flip & 2) { const double t = v0; v0 = v1; v1 = t; }
  const double a = std::fmod(angle_deg, 360.0);
  const uint32_t n0 = b.hud_n;
  teng_image_uv(h, x, y, w, hh, u0, v0, u1, v1, color);
  if (n0 >= kMaxHud || b.hud_n != n0 + 1) return; // tavan doldu: teng_image_uv soyledi (hud_n tavanda bir kez tasar — dizinin disi)
  if (flip) b.image_flip_draws++;
  if (a == 0.0) return;
  HudCmd &c = b.hud[b.hud_n - 1];
  c.rot = (float)(a * 3.14159265358979323846 / 180.0);
  c.px = (float)(x + w * pivot_u);
  c.py = (float)(y + hh * pivot_v);
}
void teng_image_rot(int h, double x, double y, double w, double hh, double angle_deg, double pivot_u, double pivot_v, int flip, int64_t color) {
  image_rot_push(h, "teng_image_rot", x, y, w, hh, 0, 0, 1, 1, angle_deg, pivot_u, pivot_v, flip, color);
}

// KIRPMA (WoE M2, 2026-11-08): kaydirilabilir listeler icin. Acik oldugu surece sonraki HUD cizimleri
// (dikdortgen, yazi, resim, 9 dilim, anlik-kip widget'lari) kutuya kesilir — CPU'da, renderer'da
// (Renderer::ui_clip). Ic ice en cok 8; kesisim alinir. Dokunma alanlari KIRPILMAZ: cagiran kutu
// disindaki ogeye dokunmayi kendisi yok sayar (kit_arayuz kaydirma kabi bunu yapar).
void teng_ui_clip(double x, double y, double w, double hh) {
  if (!ready("teng_ui_clip")) return;
  Bridge &b = *g;
  if (!b.in_frame) { BERR("teng_ui_clip: kare disinda"); return; }
  if (b.hud_n >= kMaxHud) return;
  b.hud[b.hud_n++] = HudCmd{3, (float)x, (float)y, (float)(w > 0 ? w : 0), (float)(hh > 0 ? hh : 0), 1.0f, 0, 0};
  b.clip_open++;
}
void teng_ui_clip_end(void) {
  if (!ready("teng_ui_clip_end")) return;
  Bridge &b = *g;
  if (!b.in_frame) { BERR("teng_ui_clip_end: kare disinda"); return; }
  if (b.clip_open == 0) { BERR("teng_ui_clip_end: acik kirpma yok"); return; }
  if (b.hud_n >= kMaxHud) return;
  b.hud[b.hud_n++] = HudCmd{4, 0, 0, 0, 0, 1.0f, 0, 0};
  b.clip_open--;
}
int teng_ui_clip_stat(int which) { // 0 kirpilan, 1 kesilen, 2 (F3) kesilemeyip kesilmeden cizilen donmus dortgen
  if (!ready("teng_ui_clip_stat")) return 0;
  return which == 0 ? (int)g->clip_last_clipped : which == 1 ? (int)g->clip_last_cut : which == 2 ? (int)g->clip_last_rot_uncut : 0;
}
// KARE HIZI SINIRI (WoE M5): yonetim ekraninda 60 fps pil yer. 0 = sinirsiz. Pencerede kare basinda
// uyunur; penceresizde uyunmaz ama uyku sayilir (teng_frame_cap_stat: 0 uyku sayisi, 1 toplam ms).
int teng_frame_cap(int fps) {
  if (!ready("teng_frame_cap")) return 0;
  if (fps < 0 || fps > 240) { BERR("teng_frame_cap: %d gecersiz (0..240)", fps); return 0; }
  g->frame_cap = fps;
  g->cap_last_ns = 0;
  BINFO("kare hizi siniri: %d%s", fps, fps == 0 ? " (kapali)" : " fps");
  return 1;
}
// METIN GIRISI (WoE M3): on=1 ekran klavyesini acar (Android) ve yazilanlari biriktirmeye baslar.
// teng_text_input_take: son cagridan beri yazilanlar UTF-8 ("\b" = silme, "\n" = enter).
int teng_text_input(int on) {
  if (!ready("teng_text_input")) return 0;
  Bridge &b = *g;
  if ((on != 0) == b.text_on) return 1;
  b.text_on = on != 0;
  b.text_n = 0; b.text_buf[0] = 0;
  if (b.host.soft_keyboard) b.host.soft_keyboard(b.host.user, b.text_on);
  BINFO("metin girisi %s%s", b.text_on ? "ACIK" : "kapali", b.host.soft_keyboard ? " (ekran klavyesi)" : "");
  return 1;
}
const char *teng_text_input_take(void) {
  if (!ready("teng_text_input_take")) return "";
  Bridge &b = *g;
  std::memcpy(b.text_out, b.text_buf, b.text_n + 1);
  b.text_n = 0; b.text_buf[0] = 0;
  return b.text_out;
}
// Penceresiz dogrulama: yazilmis gibi enjekte (UTF-8 metin). Betik dilleri kontrol karakteri yazamayabilir
// (TulparLang "\\b"yi 'b' okur): "<SIL>" silme, "<ENTER>" enter olarak cevrilir.
void teng_text_input_inject(const char *s) {
  if (!ready("teng_text_input_inject") || !s) return;
  Bridge &b = *g;
  if (!b.text_on) { BERR("teng_text_input_inject: metin girisi kapali"); return; }
  for (const char *p = s; *p;) {
    if (std::strncmp(p, "<SIL>", 5) == 0) { if (b.text_n + 1 < sizeof b.text_buf) b.text_buf[b.text_n++] = 8; p += 5; continue; }
    if (std::strncmp(p, "<ENTER>", 7) == 0) { if (b.text_n + 1 < sizeof b.text_buf) b.text_buf[b.text_n++] = 10; p += 7; continue; }
    if (b.text_n + 1 >= sizeof b.text_buf) { BERR("teng_text_input_inject: tampon dolu"); break; }
    b.text_buf[b.text_n++] = *p++;
  }
  b.text_buf[b.text_n] = 0;
  b.text_total++;
}
// Yazilanlari METNE UYGULAR ve tamponu bosaltir: silme (8) son UTF-8 karakteri siler, enter (10) metne
// girmez ama sayilir (teng_text_input_enter). Betik kontrol karakteri karsilastirmak zorunda kalmaz.
static uint32_t g_text_enter = 0;
const char *teng_text_apply(const char *old) {
  static char out[2048];
  g_text_enter = 0;
  if (!ready("teng_text_apply")) { out[0] = 0; return out; }
  Bridge &b = *g;
  size_t n = old ? std::strlen(old) : 0;
  if (n >= sizeof out) n = sizeof out - 1;
  if (n) std::memmove(out, old, n);
  for (uint32_t i = 0; i < b.text_n; i++) {
    const unsigned char c = (unsigned char)b.text_buf[i];
    if (c == 8) {
      while (n > 0) { n--; const unsigned char d = (unsigned char)out[n]; if (d < 0x80 || d >= 0xC0) break; }
    } else if (c == 10) { g_text_enter++; }
    else if (n + 1 < sizeof out) { out[n++] = (char)c; }
  }
  out[n] = 0;
  b.text_n = 0; b.text_buf[0] = 0;
  return out;
}
int teng_text_input_enter(void) { return (int)g_text_enter; }
// UTF-8 metnin son karakterini siler (silme tusu): devam baytlari (10xxxxxx) da gider. Statik tampon.
const char *teng_text_pop(const char *s) {
  static char out[2048];
  if (!s) { out[0] = 0; return out; }
  size_t n = std::strlen(s);
  if (n >= sizeof out) n = sizeof out - 1;
  std::memcpy(out, s, n);
  while (n > 0) {
    n--;
    const unsigned char c = (unsigned char)out[n];
    if (c < 0x80 || c >= 0xC0) break;
  }
  out[n] = 0;
  return out;
}
int teng_text_input_active(void) { return ready("teng_text_input_active") && g->text_on ? 1 : 0; }
int teng_frame_cap_stat(int which) {
  if (!ready("teng_frame_cap_stat")) return 0;
  return which == 0 ? (int)g->cap_sleeps : (int)(g->cap_sleep_us_total / 1000ull);
}

// 9 DILIM (F6, 2026-11-02). Oyun her paneli 9 ayri teng_image_uv FFI cagrisiyla ciziyordu
// (Kupler ile Kureler arayuz.tpr k_cerceve, telefonda FFI bedeli olculdu: Tuzaklar 8cv). Ayni
// geometri tek cagrida: kaynak bolge [u0,v0]-[u1,v1], kenar kaynakta `src_px` piksel, ekranda
// `edge` birim. Kose kutuya sigmazsa kutunun yarisina iner; 0.5 birimden ince orta seritler
// cizilmez. Komut SIRASI ve degerleri oyunun eski 9 cagrisiyla AYNI (piksel kapisi bunu sinar).
void teng_image_nine(int h, double x, double y, double w, double hh, double u0, double v0, double u1, double v1,
                     double src_px, double edge, int64_t color) {
  if (!image_ok(h, "teng_image_nine")) return;
  if (w <= 0 || hh <= 0) return;
  Bridge &b = *g;
  const Bridge::ImageSlot &im = b.images[h];
  double c = edge;
  if (c * 2.0 > w) c = w * 0.5;
  if (c * 2.0 > hh) c = hh * 0.5;
  const double du = src_px / (double)im.w, dv = src_px / (double)im.h;
  const double ua = u0, ub = u0 + du, uc = u1 - du, ud = u1;
  const double va = v0, vb = v0 + dv, vc = v1 - dv, vd = v1;
  const double x1 = x + c, x2 = x + w - c, y1 = y + c, y2 = y + hh - c;
  const double mw = x2 - x1, mh = y2 - y1;
  b.image_nine_calls++;
  teng_image_uv(h, x, y, c, c, ua, va, ub, vb, color);
  teng_image_uv(h, x2, y, c, c, uc, va, ud, vb, color);
  teng_image_uv(h, x, y2, c, c, ua, vc, ub, vd, color);
  teng_image_uv(h, x2, y2, c, c, uc, vc, ud, vd, color);
  if (mw > 0.5) {
    teng_image_uv(h, x1, y, mw, c, ub, va, uc, vb, color);
    teng_image_uv(h, x1, y2, mw, c, ub, vc, uc, vd, color);
  }
  if (mh > 0.5) {
    teng_image_uv(h, x, y1, c, mh, ua, vb, ub, vc, color);
    teng_image_uv(h, x2, y1, c, mh, uc, vb, ud, vc, color);
  }
  if (mw > 0.5 && mh > 0.5) teng_image_uv(h, x1, y1, mw, mh, ub, vb, uc, vc, color);
}

// ATLAS HUCRESI (F6). Resim izgaraya bolunur (hucre cell_w x cell_h piksel, soldan saga,
// yukaridan asagi numara; her kenardan `pad` piksel ice) ve hucre numarayla cizilir — oyun
// her ikon/portre icin UV hesabini kendisi yapiyordu. Izgara resmin boyuna sigmali.
int teng_image_grid(int h, int cell_w, int cell_h, int pad) {
  if (!image_ok(h, "teng_image_grid")) return 0;
  Bridge::ImageSlot &im = g->images[h];
  if (cell_w <= 0 || cell_h <= 0 || (uint32_t)cell_w > im.w || (uint32_t)cell_h > im.h || pad < 0 || pad * 2 >= cell_w || pad * 2 >= cell_h) {
    BERR("teng_image_grid: resim %d (%ux%u) icin gecersiz izgara %dx%d ic bosluk %d", h, im.w, im.h, cell_w, cell_h, pad);
    return 0;
  }
  im.cell_w = (uint32_t)cell_w; im.cell_h = (uint32_t)cell_h; im.cell_pad = (uint32_t)pad;
  return (int)((im.w / (uint32_t)cell_w) * (im.h / (uint32_t)cell_h));
}
// Alfa titretmesi (E1c, 2026-11-04): acilis isiltisi gibi dusuk alfali genis gecislerde 8 bitlik hedef halka
// cizer (penceresiz olculdu: 670 px'lik isiltida R kanali 4'er kod atliyordu). Renderer::set_ui_dither.
int teng_image_dither(int h, int on) {
  CALLF("teng_image_dither", "%d %d", h, on);
  if (!image_ok(h, "teng_image_dither")) return 0;
  if (!g->ren.set_ui_dither(g->images[h].mat, on != 0)) { BERR("teng_image_dither: resim %d malzemesi gecersiz", h); return 0; }
  BDBG("resim %d titretme %s", h, on ? "ACIK" : "kapali");
  return 1;
}
// Hucrenin UV'si; izgara yok / numara disarida HATA ve false.
static bool image_cell_uv(int h, int index, const char *fn, double *u0, double *v0, double *u1, double *v1) {
  if (!image_ok(h, fn)) return false;
  const Bridge::ImageSlot &im = g->images[h];
  if (im.cell_w == 0) { BERR("%s: resim %d icin izgara yok (once teng_image_grid)", fn, h); return false; }
  const uint32_t cols = im.w / im.cell_w, rows = im.h / im.cell_h;
  if (index < 0 || (uint32_t)index >= cols * rows) { BERR("%s: hucre %d yok (resim %d: %ux%u = %u hucre)", fn, index, h, cols, rows, cols * rows); return false; }
  const uint32_t cx = (uint32_t)index % cols, cy = (uint32_t)index / cols;
  const double iw = (double)im.w, ih = (double)im.h;
  *u0 = (double)(cx * im.cell_w + im.cell_pad) / iw; *v0 = (double)(cy * im.cell_h + im.cell_pad) / ih;
  *u1 = (double)((cx + 1) * im.cell_w - im.cell_pad) / iw; *v1 = (double)((cy + 1) * im.cell_h - im.cell_pad) / ih;
  return true;
}
void teng_image_cell(int h, int index, double x, double y, double w, double hh, int64_t color) {
  double u0, v0, u1, v1;
  if (!image_cell_uv(h, index, "teng_image_cell", &u0, &v0, &u1, &v1)) return;
  g->image_cell_calls++;
  teng_image_uv(h, x, y, w, hh, u0, v0, u1, v1, color);
}
// F3: atlas hucresi + donme / pivot / ayna (yuruyen karakter sola donunce ayna, donen ok, pervane).
void teng_image_cell_rot(int h, int index, double x, double y, double w, double hh, double angle_deg, double pivot_u, double pivot_v, int flip,
                         int64_t color) {
  double u0, v0, u1, v1;
  if (!image_cell_uv(h, index, "teng_image_cell_rot", &u0, &v0, &u1, &v1)) return;
  g->image_cell_calls++;
  image_rot_push(h, "teng_image_cell_rot", x, y, w, hh, u0, v0, u1, v1, angle_deg, pivot_u, pivot_v, flip, color);
}

// HUD metin genisligi: cizimle AYNI kural (shaping'li atlas metni tamamen kapsiyorsa onun genisligi, degilse font;
// buyuk olcekte SDF fontu — ortalanan baslik cizilenle ayni genislikte olculsun).
static float hud_text_width(Bridge &b, const char *s, float sc) {
  float w = 0;
  if (b.shaped_ok && b.shaped.width_covered(s, sc, &w)) return w;
  if (!b.font_ok) return 0.0f;
  if (hud_text_sdf(b, sc)) return b.font_sdf.text_width(s, sc * b.font.height() / b.font_sdf.height());
  return b.font.text_width(s, sc);
}
double teng_text_width(const char *s, double scale) { return g && s ? hud_text_width(*g, s, (float)(scale > 0 ? scale : 1.0)) : 0; }
int teng_text_table_add(const char *s) {
  if (!ready("teng_text_table_add") || !s) return false;
  Bridge &b = *g;
  if (b.shaped_ok) { BERR("teng_text_table_add: tablo zaten yuklendi (teng_text_table_load'dan ONCE ekle)"); return false; }
  const size_t n = std::strlen(s) + 1;
  if (b.text_table_n >= Bridge::kTextTableMax || b.text_table_bytes + n > Bridge::kTextTableBytes) {
    BERR("teng_text_table_add: metin tablosu dolu (%u metin / %u bayt)", Bridge::kTextTableMax, Bridge::kTextTableBytes);
    return false;
  }
  std::memcpy(b.text_table + b.text_table_bytes, s, n);
  b.text_table_off[b.text_table_n++] = b.text_table_bytes;
  b.text_table_bytes += (uint32_t)n;
  return true;
}
int teng_text_table_load(void) {
  CALLF("teng_text_table_load", "%u", g ? g->text_table_n : 0u);
  if (!ready("teng_text_table_load")) return false;
  Bridge &b = *g;
  if (b.in_frame) { BERR("teng_text_table_load: kare icinde (yukleme arenadan ayirir; kare disinda cagir)"); return false; }
  if (b.shaped_ok) { BERR("teng_text_table_load: zaten yuklendi"); return false; }
  if (!b.font_ok) { BERR("teng_text_table_load: font yok (HUD metni kapali)"); return false; }
  if (b.text_table_n == 0) { BERR("teng_text_table_load: tablo bos (once teng_text_table_add)"); return false; }
  const char *ptrs[Bridge::kTextTableMax];
  for (uint32_t i = 0; i < b.text_table_n; i++) ptrs[i] = b.text_table + b.text_table_off[i];
  b.shaped_ok = b.shaped.load(b.sys, b.ren, b.font_path, b.font.height(), ptrs, b.text_table_n, 1024);
  if (!b.shaped_ok) { BERR("teng_text_table_load: shaping'li font kurulamadi (%s)", b.font_path); return false; }
  BINFO("metin tablosu: %u metin, %u glif atlasta (shaping acik, %s)", b.text_table_n, b.shaped.atlas_glyphs(), b.font_path);
  return true;
}
int teng_text_shaped_stat(int which) {
  if (!ready("teng_text_shaped_stat")) return 0;
  const Bridge &b = *g;
  switch (which) {
    case 0: return (int)b.shaped_draws;
    case 1: return (int)b.shaped_fallbacks;
    case 2: return b.shaped_ok ? (int)b.shaped.atlas_glyphs() : 0;
    case 3: return (int)b.sdf_text_draws; // G8: olcek >= kSdfTextMinScale, SDF atlasiyla
    default: return 0;
  }
}

// --- anlik-kip (immediate mode) arayuz -------------------------------------------
// Yeni cizim yolu YOK: her widget teng_rect + teng_text kuyruklar. Durum tek
// yapida (Ui): isaretci + "hangi widget basili". Deger BETIKTE yasar (Tulpar'da
// cikti parametresi yok), widget YENI degeri dondurur.
static int64_t ui_shade(int64_t c, float f) {
  const int64_t a = c & 0xFF;
  int r = (int)(((c >> 24) & 0xFF) * f), gq = (int)(((c >> 16) & 0xFF) * f), b = (int)(((c >> 8) & 0xFF) * f);
  if (r > 255) r = 255;
  if (gq > 255) gq = 255;
  if (b > 255) b = 255;
  return ((int64_t)r << 24) | ((int64_t)gq << 16) | ((int64_t)b << 8) | a;
}
static bool ui_hit(double x, double y, double w, double h) {
  const Ui &u = g->ui;
  return u.px >= (float)x && u.px <= (float)(x + w) && u.py >= (float)y && u.py <= (float)(y + h);
}
// Kimlik = etiket ozeti (FNV-1a) + widget turu: cagri SIRASI degisse de (menu
// bir satir buyudu) basili widget kaymaz. Ayni karede ayni kimlik iki kez =
// gercek hata (iki parca tek durumu paylasir), loglanir.
static uint32_t ui_hash(const char *s, uint8_t kind) {
  uint32_t h = 2166136261u ^ ((uint32_t)kind * 16777619u);
  for (const char *p = s; p && *p; p++) { h ^= (uint8_t)*p; h *= 16777619u; }
  return h ? h : 1u;
}
static bool ui_frame(const char *fn) {
  if (!ready(fn)) return false;
  Bridge &b = *g;
  if (!b.in_frame) { BERR("%s: kare disinda (eng_frame_begin ile eng_frame_end arasinda cagir)", fn); return false; }
  if (!b.ui.begun || b.ui.begun_frame != b.frame) { BERR("%s: once eng_ui_begin cagrilmali (bu karede cagrilmadi)", fn); return false; }
  return true;
}
static uint32_t ui_use(const char *label, uint8_t kind, const char *fn) {
  Ui &u = g->ui;
  const uint32_t id = ui_hash(label ? label : "", kind);
  for (uint32_t i = 0; i < u.id_n && i < kMaxUiIds; i++)
    if (u.ids[i] == id) { BERR("%s: \"%s\" bu karede ikinci kez — ayni kimlik iki widget'a dusuyor (etiketi farklilastir)", fn, label ? label : ""); break; }
  if (u.id_n < kMaxUiIds) u.ids[u.id_n] = id;
  else if (u.id_n == kMaxUiIds) BERR("%s: kare basina widget siniri (%u) asildi, kimlik izlenmiyor", fn, kMaxUiIds);
  u.id_n++;
  u.widgets++;
  return id;
}
// Metin olcegi widget yuksekliginden: font cozunurluge gore yuklenir (1080p'de
// 28 px), o yuzden oran font yuksekligiyle kurulur. Font yoksa (HUD kapali)
// cizim atlanir ama TIKLAMA calisir — yerlesim testi sessizce bosa cikmasin.
static float ui_scale(double h) {
  const float fh = g->font_ok ? g->font.height() : 24.0f;
  float s = (float)h * 0.42f / (fh > 1.0f ? fh : 1.0f);
  if (s < 0.6f) s = 0.6f;
  if (s > 2.0f) s = 2.0f;
  return s;
}
// Kutunun ic genisligine sigdir (Geri bildirim #15): olcek yalniz yukseklikten
// geliyordu ve uzun etiket ("Savas Arabasi", 2240 piksellik 6 dugmelik cubukta)
// dugmeden TASIYORDU. Once kucult (yukseklik olceginin en az %55'ine kadar),
// yetmezse kod noktasi sinirinda kes + "..." (font'ta U+2026 yok, uc nokta ASCII).
// Ayirma yok: kirpilmis metin yigindaki sabit tamponda.
constexpr float kUiTextPad = 8.0f, kUiMinShrink = 0.55f;
static const char *ui_fit(const char *s, float avail, float *scale, char *buf, size_t cap) {
  const float w1 = hud_text_width(*g, s, 1.0f);
  if (w1 <= 0 || avail <= 0 || w1 * *scale <= avail) return s;
  const float floor_sc = *scale * kUiMinShrink;
  g->ui.text_shrunk++;
  if (w1 * floor_sc <= avail) { *scale = avail / w1; return s; }
  *scale = floor_sc;
  const float dots = g->font.text_width("...", floor_sc);
  size_t keep = 0;
  float used = 0;
  const char *p = s;
  while (*p) {
    const char *q = p;
    const uint32_t cp = content::Font::decode_utf8(&q);
    char one[8] = {0};
    const size_t n = (size_t)(q - p);
    if (n >= sizeof one) break;
    std::memcpy(one, p, n);
    (void)cp;
    const float cw = g->font.text_width(one, floor_sc);
    if (used + cw + dots > avail || keep + n + 4 > cap) break;
    used += cw;
    keep += n;
    p = q;
  }
  std::memcpy(buf, s, keep);
  std::memcpy(buf + keep, "...", 4);
  g->ui.text_clipped++;
  if (!g->ui.clip_warned) {
    g->ui.clip_warned = true;
    blog(1, "UYARI arayuz: \"%s\" kutuya sigmadi (%.0f px), en az olcekte de: \"%s\" diye kirpildi — kutuyu genislet ya da etiketi kisalt", s, avail, buf);
    g_log.warnings++;
  }
  return buf;
}
// align: 0 ortali, 1 sola yasli, 2 saga yasli. avail_w < 0: kutunun ic genisligi.
static void ui_text_box(const char *s, double x, double y, double w, double h, int64_t color, int align, float scale, float avail_w = -1.0f) {
  if (!s || !g->font_ok) return;
  char buf[256];
  const float avail = avail_w >= 0 ? avail_w : (float)w - 2.0f * kUiTextPad;
  s = ui_fit(s, avail, &scale, buf, sizeof buf);
  const float tw = hud_text_width(*g, s, scale), th = g->font.height() * scale;
  float tx = (float)x + 10.0f;
  if (align == 0) tx = (float)x + ((float)w - tw) * 0.5f;
  else if (align == 2) tx = (float)(x + w) - tw - 10.0f;
  teng_text(s, tx, (float)y + ((float)h - th) * 0.5f, scale, color);
}

void teng_ui_begin(void) {
  CALL("teng_ui_begin");
  if (!ready("teng_ui_begin")) return;
  Bridge &b = *g;
  if (!b.in_frame) { BERR("teng_ui_begin: kare disinda (eng_frame_begin ile eng_frame_end arasinda cagir)"); return; }
  Ui &u = b.ui;
  if (u.begun && u.begun_frame == b.frame) BERR("teng_ui_begin: bu karede ikinci kez cagrildi (kare %u) — eng_ui_end unutuldu mu", b.frame);
  u.begun = true;
  u.begun_frame = b.frame;
  u.id_n = 0;
  u.widgets = 0;
  u.hot = 0;
  u.enabled = true;
  if (u.inject) { // pencersiz dogrulama: tek karede bas+birak
    u.px = u.inj_x;
    u.py = u.inj_y;
    u.pressed = true;
    u.released = true;
    u.down = false;
    u.prev_down = false;
    u.inject = false;
    u.injects++;
    BDBG("ui: enjekte tiklama (%.0f, %.0f) — tek karede bas+birak (%u.)", u.px, u.py, u.injects);
  } else {
    float x = u.px, y = u.py;
    bool d = false;
    u.touch_pointer = false;
    if (b.touch && b.touch->count > 0) { x = (float)teng_touch_x(0); y = (float)teng_touch_y(0); d = true; u.touch_pointer = true; }
    else if (b.in) { x = (float)b.in->mouse_x; y = (float)b.in->mouse_y; d = b.in->mouse_down[0]; }
    // Onceki kare ornenmediyse (ya da hic ornenmediyse) prev_down bayattir: simdi basili bir
    // isaretci gorulmeyen bir anda basildi -> yeni basis degil (birakisi da tiklamaz).
    const bool gap = u.sample_frame == 0xFFFFFFFFu || b.frame != u.sample_frame + 1;
    const bool prev = gap ? d : u.prev_down;
    if (gap && d && !u.prev_down) { u.stale_presses++; BDBG("ui: gorulmeyen basis (kare %u) — tiklama sayilmaz", b.frame); }
    u.px = x;
    u.py = y;
    u.pressed = d && !prev;
    u.released = !d && prev && !gap;
    u.down = d;
    u.prev_down = d;
  }
  u.sample_frame = b.frame;
  u.consumed = false;
}
void teng_ui_end(void) {
  CALL("teng_ui_end");
  if (!ready("teng_ui_end")) return;
  Ui &u = g->ui;
  if (!u.begun || u.begun_frame != g->frame) { BERR("teng_ui_end: eng_ui_begin cagrilmadan (kare %u)", g->frame); return; }
  if (!u.down) u.active = 0; // isaretci kalkti: surukleme bitti
  u.begun = false;
  BTRACE("ui: %u widget, hot %u, aktif %u, isaretci (%.0f %.0f) %s", u.widgets, u.hot, u.active, u.px, u.py,
         u.down ? "basili" : "serbest");
}
void teng_ui_theme(int64_t panel, int64_t text, int64_t accent) {
  CALLF("teng_ui_theme", "%08llx %08llx %08llx", (unsigned long long)panel, (unsigned long long)text, (unsigned long long)accent);
  if (!g) g = new (g_storage) Bridge();
  g->ui.c_panel = panel;
  g->ui.c_text = text;
  g->ui.c_accent = accent;
  BDBG("ui tema: panel %08llx yazi %08llx vurgu %08llx", (unsigned long long)panel, (unsigned long long)text, (unsigned long long)accent);
}
void teng_ui_enable(int on) {
  CALLF("teng_ui_enable", "%d", on);
  if (!ui_frame("teng_ui_enable")) return;
  g->ui.enabled = on != 0;
}
void teng_ui_panel(double x, double y, double w, double h, int64_t color) {
  CALLF("teng_ui_panel", "(%.0f %.0f %.0f %.0f) %08llx", x, y, w, h, (unsigned long long)color);
  if (!ready("teng_ui_panel")) return;
  if (!g->in_frame) { BERR("teng_ui_panel: kare disinda (eng_frame_begin ile eng_frame_end arasinda cagir)"); return; }
  const int64_t c = color ? color : g->ui.c_panel;
  teng_rect(x, y, w, h, c);
  teng_rect(x, y, w, 2, ui_shade(c, 2.2)); // ust kenar cizgisi: panel zeminden ayrilsin
}
void teng_ui_label(const char *s, double x, double y, double scale, int64_t color) {
  CALLF("teng_ui_label", "\"%s\" (%.0f %.0f) x%.2f", s ? s : "", x, y, scale);
  if (!ready("teng_ui_label")) return;
  if (!g->in_frame) { BERR("teng_ui_label: kare disinda (eng_frame_begin ile eng_frame_end arasinda cagir)"); return; }
  teng_text(s, x, y, scale, color ? color : g->ui.c_text);
}
// click_once acikken bu karede tiklama zaten tuketildiyse widget basis/birakis gormez (sayilir).
static bool ui_once_ok(Ui &u, bool inside) {
  if (!(u.click_once && u.consumed)) return true;
  if (inside && (u.pressed || u.released)) u.once_blocked++;
  return false;
}
void teng_ui_click_once(int on) {
  CALLF("teng_ui_click_once", "%d", on);
  if (!ready("teng_ui_click_once")) return;
  g->ui.click_once = on != 0;
}
int teng_ui_ignored(int what) {
  if (!ready("teng_ui_ignored")) return 0;
  if (what == 0) return (int)g->ui.stale_presses;
  if (what == 1) return (int)g->ui.once_blocked;
  BERR("teng_ui_ignored: %d gecersiz (0 gorulmeyen basis, 1 click_once engeli)", what);
  return 0;
}
int teng_ui_button(const char *label, double x, double y, double w, double h) {
  CALLF("teng_ui_button", "\"%s\" (%.0f %.0f %.0f %.0f)", label ? label : "", x, y, w, h);
  if (!ui_frame("teng_ui_button")) return 0;
  Ui &u = g->ui;
  if (w <= 0 || h <= 0) { BERR("teng_ui_button: \"%s\" olculeri pozitif olmali (%.1fx%.1f)", label ? label : "", w, h); return 0; }
  const uint32_t id = ui_use(label, 1, "teng_ui_button");
  const bool en = u.enabled, inside = ui_hit(x, y, w, h);
  bool clicked = false;
  if (en && ui_once_ok(u, inside)) {
    if (inside) u.hot = id;
    if (inside && u.pressed) u.active = id;
    if (u.active == id && u.released) {
      u.active = 0;
      if (inside) { clicked = true; u.clicks++; u.consumed = true; BDBG("ui: \"%s\" tiklandi (%u. etkinlestirme)", label ? label : "", u.clicks); }
    }
  }
  int64_t fill = ui_shade(u.c_panel, 2.4);
  if (!en) fill = ui_shade(u.c_panel, 1.5);
  else if (u.active == id) fill = u.c_accent;
  else if (inside) fill = ui_shade(u.c_panel, 3.4);
  teng_rect(x, y, w, h, fill);
  teng_rect(x, y + h - 3, w, 3, ui_shade(fill, 0.55));
  ui_text_box(label, x, y, w, h, en ? u.c_text : ui_shade(u.c_text, 0.55), 0, ui_scale(h));
  return clicked ? 1 : 0;
}
int teng_ui_hit(const char *label, double x, double y, double w, double h) {
  CALLF("teng_ui_hit", "\"%s\" (%.0f %.0f %.0f %.0f)", label ? label : "", x, y, w, h);
  if (!ui_frame("teng_ui_hit")) return 0;
  Ui &u = g->ui;
  if (w <= 0 || h <= 0) { BERR("teng_ui_hit: \"%s\" olculeri pozitif olmali (%.1fx%.1f)", label ? label : "", w, h); return 0; }
  const uint32_t id = ui_use(label, 4, "teng_ui_hit");
  if (!u.enabled) return 0;
  if (!ui_once_ok(u, ui_hit(x, y, w, h))) return 0;
  const bool inside = ui_hit(x, y, w, h);
  int r = 0;
  if (inside) { u.hot = id; r |= 4; }
  if (inside && u.pressed) u.active = id;
  if (u.active == id && u.released) {
    u.active = 0;
    if (inside) { r |= 1; u.clicks++; u.consumed = true; BDBG("ui: \"%s\" alani tiklandi (%u. etkinlestirme)", label ? label : "", u.clicks); }
  }
  if (u.active == id && u.down) r |= 2;
  return r;
}
int teng_ui_checkbox(const char *label, double x, double y, double w, double h, int value) {
  CALLF("teng_ui_checkbox", "\"%s\" (%.0f %.0f %.0f %.0f) %d", label ? label : "", x, y, w, h, value);
  if (!ui_frame("teng_ui_checkbox")) return value ? 1 : 0;
  Ui &u = g->ui;
  if (w <= 0 || h <= 0) { BERR("teng_ui_checkbox: \"%s\" olculeri pozitif olmali (%.1fx%.1f)", label ? label : "", w, h); return value ? 1 : 0; }
  const uint32_t id = ui_use(label, 2, "teng_ui_checkbox");
  const bool en = u.enabled, inside = ui_hit(x, y, w, h);
  bool v = value != 0;
  if (en && ui_once_ok(u, inside)) {
    if (inside) u.hot = id;
    if (inside && u.pressed) u.active = id;
    if (u.active == id && u.released) {
      u.active = 0;
      if (inside) { v = !v; u.clicks++; u.consumed = true; BDBG("ui: \"%s\" onay kutusu -> %s (%u. etkinlestirme)", label ? label : "", v ? "acik" : "kapali", u.clicks); }
    }
  }
  const float bs = (float)(h > 16 ? h - 12 : h * 0.6);
  const int64_t frame_c = en ? ui_shade(u.c_panel, 3.2) : ui_shade(u.c_panel, 1.8);
  teng_rect(x, y, w, h, ui_shade(u.c_panel, inside && en ? 2.0f : 1.5f));
  teng_rect(x + 8, y + (h - bs) * 0.5, bs, bs, frame_c);
  if (v) teng_rect(x + 12, y + (h - bs) * 0.5 + 4, bs - 8, bs - 8, en ? u.c_accent : ui_shade(u.c_accent, 0.5));
  ui_text_box(label, x + bs + 14, y, w - bs - 22, h, en ? u.c_text : ui_shade(u.c_text, 0.55), 1, ui_scale(h), (float)(w - bs - 22) - 10.0f - kUiTextPad);
  return v ? 1 : 0;
}
double teng_ui_slider(const char *label, double x, double y, double w, double h, double value, double min_v, double max_v) {
  CALLF("teng_ui_slider", "\"%s\" (%.0f %.0f %.0f %.0f) %.3f [%.3f %.3f]", label ? label : "", x, y, w, h, value, min_v, max_v);
  if (!ui_frame("teng_ui_slider")) return value;
  Ui &u = g->ui;
  if (max_v <= min_v) { BERR("teng_ui_slider: \"%s\" araligi gecersiz (en az %.3f >= en cok %.3f)", label ? label : "", min_v, max_v); return value; }
  if (w <= 24 || h <= 0) { BERR("teng_ui_slider: \"%s\" olculeri cok kucuk (%.1fx%.1f)", label ? label : "", w, h); return value; }
  const uint32_t id = ui_use(label, 3, "teng_ui_slider");
  const bool en = u.enabled, inside = ui_hit(x, y, w, h);
  double v = value < min_v ? min_v : value > max_v ? max_v : value;
  const float pad = 12.0f, tx0 = (float)x + pad, tw = (float)w - 2 * pad;
  if (en) {
    if (inside) u.hot = id;
    if (inside && u.pressed) u.active = id;
    if (u.active == id) {
      float t = (u.px - tx0) / (tw > 1.0f ? tw : 1.0f);
      if (t < 0) t = 0;
      if (t > 1) t = 1;
      v = min_v + (double)t * (max_v - min_v);
      if (u.released) { u.active = 0; BDBG("ui: \"%s\" kaydirici %.3f (birakildi)", label ? label : "", v); }
    }
  }
  const float t = (float)((v - min_v) / (max_v - min_v));
  const float ty = (float)(y + h) - 18.0f;
  teng_rect(x, y, w, h, ui_shade(u.c_panel, inside && en ? 2.0f : 1.5f));
  teng_rect(tx0, ty, tw, 7, ui_shade(u.c_panel, 3.0));
  teng_rect(tx0, ty, tw * t, 7, en ? u.c_accent : ui_shade(u.c_accent, 0.5));
  teng_rect(tx0 + tw * t - 6, ty - 6, 12, 19, en ? u.c_text : ui_shade(u.c_text, 0.55));
  char val[32];
  std::snprintf(val, sizeof val, (max_v - min_v) >= 10.0 ? "%.0f" : "%.2f", v);
  const float sc = ui_scale(h * 0.62);
  // Etiket deger yazisinin solunda kalsin: ikisi ayni satirda.
  const float val_w = hud_text_width(*g, val, sc);
  ui_text_box(label, x, y, w, h * 0.55, en ? u.c_text : ui_shade(u.c_text, 0.55), 1, sc, (float)w - 20.0f - val_w - 12.0f);
  ui_text_box(val, x, y, w, h * 0.55, en ? u.c_accent : ui_shade(u.c_accent, 0.6), 2, sc);
  return v;
}
int teng_ui_active(void) { return g && g->ui.active ? 1 : 0; }
int teng_ui_text_shrunk(void) { return g ? (int)g->ui.text_shrunk : 0; }
int teng_ui_text_clipped(void) { return g ? (int)g->ui.text_clipped : 0; }
int teng_ui_clicks(void) { return g ? (int)g->ui.clicks : 0; }
void teng_ui_test_click(double x, double y) {
  CALLF("teng_ui_test_click", "(%.0f %.0f)", x, y);
  if (!ready("teng_ui_test_click")) return;
  Ui &u = g->ui;
  if (u.inject) BERR("teng_ui_test_click: onceki enjekte tiklama (%.0f %.0f) henuz tuketilmedi (arada eng_ui_begin yok) — ustune yazildi", u.inj_x, u.inj_y);
  u.inject = true;
  u.inj_x = (float)x;
  u.inj_y = (float)y;
  BDBG("ui: tiklama kuyruklandi (%.0f %.0f), sonraki eng_ui_begin tuketir", x, y);
}

// --- kalici kayit (anahtar-deger) -------------------------------------------------
int teng_save_open(const char *path) {
  CALLF("teng_save_open", "%s", path ? path : "");
  if (!path || !*path) { BERR("teng_save_open: yol bos"); return 0; }
  std::snprintf(g_save.path, sizeof g_save.path, "%s", path);
  return save_read_file(g_save.path);
}
const char *teng_save_path(void) { return save_path(); }
void teng_save_set(const char *key, double value) {
  CALLF("teng_save_set", "%s = %.6g", key ? key : "", value);
  save_ensure();
  char buf[kSaveValLen];
  std::snprintf(buf, sizeof buf, "%.10g", value);
  if (save_put(key, buf, "teng_save_set")) BDBG("kayit: %s = %s", key, buf);
}
double teng_save_get(const char *key, double def) {
  save_ensure();
  const int32_t i = save_find(key);
  if (i < 0) { BDBG("kayit: \"%s\" yok, varsayilan %.6g", key ? key : "", def); return def; }
  char *end = nullptr;
  const double v = std::strtod(g_save.vals[i], &end);
  if (!end || end == g_save.vals[i] || *end) {
    BERR("teng_save_get: \"%s\" degeri sayisal degil (\"%s\") — varsayilan %.6g dondu", key, g_save.vals[i], def);
    return def;
  }
  return v;
}
void teng_save_set_str(const char *key, const char *value) {
  CALLF("teng_save_set_str", "%s = %s", key ? key : "", value ? value : "");
  save_ensure();
  save_put(key, value, "teng_save_set_str");
}
const char *teng_save_get_str(const char *key, const char *def) {
  save_ensure();
  const int32_t i = save_find(key);
  if (i < 0) { BDBG("kayit: \"%s\" yok, varsayilan \"%s\"", key ? key : "", def ? def : ""); return def ? def : ""; }
  return g_save.vals[i];
}
int teng_save_has(const char *key) {
  save_ensure();
  return save_find(key) >= 0 ? 1 : 0;
}
int teng_save_count(void) {
  save_ensure();
  return (int)g_save.n;
}
void teng_save_clear(void) {
  CALL("teng_save_clear");
  save_ensure();
  BINFO("kayit temizlendi (%u anahtar dusuruldu; diske yazmak icin eng_save_write)", g_save.n);
  g_save.n = 0;
  g_save.dirty = true;
}
int teng_save_write(void) {
  CALL("teng_save_write");
  save_ensure();
  // Gecici ad SURECE ozgu (platform/fs.hpp fs_process_id): ayni kayit yolunu paylasan paralel
  // surecler (penceresiz kapilar ayni gecici dosyayi acar) birbirinin .tmp'sini tasimasin.
  // Son yazan kazanir; ikisi de hatasiz yazar.
  char tmp[sizeof g_save.path + 24];
  std::snprintf(tmp, sizeof tmp, "%s.%u.tmp", g_save.path, (unsigned)platform::fs_process_id());
  std::FILE *f = std::fopen(tmp, "wb");
  if (!f) { BERR("kayit yazilamadi (acilamadi): %s", tmp); return 0; }
  std::fprintf(f, "# tulpar engine kayit v1\n");
  for (uint32_t i = 0; i < g_save.n; i++) std::fprintf(f, "%s=%s\n", g_save.keys[i], g_save.vals[i]);
  if (std::fclose(f) != 0) { BERR("kayit yazilamadi (kapanis): %s", tmp); return 0; }
  // Tasinabilir "yerine koy": Windows rename hedef varsa duser (platform/fs.hpp).
  if (platform::fs_replace_file(tmp, g_save.path) != 0) { BERR("kayit yerine konamadi: %s -> %s", tmp, g_save.path); return 0; }
  g_save.dirty = false;
  g_save.writes++;
  BINFO("kayit yazildi: %s (%u anahtar, %u. yazma)", g_save.path, g_save.n, g_save.writes);
  return 1;
}

// --- para: odullu reklam + uygulama ici satin alma (yayin adimi 5, 2026-10-13) -----
// Soyut saglayici, duz skaler ABI (engine_api.h). Bugun yalniz TEST saglayicisi var:
// gercek AdMob / Play Billing'in davranisini (gecikme, tek kullanimlik reklam, 3 gun
// icinde onaylanmasi gereken alim, bekleyen odeme, geri yukleme) benzetir ki oyun
// akisi simdi uctan uca kosturulsun. Gercek saglayici ayni imzalarin arkasina girer
// (docs/KOPRU.md §9). Kalici urun sahipligi test saglayicisinda kayit deposunda
// "_para_test_sahip" anahtarinda durur (Play'de sahiplik Google'da durur; oyunun
// kendi bayragi yalniz onbellek).
} // extern "C"
namespace {
constexpr uint32_t kParaUrun = 8;
constexpr uint32_t kParaIdLen = 48;
constexpr uint32_t kParaFiyatLen = 32;
constexpr uint32_t kParaOlay = 16;
constexpr uint32_t kParaKural = 8;
constexpr const char *kParaSahipAnahtar = "_para_test_sahip";
enum : int8_t { PS_TAMAM = 1, PS_ODUL = 1, PS_BASARI = 1, PS_IPTAL = 2, PS_HATA = 3, PS_BEKLE = 4 };
struct ParaKural {
  int8_t v[kParaKural] = {};
  uint8_t n = 0, i = 0;
  int8_t al(int8_t def) {
    if (!n) return def;
    const int8_t r = v[i % n];
    i = (uint8_t)((i + 1) % n);
    return r;
  }
};
struct ParaUrun {
  char id[kParaIdLen] = {};
  bool tuketilir = false, sahip = false, bitmemis = false, fiyat_sorgu = false;
  char fiyat[kParaFiyatLen] = {};
  float fiyat_t = 0.0f;
};
struct ParaOlay { int8_t tur; int8_t urun; };
struct Para {
  float gecikme = 0.5f, izle = 2.0f;
  ParaKural yukle, reklam, satin;
  bool env_okundu = false;
  // reklam
  int reklam_sag = 0; // 0 yok, 1 test
  bool cocuk = false;
  char derece[4] = "G";
  char birim[96] = {};
  int durum = 0;   // teng_ads_state
  float t = 0.0f;
  int8_t gosterim_sonuc = 0;
  int sonuc = 0;   // tuketilmemis teng_ads_result
  uint32_t sayac[6] = {};
  // satin alma
  int satin_sag = 0;
  ParaUrun urun[kParaUrun];
  uint32_t urun_n = 0;
  int8_t satin_urun = -1;
  float satin_t = 0.0f;
  bool satin_ikinci = false; // "bekle": bekliyor olayindan sonra tamamlanma asamasi
  bool geri_suruyor = false;
  float geri_t = 0.0f;
  ParaOlay olay[kParaOlay] = {};
  uint32_t olay_bas = 0, olay_n = 0, olay_dusen = 0;
  int8_t olay_urun = -1;
};
#if defined(__ANDROID__)
bool g_para_test_izin = false; // host (android_host.cpp) yalniz debug APK'da acar
#else
bool g_para_test_izin = true;
#endif
Para g_para;

const char *ps_ad(int8_t v) {
  switch (v) { case PS_TAMAM: return "tamam"; case PS_IPTAL: return "iptal"; case PS_HATA: return "hata"; case PS_BEKLE: return "bekle"; }
  return "?";
}
// "a,b,c" -> kural dizisi. Bilinmeyen deger HATA (sessiz varsayilan yok).
bool para_liste(ParaKural &k, const char *anahtar, const char *v, size_t len) {
  k.n = 0; k.i = 0;
  size_t s = 0;
  while (s <= len) {
    size_t e = s;
    while (e < len && v[e] != ',') e++;
    const size_t w = e - s;
    int8_t r = 0;
    auto eq = [&](const char *t) { return std::strlen(t) == w && std::strncmp(v + s, t, w) == 0; };
    if (eq("tamam") || eq("odul") || eq("basari")) r = PS_TAMAM;
    else if (eq("iptal")) r = PS_IPTAL;
    else if (eq("hata")) r = PS_HATA;
    else if (eq("bekle") && std::strcmp(anahtar, "satin") == 0) r = PS_BEKLE;
    if (!r) { BERR("para test kurali: %s icin bilinmeyen deger \"%.*s\"", anahtar, (int)w, v + s); return false; }
    if (k.n >= kParaKural) { BERR("para test kurali: %s listesi %u degerden uzun", anahtar, kParaKural); return false; }
    k.v[k.n++] = r;
    s = e + 1;
  }
  return true;
}
bool para_kapat_test(void);
bool para_kural(const char *rule, const char *kaynak) {
  if (!rule) return false;
  bool ok = true;
  const char *p = rule;
  while (*p) {
    const char *e = p;
    while (*e && *e != ';') e++;
    const char *eq = p;
    while (eq < e && *eq != '=') eq++;
    char ad[16] = {};
    const size_t al = (size_t)(eq - p) < sizeof ad - 1 ? (size_t)(eq - p) : sizeof ad - 1;
    std::memcpy(ad, p, al);
    const char *v = eq < e ? eq + 1 : e;
    const size_t vl = (size_t)(e - v);
    if (eq == e) {
      if (std::strcmp(ad, "kapat") == 0) ok = para_kapat_test() && ok;
      else if (al) { BERR("para test kurali (%s): \"%s\" anahtar=deger degil", kaynak, ad); ok = false; }
    } else if (!std::strcmp(ad, "yukle")) ok = para_liste(g_para.yukle, ad, v, vl) && ok;
    else if (!std::strcmp(ad, "reklam")) ok = para_liste(g_para.reklam, ad, v, vl) && ok;
    else if (!std::strcmp(ad, "satin")) ok = para_liste(g_para.satin, ad, v, vl) && ok;
    else if (!std::strcmp(ad, "gecikme") || !std::strcmp(ad, "izle")) {
      char buf[24] = {};
      std::memcpy(buf, v, vl < sizeof buf - 1 ? vl : sizeof buf - 1);
      char *end = nullptr;
      const double d = std::strtod(buf, &end);
      if (!end || end == buf || *end || d < 0.0 || d > 600.0) { BERR("para test kurali (%s): %s=\"%s\" 0..600 saniye degil", kaynak, ad, buf); ok = false; }
      else if (ad[0] == 'g') g_para.gecikme = (float)d; else g_para.izle = (float)d;
    } else if (!std::strcmp(ad, "sahip")) {
      // Onceden sahip olunan kalici urunler (yeniden kurulumu benzetir): kayit deposuna.
      char buf[kSaveValLen] = {};
      std::memcpy(buf, v, vl < sizeof buf - 1 ? vl : sizeof buf - 1);
      save_ensure();
      save_put(kParaSahipAnahtar, buf, "para test kurali");
      for (uint32_t i = 0; i < g_para.urun_n; i++) {
        ParaUrun &u = g_para.urun[i];
        if (u.tuketilir) continue;
        const size_t n = std::strlen(u.id);
        for (const char *q = buf; *q;) {
          const char *c = q; while (*c && *c != ',') c++;
          if ((size_t)(c - q) == n && std::strncmp(q, u.id, n) == 0) u.sahip = true;
          q = *c ? c + 1 : c;
        }
      }
    } else { BERR("para test kurali (%s): bilinmeyen anahtar \"%s\" (yukle reklam satin gecikme izle sahip kapat)", kaynak, ad); ok = false; }
    p = *e ? e + 1 : e;
  }
  BINFO("para test kurali (%s): \"%s\" -> gecikme %.2f s, izle %.2f s, yukle %u / reklam %u / satin %u deger%s", kaynak, rule, g_para.gecikme,
        g_para.izle, g_para.yukle.n, g_para.reklam.n, g_para.satin.n, ok ? "" : " (HATALI)");
  return ok;
}
void para_env(void) {
  if (g_para.env_okundu) return;
  g_para.env_okundu = true;
  const char *e = std::getenv("TULPAR_ENGINE_PARA_TEST");
  if (e && *e) para_kural(e, "TULPAR_ENGINE_PARA_TEST");
}
// Test saglayicisinda kalici sahiplik: kayit deposundaki virgullu liste.
bool para_kayitta_sahip(const char *id) {
  save_ensure();
  const int32_t i = save_find(kParaSahipAnahtar);
  if (i < 0) return false;
  const size_t n = std::strlen(id);
  for (const char *q = g_save.vals[i]; *q;) {
    const char *c = q; while (*c && *c != ',') c++;
    if ((size_t)(c - q) == n && std::strncmp(q, id, n) == 0) return true;
    q = *c ? c + 1 : c;
  }
  return false;
}
void para_kayda_sahip(const char *id) {
  if (para_kayitta_sahip(id)) return;
  const int32_t i = save_find(kParaSahipAnahtar);
  char buf[kSaveValLen];
  if (i < 0 || !g_save.vals[i][0]) std::snprintf(buf, sizeof buf, "%s", id);
  else std::snprintf(buf, sizeof buf, "%s,%s", g_save.vals[i], id);
  if (save_put(kParaSahipAnahtar, buf, "para test saglayici")) teng_save_write();
}
int32_t para_urun_bul(const char *id) {
  if (!id) return -1;
  for (uint32_t i = 0; i < g_para.urun_n; i++) if (std::strcmp(g_para.urun[i].id, id) == 0) return (int32_t)i;
  return -1;
}
void para_olay(int8_t tur, int8_t urun) {
  Para &p = g_para;
  if (p.olay_n >= kParaOlay) { p.olay_dusen++; BERR("para: olay kuyrugu dolu (%u) — olay %d (%s) DUSTU; eng_iap_poll her kare bosaltilmali", kParaOlay, tur, urun >= 0 ? p.urun[urun].id : "-"); return; }
  p.olay[(p.olay_bas + p.olay_n) % kParaOlay] = {tur, urun};
  p.olay_n++;
  BINFO("para: olay %d %s", tur, urun >= 0 ? p.urun[urun].id : "-");
}
void para_reklam_bitir(int8_t r) {
  Para &p = g_para;
  p.durum = 0;
  if (r == PS_ODUL) { p.sonuc = 1; p.sayac[3]++; BINFO("reklam: odul kazanildi (%s)", p.birim); }
  else if (r == PS_IPTAL) { p.sonuc = 2; p.sayac[4]++; BINFO("reklam: odulsuz kapatildi (%s)", p.birim); }
  else { p.sonuc = 3; p.sayac[5]++; BINFO("reklam: gosterilemedi (%s)", p.birim); }
}
bool para_kapat_test(void) {
  if (g_para.reklam_sag != 1 || g_para.durum != 3) { BERR("para test kurali: kapat — gosterilen test reklami yok"); return false; }
  para_reklam_bitir(PS_IPTAL);
  return true;
}
void para_satin_tamam(void) {
  Para &p = g_para;
  const int8_t ui = p.satin_urun;
  ParaUrun &u = p.urun[ui];
  int8_t r = p.satin_ikinci ? (int8_t)PS_BASARI : p.satin.al(PS_BASARI);
  if (r == PS_BEKLE) {
    // Bekleyen odeme (Play PENDING: nakit / sonra ode): odul VERILMEZ, sonra tamamlanir.
    para_olay(4, ui);
    p.satin_ikinci = true;
    p.satin_t = p.gecikme * 2.0f;
    return;
  }
  p.satin_urun = -1;
  p.satin_ikinci = false;
  if (r == PS_BASARI) {
    u.sahip = true;
    u.bitmemis = true;
    if (!u.tuketilir) para_kayda_sahip(u.id);
    para_olay(1, ui);
  } else para_olay(r == PS_IPTAL ? 2 : 3, ui);
}
void para_geri_bitir(void) {
  Para &p = g_para;
  p.geri_suruyor = false;
  for (uint32_t i = 0; i < p.urun_n; i++) {
    ParaUrun &u = p.urun[i];
    if (!u.sahip) continue;
    // Bitirilmemis alim yeniden TESLIM edilir (Play: onaylanmamis alim queryPurchases'ta
    // gelir; oyun odulu verip bitirmezse 3 gunde iade).
    para_olay(u.bitmemis ? 1 : 5, (int8_t)i);
  }
  para_olay(6, -1);
}
void para_tick(float dt) {
  Para &p = g_para;
  if (p.reklam_sag == 1) {
    if (p.durum == 1) {
      p.t -= dt;
      if (p.t <= 0.0f) {
        if (p.yukle.al(PS_TAMAM) == PS_TAMAM) { p.durum = 2; BINFO("reklam: hazir (%s)", p.birim); }
        else { p.durum = 4; p.sayac[1]++; BINFO("reklam: yuklenemedi (%s, test kurali)", p.birim); }
      }
    } else if (p.durum == 3) {
      p.t -= dt;
      if (p.t <= 0.0f) para_reklam_bitir(p.gosterim_sonuc);
    }
  }
  if (p.satin_sag == 1) {
    for (uint32_t i = 0; i < p.urun_n; i++) {
      ParaUrun &u = p.urun[i];
      if (!u.fiyat_sorgu) continue;
      u.fiyat_t -= dt;
      if (u.fiyat_t <= 0.0f) { u.fiyat_sorgu = false; std::snprintf(u.fiyat, sizeof u.fiyat, "%s", u.tuketilir ? "9,99 TL (test)" : "29,99 TL (test)"); }
    }
    if (p.satin_urun >= 0) { p.satin_t -= dt; if (p.satin_t <= 0.0f) para_satin_tamam(); }
    if (p.geri_suruyor) { p.geri_t -= dt; if (p.geri_t <= 0.0f) para_geri_bitir(); }
  }
}
// Ayni surecte ikinci oturum sifirdan (Tuzaklar 8ct); izin hostun, korunur.
void para_reset(void) { g_para.~Para(); new (&g_para) Para(); }
bool para_saglayici(const char *provider, const char *ne, int *out) {
  para_env();
  *out = 0;
  if (!provider || !*provider || !std::strcmp(provider, "yok")) { BINFO("%s: saglayici yok", ne); return false; }
  if (!std::strcmp(provider, "test")) {
    if (!g_para_test_izin) { BINFO("%s: test saglayicisi bu derlemede KAPALI (yayin APK'si: sahte reklam / bedava alim oyuncuya gorunmez)", ne); return false; }
    *out = 1;
    return true;
  }
  if (!std::strcmp(provider, "admob") || !std::strcmp(provider, "play")) {
    BINFO("%s: \"%s\" saglayicisi bu derlemede yok (JNI koprusu henuz yazilmadi; docs/KOPRU.md §9)", ne, provider);
    return false;
  }
  BERR("%s: bilinmeyen saglayici \"%s\" (test | yok)", ne, provider);
  return false;
}
} // namespace

namespace tulpar::engine::bridge {
void bridge_store_test_allowed(bool on) {
  g_para_test_izin = on;
  BDBG("para: test saglayici izni %s", on ? "acik" : "kapali");
}
} // namespace tulpar::engine::bridge

extern "C" {
int teng_ads_init(const char *provider, int child_directed, const char *max_rating) {
  CALLF("teng_ads_init", "%s %d %s", provider ? provider : "", child_directed, max_rating ? max_rating : "");
  Para &p = g_para;
  const char *r = max_rating && *max_rating ? max_rating : "G";
  if (std::strcmp(r, "G") && std::strcmp(r, "PG") && std::strcmp(r, "T") && std::strcmp(r, "MA")) {
    BERR("teng_ads_init: icerik derecesi \"%s\" gecersiz (G | PG | T | MA) — G kullanildi", r);
    r = "G";
  }
  std::snprintf(p.derece, sizeof p.derece, "%s", r);
  p.cocuk = child_directed != 0;
  p.durum = 0; p.sonuc = 0;
  const bool ok = para_saglayici(provider, "reklam", &p.reklam_sag);
  if (ok) BINFO("reklam: saglayici test, cocuga yonelik %d (%s), en yuksek derece %s", p.cocuk ? 1 : 0,
                p.cocuk ? "kisisellestirilmemis reklam" : "kisisellestirme onaya bagli", p.derece);
  return ok ? 1 : 0;
}
int teng_ads_available(void) { return g_para.reklam_sag ? 1 : 0; }
const char *teng_ads_provider(void) { return g_para.reklam_sag == 1 ? "test" : ""; }
int teng_ads_child_directed(void) { return g_para.cocuk ? 1 : 0; }
int teng_ads_load(const char *unit) {
  CALLF("teng_ads_load", "%s", unit ? unit : "");
  Para &p = g_para;
  if (!p.reklam_sag) { BERR("teng_ads_load: reklam saglayicisi kurulu degil (once eng_ads_init; eng_ads_available false iken dugme gosterilmemeli)"); return 0; }
  if (p.durum == 1 || p.durum == 2 || p.durum == 3) { BDBG("reklam: zaten durum %d, yukleme istegi yok sayildi", p.durum); return 0; }
  std::snprintf(p.birim, sizeof p.birim, "%s", unit ? unit : "");
  p.durum = 1;
  p.t = p.gecikme;
  p.sayac[0]++;
  BINFO("reklam: yukleniyor (%s, test gecikmesi %.2f s)", p.birim, p.gecikme);
  return 1;
}
int teng_ads_state(void) { return g_para.durum; }
int teng_ads_show(void) {
  CALL("teng_ads_show");
  Para &p = g_para;
  if (!p.reklam_sag || p.durum != 2) { BERR("teng_ads_show: hazir reklam yok (durum %d) — dugme yalniz eng_ads_state()==2 iken basilabilir olmali", p.durum); return 0; }
  p.sayac[2]++;
  p.sonuc = 0;
  p.gosterim_sonuc = p.reklam.al(PS_ODUL);
  if (p.gosterim_sonuc == PS_HATA) { para_reklam_bitir(PS_HATA); return 1; }
  p.durum = 3;
  p.t = p.izle;
  BINFO("reklam: gosteriliyor (%s, test %.1f s, kural %s)", p.birim, p.izle, ps_ad(p.gosterim_sonuc));
  return 1;
}
int teng_ads_result(void) {
  const int r = g_para.sonuc;
  g_para.sonuc = 0;
  return r;
}
int teng_ads_count(int what) {
  if (what < 0 || what >= 6) { BERR("teng_ads_count: %d gecersiz (0..5)", what); return 0; }
  return (int)g_para.sayac[what];
}
int teng_iap_init(const char *provider) {
  CALLF("teng_iap_init", "%s", provider ? provider : "");
  const bool ok = para_saglayici(provider, "satin alma", &g_para.satin_sag);
  if (ok) BINFO("satin alma: saglayici test (gecikme %.2f s)", g_para.gecikme);
  return ok ? 1 : 0;
}
int teng_iap_available(void) { return g_para.satin_sag ? 1 : 0; }
int teng_iap_product(const char *id, int consumable) {
  CALLF("teng_iap_product", "%s %d", id ? id : "", consumable);
  Para &p = g_para;
  if (!p.satin_sag) { BERR("teng_iap_product: satin alma saglayicisi kurulu degil"); return 0; }
  if (!id || !*id || std::strlen(id) >= kParaIdLen) { BERR("teng_iap_product: urun kimligi bos ya da %u bayttan uzun", kParaIdLen - 1); return 0; }
  for (const char *q = id; *q; q++)
    if (*q == ',' || *q == '=' || *q == ';' || *q == '\n') { BERR("teng_iap_product: \"%s\" kimliginde , = ; satir sonu olamaz", id); return 0; }
  int32_t i = para_urun_bul(id);
  if (i < 0) {
    if (p.urun_n >= kParaUrun) { BERR("teng_iap_product: urun tavani dolu (%u), \"%s\" kaydedilmedi", kParaUrun, id); return 0; }
    i = (int32_t)p.urun_n++;
    std::snprintf(p.urun[i].id, kParaIdLen, "%s", id);
  }
  ParaUrun &u = p.urun[i];
  u.tuketilir = consumable != 0;
  u.fiyat[0] = 0;
  u.fiyat_sorgu = true;
  u.fiyat_t = p.gecikme;
  if (!u.tuketilir && para_kayitta_sahip(id)) u.sahip = true;
  BINFO("satin alma: urun %s (%s)%s", id, u.tuketilir ? "tuketilir" : "kalici", u.sahip ? ", sahip" : "");
  return 1;
}
const char *teng_iap_price(const char *id) {
  const int32_t i = para_urun_bul(id);
  if (i < 0) { BERR("teng_iap_price: kayitsiz urun \"%s\"", id ? id : ""); return ""; }
  return g_para.urun[i].fiyat;
}
int teng_iap_buy(const char *id) {
  CALLF("teng_iap_buy", "%s", id ? id : "");
  Para &p = g_para;
  if (!p.satin_sag) { BERR("teng_iap_buy: satin alma saglayicisi kurulu degil"); return 0; }
  const int32_t i = para_urun_bul(id);
  if (i < 0) { BERR("teng_iap_buy: kayitsiz urun \"%s\" (once eng_iap_product)", id ? id : ""); return 0; }
  if (p.satin_urun >= 0) { BDBG("satin alma: %s suruyor, %s istegi yok sayildi", p.urun[p.satin_urun].id, id); return 0; }
  if (p.urun[i].sahip) { para_olay(7, (int8_t)i); return 1; }
  p.satin_urun = (int8_t)i;
  p.satin_t = p.gecikme;
  p.satin_ikinci = false;
  BINFO("satin alma: %s akisi basladi (test gecikmesi %.2f s)", id, p.gecikme);
  return 1;
}
int teng_iap_restore(void) {
  CALL("teng_iap_restore");
  Para &p = g_para;
  if (!p.satin_sag) { BERR("teng_iap_restore: satin alma saglayicisi kurulu degil"); return 0; }
  if (p.geri_suruyor) return 0;
  p.geri_suruyor = true;
  p.geri_t = p.gecikme;
  BINFO("satin alma: geri yukleme basladi");
  return 1;
}
int teng_iap_poll(void) {
  Para &p = g_para;
  if (!p.olay_n) { p.olay_urun = -1; return 0; }
  const ParaOlay o = p.olay[p.olay_bas];
  p.olay_bas = (p.olay_bas + 1) % kParaOlay;
  p.olay_n--;
  p.olay_urun = o.urun;
  return o.tur;
}
const char *teng_iap_event_product(void) { return g_para.olay_urun >= 0 ? g_para.urun[g_para.olay_urun].id : ""; }
int teng_iap_finish(const char *id) {
  CALLF("teng_iap_finish", "%s", id ? id : "");
  const int32_t i = para_urun_bul(id);
  if (i < 0) { BERR("teng_iap_finish: kayitsiz urun \"%s\"", id ? id : ""); return 0; }
  ParaUrun &u = g_para.urun[i];
  if (!u.sahip || !u.bitmemis) { BERR("teng_iap_finish: \"%s\" icin bitirilecek alim yok (iki kez bitirme ya da alinmamis urun)", id); return 0; }
  u.bitmemis = false;
  if (u.tuketilir) u.sahip = false;
  BINFO("satin alma: %s %s", id, u.tuketilir ? "tuketildi (yeniden alinabilir)" : "onaylandi");
  return 1;
}
int teng_iap_owned(const char *id) {
  const int32_t i = para_urun_bul(id);
  return i >= 0 && g_para.urun[i].sahip ? 1 : 0;
}
int teng_store_test(const char *rule) {
  CALLF("teng_store_test", "%s", rule ? rule : "");
  para_env();
  if (!rule) { BERR("teng_store_test: kural bos"); return 0; }
  return para_kural(rule, "eng_store_test") ? 1 : 0;
}
void teng_store_test_advance(double seconds) {
  if (seconds < 0.0) { BERR("teng_store_test_advance: negatif sure %.3f", seconds); return; }
  para_tick((float)seconds);
}


// --- sahne sicak yeniden yukleme ---------------------------------------------------
// Dosyanin (mtime, boyut) damgasi izlenir. Degisim GORULUNCE hemen yuklenmez:
// bir kontrol daha beklenir ve damga ayni cikarsa yuklenir — editor/derleyici
// dosyayi yazarken yakalanan YARIM blob'u yuklememek icin.
// Govde platform/fs.hpp'ye tasindi (editorun betik ozellik taramasi da ayni
// damgaya bakiyor; Windows'un saniye cozunurluklu stat tuzagi orada anlatildi).
static bool file_stamp_pub(const char *path, int64_t *mtime, int64_t *size) {
  return platform::fs_file_stamp(path, mtime, size);
}
static void scene_watch_tick(void) {
  Bridge &b = *g;
  if (!b.scene_watch || !b.watch_path[0]) return;
  if (b.frame - b.watch_last_frame < kWatchInterval) return;
  b.watch_last_frame = b.frame;
  int64_t mt = 0, sz = 0;
  if (!file_stamp_pub(b.watch_path, &mt, &sz)) { // dosya silindi ya da tasindi: yukleme yok, sessiz de degil
    if (!b.watch_pending) { b.watch_pending = true; BERR("sahne izleme: dosya okunamiyor (%s) — yeniden yukleme yok", b.watch_path); }
    return;
  }
  if (mt == b.watch_mtime && sz == b.watch_size) { b.watch_pending = false; return; }
  if (!b.watch_pending || mt != b.pend_mtime || sz != b.pend_size) {
    b.watch_pending = true;
    b.pend_mtime = mt;
    b.pend_size = sz;
    BINFO("sahne dosyasi degisti: %s (%lld bayt) — yazim bitisi bekleniyor", b.watch_path, (long long)sz);
    return;
  }
  char path[sizeof b.watch_path];
  std::snprintf(path, sizeof path, "%s", b.watch_path);
  b.watch_pending = false;
  b.reloading = true;
  if (b.scene_ok) teng_scene_unload();
  const bool ok = teng_scene_load(path) != 0;
  b.reloading = false;
  if (ok) {
    b.scene_reloads++;
    b.scene_reloaded = true;
    BINFO("SICAK YUKLEME: sahne yenilendi (%s), %u. kez — betik eng_scene_reloaded() ile haberdar olur", path, b.scene_reloads);
  } else {
    // Yukleme basarisiz: izleme SURER (dosya duzeltilince yeniden denenir).
    std::snprintf(b.watch_path, sizeof b.watch_path, "%s", path);
    b.watch_mtime = mt;
    b.watch_size = sz;
    BERR("SICAK YUKLEME BASARISIZ: %s (%s) — sahne bos kaldi, izleme suruyor", path, b.err);
  }
}
void teng_scene_watch(int on) {
  CALLF("teng_scene_watch", "%d", on);
  if (!ready("teng_scene_watch")) return;
  Bridge &b = *g;
  b.scene_watch = on != 0;
  b.watch_pending = false;
  b.watch_last_frame = b.frame;
  BINFO("sahne izleme %s (%s; her %u karede bir damga kontrolu)", b.scene_watch ? "ACIK" : "kapali",
        b.watch_path[0] ? b.watch_path : "izlenen dosya yok", kWatchInterval);
}
int teng_scene_reloaded(void) {
  if (!g) return 0;
  const bool r = g->scene_reloaded;
  g->scene_reloaded = false; // tuketilir: BIR kez true
  return r ? 1 : 0;
}
int teng_scene_reload_count(void) { return g ? (int)g->scene_reloads : 0; }
const char *teng_scene_path(void) { return g ? g->watch_path : ""; }

int teng_file_copy(const char *src, const char *dst) {
  CALLF("teng_file_copy", "%s -> %s", src ? src : "", dst ? dst : "");
  if (!src || !dst || !*src || !*dst) { BERR("teng_file_copy: kaynak ya da hedef yolu bos"); return 0; }
  std::FILE *in = std::fopen(src, "rb");
  if (!in) { BERR("teng_file_copy: kaynak acilamadi: %s", src); return 0; }
  std::FILE *out = std::fopen(dst, "wb");
  if (!out) { BERR("teng_file_copy: hedef acilamadi: %s", dst); std::fclose(in); return 0; }
  static unsigned char buf[64 << 10]; // sabit tampon: ayirma yok
  size_t total = 0, n = 0;
  bool ok = true;
  while ((n = std::fread(buf, 1, sizeof buf, in)) > 0) {
    if (std::fwrite(buf, 1, n, out) != n) { BERR("teng_file_copy: yazma hatasi (%s)", dst); ok = false; break; }
    total += n;
  }
  std::fclose(in);
  if (std::fclose(out) != 0) { BERR("teng_file_copy: hedef kapatilamadi: %s", dst); ok = false; }
  if (ok) BINFO("dosya kopyalandi: %s -> %s (%zu bayt)", src, dst, total);
  return ok ? 1 : 0;
}
double teng_file_mtime(const char *path) {
  int64_t mt = 0, sz = 0;
  if (!file_stamp_pub(path, &mt, &sz)) { BDBG("teng_file_mtime: dosya yok (%s)", path ? path : ""); return 0.0; }
  return (double)mt / 1e9;
}

// --- ses --------------------------------------------------------------------
// Cihaz betigin istegiyle acilir. ACILAMAZSA oyun durmaz: hata loglanir, butun
// ses cagrilari yok sayilir (audio_live) ve kapanis raporu sessiz gectigini
// soyler. Klipler yukleme aninda arenada cozulur; cihaz thread'i o ornekleri
// okudugu icin teng_shutdown once sesi kapatir.
int teng_audio_open(int sample_rate, int channels) {
  CALLF("teng_audio_open", "%d Hz %d kanal", sample_rate, channels);
  if (!ready("teng_audio_open")) return 0;
  Bridge &b = *g;
  if (b.audio_ok) { BERR("teng_audio_open: ses zaten acik (%s)", b.audio_desc); return 0; }
  audio::DeviceConfig cfg;
  if (sample_rate > 0) cfg.sample_rate = (uint32_t)sample_rate;
  if (channels > 0) cfg.channels = (uint32_t)(channels > 2 ? 2 : channels);
  cfg.null_backend = std::getenv("TULPAR_ENGINE_AUDIO_NULL") != nullptr;
  if (!b.audio_dev.init(b.mixer, cfg)) {
    BERR("ses cihazi acilamadi (%s) — oyun SESSIZ devam eder", b.audio_dev.last_error());
    std::snprintf(b.err, sizeof b.err, "%s", b.audio_dev.last_error());
    return 0;
  }
  const audio::DeviceInfo &di = b.audio_dev.info();
  std::snprintf(b.audio_desc, sizeof b.audio_desc, "%s '%s' %u Hz %u kanal periyot %u", di.backend, di.name, di.sample_rate, di.channels, di.period_frames);
  b.audio_ok = true;
  b.audio_null = cfg.null_backend;
  b.audio_master = 1.0f;
  b.clip_fmt = std::getenv("TULPAR_ENGINE_AUDIO_F32") ? audio::SampleFormat::F32 : audio::SampleFormat::S16;
  // Muzik yuvasi tamponlari (M3b): yalniz ilk acilista (ya da bicim degistiyse) ayrilir.
  // Arena sayfalari yazilinca bellege girer: yuva hic kullanilmazsa RSS'e yansimaz.
  for (uint32_t s = 0; s < b.music_slots; s++) {
    Bridge::MusicSlot &m = b.music[s];
    const uint32_t cap = b.music_slot_sec * b.mixer.rate();
    if (m.buf && m.cap_frames == cap && m.channels == b.mixer.channels() && m.fmt == b.clip_fmt) continue;
    const size_t n = (size_t)cap * b.mixer.channels();
    m.buf = b.clip_fmt == audio::SampleFormat::S16 ? (void *)b.sys.alloc_array<int16_t>(n) : (void *)b.sys.alloc_array<float>(n);
    m.fmt = b.clip_fmt;
    m.cap_frames = m.buf ? cap : 0;
    m.channels = b.mixer.channels();
    if (!m.buf) BERR("muzik yuvasi %u: arena dolu (%u kare x %u kanal)", s, cap, m.channels);
    if (m.clip >= 0) b.clips[m.clip].clip = audio::Clip{};
  }
  for (uint32_t i = 0; i < kMaxVoices; i++) b.voices[i] = Bridge::VoiceSlot{};
  BINFO("ses acildi: %s%s", b.audio_desc, cfg.null_backend ? " (NULL arka uc: TULPAR_ENGINE_AUDIO_NULL, hoparlore gitmez)" : "");
  // Arka plandayken acilan ses (oyun PAUSE ile acilis arasinda) baslamasin.
  if (b.app_paused && b.audio_dev.pause()) {
    b.audio_auto_paused = true;
    b.audio_auto_pauses++;
    BINFO("uygulama arka planda: yeni acilan ses cihazi hemen durduruldu");
  }
  return 1;
}
void teng_audio_close(void) {
  CALL("teng_audio_close");
  if (!g || !g->audio_ok) { BDBG("teng_audio_close: ses zaten kapali"); return; }
  Bridge &b = *g;
  b.mixer.stop_all();
  b.audio_dev.shutdown();
  b.audio_ok = false;
  b.audio_auto_paused = false;
  for (uint32_t i = 0; i < kMaxVoices; i++) b.voices[i] = Bridge::VoiceSlot{};
  BINFO("ses kapatildi (%u cal cagrisi, %u klip)", b.audio_plays, b.clip_count);
  b.audio_desc[0] = 0;
}
int teng_audio_ok(void) { return g && g->audio_ok ? 1 : 0; }
const char *teng_audio_backend(void) { return g && g->audio_ok ? g->audio_desc : ""; }

int teng_audio_load(const char *path) {
  CALLF("teng_audio_load", "%s", path ? path : "");
  if (!audio_live("teng_audio_load") || !path) return -1;
  Bridge &b = *g;
  // Ayni dosya iki kez yuklenmez: arena buyumesin, tutamac kararli kalsin.
  for (uint32_t i = 0; i < b.clip_count; i++)
    if (!b.clips[i].tone && std::strcmp(b.clips[i].name, path) == 0) { BDBG("ses klibi %u yeniden kullanildi: %s", i, path); return (int)i; }
  if (b.clip_count >= kMaxClips) { BERR("teng_audio_load: klip kapasitesi dolu (%u): %s", kMaxClips, path); return -1; }
  const uint32_t i = b.clip_count;
  char cerr[160] = {0};
  if (!audio::clip_load(b.sys, path, b.mixer.rate(), b.mixer.channels(), &b.clips[i].clip, cerr, sizeof cerr, b.clip_fmt)) {
    BERR("ses klibi yuklenemedi %s: %s", path, cerr);
    return -1;
  }
  b.clips[i].tone = false;
  std::snprintf(b.clips[i].name, sizeof b.clips[i].name, "%s", path);
  b.clip_count++;
  const audio::Clip &c = b.clips[i].clip;
  b.clip_pcm_bytes += c.bytes();
  BINFO("ses klibi %u: %s (%u kare, %u kanal, %u Hz, %.2f s, %s)", i, path, c.frames, c.channels, c.rate, (double)c.frames / (double)(c.rate ? c.rate : 1),
        c.samples16 ? "s16" : "f32");
  return (int)i;
}
int teng_audio_tone(double hz, double seconds) {
  CALLF("teng_audio_tone", "%.1f Hz %.2f s", hz, seconds);
  if (!audio_live("teng_audio_tone")) return -1;
  Bridge &b = *g;
  if (hz <= 0.0 || seconds <= 0.0) { BERR("teng_audio_tone: frekans ve sure pozitif olmali (%.2f Hz, %.2f s)", hz, seconds); return -1; }
  if (seconds > 10.0) { BERR("teng_audio_tone: sure %.2f s cok uzun (en fazla 10 s), kirpildi", seconds); seconds = 10.0; }
  // Ayni (frekans, sure) ciftinde ayni tutamac: her bip'te arena yemesin.
  for (uint32_t i = 0; i < b.clip_count; i++)
    if (b.clips[i].tone && std::fabs(b.clips[i].hz - hz) < 0.01 && std::fabs(b.clips[i].secs - seconds) < 0.001) return (int)i;
  if (b.clip_count >= kMaxClips) { BERR("teng_audio_tone: klip kapasitesi dolu (%u)", kMaxClips); return -1; }
  const uint32_t i = b.clip_count;
  if (!audio::clip_sine(b.sys, (float)hz, (float)seconds, b.mixer.rate(), 0.5f, &b.clips[i].clip)) { BERR("teng_audio_tone: klip ayrilamadi (arena dolu)"); return -1; }
  b.clips[i].tone = true;
  b.clips[i].hz = (float)hz;
  b.clips[i].secs = (float)seconds;
  std::snprintf(b.clips[i].name, sizeof b.clips[i].name, "ton %.0f Hz", hz);
  b.clip_count++;
  BDBG("ton klibi %u: %.1f Hz %.2f s (%u kare)", i, hz, seconds, b.clips[i].clip.frames);
  return (int)i;
}
int teng_audio_play(int clip, double gain, int loop) {
  CALLF("teng_audio_play", "klip %d gain %.2f %s", clip, gain, loop ? "dongu" : "tek");
  if (!audio_live("teng_audio_play")) return 0;
  Bridge &b = *g;
  if (clip < 0 || (uint32_t)clip >= b.clip_count) { BERR("teng_audio_play: klip %d yok (%u yuklu)", clip, b.clip_count); return 0; }
  if (b.clips[clip].clip.frames == 0) { BERR("teng_audio_play: klip %d (%s) BOS — muzik yuvasi yuklenmedi ya da yukleme dustu", clip, b.clips[clip].name); return 0; }
  if (gain < 0.0) { BERR("teng_audio_play: ses seviyesi negatif (%.2f), 0 yapildi", gain); gain = 0.0; }
  const audio::VoiceHandle v = b.mixer.play(&b.clips[clip].clip, (float)gain * b.audio_master, loop != 0);
  if (!v.valid()) { BERR("teng_audio_play: komut kuyrugu dolu (klip %d) — ses calmadi", clip); return 0; }
  b.voices[v.id & 0xFFu] = Bridge::VoiceSlot{v.id, (float)gain, clip};
  b.audio_plays++;
  BDBG("ses #%u: klip %d (%s) gain %.2f%s", v.id, clip, b.clips[clip].name, gain, loop ? " dongulu" : "");
  return (int)v.id;
}
int teng_audio_play_3d(int clip, double x, double y, double z, double gain, int loop) {
  CALLF("teng_audio_play_3d", "klip %d (%.2f %.2f %.2f) gain %.2f %s", clip, x, y, z, gain, loop ? "dongu" : "tek");
  if (!audio_live("teng_audio_play_3d")) return 0;
  Bridge &b = *g;
  if (clip < 0 || (uint32_t)clip >= b.clip_count) { BERR("teng_audio_play_3d: klip %d yok (%u yuklu)", clip, b.clip_count); return 0; }
  if (b.clips[clip].clip.frames == 0) { BERR("teng_audio_play_3d: klip %d (%s) BOS", clip, b.clips[clip].name); return 0; }
  if (gain < 0.0) { BERR("teng_audio_play_3d: ses seviyesi negatif (%.2f), 0 yapildi", gain); gain = 0.0; }
  audio::SpatialParams sp;
  sp.pos = Vec3{(float)x, (float)y, (float)z};
  sp.min_distance = b.a3_min;
  sp.max_distance = b.a3_max;
  sp.hrtf = b.a3_hrtf;
  const audio::VoiceHandle v = b.mixer.play_3d(&b.clips[clip].clip, sp, (float)gain * b.audio_master, loop != 0);
  if (!v.valid()) { BERR("teng_audio_play_3d: komut kuyrugu dolu (klip %d) — ses calmadi", clip); return 0; }
  b.voices[v.id & 0xFFu] = Bridge::VoiceSlot{v.id, (float)gain, clip};
  b.audio_plays++;
  b.audio_plays_3d++;
  BDBG("3B ses #%u: klip %d (%s) (%.2f %.2f %.2f)%s", v.id, clip, b.clips[clip].name, x, y, z, b.a3_hrtf ? " HRTF" : "");
  return (int)v.id;
}
void teng_audio_position(int voice, double x, double y, double z) {
  CALLF("teng_audio_position", "#%d (%.2f %.2f %.2f)", voice, x, y, z);
  if (!audio_live("teng_audio_position")) return;
  if (voice <= 0) { BERR("teng_audio_position: gecersiz ses id %d", voice); return; }
  g->mixer.set_voice_position(audio::VoiceHandle{(uint32_t)voice}, Vec3{(float)x, (float)y, (float)z});
}
void teng_audio_listener(double x, double y, double z, double fx, double fy, double fz) {
  CALLF("teng_audio_listener", "(%.2f %.2f %.2f) bakis (%.2f %.2f %.2f)", x, y, z, fx, fy, fz);
  if (!audio_live("teng_audio_listener")) return;
  Bridge &b = *g;
  const Vec3 f{(float)fx, (float)fy, (float)fz};
  if (length(f) < 1e-6f) { b.listener_manual = false; BDBG("dinleyici: kamerayi izliyor"); return; }
  b.listener_manual = true;
  b.listener.pos = Vec3{(float)x, (float)y, (float)z};
  b.listener.forward = normalize(f);
  b.listener.up = {0, 1, 0};
  b.mixer.set_listener(b.listener);
}
int teng_audio_3d(double min_distance, double max_distance, int hrtf) {
  CALLF("teng_audio_3d", "min %.2f max %.2f hrtf %d", min_distance, max_distance, hrtf);
  if (!g || !g->inited) { BERR("teng_audio_3d: motor kurulmadan cagrildi (once eng_init)"); return 0; }
  if (!(min_distance > 0.0) || !(max_distance > min_distance)) {
    BERR("teng_audio_3d: gecersiz mesafe (min %.2f, max %.2f): 0 < min < max olmali", min_distance, max_distance);
    return 0;
  }
  g->a3_min = (float)min_distance;
  g->a3_max = (float)max_distance;
  g->a3_hrtf = hrtf != 0;
  BINFO("3B ses: sonum %.2f..%.2f, %s", min_distance, max_distance, hrtf ? "HRTF (MIT KEMAR)" : "panlama + kafa golgesi");
  return 1;
}
int teng_audio_beep(double hz, double seconds, double gain) {
  CALLF("teng_audio_beep", "%.1f Hz %.2f s gain %.2f", hz, seconds, gain);
  const int c = teng_audio_tone(hz, seconds);
  if (c < 0) return 0;
  return teng_audio_play(c, gain, 0);
}
void teng_audio_stop(int voice) {
  CALLF("teng_audio_stop", "#%d", voice);
  if (!audio_live("teng_audio_stop")) return;
  if (voice <= 0) { BERR("teng_audio_stop: gecersiz ses id %d", voice); return; }
  Bridge &b = *g;
  const audio::VoiceHandle h{(uint32_t)voice};
  b.mixer.stop(h);
  const uint32_t slot = (uint32_t)voice & 0xFFu;
  if (slot < kMaxVoices && b.voices[slot].id == (uint32_t)voice) b.voices[slot] = Bridge::VoiceSlot{};
  BDBG("ses #%d durduruldu", voice);
}
void teng_audio_stop_all(void) {
  CALL("teng_audio_stop_all");
  if (!audio_live("teng_audio_stop_all")) return;
  Bridge &b = *g;
  b.mixer.stop_all();
  for (uint32_t i = 0; i < kMaxVoices; i++) b.voices[i] = Bridge::VoiceSlot{};
  BDBG("butun sesler durduruldu");
}
void teng_audio_master(double gain) {
  CALLF("teng_audio_master", "%.2f", gain);
  if (!audio_live("teng_audio_master")) return;
  Bridge &b = *g;
  if (gain < 0.0) { BERR("teng_audio_master: seviye negatif (%.2f), 0 yapildi", gain); gain = 0.0; }
  if (gain > 4.0) { BERR("teng_audio_master: seviye %.2f cok yuksek (kirpma), 4 yapildi", gain); gain = 4.0; }
  b.audio_master = (float)gain;
  uint32_t n = 0;
  for (uint32_t i = 0; i < kMaxVoices; i++) {
    if (!b.voices[i].id) continue;
    b.mixer.set_gain(audio::VoiceHandle{b.voices[i].id}, b.voices[i].gain * b.audio_master);
    n++;
  }
  BDBG("ana ses seviyesi %.2f (%u calan ses guncellendi)", gain, n);
}
// Calan TEK sesin seviyesi (M3): muzik capraz gecisi, diyalogda muzigi kisma, boss
// girisinde sonumleme. Karistirici blok boyunca dogrusal rampalar (tik yok). Olmus/eski
// nesil ses id'si karistiricida yok sayilir (hata degil: ses kendiliginden bitmis olabilir).
void teng_audio_gain(int voice, double gain) {
  CALLF("teng_audio_gain", "#%d %.2f", voice, gain);
  if (!audio_live("teng_audio_gain")) return;
  if (voice <= 0) { BERR("teng_audio_gain: gecersiz ses id %d", voice); return; }
  if (gain < 0.0) { BERR("teng_audio_gain: seviye negatif (%.2f), 0 yapildi", gain); gain = 0.0; }
  if (gain > 4.0) { BERR("teng_audio_gain: seviye %.2f cok yuksek (kirpma), 4 yapildi", gain); gain = 4.0; }
  Bridge &b = *g;
  const uint32_t slot = (uint32_t)voice & 0xFFu;
  if (slot < kMaxVoices && b.voices[slot].id == (uint32_t)voice) b.voices[slot].gain = (float)gain;
  b.mixer.set_gain(audio::VoiceHandle{(uint32_t)voice}, (float)gain * b.audio_master);
}
int teng_audio_playing(void) { return g && g->audio_ok ? (int)g->mixer.stats().voices_active : 0; }
// Calan TEK sesin perdesi (S1): calma hizi orani, 2 = bir oktav ince ve iki kat kisa. Motor sesi gaza gore incelir,
// ayni carpma sesi her seferinde biraz farkli perdede calinir. 0,1..4 disi kenetlenir ve HATA loglanir.
static_assert(content::kSceneAudioPitchMin == audio::Mixer::kPitchMin && content::kSceneAudioPitchMax == audio::Mixer::kPitchMax,
              "sahne ve karistirici perde siniri ayni olmali");
void teng_audio_pitch(int voice, double pitch) {
  CALLF("teng_audio_pitch", "#%d %.3f", voice, pitch);
  if (!audio_live("teng_audio_pitch")) return;
  if (voice <= 0) { BERR("teng_audio_pitch: gecersiz ses id %d", voice); return; }
  if (!(pitch > 0.0)) { BERR("teng_audio_pitch: perde pozitif olmali (%.3f), 1 yapildi", pitch); pitch = 1.0; }
  const float p = audio::Mixer::clamp_pitch((float)pitch);
  if ((double)p != (double)(float)pitch) BERR("teng_audio_pitch: perde %.3f 0.1..4 disinda, %.2f yapildi", pitch, (double)p);
  Bridge &b = *g;
  const uint32_t slot = (uint32_t)voice & 0xFFu;
  if (slot < kMaxVoices && b.voices[slot].id == (uint32_t)voice) b.voices[slot].pitch = p;
  b.mixer.set_pitch(audio::VoiceHandle{(uint32_t)voice}, p);
}
double teng_debug_audio_pitch(int voice) {
  if (!g || voice <= 0) return 0.0;
  const uint32_t slot = (uint32_t)voice & 0xFFu;
  return slot < kMaxVoices && g->voices[slot].id == (uint32_t)voice ? (double)g->voices[slot].pitch : 0.0;
}

// --- Muzik yuvalari (M3b) -----------------------------------------------------
int teng_music_slots(int count, int seconds) {
  CALLF("teng_music_slots", "%d x %d s", count, seconds);
  if (!ready("teng_music_slots")) return 0;
  Bridge &b = *g;
  if (b.audio_ok) { BERR("teng_music_slots: ses ACIKKEN cagrildi — teng_audio_open'dan once ver (simdiki %u x %u s)", b.music_slots, b.music_slot_sec); return 0; }
  if (count < 0 || (uint32_t)count > Bridge::kMusicSlotsMax) { BERR("teng_music_slots: sayi 0..%u olmali (%d)", Bridge::kMusicSlotsMax, count); return 0; }
  if (count > 0 && (seconds < 1 || (uint32_t)seconds > Bridge::kMusicSlotSecMax)) { BERR("teng_music_slots: sure 1..%u s olmali (%d)", Bridge::kMusicSlotSecMax, seconds); return 0; }
  b.music_slots = (uint32_t)count;
  if (count > 0) b.music_slot_sec = (uint32_t)seconds;
  BINFO("muzik yuvasi: %u x %u s (sonraki teng_audio_open'da)", b.music_slots, b.music_slot_sec);
  return 1;
}
static int music_slot_clip_index(Bridge &b, int slot, const char *fn) {
  if (slot < 0 || (uint32_t)slot >= b.music_slots) {
    if (b.music_slots == 0) BERR("%s: yuva %d yok (muzik yuvasi kapali: teng_music_slots(0, ...))", fn, slot);
    else BERR("%s: yuva %d yok (0..%u; sayi teng_music_slots ile)", fn, slot, b.music_slots - 1);
    return -1;
  }
  Bridge::MusicSlot &m = b.music[slot];
  if (m.clip >= 0) return m.clip;
  if (b.clip_count >= kMaxClips) { BERR("%s: klip kapasitesi dolu (%u), yuva %d kurulamadi", fn, kMaxClips, slot); return -1; }
  m.clip = (int)b.clip_count++;
  b.clips[m.clip] = Bridge::ClipSlot{};
  b.clips[m.clip].tone = false;
  std::snprintf(b.clips[m.clip].name, sizeof b.clips[m.clip].name, "muzik yuvasi %d", slot);
  return m.clip;
}
int teng_music_slot_clip(int slot) {
  CALLF("teng_music_slot_clip", "%d", slot);
  if (!audio_live("teng_music_slot_clip")) return -1;
  return music_slot_clip_index(*g, slot, "teng_music_slot_clip");
}
int teng_music_slot_load(int slot, const char *path) {
  CALLF("teng_music_slot_load", "%d %s", slot, path ? path : "");
  if (!audio_live("teng_music_slot_load") || !path) return -1;
  Bridge &b = *g;
  const int ci = music_slot_clip_index(b, slot, "teng_music_slot_load");
  if (ci < 0) return -1;
  Bridge::MusicSlot &m = b.music[slot];
  if (!m.buf) { BERR("teng_music_slot_load: yuva %d tamponu yok (arena dolu)", slot); return -1; }
  // 1) Bu klibi calan sesleri durdur (karistirici komutu bir sonraki callback basinda tuketir).
  uint32_t durdu = 0;
  for (uint32_t i = 0; i < kMaxVoices; i++) {
    if (b.voices[i].id && b.voices[i].clip == ci) { b.mixer.stop(audio::VoiceHandle{b.voices[i].id}); b.voices[i] = Bridge::VoiceSlot{}; durdu++; }
  }
  // 2) Callback tamponu okuyor olabilir: durdurma komutunu goren bir callback'in
  //    BITMESINI bekle (sayac c0'dan ilerleyince komuttan once baslamis callback de
  //    bitmistir). Cihaz durakliyken (arka plan) callback yok: okuyan da yok.
  if (durdu && !b.audio_auto_paused) {
    m.waits++;
    const long long c0 = (long long)b.mixer.stats().callbacks;
    const uint64_t t0 = platform::now_ns();
    while ((long long)b.mixer.stats().callbacks <= c0) {
      if (platform::now_ns() - t0 > 500000000ull) { m.wait_timeouts++; BERR("teng_music_slot_load: yuva %d icin karistirici 500 ms callback vermedi — tampon yine de yaziliyor", slot); break; }
      platform::thread_sleep_us(1000);
    }
  }
  // 3) Coz. Yazma boyunca klip BOS (frames 0): bu aralikta calma istegi reddedilir.
  b.clips[ci].clip = audio::Clip{};
  bool uzun = false;
  char cerr[160] = {0};
  audio::Clip c;
  if (!audio::clip_load_into(m.buf, m.cap_frames, path, b.mixer.rate(), m.channels, &c, &uzun, cerr, sizeof cerr, m.fmt)) {
    if (uzun) m.rejects++;
    m.path[0] = 0;
    BERR("muzik yuvasi %d: %s %s: %s", slot, path, uzun ? "REDDEDILDI (cok uzun)" : "yuklenemedi", cerr);
    return uzun ? -2 : -1;
  }
  b.clips[ci].clip = c;
  m.loads++;
  std::snprintf(m.path, sizeof m.path, "%s", path);
  std::snprintf(b.clips[ci].name, sizeof b.clips[ci].name, "muzik yuvasi %d: %s", slot, path);
  const int ms = (int)((uint64_t)c.frames * 1000ull / (c.rate ? c.rate : 1));
  BINFO("muzik yuvasi %d <- %s (%u kare, %u kanal, %d ms; %u calan ses durduruldu)", slot, path, c.frames, c.channels, ms, durdu);
  return ms;
}
double teng_audio_peak(void) { return g && g->audio_ok ? (double)g->mixer.stats().peak : 0.0; }
// Ana yol SINIRLAYICI (yumusak tanh; tavan 0 = kapali) + sert kirpma sayaci.
// Karistirici +-1'de sert kirpar; yuksek seviyeli muzik + kalabalik efekt
// toplami bunu asinca hoparlorde cizirti olur. Sinirlayici zincirin sonunda.
int teng_audio_limiter(double ceiling) {
  CALLF("teng_audio_limiter", "%.2f", ceiling);
  if (!audio_live("teng_audio_limiter")) return 0;
  Bridge &b = *g;
  if (ceiling > 1.0) ceiling = 1.0;
  if (b.limiter_node < 0) {
    if (!(ceiling > 0.0)) return 1;
    b.limiter_node = b.mixer.dsp().add_limiter((float)ceiling);
    if (b.limiter_node < 0) { BERR("teng_audio_limiter: DSP zinciri dolu"); return 0; }
  } else {
    b.mixer.dsp().set_param(b.limiter_node, (float)(ceiling > 0.0 ? ceiling : 1.0));
  }
  b.mixer.dsp().set_enabled(b.limiter_node, ceiling > 0.0);
  BDBG("ana yol sinirlayici %s (tavan %.2f)", ceiling > 0.0 ? "acik" : "kapali", ceiling);
  return 1;
}
int teng_audio_clipped(void) {
  if (!g || !g->audio_ok) return 0;
  const uint64_t n = g->mixer.stats().clipped_samples;
  return n > 2000000000ull ? 2000000000 : (int)n;
}
double teng_audio_peak_max(void) { return g && g->audio_ok ? (double)g->mixer.stats().peak_pre_max : 0.0; }

// --- sorgular: isin testi ve yakinlik -------------------------------------------
// Neden kopruye girdi: oyun mantigi Tulpar'da yaziliyor ve savas/yapay zeka icin
// "onumde ne var" ile "yakinimda kim var" sorularinin cevabi lazim. Callback FFI
// olmadigi icin carpisma OLAYI veremiyoruz; bu iki SORGU onun yerini tutuyor
// (dusman gorus hatti, kilic menzili, zemin kontrolu).

// --- Jolt govdesinden varliga: O(1) esleme (Bridge::bmap) --------------------
// Carpisma halkasinin, tetik kuyrugunun ve isin testinin her sonucu bu uc
// sorgudan geciyor. Eskiden ucu de dogrusal taramaydi (ent_high <= 4096,
// betik havuzu 512, sahne varliklari); tablo artik govde indeksiyle dogrudan
// okunuyor. Tablodan gelen cevap bir de VARLIGIN kendisine karsi dogrulanir
// (canli mi, govdesi gercekten bu mu): bayat girdi "yok" olur, yanlis varlik
// olmaz.
static int bmap_slot_raw(sim::BodyId b) {
  if (!g || !g->bmap || !b.valid()) return -1;
  const uint32_t i = g->phys.body_index(b);
  if (i >= g->bmap_n) return -1;
  const Bridge::BodyMapEntry &m = g->bmap[i];
  if (m.v != b.v || m.slot < 0 || (uint32_t)m.slot >= kMaxEntities) return -1;
  const Ent &e = g->ents[m.slot];
  return e.alive && e.body.v == b.v ? m.slot : -1;
}
static int bmap_scene_raw(sim::BodyId b) {
  if (!g || !g->bmap || !g->scene_ok || !b.valid()) return -1;
  const uint32_t i = g->phys.body_index(b);
  if (i >= g->bmap_n) return -1;
  const Bridge::BodyMapEntry &m = g->bmap[i];
  if (m.v != b.v || m.scene < 0 || (uint32_t)m.scene >= g->srt.view().h->entity_count) return -1;
  return g->srt.entity_body((uint32_t)m.scene).v == b.v ? m.scene : -1;
}
// ESKI dogrusal taramalar — yalniz denetim kipinde (TULPAR_ENGINE_GOVDE_DENETIM)
// kosar; eslemenin olcut cubugu.
static int scan_slot_of_body(sim::BodyId b) {
  if (!g || !b.valid()) return -1;
  for (uint32_t i = 0; i < g->ent_high; i++) {
    const Ent &e = g->ents[i];
    if (e.alive && e.body.valid() && e.body.v == b.v) return (int)i;
  }
  return -1;
}
static int scan_scene_of_body(sim::BodyId b) {
  if (!g || !g->scene_ok || !b.valid()) return -1;
  const uint32_t n = g->srt.view().h->entity_count;
  for (uint32_t i = 0; i < n; i++) {
    const sim::BodyId sb = g->srt.entity_body(i);
    if (sb.valid() && sb.v == b.v) return (int)i;
  }
  return -1;
}
static int scan_bound_slot_of_body(sim::BodyId body) {
  if (!g || !body.valid() || !g->bound_n) return -1;
  for (uint32_t k = 0; k < kMaxBoundScripts; k++) {
    const int32_t s = g->bound[k].slot;
    if (s < 0) continue;
    const Ent &e = g->ents[s];
    if (e.alive && e.body.valid() && e.body.v == body.v) return s;
  }
  return -1;
}
// Denetim: esleme != tarama. HATA loglar (ilk 8'i satir basar, gerisi sayilir
// ve kapanis satirinda gorunur) ve ESLEMENIN cevabini dondurmeye devam eder —
// denetim davranisi degistirmez, yalniz gozler.
static void bmap_denetle(const char *ne, sim::BodyId b, int esleme, int tarama) {
  g->bmap_checks++;
  if (esleme == tarama) return;
  g->bmap_mismatch++;
  if (g->bmap_mismatch <= 8)
    BERR("govde eslemesi UYUSMAZLIGI (%s): govde %08x indeks %u -> esleme %d, dogrusal tarama %d", ne, b.v, g->phys.body_index(b), esleme, tarama);
  else
    g_log.errors++; // satir basilmadi ama hata SAYILDI (kapanista toplam)
}
// Jolt govde id'sinden kopru varlik id'si (0 = kopru varligi degil).
static int ent_id_of_body(sim::BodyId b) {
  const int s = bmap_slot_raw(b);
  if (g && g->bmap_audit && b.valid()) bmap_denetle("kopru varligi", b, s, scan_slot_of_body(b));
  return s >= 0 ? make_id((uint32_t)s) : 0;
}
// Jolt govde id'sinden sahne varlik dizini (-1 = sahne govdesi degil).
static int scene_idx_of_body(sim::BodyId b) {
  const int i = bmap_scene_raw(b);
  if (g && g->bmap_audit && b.valid()) bmap_denetle("sahne varligi", b, i, scan_scene_of_body(b));
  return i;
}
// Govdeden BETIKLI kopru varliginin yuvasi (-1 = yok).
static int bound_slot_of_body(Bridge &b, sim::BodyId body) {
  int s = b.bound_n ? bmap_slot_raw(body) : -1;
  if (s >= 0 && b.ents[s].bound < 0) s = -1;
  if (b.bmap_audit && body.valid()) bmap_denetle("betikli kopru varligi", body, s, scan_bound_slot_of_body(body));
  return s;
}
int teng_body_map_audit_checks(void) { return g ? (int)g->bmap_checks : 0; }
int teng_body_map_audit_mismatches(void) { return g ? (int)g->bmap_mismatch : 0; }
int teng_debug_body_map_corrupt(int id) {
  const int32_t s = slot_of(id, "teng_debug_body_map_corrupt");
  if (s < 0 || !g->bmap) return 0;
  const sim::BodyId body = g->ents[s].body;
  const uint32_t i = g->phys.body_index(body);
  if (!body.valid() || i >= g->bmap_n) return 0;
  // Tam kimligin sira numarasi bitlerini ters cevir: girdi "baska bir govdenin"
  // gibi gorunur, sorgu yok der. Ikinci cagri geri alir.
  g->bmap[i].v ^= 0xFF000000u;
  BINFO("govde eslemesi: #%d (govde %08x) girdisi TEST icin %s", id, body.v, g->bmap[i].v == body.v ? "geri alindi" : "bozuldu");
  return 1;
}

// Varligin sinir yaricapi (kure sorgusu icin kaba kusatma).
static float ent_bound_radius(const Ent &e) {
  switch (e.kind) {
  case Kind::Sphere: return e.radius * e.scale;
  case Kind::Box: return length(e.half) * e.scale;
  case Kind::Model: return 0.5f * e.scale; // govdesiz: nominal kutu olcusu
  case Kind::Character: return (e.height * 0.5f > e.radius ? e.height * 0.5f : e.radius) * e.scale;
  default: return 0.0f;
  }
}
// --- kamera: gorus acisi, ekran isini, secme, dunya->ekran (Geri bildirim #12) ---
void teng_camera_fov(double deg) {
  CALLF("teng_camera_fov", "%.2f", deg);
  if (!g) g = new (g_storage) Bridge();
  if (!(deg >= 10.0 && deg <= 120.0)) {
    BERR("teng_camera_fov: dikey aci 10..120 derece olmali (%.2f), kirpildi", deg);
    deg = deg > 120.0 ? 120.0 : 10.0;
  }
  g->cam_fov = (float)(deg * (double)kBridgePi / 180.0);
}
int teng_camera_mirror(int on) {
  CALLF("teng_camera_mirror", "%d", on);
  if (!ready("teng_camera_mirror")) return 0;
  Bridge &b = *g;
  // POZITIF KONTROL (kapi bridge_camera_mirror_*): ayna acik, sarim DUZ
  // boru hatlari -> on yuzler ayiklanir; kapinin sarimi olctugunu gosterir.
  const char *ke = std::getenv("TULPAR_ENGINE_AYNA_SARIM_ESKI");
  b.ren.debug_mirror_keep_winding(ke && ke[0] == '1');
  if (!b.ren.set_mirror_x(on != 0)) {
    BERR("teng_camera_mirror: ayna acilamadi (%s) — sahne aynasiz", b.ren.mirror_error());
    b.cam_mirror = false;
    return 0;
  }
  if (b.cam_mirror != (on != 0)) BINFO("kamera aynasi %s", on ? "ACIK (sahne yatay cevrik, HUD duz)" : "kapali");
  b.cam_mirror = on != 0;
  return b.cam_mirror ? 1 : 0;
}
int teng_camera_mirror_get(void) { return g && g->cam_mirror ? 1 : 0; }
double teng_camera_fov_get(void) { return (g ? (double)g->cam_fov : (double)kBridgePi / 3.5) * 180.0 / (double)kBridgePi; }
int teng_screen_ray(double sx, double sy) {
  if (!ready("teng_screen_ray")) return 0;
  CamFrame c;
  if (!cam_frame(*g, &c)) { BERR("teng_screen_ray: gorunen alan yok (pencere 0x0)"); return 0; }
  const float nx = (float)(sx / c.w) * 2.0f - 1.0f, ny = 1.0f - (float)(sy / c.h) * 2.0f;
  g->sray_o = c.eye;
  g->sray_d = normalize(c.f + c.r * (nx * c.tan_half * c.aspect) + c.u * (ny * c.tan_half));
  return 1;
}
double teng_screen_ray_ox(void) { return g ? g->sray_o.x : 0; }
double teng_screen_ray_oy(void) { return g ? g->sray_o.y : 0; }
double teng_screen_ray_oz(void) { return g ? g->sray_o.z : 0; }
double teng_screen_ray_dx(void) { return g ? g->sray_d.x : 0; }
double teng_screen_ray_dy(void) { return g ? g->sray_d.y : 0; }
double teng_screen_ray_dz(void) { return g ? g->sray_d.z : -1; }
double teng_pick(double sx, double sy, double max_dist) {
  CALLF("teng_pick", "(%.1f %.1f) mesafe %.1f", sx, sy, max_dist);
  if (!teng_screen_ray(sx, sy)) return -1.0;
  const Vec3 o = g->sray_o, d = g->sray_d;
  return teng_raycast(o.x, o.y, o.z, d.x, d.y, d.z, max_dist, 0);
}
int teng_world_to_screen(double x, double y, double z) {
  if (!ready("teng_world_to_screen")) return 0;
  CamFrame c;
  if (!cam_frame(*g, &c)) return 0;
  const Vec3 v = Vec3{(float)x, (float)y, (float)z} - c.eye;
  const float zf = dot(v, c.f);
  if (zf <= g->cam_near) { g->scr_x = g->scr_y = -1.0f; return 0; } // kameranin arkasinda / yakin duzlemin onunde
  const float nx = dot(v, c.r) / (zf * c.tan_half * c.aspect), ny = dot(v, c.u) / (zf * c.tan_half);
  g->scr_x = (nx + 1.0f) * 0.5f * c.w;
  g->scr_y = (1.0f - ny) * 0.5f * c.h;
  return (nx >= -1.0f && nx <= 1.0f && ny >= -1.0f && ny <= 1.0f) ? 1 : 0;
}
double teng_screen_x(void) { return g ? g->scr_x : -1; }
double teng_screen_y(void) { return g ? g->scr_y : -1; }

double teng_raycast(double ox, double oy, double oz, double dx, double dy, double dz, double max_dist, int skip_id) {
  CALLF("teng_raycast", "(%.2f %.2f %.2f) yon (%.2f %.2f %.2f) mesafe %.2f atla #%d", ox, oy, oz, dx, dy, dz, max_dist, skip_id);
  if (!ready("teng_raycast")) return -1.0;
  Bridge &b = *g;
  b.ray_dist = -1.0f;
  b.ray_point = Vec3{0, 0, 0};
  b.ray_normal = Vec3{0, 0, 0};
  b.ray_id = 0;
  b.ray_scene = -1;
  if (max_dist <= 0.0) { BERR("teng_raycast: mesafe pozitif olmali (%.2f)", max_dist); return -1.0; }
  Vec3 dir{(float)dx, (float)dy, (float)dz};
  const float dl = length(dir);
  if (dl <= 1e-6f) { BERR("teng_raycast: yon vektoru sifir uzunlukta"); return -1.0; }
  dir = dir * (1.0f / dl);
  // skip_id: o varligin govdesi sorguda YOK sayilir (Jolt IgnoreSingleBodyFilter)
  // — tam sonuc, her turde. ESKI yol (2026-09-24'e kadar): atlanacak govdeye
  // carpinca onu kusatan kure kadar ileriden yeniden at; o kurenin icindeki
  // baska carpmalar ATLANIYORDU. Kurede bu, govdeye bitisik ~1 m'lik bir kor
  // bolge demekti: dusmanin engel yoklamasi bitisik duvari gormuyor, gorus
  // hatti bitisik duvarin icinden geciyordu. Karakterde daha kotuydu (kusatma
  // yarim boy): ortadan asagi isin zemine 0.90 m yerine 1.82 m dedi (kapi 10c).
  // Tam filtreye gecis engine_aksiyon'un dengesini oynatti (oyun eski kor
  // bolgeye gore ayarlanmisti); oyun yeniden ayarlandi, olcumu oyunun basinda.
  sim::BodyId skip{};
  if (skip_id != 0) {
    const int32_t s = slot_of(skip_id, "teng_raycast");
    if (s >= 0) skip = b.ents[s].body;
  }
  const Vec3 org{(float)ox, (float)oy, (float)oz};
  sim::RayHit h{};
  if (b.phys.raycast(org, dir, (float)max_dist, &h, skip)) {
    b.ray_dist = h.distance;
    b.ray_point = h.point;
    b.ray_normal = h.normal;
    b.ray_id = ent_id_of_body(h.body);
    b.ray_scene = scene_idx_of_body(h.body);
    BTRACE("isin carpti: mesafe %.3f nokta (%.2f %.2f %.2f) varlik #%d sahne %d", b.ray_dist, b.ray_point.x, b.ray_point.y, b.ray_point.z,
           b.ray_id, b.ray_scene);
    return b.ray_dist;
  }
  BTRACE("isin iskaladi (mesafe %.2f)", max_dist);
  return -1.0;
}
// F2 SUPURME: kure / kutu `o`dan `d` yonunde kaydirilir, ilk dokunus. Sonuc teng_raycast ile AYNI alanlara yazilir
// (teng_ray_x/y/z nokta, teng_ray_n* normal, teng_ray_id / teng_ray_scene): "son sorgu" isin ya da supurmedir.
static double sweep_query(const char *fn, bool kutu, double ox, double oy, double oz, double dx, double dy, double dz, double r_or_hx,
                          double hy, double hz, double yaw_deg, double max_dist, int skip_id) {
  if (!ready(fn)) return -1.0;
  Bridge &b = *g;
  b.ray_dist = -1.0f;
  b.ray_point = Vec3{0, 0, 0};
  b.ray_normal = Vec3{0, 0, 0};
  b.ray_id = 0;
  b.ray_scene = -1;
  if (!(max_dist > 0.0) || !std::isfinite(max_dist)) { BERR("%s: mesafe pozitif olmali (%.2f)", fn, max_dist); return -1.0; }
  const Vec3 dir{(float)dx, (float)dy, (float)dz};
  if (!(length(dir) > 1e-6f)) { BERR("%s: yon vektoru sifir uzunlukta", fn); return -1.0; }
  if (!(r_or_hx > 0.0) || (kutu && (!(hy > 0.0) || !(hz > 0.0))) || !std::isfinite(r_or_hx) || !std::isfinite(hy) || !std::isfinite(hz)) {
    BERR(kutu ? "%s: yari kenarlar pozitif olmali" : "%s: yaricap pozitif olmali", fn);
    return -1.0;
  }
  if (!std::isfinite(yaw_deg) || !std::isfinite(ox) || !std::isfinite(oy) || !std::isfinite(oz)) { BERR("%s: konum / aci sonlu degil", fn); return -1.0; }
  sim::BodyId skip{};
  if (skip_id != 0) {
    const int32_t s = slot_of(skip_id, fn);
    if (s >= 0) skip = b.ents[s].body;
  }
  const Vec3 org{(float)ox, (float)oy, (float)oz};
  sim::RayHit h{};
  bool carpti;
  if (kutu) {
    const float yr = (float)(yaw_deg * 3.14159265358979323846 / 180.0);
    carpti = b.phys.box_cast(org, dir, Vec3{(float)r_or_hx, (float)hy, (float)hz}, Quat::axis_angle(Vec3{0, 1, 0}, yr), (float)max_dist, &h, skip);
  } else carpti = b.phys.sphere_cast(org, dir, (float)r_or_hx, (float)max_dist, &h, skip);
  b.sweep_calls++;
  if (!carpti) return -1.0;
  b.sweep_hits++;
  b.ray_dist = h.distance;
  b.ray_point = h.point;
  b.ray_normal = h.normal;
  b.ray_id = ent_id_of_body(h.body);
  b.ray_scene = scene_idx_of_body(h.body);
  return b.ray_dist;
}
double teng_sphere_cast(double ox, double oy, double oz, double dx, double dy, double dz, double radius, double max_dist, int skip_id) {
  CALLF("teng_sphere_cast", "(%.2f %.2f %.2f) yon (%.2f %.2f %.2f) r %.2f mesafe %.2f atla #%d", ox, oy, oz, dx, dy, dz, radius, max_dist, skip_id);
  return sweep_query("teng_sphere_cast", false, ox, oy, oz, dx, dy, dz, radius, 1.0, 1.0, 0.0, max_dist, skip_id);
}
double teng_box_cast(double ox, double oy, double oz, double dx, double dy, double dz, double hx, double hy, double hz, double yaw_deg, double max_dist,
                     int skip_id) {
  CALLF("teng_box_cast", "(%.2f %.2f %.2f) yon (%.2f %.2f %.2f) yari (%.2f %.2f %.2f) yaw %.1f mesafe %.2f atla #%d", ox, oy, oz, dx, dy, dz, hx, hy, hz,
        yaw_deg, max_dist, skip_id);
  return sweep_query("teng_box_cast", true, ox, oy, oz, dx, dy, dz, hx, hy, hz, yaw_deg, max_dist, skip_id);
}
double teng_ray_x(void) { return g ? g->ray_point.x : 0.0; }
double teng_ray_y(void) { return g ? g->ray_point.y : 0.0; }
double teng_ray_z(void) { return g ? g->ray_point.z : 0.0; }
double teng_ray_nx(void) { return g ? g->ray_normal.x : 0.0; }
double teng_ray_ny(void) { return g ? g->ray_normal.y : 0.0; }
double teng_ray_nz(void) { return g ? g->ray_normal.z : 0.0; }
int teng_ray_id(void) { return g ? g->ray_id : 0; }
int teng_ray_scene(void) { return g ? g->ray_scene : -1; }

// Kure sorgusunun govdesi (teng_overlap ve teng_nearest ayni kodu kullanir ki
// "en yakin" ile "listenin ilki" ayrisamasin).
static uint32_t overlap_query(const char *fn, double x, double y, double z, double radius, int skip_id) {
  Bridge &b = *g;
  b.ovl_n = 0;
  if (radius <= 0.0) { BERR("%s: yaricap pozitif olmali (%.2f)", fn, radius); return 0; }
  int32_t skip_slot = -1;
  if (skip_id != 0) skip_slot = slot_of(skip_id, fn);
  const Vec3 c{(float)x, (float)y, (float)z};
  bool full = false;
  for (uint32_t i = 0; i < b.ent_high; i++) {
    const Ent &e = b.ents[i];
    if (!e.alive || (int32_t)i == skip_slot) continue;
    // Zemin her sorguyu doldururdu (tek dev govde), isigin govdesi yok. Tetik
    // hacmi de HEDEF degil: "en yakin dusman" sorgusu bolgeyi dondurmesin.
    if (e.kind == Kind::Ground || e.kind == Kind::Light || e.sensor) continue;
    const float d = length(ent_pos(e) - c);
    if (d > (float)radius + ent_bound_radius(e)) continue;
    if (b.ovl_n >= kMaxOverlap) { full = true; break; }
    uint32_t k = b.ovl_n++;
    while (k > 0 && b.ovl[k - 1].dist > d) { b.ovl[k] = b.ovl[k - 1]; k--; } // yakindan uzaga (n <= 64)
    b.ovl[k].id = make_id(i);
    b.ovl[k].dist = d;
  }
  if (full) BDBG("%s: sonuc tavani %u doldu, kalan varliklar atlandi", fn, kMaxOverlap);
  BTRACE("%s: (%.2f %.2f %.2f) r%.2f -> %u sonuc", fn, x, y, z, radius, b.ovl_n);
  return b.ovl_n;
}
int teng_overlap(double x, double y, double z, double radius, int skip_id) {
  CALLF("teng_overlap", "(%.2f %.2f %.2f) r%.2f atla #%d", x, y, z, radius, skip_id);
  if (!ready("teng_overlap")) return 0;
  return (int)overlap_query("teng_overlap", x, y, z, radius, skip_id);
}
int teng_overlap_id(int i) {
  if (!g) return 0;
  if (i < 0 || (uint32_t)i >= g->ovl_n) { BERR("teng_overlap_id: dizin %d sinir disi (%u sonuc)", i, g->ovl_n); return 0; }
  return g->ovl[i].id;
}
double teng_overlap_dist(int i) {
  if (!g) return 0.0;
  if (i < 0 || (uint32_t)i >= g->ovl_n) { BERR("teng_overlap_dist: dizin %d sinir disi (%u sonuc)", i, g->ovl_n); return 0.0; }
  return g->ovl[i].dist;
}
int teng_nearest(double x, double y, double z, double radius, int skip_id) {
  CALLF("teng_nearest", "(%.2f %.2f %.2f) r%.2f atla #%d", x, y, z, radius, skip_id);
  if (!ready("teng_nearest")) return 0;
  return overlap_query("teng_nearest", x, y, z, radius, skip_id) ? g->ovl[0].id : 0;
}

// --- navmesh (sahne blob'undaki bake; runtime yalniz sorgular) -------------------
int teng_nav_ok(void) { return g && g->nav_ok ? 1 : 0; }
int teng_nav_polys(void) { return g && g->nav_ok ? (int)g->nav.polys() : 0; }
// --- Carpisma olaylari -------------------------------------------------------
// Kuyruk okumasi: gecersiz indis SESSIZCE 0 donmez, hata loglar. Bir oyun
// donguyu yanlis sinirlarsa bunu gormeli; sessiz 0 "carpma yok" gibi okunur.
static const sim::ContactEvent *contact_at(const char *who, int i) {
  if (!ready(who)) return nullptr;
  const uint32_t n = g->phys.contact_count();
  if (i < 0 || (uint32_t)i >= n) {
    BERR("%s: carpisma dizini %d sinir disi (%u olay)", who, i, n);
    return nullptr;
  }
  static sim::ContactEvent tmp;
  tmp = g->phys.contact((uint32_t)i);
  return &tmp;
}
int teng_collision_count(void) {
  if (!ready("teng_collision_count")) return 0;
  const uint32_t n = g->phys.contact_count();
  const uint32_t d = g->phys.contact_overflow();
  // Tasma BIR KEZ degil, oldugu her karede loglanir: sessiz kirpilma bu
  // koprude en pahali hata sinifi olurdu (oyun "carpma gelmedi" sanir).
  if (d && g->frame != g->collision_warn_frame) {
    g->collision_warn_frame = g->frame;
    BERR("teng_collision_count: %u carpisma olayi DUSTU (halka %u yuva) — kapasiteyi buyut ya da daha erken tuket", d, n);
  }
  return (int)n;
}
int teng_collision_dropped(void) { return g ? (int)g->phys.contact_overflow() : 0; }
int teng_collision_a(int i) {
  const sim::ContactEvent *e = contact_at("teng_collision_a", i);
  return e ? ent_id_of_body(e->a) : 0;
}
int teng_collision_b(int i) {
  const sim::ContactEvent *e = contact_at("teng_collision_b", i);
  return e ? ent_id_of_body(e->b) : 0;
}
int teng_collision_scene_a(int i) {
  const sim::ContactEvent *e = contact_at("teng_collision_scene_a", i);
  return e ? scene_idx_of_body(e->a) : -1;
}
int teng_collision_scene_b(int i) {
  const sim::ContactEvent *e = contact_at("teng_collision_scene_b", i);
  return e ? scene_idx_of_body(e->b) : -1;
}
double teng_collision_x(int i) {
  const sim::ContactEvent *e = contact_at("teng_collision_x", i);
  return e ? e->point.x : 0.0;
}
double teng_collision_y(int i) {
  const sim::ContactEvent *e = contact_at("teng_collision_y", i);
  return e ? e->point.y : 0.0;
}
double teng_collision_z(int i) {
  const sim::ContactEvent *e = contact_at("teng_collision_z", i);
  return e ? e->point.z : 0.0;
}
double teng_collision_nx(int i) {
  const sim::ContactEvent *e = contact_at("teng_collision_nx", i);
  return e ? e->normal.x : 0.0;
}
double teng_collision_ny(int i) {
  const sim::ContactEvent *e = contact_at("teng_collision_ny", i);
  return e ? e->normal.y : 0.0;
}
double teng_collision_nz(int i) {
  const sim::ContactEvent *e = contact_at("teng_collision_nz", i);
  return e ? e->normal.z : 0.0;
}
double teng_collision_speed(int i) {
  const sim::ContactEvent *e = contact_at("teng_collision_speed", i);
  return e ? e->speed : 0.0;
}

// --- Tetik olaylari -----------------------------------------------------------
// Sirali tampondan (teng_frame_end). Gecersiz indis SESSIZCE 0 donmez, hata
// loglar — carpisma kuyruguyla ayni sozlesme.
static const sim::SensorEvent *trigger_at(const char *who, int i) {
  if (!ready(who)) return nullptr;
  if (i < 0 || (uint32_t)i >= g->tetik_n) {
    BERR("%s: tetik olay dizini %d sinir disi (%u olay)", who, i, g->tetik_n);
    return nullptr;
  }
  return &g->tetik[i];
}
int teng_trigger_count(void) { return ready("teng_trigger_count") ? (int)g->tetik_n : 0; }
int teng_trigger_dropped(void) { return g ? (int)g->phys.sensor_overflow() : 0; }
int teng_trigger_zone(int i) {
  const sim::SensorEvent *e = trigger_at("teng_trigger_zone", i);
  return e ? ent_id_of_body(e->sensor) : 0;
}
int teng_trigger_zone_scene(int i) {
  const sim::SensorEvent *e = trigger_at("teng_trigger_zone_scene", i);
  return e ? scene_idx_of_body(e->sensor) : -1;
}
int teng_trigger_other(int i) {
  const sim::SensorEvent *e = trigger_at("teng_trigger_other", i);
  return e ? ent_id_of_body(e->other) : 0;
}
int teng_trigger_other_scene(int i) {
  const sim::SensorEvent *e = trigger_at("teng_trigger_other_scene", i);
  return e ? scene_idx_of_body(e->other) : -1;
}
int teng_trigger_entered(int i) {
  const sim::SensorEvent *e = trigger_at("teng_trigger_entered", i);
  return e && e->enter ? 1 : 0;
}

int teng_nav_partial(void) { return g && g->nav_partial ? 1 : 0; }
int teng_nav_path(double fx, double fy, double fz, double tx, double ty, double tz) {
  CALLF("teng_nav_path", "(%.2f %.2f %.2f) -> (%.2f %.2f %.2f)", fx, fy, fz, tx, ty, tz);
  if (!ready("teng_nav_path")) return 0;
  Bridge &b = *g;
  b.nav_n = 0;
  b.nav_partial = false;
  if (!b.nav_ok) { BERR("teng_nav_path: yuklu sahnede navmesh yok (engine_sahnec bake etmedi)"); return 0; }
  bool partial = false;
  const int n = b.nav.find_path(Vec3{(float)fx, (float)fy, (float)fz}, Vec3{(float)tx, (float)ty, (float)tz}, b.nav_pts, (int)kMaxNavPoints,
                                &partial);
  b.nav_n = n > 0 ? (uint32_t)n : 0;
  b.nav_partial = partial;
  BTRACE("navmesh yolu: %u nokta%s", b.nav_n, partial ? " (kismi)" : "");
  return (int)b.nav_n;
}
static bool nav_idx_ok(int i, const char *fn) {
  if (!g) return false;
  if (i < 0 || (uint32_t)i >= g->nav_n) { BERR("%s: dizin %d sinir disi (%u nokta)", fn, i, g ? g->nav_n : 0u); return false; }
  return true;
}
double teng_nav_x(int i) { return nav_idx_ok(i, "teng_nav_x") ? g->nav_pts[i].x : 0.0; }
double teng_nav_y(int i) { return nav_idx_ok(i, "teng_nav_y") ? g->nav_pts[i].y : 0.0; }
double teng_nav_z(int i) { return nav_idx_ok(i, "teng_nav_z") ? g->nav_pts[i].z : 0.0; }

int teng_nav_nearest(double x, double y, double z) {
  CALLF("teng_nav_nearest", "(%.2f %.2f %.2f)", x, y, z);
  if (!ready("teng_nav_nearest")) return 0;
  Bridge &b = *g;
  b.nav_near_ok = false;
  b.nav_near = Vec3{(float)x, (float)y, (float)z};
  if (!b.nav_ok) { BERR("teng_nav_nearest: yuklu sahnede navmesh yok (engine_sahnec bake etmedi)"); return 0; }
  Vec3 out{};
  if (!b.nav.nearest_point(Vec3{(float)x, (float)y, (float)z}, &out)) {
    // Sessiz 0 degil: cagiran "nokta mesh'in cok uzaginda" ile "navmesh yok"u
    // ayirt edebilmeli, ikisi de 0 donuyor.
    BTRACE("navmesh en yakin nokta: arama kutusunda poligon yok");
    return 0;
  }
  b.nav_near = out;
  b.nav_near_ok = true;
  BTRACE("navmesh en yakin nokta: (%.2f %.2f %.2f) -> (%.2f %.2f %.2f)", x, y, z, (double)out.x, (double)out.y, (double)out.z);
  return 1;
}
double teng_nav_near_x(void) { return g ? (double)g->nav_near.x : 0.0; }
double teng_nav_near_y(void) { return g ? (double)g->nav_near.y : 0.0; }
double teng_nav_near_z(void) { return g ? (double)g->nav_near.z : 0.0; }

int teng_nav_raycast(double fx, double fy, double fz, double tx, double ty, double tz) {
  CALLF("teng_nav_raycast", "(%.2f %.2f %.2f) -> (%.2f %.2f %.2f)", fx, fy, fz, tx, ty, tz);
  if (!ready("teng_nav_raycast")) return 0;
  Bridge &b = *g;
  b.nav_ray_t = 1.0f;
  if (!b.nav_ok) { BERR("teng_nav_raycast: yuklu sahnede navmesh yok (engine_sahnec bake etmedi)"); return 0; }
  float t = 1.0f;
  const bool blocked = b.nav.raycast(Vec3{(float)fx, (float)fy, (float)fz}, Vec3{(float)tx, (float)ty, (float)tz}, &t);
  b.nav_ray_t = t;
  BTRACE("navmesh gorus: %s (t=%.3f)", blocked ? "ENGEL" : "temiz", (double)t);
  return blocked ? 1 : 0;
}
double teng_nav_ray_t(void) { return g ? (double)g->nav_ray_t : 1.0; }

// --- olcum ----------------------------------------------------------------------
int teng_draw_count(void) { return g ? (int)g->ren.stats().draws : 0; }
int teng_body_count(void) { return g && g->inited ? (int)g->phys.stats().bodies : 0; }
int teng_light_count(void) { return g ? (int)g->last_lights : 0; }
double teng_frame_ms(void) {
  if (!g || !g->inited) return 0;
  static uint64_t scratch[1200]; // profiler sozlesmesi: kare kapasitesinin 2 KATI (ilk yari ornek, ikinci yari siralama)
  const FrameStats st = g->prof.frame_stats(Span<uint64_t>(scratch, 1200), 120);
  return st.p50_ns / 1e6;
}
int teng_rss_kb(void) { return (int)(platform::os_resident_bytes() / 1024); }
int teng_local_day(void) { return (int)platform::local_day_index(-1); }
int teng_virtual_mb(void) { return (int)(platform::os_virtual_bytes() >> 20); }
int teng_thread_count(void) { return (int)platform::os_thread_count(); }
int teng_vk_live(void) {
  if (g && g->inited) {
    rhi::VkObjCounts c{};
    return rhi::vk_counters_read(g->dev.handle(), &c) ? vk_live_of(c) : -1;
  }
  return g_vk_live_last;
}

} // extern "C"

// ---------------------------------------------------------------------------
// Teshis raporu (yayin adimi 6, 2026-10-13): AG YOK. Cokmede (platform/crash
// isleyicisi) ve oturumun HATA'sinda uygulamanin kendi dizinine kucuk bir metin
// yazilir: surum, cihaz, hata sayisi, son log satirlari. Oyun bir SONRAKI
// acilista teng_report_pending ile bulur, oyuncu isterse teng_report_share ile
// paylasir (Android: ACTION_SEND metni — hangi uygulamaya gidecegini OYUNCU
// secer), sonra teng_report_dismiss ile siler. Hicbir sey kendiliginden
// gonderilmez (Data safety: "veri toplanmiyor / paylasilmiyor" bu yuzden dogru).
//
// Dizin: Android'de host verir (cokme raporlariyla AYNI dizin, externalDataPath
// ya da internalDataPath); masaustunde TULPAR_ENGINE_RAPOR ya da "." — penceresiz
// kosumda (kapilar, otopilot) YALNIZ TULPAR_ENGINE_RAPOR verilirse: kapi kosumlari
// oyun dizinine rapor dokmesin.
// ---------------------------------------------------------------------------
#if !defined(_WIN32)
#include <sys/utsname.h>
#endif
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ctime>

namespace {
constexpr uint32_t kRaporPaylasMax = 16384; // paylasilan metin tavani (bayt)
struct Rapor {
  bool on = false;
  bool yazildi = false;  // bu oturumda rapor dosyasi yazildi mi (ilk HATA)
  bool yaziyor = false;  // yeniden giris korumasi
  char dir[512] = {0};
  char version[64] = {0};
  char device[192] = {0};
  char pending[640] = {0};
  char path[640] = {0};  // bu oturumun rapor dosyasi
  bool (*share)(const char *subject, const char *text) = nullptr;
  uint32_t writes = 0, shares = 0;
};
Rapor g_rapor;
char g_rapor_host_dir[512] = {0};
char g_rapor_host_device[192] = {0};
char g_rapor_metin[kRaporPaylasMax + 1];

// --- async-signal-safe yazim (cokme isleyicisi ek govdesi) --------------------
void rw_str(int fd, const char *p) {
  size_t n = std::strlen(p);
  while (n) {
    const ssize_t k = ::write(fd, p, n);
    if (k <= 0) return;
    p += k;
    n -= (size_t)k;
  }
}
void rw_dec(int fd, uint32_t v) {
  char buf[12];
  int i = 11;
  buf[i] = 0;
  if (v == 0) buf[--i] = '0';
  while (v) { buf[--i] = (char)('0' + v % 10); v /= 10; }
  rw_str(fd, buf + i);
}
// Ortak govde: hem cokme raporu (fd, isleyici icinden) hem HATA raporu bunu yazar.
// Yalniz hazir tamponlar okunur; malloc/printf/kilit yok.
void rapor_govde_fd(int fd) {
  rw_str(fd, "surum: ");
  rw_str(fd, g_rapor.version[0] ? g_rapor.version : "?");
  rw_str(fd, "\ncihaz: ");
  rw_str(fd, g_rapor.device[0] ? g_rapor.device : "?");
  rw_str(fd, "\nhata: ");
  rw_dec(fd, g_log.errors);
  rw_str(fd, " uyari: ");
  rw_dec(fd, g_log.warnings);
  rw_str(fd, " kare: ");
  rw_dec(fd, g_log.frame);
  rw_str(fd, "\nson_cagri: ");
  rw_str(fd, g_log.last_call ? g_log.last_call : "-");
  rw_str(fd, "\nlog (son ");
  rw_dec(fd, g_log.ring_n);
  rw_str(fd, " satir):\n");
  for (uint32_t i = 0; i < g_log.ring_n; i++) {
    const uint32_t idx = (g_log.ring_head + kLogRing - g_log.ring_n + i) % kLogRing;
    char *sat = g_log.ring[idx];
    const void *son = std::memchr(sat, 0, kLogLine);
    const size_t n = son ? (size_t)((const char *)son - sat) : kLogLine;
    rw_str(fd, "  ");
    for (size_t yaz = 0; yaz < n;) {
      const ssize_t k = ::write(fd, sat + yaz, n - yaz);
      if (k <= 0) break;
      yaz += (size_t)k;
    }
    rw_str(fd, "\n");
  }
}
void rapor_cokme_eki(int fd) { if (g_rapor.on) rapor_govde_fd(fd); }

bool rapor_adi_mi(const char *ad) {
  const size_t n = std::strlen(ad);
  if (std::strcmp(ad, "tulpar_rapor.txt") == 0) return true;
  return n > 10 && std::strncmp(ad, "crash_", 6) == 0 && std::strcmp(ad + n - 4, ".txt") == 0;
}
// Dizindeki en yeni rapor (cokme ya da HATA) -> g_rapor.pending. Bu oturumun
// raporu henuz yazilmadigi icin bulunan her sey ONCEKI oturumlardan.
void rapor_tara() {
  g_rapor.pending[0] = 0;
  DIR *d = opendir(g_rapor.dir);
  if (!d) return;
  double en_yeni = -1.0;
  while (struct dirent *e = readdir(d)) {
    if (!rapor_adi_mi(e->d_name)) continue;
    char yol[640];
    std::snprintf(yol, sizeof yol, "%.500s/%.120s", g_rapor.dir, e->d_name);
    struct stat st;
    if (stat(yol, &st) != 0 || st.st_size <= 0) continue;
    if ((double)st.st_mtime > en_yeni) { en_yeni = (double)st.st_mtime; std::snprintf(g_rapor.pending, sizeof g_rapor.pending, "%s", yol); }
  }
  closedir(d);
}
bool rapor_yaz(const char *sebep) {
  if (!g_rapor.on || g_rapor.yaziyor) return false;
  g_rapor.yaziyor = true;
  std::snprintf(g_rapor.path, sizeof g_rapor.path, "%s/tulpar_rapor.txt", g_rapor.dir);
  char gecici[660];
  std::snprintf(gecici, sizeof gecici, "%s.yeni", g_rapor.path);
  std::FILE *f = std::fopen(gecici, "wb");
  bool ok = false;
  if (f) {
    char zaman[40] = "?";
    const std::time_t t = std::time(nullptr);
    if (const std::tm *tm = std::gmtime(&t)) std::strftime(zaman, sizeof zaman, "%Y-%m-%d %H:%M:%S UTC", tm);
    std::fprintf(f, "=== tulpar teshis raporu ===\nsebep: %s\nzaman: %s\ngpu: %s\n", sebep && *sebep ? sebep : "-", zaman,
                 g && g->inited ? g->dev.caps().device_name : "-");
    std::fflush(f);
    rapor_govde_fd(fileno(f));
    std::fputs("=== end ===\n", f);
    ok = std::fclose(f) == 0;
    // Gecici dosya + rename: yarim yazilmis rapor "bekleyen" sayilmasin.
    ok = ok && std::rename(gecici, g_rapor.path) == 0;
  }
  if (ok) { g_rapor.writes++; g_rapor.yazildi = true; }
  g_rapor.yaziyor = false;
  return ok;
}
void rapor_ilk_hata() {
  if (g_rapor.on && !g_rapor.yazildi) rapor_yaz("ilk HATA");
}
} // namespace

namespace {
void rapor_kapanis(uint32_t oturum_hata) {
  if (g_rapor.on && oturum_hata > 0) rapor_yaz("kapanis (oturumda HATA)");
}
} // namespace

namespace tulpar::engine::bridge {
void bridge_report_host(const char *dir, const char *device, bool (*share_text)(const char *, const char *)) {
  if (!dir) { // kapat (testler): rapor ve ilk-HATA kancasi devre disi
    g_rapor.on = false;
    g_rapor_hata_kancasi = nullptr;
    platform::crash_reporter_set_extra(nullptr);
  }
  std::snprintf(g_rapor_host_dir, sizeof g_rapor_host_dir, "%s", dir ? dir : "");
  std::snprintf(g_rapor_host_device, sizeof g_rapor_host_device, "%s", device ? device : "");
  g_rapor.share = share_text;
}
void bridge_report_crash_extra(int fd) { rapor_govde_fd(fd); }
} // namespace tulpar::engine::bridge

extern "C" {
int teng_report_setup(const char *version) {
  CALLF("teng_report_setup", "%s", version ? version : "");
  Rapor &r = g_rapor;
  const char *env_dir = std::getenv("TULPAR_ENGINE_RAPOR");
  const bool headless = g && g->headless;
  const char *dir = env_dir && *env_dir ? env_dir : g_rapor_host_dir[0] ? g_rapor_host_dir : headless ? nullptr : ".";
  if (!dir) {
    r.on = false;
    g_rapor_hata_kancasi = nullptr;
    BINFO("teshis raporu: penceresiz kosum, kapali (TULPAR_ENGINE_RAPOR=<dizin> ile acilir)");
    return 0;
  }
  std::snprintf(r.dir, sizeof r.dir, "%s", dir);
  std::snprintf(r.version, sizeof r.version, "%s", version && *version ? version : "?");
  if (g_rapor_host_device[0]) {
    std::snprintf(r.device, sizeof r.device, "%s", g_rapor_host_device);
  } else {
#if !defined(_WIN32)
    struct utsname u;
    if (uname(&u) == 0) std::snprintf(r.device, sizeof r.device, "%.60s %.60s %.60s", u.sysname, u.release, u.machine);
    else std::snprintf(r.device, sizeof r.device, "posix");
#else
    std::snprintf(r.device, sizeof r.device, "windows");
#endif
  }
  r.on = true;
  r.yazildi = false;
  rapor_tara();
  g_rapor_hata_kancasi = rapor_ilk_hata;
  platform::crash_reporter_set_extra(rapor_cokme_eki);
  BINFO("teshis raporu: dizin %s, surum %s, cihaz %s, bekleyen %s, paylasim %s", r.dir, r.version, r.device,
        r.pending[0] ? r.pending : "yok", r.share ? "var" : "yok (dosya kalir)");
  return 1;
}
const char *teng_report_pending(void) { return g_rapor.on ? g_rapor.pending : ""; }
int teng_report_write(const char *why) {
  CALLF("teng_report_write", "%s", why ? why : "");
  if (!g_rapor.on) { BERR("teng_report_write: teshis raporu kurulmadi (once teng_report_setup)"); return 0; }
  if (!rapor_yaz(why)) { BERR("teng_report_write: %s yazilamadi", g_rapor.path); return 0; }
  BINFO("teshis raporu yazildi: %s (%s)", g_rapor.path, why ? why : "-");
  return 1;
}
// Rapor yolu YALNIZ rapor dizinindeki rapor adlari olabilir: oyun koduna rastgele
// dosya okutup paylastirmak / sildirmek kapisi acilmasin.
static bool rapor_yolu_gecerli(const char *path, const char *fn) {
  if (!g_rapor.on) { BERR("%s: teshis raporu kurulmadi", fn); return false; }
  if (!path || !*path) { BERR("%s: yol bos", fn); return false; }
  const size_t dl = std::strlen(g_rapor.dir);
  if (std::strncmp(path, g_rapor.dir, dl) != 0 || path[dl] != '/' || std::strchr(path + dl + 1, '/') || !rapor_adi_mi(path + dl + 1)) {
    BERR("%s: \"%s\" rapor dizinindeki bir rapor degil", fn, path);
    return false;
  }
  return true;
}
int teng_report_share(const char *path) {
  CALLF("teng_report_share", "%s", path ? path : "");
  if (!rapor_yolu_gecerli(path, "teng_report_share")) return 0;
  std::FILE *f = std::fopen(path, "rb");
  if (!f) { BERR("teng_report_share: %s acilamadi", path); return 0; }
  const size_t n = std::fread(g_rapor_metin, 1, kRaporPaylasMax, f);
  std::fclose(f);
  g_rapor_metin[n] = 0;
  if (!g_rapor.share) {
    BINFO("teshis raporu: bu platformda paylasim yok, dosya yerinde: %s", path);
    return 0;
  }
  const bool ok = g_rapor.share("Kupler ile Kureler - sorun raporu", g_rapor_metin);
  if (ok) g_rapor.shares++;
  BINFO("teshis raporu paylasim penceresi %s (%u bayt)", ok ? "acildi" : "ACILAMADI", (unsigned)n);
  return ok ? 1 : 0;
}
int teng_report_dismiss(const char *path) {
  CALLF("teng_report_dismiss", "%s", path ? path : "");
  if (!rapor_yolu_gecerli(path, "teng_report_dismiss")) return 0;
  const bool ok = std::remove(path) == 0;
  if (std::strcmp(path, g_rapor.pending) == 0) {
    rapor_tara(); // bir oncekine gec (yoksa bos) — bu oturumun raporu bekleyen sayilmaz
    if (g_rapor.yazildi && std::strcmp(g_rapor.pending, g_rapor.path) == 0) g_rapor.pending[0] = 0;
  }
  BINFO("teshis raporu silindi: %s%s", path, ok ? "" : " (dosya zaten yoktu)");
  return ok ? 1 : 0;
}
} // extern "C"

// ---------------------------------------------------------------------------
// Yerel ag: engellemesiz UDP (N2a, 2026-10-23). Ag 1v1'in tasimasi (oyun
// TASARIM §21): ayni Wi-Fi'da sunucusuz, kilit adimli komut alisverisi.
// Sozlesme KOPRU.md §11. Kurallar:
//   * Duz skaler: tutamac int (0 gecersiz, (nesil<<8)|yuva+1), adres "a.b.c.d"
//     metni, yuk Tulpar str'i. Cok degerli alim "hesapla sonra oku":
//     teng_net_recv(h) bir datagrami soketin SON yuvasina okur, alanlari
//     teng_net_last_* verir.
//   * Yuk METIN: Tulpar str'i C tarafinda NUL ile biter (eng_file_copy
//     notu), yani NUL iceren bir datagram Tulpar'a sessizce KESILEREK giderdi.
//     Alimda NUL iceren paket DUSURULUR ve sayilir (kNetStatNul); oyunun
//     protokolu metin (onaltilik/ondalik alanlar) olmali.
//   * Kapasite sabit (BSS, buyumez): kNetSock soket, yuk en cok kNetMax bayt.
//     Tavan asimi gecersiz tutamac/false doner ve SAYILIR (teng_net_stat).
//   * Kare icinde ayirma yok: gonder/al yalniz sistem cagrisi + memcpy. Yerel
//     adres (getifaddrs) ayirir: lobi aninda cagrilir.
//   * Motor kurulmadan da calisir (testler, lobi); teng_shutdown butun
//     soketleri kapatir — ayni surecte ikinci oturum (Tuzaklar 8ct) portu
//     yeniden baglayabilsin.
namespace {
constexpr uint32_t kNetSock = 4;
constexpr uint32_t kNetMax = 1200; // IPv4 UDP: 1500 MTU - 28 baslik; 1200 = parcalanmasiz guvenli pay
enum NetStat : int {
  kNetStatOpen = 0,     // su an acik soket
  kNetStatTx = 1,       // gonderilen paket
  kNetStatRx = 2,       // alinan (teslim edilen) paket
  kNetStatTxDrop = 3,   // gonderim dustu: cekirdek tamponu dolu (EAGAIN/ENOBUFS) ya da sendto hatasi
  kNetStatTxLong = 4,   // yuk kNetMax'tan uzun: gonderilmedi
  kNetStatRxTrunc = 5,  // gelen datagram kNetMax'tan uzun: kesildi, dusuruldu
  kNetStatNul = 6,      // gelen datagram NUL iceriyor: Tulpar str'ine sigmaz, dusuruldu
  kNetStatSockFull = 7, // soket tavani dolu: acilamadi
  kNetStatDead = 8,     // olu/gecersiz tutamacla cagri
  kNetStatOpenFail = 9, // isletim sistemi soketi acmadi (port kullanimda, izin yok...)
  kNetStatRxErr = 10,   // recv hatasi (gecici olmayan)
  kNetStatCount = 11
};
struct NetSock {
  int64_t fd = -1;
  uint16_t gen = 0;
  uint16_t port = 0;
  bool open = false;
  bool bcast = false;
  char last[kNetMax + 1] = {0}; // +1: NUL sonlandirici (kesilme tespiti platformdan, MSG_TRUNC)
  char last_ip[16] = {0};
  int32_t last_port = 0;
};
struct Net {
  NetSock s[kNetSock];
  uint32_t stat[kNetStatCount] = {0};
  char local_ip[16] = {0};
  char bcast_ip[16] = {0};
  char ifname[32] = {0};
  bool (*wifi_lock)(bool on) = nullptr; // Android: WifiManager.MulticastLock (host verir)
  bool lock_held = false;
};
Net g_net;

NetSock *net_sock(int h, const char *fn) {
  const uint32_t slot = (uint32_t)(h & 0xFF);
  const uint16_t gen = (uint16_t)((uint32_t)h >> 8);
  if (h <= 0 || slot == 0 || slot > kNetSock || !g_net.s[slot - 1].open || g_net.s[slot - 1].gen != gen) {
    g_net.stat[kNetStatDead]++;
    BERR("%s: gecersiz ya da kapali ag tutamaci %d", fn, h);
    return nullptr;
  }
  return &g_net.s[slot - 1];
}
int net_handle(uint32_t i) { return (int)(((uint32_t)g_net.s[i].gen << 8) | (i + 1)); }
bool net_send_to(NetSock &s, uint32_t ip, int port, const char *payload, const char *fn) {
  const size_t n = payload ? std::strlen(payload) : 0;
  if (n > kNetMax) {
    g_net.stat[kNetStatTxLong]++;
    BERR("%s: yuk %u bayt, tavan %u — gonderilmedi", fn, (unsigned)n, kNetMax);
    return false;
  }
  if (port <= 0 || port > 65535) { BERR("%s: port %d gecersiz", fn, port); return false; }
  char err[96] = {0};
  const int32_t r = platform::udp_send(s.fd, ip, (uint16_t)port, payload ? payload : "", (uint32_t)n, err, sizeof err);
  if (r == (int32_t)n) { g_net.stat[kNetStatTx]++; return true; }
  g_net.stat[kNetStatTxDrop]++;
  if (r == -1) BDBG("%s: cekirdek tamponu dolu, paket dustu", fn);
  else BINFO("%s: gonderilemedi (%s) — paket dustu", fn, r == -2 ? err : "kisa yazim");
  return false;
}
void net_kapanis() {
  for (uint32_t i = 0; i < kNetSock; i++) {
    NetSock &s = g_net.s[i];
    if (!s.open) continue;
    platform::udp_close(s.fd);
    s.open = false;
    s.fd = -1;
    s.gen++;
    g_net.stat[kNetStatOpen]--;
    BINFO("ag: soket %u (port %u) kapanista kapatildi", i + 1, (unsigned)s.port);
  }
  if (g_net.lock_held && g_net.wifi_lock) g_net.wifi_lock(false);
  g_net.lock_held = false;
}
} // namespace

namespace tulpar::engine::bridge {
void bridge_net_host(bool (*wifi_lock)(bool on)) { g_net.wifi_lock = wifi_lock; }
} // namespace tulpar::engine::bridge

// --- YEREL BILDIRIM (WoE M6, 2026-11-09; KOPRU §15) ------------------------------------------------
// Oyun arka plandayken olaylari (rapor geldi, insaat bitti) bildirim cubuguna yazar. Android host
// yolu verir (bridge_notify_host); masaustunde bildirim cubugu entegrasyonu YOK: bilgi satiri + sayac,
// oyun ayni kodla penceresiz dogrulanir. Uzak (push) bildirim degil — surec olmusse gelmez.
namespace {
struct Notify {
  bool (*post)(const char *title, const char *text, int id) = nullptr;
  int (*permission)(bool request) = nullptr;
  // Zamanli (KOPRU §15.1): Android host AlarmManager; yoksa masaustu tablosu (asagida).
  int (*at)(const char *title, const char *text, int id, int delay_s) = nullptr;
  int (*cancel)(int id) = nullptr;
  int (*due)(int id) = nullptr;
  uint32_t stat[6] = {0, 0, 0, 0, 0, 0}; // 0 gonderilen, 1 basarisiz, 2 izin sorgusu, 3 izin istegi, 4 zamanli kurulan, 5 iptal
  char last[256] = {0};            // son gonderilenin "baslik|metin" ozeti (dogrulama)
};
Notify g_notify;
// Masaustu zamanli tablo: bildirim cubugu yok; kayit tutulur, suresi gelince bilgi satiri yazilip silinir
// (Android'de alici gosterip kaydi siler — teng_notify_due ikisinde de -1'e doner).
struct Zamanli {
  int id = -1;
  long long an = 0;  // duvar saati (sn)
  char ozet[256] = {0};
};
constexpr int kZamanliMax = 64;
Zamanli g_zamanli[kZamanliMax];
long long g_zamanli_saat = 0; // testler: 0 = gercek saat
long long zamanli_simdi() { return g_zamanli_saat ? g_zamanli_saat : (long long)std::time(nullptr); }
void zamanli_supur() {
  const long long s = zamanli_simdi();
  for (Zamanli &z : g_zamanli) {
    if (z.id >= 0 && z.an <= s) {
      BINFO("zamanli bildirim #%d suresi geldi (masaustu: bildirim cubugu yok): %s", z.id, z.ozet);
      z.id = -1;
    }
  }
}
} // namespace
namespace tulpar::engine::bridge {
void bridge_notify_host(bool (*post)(const char *, const char *, int), int (*permission)(bool)) {
  g_notify.post = post;
  g_notify.permission = permission;
}
void bridge_notify_sched_host(int (*at)(const char *, const char *, int, int), int (*cancel)(int), int (*due)(int)) {
  g_notify.at = at;
  g_notify.cancel = cancel;
  g_notify.due = due;
}
void bridge_notify_test_clock(long long now_s) { g_zamanli_saat = now_s; }
void bridge_host_test_open(bool (*open)(BridgeHost *)) { g_test_host_open = open; }
} // namespace tulpar::engine::bridge
extern "C" {
int teng_notify(const char *title, const char *text, int id) {
  CALLF("teng_notify", "%d", id);
  if (!title || !*title) { BERR("teng_notify: baslik bos"); g_notify.stat[1]++; return 0; }
  if (id < 0) { BERR("teng_notify: kimlik %d gecersiz (>= 0; ayni kimlik oncekinin yerine gecer)", id); g_notify.stat[1]++; return 0; }
  if (!text) text = "";
  bool ok = true;
  if (g_notify.post) ok = g_notify.post(title, text, id);
  else BINFO("bildirim #%d (bu platformda bildirim cubugu yok, yalniz kayit): %s — %s", id, title, text);
  if (ok) {
    g_notify.stat[0]++;
    std::snprintf(g_notify.last, sizeof g_notify.last, "%s|%s", title, text);
  } else {
    g_notify.stat[1]++;
  }
  return ok ? 1 : 0;
}
int teng_notify_permission(int request) {
  CALLF("teng_notify_permission", "%d", request);
  g_notify.stat[request ? 3 : 2]++;
  if (!g_notify.permission) return 1; // masaustu: izin kavrami yok
  return g_notify.permission(request != 0) ? 1 : 0;
}
int teng_notify_stat(int which) {
  if (which < 0 || which > 5) { BERR("teng_notify_stat: %d gecersiz (0..5)", which); return 0; }
  return (int)g_notify.stat[which];
}
// Zamanli: en az 1 sn, en cok 30 gun. Ayni id oncekinin yerine gecer (Android: PendingIntent istek kodu).
int teng_notify_at(const char *title, const char *text, int id, int delay_s) {
  CALLF("teng_notify_at", "%d %d", id, delay_s);
  if (!title || !*title) { BERR("teng_notify_at: baslik bos"); g_notify.stat[1]++; return 0; }
  if (id < 0) { BERR("teng_notify_at: kimlik %d gecersiz (>= 0)", id); g_notify.stat[1]++; return 0; }
  if (delay_s < 1 || delay_s > 30 * 86400) {
    BERR("teng_notify_at: gecikme %d sn gecersiz (1..2592000; hemen gostermek icin teng_notify)", delay_s);
    g_notify.stat[1]++;
    return 0;
  }
  if (!text) text = "";
  bool ok = false;
  if (g_notify.at) {
    ok = g_notify.at(title, text, id, delay_s) == 1;
  } else {
    zamanli_supur();
    Zamanli *bos = nullptr;
    for (Zamanli &z : g_zamanli) {
      if (z.id == id) { bos = &z; break; }
      if (z.id < 0 && !bos) bos = &z;
    }
    if (!bos) {
      BERR("teng_notify_at: masaustu tablosu dolu (%d kayit)", kZamanliMax);
    } else {
      bos->id = id;
      bos->an = zamanli_simdi() + delay_s;
      std::snprintf(bos->ozet, sizeof bos->ozet, "%s|%s", title, text);
      ok = true;
    }
  }
  g_notify.stat[ok ? 4 : 1]++;
  return ok ? 1 : 0;
}
int teng_notify_cancel(int id) {
  CALLF("teng_notify_cancel", "%d", id);
  int n = 0;
  if (g_notify.cancel) {
    n = g_notify.cancel(id);
    if (n < 0) { BERR("teng_notify_cancel: host iptal edemedi (#%d)", id); return 0; }
  } else {
    zamanli_supur();
    for (Zamanli &z : g_zamanli) {
      if (z.id >= 0 && (id < 0 || z.id == id)) { z.id = -1; n++; }
    }
  }
  g_notify.stat[5] += (uint32_t)n;
  return n;
}
int teng_notify_due(int id) {
  if (id < 0) { BERR("teng_notify_due: kimlik %d gecersiz (>= 0)", id); return -1; }
  if (g_notify.due) return g_notify.due(id);
  zamanli_supur();
  for (const Zamanli &z : g_zamanli) {
    if (z.id == id) return (int)std::max(0LL, z.an - zamanli_simdi());
  }
  return -1;
}
const char *teng_notify_last(void) { return g_notify.last; }
} // extern "C"

// --- BAGLANTI AC (WoE, 2026-11-09; KOPRU §15) ---------------------------------------------------------
// Google cihaz girisi "google.com/device" adresini acar. Yalniz http:// ve https:// (baska sema — intent:,
// file:, javascript: — HATA: oyun metni sunucudan gelebilir). Masaustunde tarayici acilmaz (penceresiz
// testler tarayici baslatmasin): bilgi satiri + 0.
namespace {
bool (*g_url_open)(const char *) = nullptr;
uint32_t g_url_stat[2] = {0, 0}; // 0 acilan, 1 reddedilen/acilamayan
} // namespace
namespace tulpar::engine::bridge {
void bridge_url_host(bool (*open_url)(const char *)) { g_url_open = open_url; }
} // namespace tulpar::engine::bridge
extern "C" {
int teng_open_url(const char *url) {
  CALLF("teng_open_url", "%s", url ? url : "(null)");
  const bool sema = url && (std::strncmp(url, "https://", 8) == 0 || std::strncmp(url, "http://", 7) == 0);
  bool temiz = sema;
  for (const char *p = url; temiz && *p; p++) if ((unsigned char)*p < 0x20) temiz = false;
  if (!temiz || std::strlen(url) > 2048) {
    BERR("teng_open_url: yalniz http(s) baglantisi, kontrol karakteri yok, <= 2048 bayt");
    g_url_stat[1]++;
    return 0;
  }
  if (!g_url_open) { BINFO("baglanti (bu platformda tarayici acilmaz): %s", url); g_url_stat[1]++; return 0; }
  const bool ok = g_url_open(url);
  g_url_stat[ok ? 0 : 1]++;
  return ok ? 1 : 0;
}
int teng_open_url_stat(int which) {
  if (which < 0 || which > 1) { BERR("teng_open_url_stat: %d gecersiz (0..1)", which); return 0; }
  return (int)g_url_stat[which];
}
} // extern "C"

// --- GOOGLE ILE GIRIS (WoE, 2026-11-09; KOPRU §16) ---------------------------------------------------
// Android: Credential Manager hesap secicisi (alttan acilan sistem penceresi; Chrome yok). Java tarafi
// dev.tulparlang.engine.GoogleGiris — APK'ya tools/android_google.py ile girer; girmemisse host -1 doner
// ("kullanilamaz"), oyun tarayici yoluna duser. Sonuc bir id_token: oyun SUNUCUYA yollar, sunucu Google'da
// dogrular (istemcide dogrulama yok). Masaustunde hesap secici YOK: -1; yalniz penceresiz dogrulama icin
// TULPAR_ENGINE_GOOGLE_SAHTE=<id_token> verilirse aninda o jetonla "tamam" (Android'de yok sayilir).
namespace {
struct Google {
  int (*start)(const char *client) = nullptr;           // 1 basladi, 0 mesgul, -1 kullanilamaz
  int (*poll)(char *tok, size_t tcap, char *err, size_t ecap) = nullptr; // durum 0..5
  void (*reset)() = nullptr;
  int state = 0;          // 0 bos, 1 suruyor, 2 tamam, 3 vazgecildi, 4 hata, 5 hesap yok, 6 kullanilamaz
  char token[4096] = {0};
  char error[512] = {0};
  uint32_t starts = 0;
};
Google g_google;
} // namespace
namespace tulpar::engine::bridge {
void bridge_google_host(int (*start)(const char *), int (*poll)(char *, size_t, char *, size_t), void (*reset)()) {
  g_google.start = start;
  g_google.poll = poll;
  g_google.reset = reset;
}
} // namespace tulpar::engine::bridge
extern "C" {
int teng_google_signin(const char *client_id) {
  CALLF("teng_google_signin", "%s", client_id ? client_id : "(null)");
  if (!client_id || std::strlen(client_id) < 8 || std::strlen(client_id) > 255 || std::strchr(client_id, ' ')) {
    BERR("teng_google_signin: sunucu istemci kimligi gecersiz (Google Cloud 'Web uygulamasi' istemcisi, ...apps.googleusercontent.com)");
    return 0;
  }
  if (g_google.state == 1) return 0;
  g_google.token[0] = 0;
  g_google.error[0] = 0;
  if (!g_google.start) {
    const char *sahte = std::getenv("TULPAR_ENGINE_GOOGLE_SAHTE");
    if (sahte && *sahte) {
      std::snprintf(g_google.token, sizeof g_google.token, "%s", sahte);
      g_google.state = 2;
      g_google.starts++;
      BINFO("google girisi: SAHTE jeton (TULPAR_ENGINE_GOOGLE_SAHTE, yalniz masaustu dogrulamasi)");
      return 1;
    }
    std::snprintf(g_google.error, sizeof g_google.error, "bu platformda Google hesap secicisi yok");
    g_google.state = 6;
    return -1;
  }
  const int r = g_google.start(client_id);
  if (r == 1) { g_google.state = 1; g_google.starts++; }
  else if (r < 0) {
    g_google.state = 6;
    std::snprintf(g_google.error, sizeof g_google.error, "Google paketi bu APK'da yok (tools/android_google.py)");
  }
  return r;
}
int teng_google_state(void) {
  if (g_google.state == 1 && g_google.poll) {
    const int s = g_google.poll(g_google.token, sizeof g_google.token, g_google.error, sizeof g_google.error);
    if (s >= 2 && s <= 5) {
      g_google.state = s;
      if (s == 2) BINFO("google girisi: hesap secildi (id_token %zu bayt)", std::strlen(g_google.token));
      else BINFO("google girisi: %s (%s)", s == 3 ? "oyuncu vazgecti" : s == 5 ? "cihazda Google hesabi yok" : "HATA", g_google.error);
    }
  }
  return g_google.state;
}
const char *teng_google_token(void) { return g_google.state == 2 ? g_google.token : ""; }
const char *teng_google_error(void) { return g_google.error; }
void teng_google_reset(void) {
  if (g_google.state == 1) return;
  g_google.state = 0;
  g_google.token[0] = 0;
  g_google.error[0] = 0;
  if (g_google.reset) g_google.reset();
}
int teng_google_stat(void) { return (int)g_google.starts; }
} // extern "C"

// --- GOOGLE PLAY OYUNLAR: giris + kayitli oyun (Kupler ile Kureler, 2026-11-10; KOPRU §17) ---------------
// Android: Play Games Services v2 (dev.tulparlang.engine.PlayOyunlar; APK'ya android_google.py --profil oyunlar).
// Kayit oyuncunun Drive'indaki gizli uygulama klasorunde, Play yonetir; sunucu ve istemci gizli yok.
// Masaustu: Play Oyunlar yok (-1, durum 6). Penceresiz dogrulama icin TULPAR_ENGINE_PGS_SAHTE=<dizin>:
// "Sahte Oyuncu" girisli, kayitlar <dizin>/<ad>.txt (islem ANINDA biter); "-" verilirse oyuncu girissiz (3).
namespace {
struct Pgs {
  int (*signin)(int) = nullptr;
  int (*poll_signin)(char *, size_t, char *, size_t) = nullptr;
  int (*open)(const char *, const char *, const char *, int) = nullptr;
  int (*poll_op)(char *, size_t, char *, size_t) = nullptr;
  void (*op_reset)() = nullptr;
  int state = 0;   // 0 sorulmadi, 1 suruyor, 2 girisli, 3 girissiz, 4 hata, 6 kullanilamaz
  int op = 0;      // 0 bos, 1 suruyor, 2 tamam, 4 hata, 5 kayit yok (bos)
  char player[256] = {0};
  char data[65536] = {0};
  char error[512] = {0};
  uint32_t stat[4] = {0, 0, 0, 0};   // giris, okuma, yazma, hata
};
Pgs g_pgs;
const char *pgs_sahte() { const char *s = std::getenv("TULPAR_ENGINE_PGS_SAHTE"); return (s && *s) ? s : nullptr; }
// Play Oyunlar kayit adi kurali: 1-100 karakter, [A-Za-z0-9-._~].
bool pgs_ad_gecerli(const char *ad) {
  if (!ad) return false;
  const size_t n = std::strlen(ad);
  if (n == 0 || n > 100) return false;
  for (size_t i = 0; i < n; i++) {
    const char c = ad[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '~')) return false;
  }
  return true;
}
void pgs_hata_say(int st) { if (st == 4) g_pgs.stat[3]++; }
} // namespace
namespace tulpar::engine::bridge {
void bridge_pgs_host(int (*signin)(int), int (*poll_signin)(char *, size_t, char *, size_t),
                     int (*open)(const char *, const char *, const char *, int),
                     int (*poll_op)(char *, size_t, char *, size_t), void (*op_reset)()) {
  g_pgs.signin = signin;
  g_pgs.poll_signin = poll_signin;
  g_pgs.open = open;
  g_pgs.poll_op = poll_op;
  g_pgs.op_reset = op_reset;
  g_pgs.state = 0;
  g_pgs.op = 0;
}
} // namespace tulpar::engine::bridge
extern "C" {
int teng_pgs_signin(int interactive) {
  CALLF("teng_pgs_signin", "%d", interactive);
  if (g_pgs.state == 1) return 0;
  g_pgs.error[0] = 0;
  if (!g_pgs.signin) {
    if (const char *d = pgs_sahte()) {
      g_pgs.stat[0]++;
      if (std::strcmp(d, "-") == 0) { g_pgs.state = 3; g_pgs.player[0] = 0; return 1; }
      g_pgs.state = 2;
      std::snprintf(g_pgs.player, sizeof g_pgs.player, "Sahte Oyuncu");
      BINFO("Play Oyunlar: SAHTE (TULPAR_ENGINE_PGS_SAHTE=%s, yalniz masaustu dogrulamasi)", d);
      return 1;
    }
    std::snprintf(g_pgs.error, sizeof g_pgs.error, "bu platformda Google Play Oyunlar yok");
    g_pgs.state = 6;
    return -1;
  }
  const int r = g_pgs.signin(interactive);
  if (r == 1) { g_pgs.state = 1; g_pgs.stat[0]++; }
  else if (r < 0) { g_pgs.state = 6; std::snprintf(g_pgs.error, sizeof g_pgs.error, "Play Oyunlar paketi bu APK'da yok"); }
  return r;
}
int teng_pgs_state(void) {
  if (g_pgs.state == 1 && g_pgs.poll_signin) {
    const int s = g_pgs.poll_signin(g_pgs.player, sizeof g_pgs.player, g_pgs.error, sizeof g_pgs.error);
    if (s >= 2 && s <= 4) {
      g_pgs.state = s;
      pgs_hata_say(s);
      if (s == 2) BINFO("Play Oyunlar: girisli (%s)", g_pgs.player);
      else BINFO("Play Oyunlar: %s %s", s == 3 ? "girissiz" : "giris HATASI", g_pgs.error);
    }
  }
  return g_pgs.state;
}
const char *teng_pgs_player(void) { return g_pgs.state == 2 ? g_pgs.player : ""; }
// data nullptr: oku. Doner 1 basladi, 0 mesgul / gecersiz / girissiz, -1 kullanilamaz.
static int pgs_ac(const char *name, const char *data, const char *desc, int progress) {
  if (!pgs_ad_gecerli(name)) { BERR("Play Oyunlar: kayit adi gecersiz (1-100, [A-Za-z0-9-._~]): %s", name ? name : "(null)"); return 0; }
  if (data && std::strlen(data) >= sizeof g_pgs.data) { BERR("Play Oyunlar: kayit cok buyuk (%zu bayt, en cok %zu)", std::strlen(data), sizeof g_pgs.data - 1); return 0; }
  if (g_pgs.op == 1 || g_pgs.state != 2) return 0;
  g_pgs.error[0] = 0;
  g_pgs.data[0] = 0;
  g_pgs.stat[data ? 2 : 1]++;
  if (!g_pgs.open) {
    const char *d = pgs_sahte();
    if (!d) return -1;
    char yol[1024];
    std::snprintf(yol, sizeof yol, "%s/%s.txt", d, name);
    if (data) {
      std::FILE *f = std::fopen(yol, "wb");
      const bool ok = f && std::fwrite(data, 1, std::strlen(data), f) == std::strlen(data);
      if (f) std::fclose(f);
      g_pgs.op = ok ? 2 : 4;
      if (!ok) std::snprintf(g_pgs.error, sizeof g_pgs.error, "sahte kayit yazilamadi: %.400s", yol);
    } else {
      std::FILE *f = std::fopen(yol, "rb");
      size_t n = f ? std::fread(g_pgs.data, 1, sizeof g_pgs.data - 1, f) : 0;
      if (f) std::fclose(f);
      g_pgs.data[n] = 0;
      g_pgs.op = n > 0 ? 2 : 5;
    }
    pgs_hata_say(g_pgs.op);
    return 1;
  }
  const int r = g_pgs.open(name, data, desc, progress);
  if (r == 1) g_pgs.op = 1;
  return r;
}
int teng_pgs_load(const char *name) { CALLF("teng_pgs_load", "%s", name ? name : "(null)"); return pgs_ac(name, nullptr, nullptr, 0); }
int teng_pgs_save(const char *name, const char *data, const char *desc, int progress) {
  CALLF("teng_pgs_save", "%s %d", name ? name : "(null)", progress);
  return pgs_ac(name, data ? data : "", desc, progress);
}
int teng_pgs_op(void) {
  if (g_pgs.op == 1 && g_pgs.poll_op) {
    const int s = g_pgs.poll_op(g_pgs.data, sizeof g_pgs.data, g_pgs.error, sizeof g_pgs.error);
    if (s == 2 || s == 4 || s == 5) {
      g_pgs.op = s;
      pgs_hata_say(s);
      if (s == 4) BINFO("Play Oyunlar: kayit islemi HATA %s", g_pgs.error);
    }
  }
  return g_pgs.op;
}
const char *teng_pgs_data(void) { return g_pgs.op == 2 ? g_pgs.data : ""; }
const char *teng_pgs_error(void) { return g_pgs.error; }
void teng_pgs_op_reset(void) {
  if (g_pgs.op == 1) return;
  g_pgs.op = 0;
  g_pgs.data[0] = 0;
  if (g_pgs.op_reset) g_pgs.op_reset();
}
int teng_pgs_stat(int which) { return which >= 0 && which < 4 ? (int)g_pgs.stat[which] : 0; }
} // extern "C"

// --- PLAY UYGULAMA ICI DEGERLENDIRME (Kupler ile Kureler, 2026-11-27; KOPRU §17.1) ----------------------
// Android: In-App Review (dev.tulparlang.engine.PlayDegerlendirme; APK'ya android_google.py --profil oyunlar).
// Pencerenin gosterilip gosterilmedigini Play soylemez (kota): durum 2 yalniz "akis bitti".
// Masaustu: yok (-1, durum 6). Penceresiz dogrulama: TULPAR_ENGINE_DEGERLENDIRME_SAHTE=1 -> istek aninda 2.
namespace {
struct Review {
  int (*start)() = nullptr;
  int (*poll)(char *, size_t) = nullptr;
  int state = 0;   // 0 bos, 1 suruyor, 2 bitti, 4 hata, 6 kullanilamaz
  char error[512] = {0};
  uint32_t stat = 0;
};
Review g_review;
} // namespace
namespace tulpar::engine::bridge {
void bridge_review_host(int (*start)(), int (*poll)(char *, size_t)) {
  g_review.start = start;
  g_review.poll = poll;
  g_review.state = 0;
  g_review.error[0] = 0;
}
} // namespace tulpar::engine::bridge
extern "C" {
int teng_review_request(void) {
  CALL("teng_review_request");
  if (g_review.state == 1) return 0;
  g_review.error[0] = 0;
  if (!g_review.start) {
    const char *s = std::getenv("TULPAR_ENGINE_DEGERLENDIRME_SAHTE");
    if (s && *s) {
      g_review.stat++;
      g_review.state = 2;
      BINFO("Play degerlendirme: SAHTE akis bitti (TULPAR_ENGINE_DEGERLENDIRME_SAHTE, yalniz masaustu dogrulamasi)");
      return 1;
    }
    std::snprintf(g_review.error, sizeof g_review.error, "bu platformda Play degerlendirme penceresi yok");
    g_review.state = 6;
    return -1;
  }
  const int r = g_review.start();
  if (r == 1) { g_review.state = 1; g_review.stat++; }
  else if (r < 0) { g_review.state = 6; std::snprintf(g_review.error, sizeof g_review.error, "Play degerlendirme paketi bu APK'da yok"); }
  return r;
}
int teng_review_state(void) {
  if (g_review.state == 1 && g_review.poll) {
    const int s = g_review.poll(g_review.error, sizeof g_review.error);
    if (s == 2 || s == 4) {
      g_review.state = s;
      if (s == 2) BINFO("Play degerlendirme: akis bitti");
      else BINFO("Play degerlendirme: HATA %s", g_review.error);
    }
  }
  return g_review.state;
}
const char *teng_review_error(void) { return g_review.error; }
int teng_review_stat(void) { return (int)g_review.stat; }
} // extern "C"

extern "C" {
int teng_net_open(int port, int broadcast) {
  CALLF("teng_net_open", "%d %d", port, broadcast);
  if (port < 0 || port > 65535) { BERR("teng_net_open: port %d gecersiz (0 = isletim sistemi secer)", port); return 0; }
  uint32_t i = 0;
  while (i < kNetSock && g_net.s[i].open) i++;
  if (i == kNetSock) {
    g_net.stat[kNetStatSockFull]++;
    BERR("teng_net_open: soket tavani dolu (%u) — once eng_net_close", kNetSock);
    return 0;
  }
  char err[128] = {0};
  const int64_t fd = platform::udp_open((uint16_t)port, broadcast != 0, err, sizeof err);
  if (fd < 0) {
    g_net.stat[kNetStatOpenFail]++;
    BERR("teng_net_open: UDP soketi acilamadi: %s", err);
    return 0;
  }
  NetSock &s = g_net.s[i];
  s.fd = fd;
  s.open = true;
  s.bcast = broadcast != 0;
  s.port = platform::udp_local_port(fd);
  s.last[0] = 0;
  s.last_ip[0] = 0;
  s.last_port = 0;
  g_net.stat[kNetStatOpen]++;
  BINFO("ag: UDP soketi %u acildi, port %u%s", i + 1, (unsigned)s.port, s.bcast ? ", yayin acik" : "");
  return net_handle(i);
}
int teng_net_close(int h) {
  CALLF("teng_net_close", "%d", h);
  NetSock *s = net_sock(h, "teng_net_close");
  if (!s) return 0;
  platform::udp_close(s->fd);
  s->fd = -1;
  s->open = false;
  s->gen++;
  g_net.stat[kNetStatOpen]--;
  return 1;
}
int teng_net_port(int h) {
  NetSock *s = net_sock(h, "teng_net_port");
  return s ? (int)s->port : 0;
}
int teng_net_send(int h, const char *ip, int port, const char *payload) {
  CALLF("teng_net_send", "%d %s:%d", h, ip ? ip : "", port);
  NetSock *s = net_sock(h, "teng_net_send");
  if (!s) return 0;
  uint32_t a = 0;
  if (!platform::ipv4_parse(ip, &a)) { BERR("teng_net_send: \"%s\" IPv4 adresi degil", ip ? ip : ""); return 0; }
  if ((a == 0xFFFFFFFFu || (a & 0xFF) == 0xFF) && !s->bcast)
    BINFO("teng_net_send: %s yayin adresi gibi ama soket yayinsiz acildi (sistem reddedebilir)", ip);
  return net_send_to(*s, a, port, payload, "teng_net_send") ? 1 : 0;
}
int teng_net_broadcast(int h, int port, const char *payload) {
  CALLF("teng_net_broadcast", "%d %d", h, port);
  NetSock *s = net_sock(h, "teng_net_broadcast");
  if (!s) return 0;
  if (!s->bcast) { BERR("teng_net_broadcast: soket yayinsiz acildi (eng_net_open(port, 1) gerekir)"); return 0; }
  uint32_t ip = 0, bc = 0xFFFFFFFFu;
  char ad[32];
  if (!platform::local_ipv4(&ip, &bc, ad, sizeof ad)) bc = 0xFFFFFFFFu; // arayuz yok: sinirli yayin
  return net_send_to(*s, bc, port, payload, "teng_net_broadcast") ? 1 : 0;
}
int teng_net_recv(int h) {
  NetSock *s = net_sock(h, "teng_net_recv");
  if (!s) return 0;
  // Gecersiz paketler (kesik, NUL'lu) bu cagrida atlanir ve sayilir; siradaki gecerli
  // paket donulur — oyunun "while net_al(h)" dongusu bozuk bir pakette durmasin.
  for (int deneme = 0; deneme < 64; deneme++) {
    uint32_t ip = 0;
    uint16_t port = 0;
    bool kesik = false;
    char err[96] = {0};
    const int32_t r = platform::udp_recv(s->fd, s->last, kNetMax, &ip, &port, &kesik, err, sizeof err);
    if (r == -1) { s->last[0] = 0; return 0; }
    if (r < 0) {
      g_net.stat[kNetStatRxErr]++;
      BERR("teng_net_recv: %s", err);
      s->last[0] = 0;
      return 0;
    }
    if (kesik) {
      g_net.stat[kNetStatRxTrunc]++;
      BINFO("ag: %u bayttan uzun datagram dusuruldu", kNetMax);
      continue;
    }
    if (std::memchr(s->last, 0, (size_t)r)) {
      g_net.stat[kNetStatNul]++;
      BINFO("ag: NUL iceren datagram dusuruldu (%d bayt; yuk metin olmali)", (int)r);
      continue;
    }
    s->last[r] = 0;
    platform::ipv4_format(ip, s->last_ip, sizeof s->last_ip);
    s->last_port = port;
    g_net.stat[kNetStatRx]++;
    return 1;
  }
  s->last[0] = 0;
  return 0;
}
const char *teng_net_last_payload(int h) {
  NetSock *s = net_sock(h, "teng_net_last_payload");
  return s ? s->last : "";
}
const char *teng_net_last_ip(int h) {
  NetSock *s = net_sock(h, "teng_net_last_ip");
  return s ? s->last_ip : "";
}
int teng_net_last_port(int h) {
  NetSock *s = net_sock(h, "teng_net_last_port");
  return s ? s->last_port : 0;
}
const char *teng_net_local_ip(void) {
  uint32_t ip = 0, bc = 0;
  if (!platform::local_ipv4(&ip, &bc, g_net.ifname, sizeof g_net.ifname)) {
    g_net.local_ip[0] = g_net.bcast_ip[0] = 0;
    return "";
  }
  platform::ipv4_format(ip, g_net.local_ip, sizeof g_net.local_ip);
  platform::ipv4_format(bc, g_net.bcast_ip, sizeof g_net.bcast_ip);
  return g_net.local_ip;
}
const char *teng_net_broadcast_ip(void) {
  teng_net_local_ip();
  return g_net.bcast_ip[0] ? g_net.bcast_ip : "255.255.255.255";
}
int teng_net_stat(int which) {
  if (which < 0 || which >= kNetStatCount) { BERR("teng_net_stat: %d gecersiz (0..%d)", which, kNetStatCount - 1); return 0; }
  return (int)g_net.stat[which];
}
int teng_net_wifi_lock(int on) {
  CALLF("teng_net_wifi_lock", "%d", on);
  if (!g_net.wifi_lock) {
    // Masaustu: Wi-Fi surucusu yayin paketlerini suzmez, kilit gerekmez.
    BDBG("ag: Wi-Fi yayin kilidi bu platformda gerekmiyor");
    return 1;
  }
  const bool ok = g_net.wifi_lock(on != 0);
  g_net.lock_held = ok && on != 0;
  BINFO("ag: Wi-Fi yayin kilidi (MulticastLock) %s: %s", on ? "al" : "birak", ok ? "tamam" : "BASARISIZ (izin? CHANGE_WIFI_MULTICAST_STATE)");
  return ok ? 1 : 0;
}
} // extern "C"

// --- Kilit adim (lockstep) cekirdegi: teng_ls_* (F6, 2026-11-04; KOPRU §11.1) ------------------------
// sim::Lockstep'in duz skaler yuzu. Motor kurulmadan da calisir (ag gibi); teng_shutdown kapatir. Tasima
// oyunda: teng_ls_packet() on eksiz metni verir, oyun kendi on ekiyle eng_net_send'e koyar; gelen G
// paketini teng_ls_receive'e verir. Zaman (RTT) motorun saatinden.
namespace {
sim::Lockstep g_ls;
char g_ls_pkt[1152];
int g_ls_due_n = 0;
uint32_t g_ls_session_n = 0;
int64_t ls_now_ms() { return (int64_t)(platform::now_ns() / 1000000ull); }
bool ls_ready(const char *fn) {
  if (g_ls.active()) return true;
  BERR("%s: kilit adim kapali — once eng_ls_begin", fn);
  return false;
}
} // namespace
namespace {
void ls_kapanis() {
  if (g_ls.active() || g_ls_session_n) {
    const sim::Lockstep::Stats &s = g_ls.stats();
    BINFO("kapanis (kilit adim): %u oturum; son: tik %d, %u paket, %u alinan (%u yedek, %u bosluk, %u bozuk), ozet %u "
          "karsilastirma, ayrisma %d, dusen %u",
          g_ls_session_n, g_ls.tick(), s.packets_built, s.received, s.backup_dup, s.gaps, s.bad, s.compared, g_ls.desync_tick(),
          s.dropped);
  }
  g_ls.end();
  g_ls_due_n = 0;
  g_ls_session_n = 0;
}
} // namespace

extern "C" {
int teng_ls_begin(int seat, int delay, int group, int session, int hash_every, int flags) {
  CALLF("teng_ls_begin", "%d %d %d %d %d %d", seat, delay, group, session, hash_every, flags);
  if (!g_ls.begin(seat, delay, group, session, hash_every, (uint32_t)flags)) {
    BERR("teng_ls_begin: gecersiz (koltuk 0/1, gecikme 0..120, grup 1..16, ozet araligi >= 1): %d %d %d %d", seat, delay, group,
         hash_every);
    return 0;
  }
  g_ls_due_n = 0;
  g_ls_session_n++;
  BINFO("kilit adim basladi: koltuk %d gecikme %d grup %d oturum %d ozet/%d %s%s", seat, delay, group, session, hash_every,
        (flags & 1) ? "cevrimici" : "cevrimdisi", (flags & 2) ? " SIRA TERS (pozitif kontrol)" : "");
  return 1;
}
void teng_ls_end(void) {
  if (g_ls.active()) BDBG("kilit adim bitti: tik %d", g_ls.tick());
  g_ls.end();
  g_ls_due_n = 0;
}
int teng_ls_cmd(int kind, int a, int b) {
  if (!ls_ready("teng_ls_cmd")) return -1;
  const int tk = g_ls.local_cmd(kind, a, b);
  if (tk < 0) BERR("teng_ls_cmd: kuyruk/gonderim gunlugu dolu (tik %d) — komut DUSTU", g_ls.tick());
  return tk;
}
int teng_ls_push(int seat, int tick, int kind, int a, int b) {
  if (!ls_ready("teng_ls_push")) return 0;
  if (!g_ls.push(seat, tick, kind, a, b)) {
    BERR("teng_ls_push: koltuk %d kuyrugu dolu ya da gecersiz (tik %d) — komut DUSTU", seat, tick);
    return 0;
  }
  return 1;
}
int teng_ls_frame(void) { return g_ls.active() ? g_ls.frame_ticks() : 0; }
int teng_ls_due(void) {
  if (!ls_ready("teng_ls_due")) return 0;
  g_ls_due_n = g_ls.take_due();
  return g_ls_due_n;
}
static const sim::Lockstep::Cmd *ls_due_at(int i, int *seat, const char *fn) {
  if (i < 0 || i >= g_ls_due_n) {
    BERR("%s: %d gecersiz (bu tik %d komut)", fn, i, g_ls_due_n);
    return nullptr;
  }
  return &g_ls.due(i, seat);
}
int teng_ls_due_seat(int i) {
  int s = -1;
  return ls_due_at(i, &s, "teng_ls_due_seat") ? s : -1;
}
int teng_ls_due_kind(int i) {
  int s;
  const sim::Lockstep::Cmd *c = ls_due_at(i, &s, "teng_ls_due_kind");
  return c ? c->kind : -1;
}
int teng_ls_due_a(int i) {
  int s;
  const sim::Lockstep::Cmd *c = ls_due_at(i, &s, "teng_ls_due_a");
  return c ? c->a : 0;
}
int teng_ls_due_b(int i) {
  int s;
  const sim::Lockstep::Cmd *c = ls_due_at(i, &s, "teng_ls_due_b");
  return c ? c->b : 0;
}
void teng_ls_tick_end(int hash) {
  if (!ls_ready("teng_ls_tick_end")) return;
  const int d0 = g_ls.desync_tick();
  g_ls.tick_end(hash);
  if (d0 < 0 && g_ls.desync_tick() >= 0) BERR("kilit adim: SENKRON BOZULDU tik %d (simdiki tik %d)", g_ls.desync_tick(), g_ls.tick());
}
int teng_ls_tick(void) { return g_ls.active() ? g_ls.tick() : -1; }
const char *teng_ls_packet(void) {
  g_ls_pkt[0] = 0;
  if (!ls_ready("teng_ls_packet")) return g_ls_pkt;
  // 1200 baytlik yuk tavanindan oyunun on ekine pay (KOPRU §11)
  if (!g_ls.build_packet(g_ls_pkt, (int)sizeof g_ls_pkt - 32, ls_now_ms())) g_ls_pkt[0] = 0;
  return g_ls_pkt;
}
int teng_ls_receive(const char *pkt) {
  if (!ls_ready("teng_ls_receive")) return (int)sim::Lockstep::kRxIdle;
  const int d0 = g_ls.desync_tick();
  const int r = g_ls.receive(pkt ? pkt : "", ls_now_ms());
  if (r == sim::Lockstep::kRxBad) BINFO("kilit adim: bozuk paket atlandi (%u. kez)", g_ls.stats().bad);
  if (d0 < 0 && g_ls.desync_tick() >= 0) BERR("kilit adim: SENKRON BOZULDU tik %d (simdiki tik %d)", g_ls.desync_tick(), g_ls.tick());
  return r;
}
int teng_ls_desync_tick(void) { return g_ls.desync_tick(); }
int teng_ls_hash(int side, int i) { return g_ls.hash_at(side, i); }
int teng_ls_log(int i, int field) {
  if (i < 0 || i >= g_ls.send_log_count() || field < 0 || field > 3) return -1;
  const sim::Lockstep::Cmd &c = g_ls.send_log(i);
  return field == 0 ? c.tick : field == 1 ? c.kind : field == 2 ? c.a : c.b;
}
int teng_ls_stat(int which) {
  const sim::Lockstep::Stats &s = g_ls.stats();
  switch (which) {
  case 0: return (int)s.packets_built;
  case 1: return (int)s.received;
  case 2: return (int)s.backup_dup;
  case 3: return (int)s.gaps;
  case 4: return (int)s.bad;
  case 5: return (int)s.wrong_session;
  case 6: return (int)s.remote_cmds;
  case 7: return (int)s.local_cmds;
  case 8: return (int)s.dropped;
  case 9: return (int)s.compared;
  case 10: return (int)s.wait_frames;
  case 11: return (int)s.rtt_n;
  case 12: return (int)s.rtt_max;
  case 13: return g_ls.rtt_percentile(50);
  case 14: return g_ls.rtt_percentile(95);
  case 15: return g_ls.local_last();
  case 16: return g_ls.remote_last();
  case 17: return g_ls.remote_ack();
  case 18: return g_ls.hash_count();
  case 19: return g_ls.send_log_count();
  default: BERR("teng_ls_stat: %d gecersiz (0..19, KOPRU §11.1)", which); return 0;
  }
}

// ===========================================================================
// HTTP istemcisi (WoE M1a, 2026-11-08): cevrimici oyunun sunucu konusmasi. Kare dongusu BEKLEMEZ:
// istek kuyruga yazilir, tek is parcacigi platform::http_exchange ile (engelleyerek) yapar, oyun her
// kare durumu sorar. Sabit 8 yuva; tamponlar statik (ayirma yok, A2): istek govdesi 64 KB, yanit 1 MB.
// Tutamac (nesil << 8) | yuva: birakilmis yuvaya eski tutamacla erisim HATA + 0 (Tuzaklar: nesil etiketi).
// http:// ve https:// (M1b: mbedTLS, sertifika + ad dogrulamasi zorunlu; platform/http.hpp).
// ===========================================================================
} // extern "C"
namespace {
constexpr uint32_t kHttpSlots = 8, kHttpReqMax = 64u << 10, kHttpRespMax = 1u << 20;
struct HttpSlot {
  std::atomic<int> state{0}; // 0 bos, 1 kuyrukta, 2 calisiyor, 3 bitti, 4 hata
  uint16_t gen = 0;
  char method[8] = {0};
  char url[1024] = {0};
  char headers[1024] = {0};
  uint32_t req_len = 0;
  bool has_body = false;
  platform::HttpResult res;
  uint32_t ms = 0;
};
struct HttpSys {
  HttpSlot s[kHttpSlots];
  platform::Thread th;
  std::atomic<bool> stop{false};
  bool started = false;
  uint32_t timeout_ms = 15000;
  uint64_t sent = 0, ok = 0, failed = 0;
};
HttpSys g_http;
char g_http_req[kHttpSlots][kHttpReqMax];
char g_http_resp[kHttpSlots][kHttpRespMax];

void http_worker(void *) {
  while (!g_http.stop.load()) {
    bool did = false;
    for (uint32_t i = 0; i < kHttpSlots; i++) {
      HttpSlot &sl = g_http.s[i];
      int bekle = 1;
      if (!sl.state.compare_exchange_strong(bekle, 2)) continue;
      const uint64_t t0 = platform::now_ns();
      const bool ok = platform::http_exchange(sl.method, sl.url, sl.headers[0] ? sl.headers : nullptr,
                                              sl.has_body ? g_http_req[i] : nullptr, sl.req_len, g_http_resp[i], kHttpRespMax,
                                              g_http.timeout_ms, &sl.res);
      sl.ms = (uint32_t)((platform::now_ns() - t0) / 1000000ull);
      sl.state.store(ok ? 3 : 4);
      did = true;
    }
    if (!did) platform::thread_sleep_us(3000);
  }
}
HttpSlot *http_slot(int h, const char *fn) {
  const uint32_t i = (uint32_t)(h & 0xFF);
  const uint16_t gen = (uint16_t)((uint32_t)h >> 8);
  if (h <= 0 || i == 0 || i > kHttpSlots || g_http.s[i - 1].gen != gen || g_http.s[i - 1].state.load() == 0) {
    BERR("%s: gecersiz ya da birakilmis http tutamaci %d", fn, h);
    return nullptr;
  }
  return &g_http.s[i - 1];
}
void http_kapanis() {
  if (!g_http.started) return;
  g_http.stop.store(true);
  platform::thread_join(g_http.th);
  g_http.started = false;
  g_http.stop.store(false);
  for (uint32_t i = 0; i < kHttpSlots; i++) g_http.s[i].state.store(0);
  if (g_http.sent) BINFO("kapanis (http): %llu istek, %llu yanit, %llu hata", (unsigned long long)g_http.sent, (unsigned long long)g_http.ok, (unsigned long long)g_http.failed);
}
} // namespace
extern "C" {
int teng_http_request(const char *method, const char *url, const char *body, const char *headers) {
  CALLF("teng_http_request", "%s %s", method ? method : "", url ? url : "");
  if (!method || !url || !*url) { BERR("teng_http_request: yontem/url yok"); return 0; }
  if (std::strcmp(method, "GET") && std::strcmp(method, "POST") && std::strcmp(method, "PUT") && std::strcmp(method, "DELETE")) {
    BERR("teng_http_request: yontem %s desteklenmiyor (GET/POST/PUT/DELETE)", method);
    return 0;
  }
  const size_t bl = body ? std::strlen(body) : 0;
  if (bl >= kHttpReqMax) { BERR("teng_http_request: govde %zu bayt (en cok %u)", bl, kHttpReqMax - 1); return 0; }
  if (std::strlen(url) >= sizeof g_http.s[0].url) { BERR("teng_http_request: url cok uzun"); return 0; }
  if (headers && std::strlen(headers) >= sizeof g_http.s[0].headers) { BERR("teng_http_request: basliklar cok uzun"); return 0; }
  if (!g_http.started) {
    if (!platform::thread_create(g_http.th, http_worker, nullptr, "tulpar_http")) { BERR("teng_http_request: is parcacigi baslatilamadi"); return 0; }
    g_http.started = true;
  }
  for (uint32_t i = 0; i < kHttpSlots; i++) {
    HttpSlot &sl = g_http.s[i];
    if (sl.state.load() != 0) continue;
    sl.gen = (uint16_t)(sl.gen + 1 == 0 ? 1 : sl.gen + 1);
    std::snprintf(sl.method, sizeof sl.method, "%s", method);
    std::snprintf(sl.url, sizeof sl.url, "%s", url);
    // basliklar: oyun "Ad: deger" satirlarini \n ile verir; CRLF'ye cevrilir
    uint32_t w = 0;
    for (const char *p = headers ? headers : ""; *p && w + 3 < sizeof sl.headers; p++) {
      if (*p == '\n') { sl.headers[w++] = '\r'; sl.headers[w++] = '\n'; }
      else sl.headers[w++] = *p;
    }
    if (w >= 2 && !(sl.headers[w - 2] == '\r' && sl.headers[w - 1] == '\n') && w + 2 < sizeof sl.headers) { sl.headers[w++] = '\r'; sl.headers[w++] = '\n'; }
    sl.headers[w] = 0;
    sl.has_body = body != nullptr && bl > 0;
    sl.req_len = (uint32_t)bl;
    if (sl.has_body) std::memcpy(g_http_req[i], body, bl);
    sl.res = platform::HttpResult{};
    g_http.sent++;
    sl.state.store(1);
    return (int)(((uint32_t)sl.gen << 8) | (i + 1));
  }
  BERR("teng_http_request: %u yuva dolu (yanitlari teng_http_release ile birak)", kHttpSlots);
  return 0;
}
int teng_http_state(int h) {
  HttpSlot *sl = http_slot(h, "teng_http_state");
  if (!sl) return 0;
  const int st = sl->state.load();
  return st == 1 || st == 2 ? 1 : (st == 3 ? 2 : 3);
}
int teng_http_status(int h) {
  HttpSlot *sl = http_slot(h, "teng_http_status");
  return sl && sl->state.load() >= 3 ? sl->res.status : 0;
}
const char *teng_http_body(int h) {
  HttpSlot *sl = http_slot(h, "teng_http_body");
  if (!sl || sl->state.load() != 3) return "";
  return g_http_resp[sl - g_http.s];
}
const char *teng_http_error(int h) {
  HttpSlot *sl = http_slot(h, "teng_http_error");
  if (!sl) return "gecersiz tutamac";
  return sl->state.load() == 4 ? sl->res.error : "";
}
int teng_http_ms(int h) {
  HttpSlot *sl = http_slot(h, "teng_http_ms");
  return sl && sl->state.load() >= 3 ? (int)sl->ms : 0;
}
int teng_http_release(int h) {
  HttpSlot *sl = http_slot(h, "teng_http_release");
  if (!sl) return 0;
  const int st = sl->state.load();
  if (st == 1 || st == 2) { BERR("teng_http_release: istek suruyor (bitmesini bekle)"); return 0; }
  if (st == 3) g_http.ok++;
  else g_http.failed++;
  sl->state.store(0);
  return 1;
}
void teng_http_timeout(int ms) { g_http.timeout_ms = (uint32_t)(ms < 1000 ? 1000 : (ms > 120000 ? 120000 : ms)); }
} // extern "C"
