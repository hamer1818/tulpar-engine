#include "content/scene.hpp"
#include "content/poly.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new> // scene_desc_reset: yerinde kurulum (ayirma DEGIL)

namespace tulpar::engine::content {

namespace {
constexpr float kDeg2Rad = 3.14159265358979f / 180.0f;

uint32_t bits_of(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
bool feq(float a, float b) { return bits_of(a) == bits_of(b); }
bool veq(Vec3 a, Vec3 b) { return feq(a.x, b.x) && feq(a.y, b.y) && feq(a.z, b.z); }
// Vec2 icin AYRI: su/ruzgar yonu Vec2. Yazicida vec2() vardi ama ESITLIK yolu
// veq(Vec3) cagirmisti — ayni derleme hatasinin ikinci yuzu (Vec2 -> Vec3
// ortulu donusum yok).
bool veq2(Vec2 a, Vec2 b) { return feq(a.x, b.x) && feq(a.y, b.y); }

// --- yazici: bayt sayar, kapasite asilsa da uzunlugu dogru dondurur ---
struct Out {
  char *buf;
  size_t cap, len = 0;
  void put(const char *s, size_t n) {
    if (buf && len < cap) {
      size_t room = cap - len, k = n < room ? n : room;
      std::memcpy(buf + len, s, k);
    }
    len += n;
  }
  void puts(const char *s) { put(s, std::strlen(s)); }
  void ch(char c) { put(&c, 1); }
  // En kisa, bit-tam geri okunan ondalik: %.6g'den %.9g'ye ilk tutan. strtof/
  // snprintf dogru yuvarlar (glibc, musl, bionic, Apple) -> deterministik.
  void num(float v) {
    char tmp[40];
    for (int p = 6; p <= 9; p++) {
      std::snprintf(tmp, sizeof tmp, "%.*g", p, (double)v);
      if (feq(std::strtof(tmp, nullptr), v)) break;
    }
    puts(tmp);
  }
  void vec(Vec3 v) { num(v.x); ch(' '); num(v.y); ch(' '); num(v.z); }
  void vec2(Vec2 v) { num(v.x); ch(' '); num(v.y); }
  // Tamsayi alanlari (tohum, izgara boyu, yuva indeksi) float'a CEVRILMEDEN
  // yazilir: float mantissasi 24 bit, yani 2^24'un ustundeki bir uint32 tohum
  // (`terrain_seed`, `wind_seed`) float yolundan gecerse SESSIZCE yuvarlanirdi.
  // ASIRI YUKLEME (ayri bir `inum` adi degil): tools/scene_check.py yazici
  // satirlarinin JETON sayisini `o.num(`/`o.vec(` cagrilarini sayarak olcuyor;
  // baska adli bir yazici o sayimda GORUNMEZ olur ve kapi, jeton sayisi dogru
  // olan satirlari yanlislikla kirmizi yapardi. int32/uint32 icin AYRI
  // asiri yuklemeler var cunku tek bir `long long` asiri yuklemesi float ile
  // BELIRSIZ kalirdi (ikisi de donusum sirasinda).
  void inum(long long v) {
    char tmp[24];
    std::snprintf(tmp, sizeof tmp, "%lld", v);
    puts(tmp);
  }
  void num(int32_t v) { inum((long long)v); }
  void num(uint32_t v) { inum((long long)v); }
  void str(const char *s) { ch('"'); puts(s); ch('"'); }
  void finish() {
    if (buf && cap) buf[len < cap ? len : cap - 1] = 0;
  }
};

// --- ayristirici ---
struct Tok {
  const char *s;
  size_t n;
  bool quoted;
};
// 8 idi; `partikul` satiri anahtar + 11 sayi = 12 jeton istiyor (en uzun
// satir). Tavan bir GUVENLIK siniri, bicim kurali degil: her satirin kendi
// jeton sayisi zaten ayri ayri denetleniyor, o yuzden buyutmek bir satiri
// sessizce kabul ettirmez — yalniz "fazla jeton" hatasinin esigini kaldirir.
constexpr size_t kMaxTok = 72; // P2: `cokgen h n x z x z ...` en cok 3 + 64 jeton

// Satiri bosluklardan boler; "..." tek jeton (kacis yok, cift tirnak ad icinde olamaz).
// Donus: jeton sayisi; *bad = kapanmamis tirnak / fazla jeton.
size_t split(const char *line, size_t len, Tok *toks, bool *bad) {
  size_t n = 0, i = 0;
  *bad = false;
  while (i < len) {
    while (i < len && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) i++;
    if (i >= len) break;
    if (line[i] == '#') break; // yorum
    if (n == kMaxTok) { *bad = true; return n; }
    if (line[i] == '"') {
      size_t j = i + 1;
      while (j < len && line[j] != '"') j++;
      if (j >= len) { *bad = true; return n; }
      toks[n++] = Tok{line + i + 1, j - i - 1, true};
      i = j + 1;
    } else {
      size_t j = i;
      while (j < len && line[j] != ' ' && line[j] != '\t' && line[j] != '\r') j++;
      toks[n++] = Tok{line + i, j - i, false};
      i = j;
    }
  }
  return n;
}
bool tok_is(const Tok &t, const char *kw) { return !t.quoted && std::strlen(kw) == t.n && std::memcmp(t.s, kw, t.n) == 0; }

struct Parser {
  SceneError *err;
  uint32_t line = 0;
  bool fail(const char *what) {
    if (err) {
      err->line = line;
      std::snprintf(err->msg, sizeof err->msg, "satir %u: %s", line, what);
    }
    return false;
  }
  bool num(const Tok &t, float *out) {
    char tmp[64];
    if (t.quoted || t.n == 0 || t.n >= sizeof tmp) return fail("sayi bekleniyor");
    std::memcpy(tmp, t.s, t.n);
    tmp[t.n] = 0;
    char *end = nullptr;
    float v = std::strtof(tmp, &end);
    if (end != tmp + t.n || !std::isfinite(v)) return fail("gecersiz sayi");
    *out = v;
    return true;
  }
  bool uint(const Tok &t, uint32_t *out) {
    char tmp[32];
    if (t.quoted || t.n == 0 || t.n >= sizeof tmp) return fail("tamsayi bekleniyor");
    std::memcpy(tmp, t.s, t.n);
    tmp[t.n] = 0;
    char *end = nullptr;
    unsigned long v = std::strtoul(tmp, &end, 10);
    if (end != tmp + t.n || tmp[0] == '-' || v > 0xFFFFFFFFul) return fail("gecersiz tamsayi");
    *out = (uint32_t)v;
    return true;
  }
  // Isaretli tamsayi: `model` kaynak indeksi ve `ilkel` / `eklem` hedefi -1
  // olabiliyor (yok anlaminda), uint() ise '-' goren her jetonu reddediyor.
  bool sint(const Tok &t, int32_t *out) {
    char tmp[32];
    if (t.quoted || t.n == 0 || t.n >= sizeof tmp) return fail("tamsayi bekleniyor");
    std::memcpy(tmp, t.s, t.n);
    tmp[t.n] = 0;
    char *end = nullptr;
    long v = std::strtol(tmp, &end, 10);
    if (end != tmp + t.n || v < -2147483647l - 1 || v > 2147483647l) return fail("gecersiz tamsayi");
    *out = (int32_t)v;
    return true;
  }
  bool vec(const Tok *t, Vec3 *out) { return num(t[0], &out->x) && num(t[1], &out->y) && num(t[2], &out->z); }
  bool vec2(const Tok *t, Vec2 *out) { return num(t[0], &out->x) && num(t[1], &out->y); }
  bool str(const Tok &t, char *out, size_t cap) {
    if (!t.quoted) return fail("tirnakli metin bekleniyor");
    if (t.n >= cap) return fail("metin cok uzun");
    std::memcpy(out, t.s, t.n);
    out[t.n] = 0;
    return true;
  }
  // `ozellik_<tur> "ad" <deger...>` satiri (E3). Jeton sayisi cagiranda
  // denetlenir; burada ad + deger. Her ret SATIR NUMARALI ve hicbiri kirpma
  // ya da sessiz dusurme degil: kirpilan bir ad betikte BASKA bir anahtara
  // denk gelir, dusurulen bir deger betigin varsayilanina doner — ikisi de
  // hata vermeden yanlis oyun demek.
  bool prop(SceneEntity &e, const Tok *t, uint32_t type) {
    if (!t[1].quoted) return fail("ozellik adi tirnakli olmali");
    if (t[1].n >= kScenePropNameLen) return fail("ozellik adi cok uzun (en cok 23 karakter)");
    char name[kScenePropNameLen];
    std::memcpy(name, t[1].s, t[1].n);
    name[t[1].n] = 0;
    if (!scene_prop_name_ok(name)) return fail("gecersiz ozellik adi (yalniz a-z 0-9 _)");
    if (scene_prop_find(e, name)) return fail("yinelenen ozellik adi");
    if (e.prop_count >= kSceneMaxProps) return fail("cok fazla ozellik (varlik basina en cok 16)");
    float v[3] = {0, 0, 0};
    if (type == kScenePropSayi) {
      if (!num(t[2], &v[0])) return false;
    } else if (type == kScenePropTam) {
      int32_t iv = 0;
      if (!sint(t[2], &iv)) return false;
      if (iv > (int32_t)kScenePropTamMax || iv < -(int32_t)kScenePropTamMax)
        return fail("ozellik_tam 2^24 sinirini asiyor (float'ta tam temsil edilmez)");
      v[0] = (float)iv;
    } else if (type == kScenePropBayrak) {
      if (tok_is(t[2], "evet")) v[0] = 1.0f;
      else if (tok_is(t[2], "hayir")) v[0] = 0.0f;
      else return fail("ozellik_bayrak evet|hayir bekleniyor");
    } else {
      if (!num(t[2], &v[0]) || !num(t[3], &v[1]) || !num(t[4], &v[2])) return false;
    }
    // Sirali ekleme: dosyadaki sira ne olursa olsun bellekte (ve yazilinca
    // metinde) ada gore sirali — okuma kanoniklestirir.
    if (!scene_prop_set(e, name, type, v)) return fail("ozellik kabul edilmedi");
    return true;
  }
};

// Malzeme alanlari SceneEntity'nin varsayilanlarinda mi (bit-tam). Yazici
// bunu "satiri hic yazma" karari icin kullaniyor; degerler PbrParams'in
// varsayilanlariyla ayni olmak zorunda (bkz. scene.hpp yorumu).
bool material_is_default(const SceneEntity &e) {
  const SceneEntity d{};
  return feq(e.metallic, d.metallic) && feq(e.roughness, d.roughness) && feq(e.reflectance, d.reflectance) &&
         veq(e.emissive, d.emissive) && feq(e.emissive_strength, d.emissive_strength);
}

void write_entity(Out &o, const SceneEntity &e) {
  o.puts("nesne "); o.str(e.name); o.ch('\n');
  o.puts("  konum "); o.vec(e.pos); o.ch('\n');
  o.puts("  donus "); o.vec(e.rot_deg); o.ch('\n');
  o.puts("  olcek "); o.vec(e.scale); o.ch('\n');
  // Ebeveyn/bayrak yalniz VARSA yazilir: duz sahnelerin (kok varliklar,
  // bayraksiz) baytlari Faz E2 oncesiyle AYNI kalsin — editor.sahne kanonik
  // kapisi bunu olcuyor.
  if (e.parent >= 0) { o.puts("  ebeveyn "); o.num((float)e.parent); o.ch('\n'); }
  if (e.flags) { o.puts("  bayrak "); o.num((float)e.flags); o.ch('\n'); }
  if (e.components & kSceneModel) {
    // `kaynak` ayirici: satirin ikinci jetonu ne oldugunu SOYLER, sayinin
    // yorumu konuma degil anahtar sozcuge bagli. Okuyucu ayirici olmayan eski
    // satiri (`model 0 1 1 1`) da kabul ediyor, yani bu yalnizca yazicinin
    // kanonik bicimi. Kaynak indeksi -1 olabilir: varlik glTF'ten degil
    // asagidaki `ilkel` satirindaki prosedurel mesh'ten cizilir.
    o.puts("  model kaynak "); o.num(e.asset); o.ch(' '); o.vec(e.tint); o.ch('\n');
  }
  // E13 (Tuzaklar 8fe): modelsiz yuzeyin (arazi / voksel / su / cokgen) rengi. Oyun v18'den beri bu rengi cizer;
  // satir yokken renk YALNIZ model satirinda yaziliyordu, yani arazi rengi kaydet-ac'ta sessizce beyaza donuyordu.
  // Yalniz varsayilandan (beyaz) farkliysa: eski sahnelerin baytlari degismez.
  if (!(e.components & kSceneModel) && (e.components & (kSceneTerrain | kSceneVoxel | kSceneWater | kScenePoly)) &&
      (e.tint.x != 1.0f || e.tint.y != 1.0f || e.tint.z != 1.0f)) {
    o.puts("  renk "); o.vec(e.tint); o.ch('\n');
  }
  // `ilkel` ve `malzeme` bir bilesen DEGIL, model alanlarinin uzantisi — ve
  // ikisi de yalniz VARSAYILANDAN FARKLIYSA yazilir. Sebep kanonik bicim
  // kapisi (scene_file_editor_sahne_is_canonical): mevcut editor.sahne'de her
  // ikisi de varsayilanda, yani bu iki satir hic cikmiyor ve dosya bayt bayt
  // ayni kaliyor. Bilesen bitine BAGLANMADILAR cunku `primitive >= 0` olan bir
  // varlikta kSceneModel olmayabilir; kosul degere bakar, bite degil.
  if (e.primitive >= 0) { o.puts("  ilkel "); o.num(e.primitive); o.ch('\n'); }
  if (!material_is_default(e)) {
    o.puts("  malzeme "); o.num(e.metallic); o.ch(' '); o.num(e.roughness); o.ch(' '); o.num(e.reflectance);
    o.ch(' '); o.vec(e.emissive); o.ch(' '); o.num(e.emissive_strength); o.ch('\n');
  }
  // H4: yalniz bir doku yuvasi doluysa (dokusuz sahnelerin baytlari degismez). Olcek/AO dokuya ait, onunla yazilir.
  if (e.mat_tex[0] >= 0 || e.mat_tex[1] >= 0 || e.mat_tex[2] >= 0 || e.mat_tex[3] >= 0) {
    o.puts("  malzeme_doku "); o.num(e.mat_tex[0]); o.ch(' '); o.num(e.mat_tex[1]); o.ch(' '); o.num(e.mat_tex[2]); o.ch(' ');
    o.num(e.mat_tex[3]); o.ch(' '); o.num(e.mat_normal_scale); o.ch(' '); o.num(e.mat_occlusion); o.ch('\n');
  }
  if (e.components & kSceneAnim) {
    o.puts("  animasyon "); o.num((float)e.clip); o.ch(' '); o.num(e.phase); o.ch(' '); o.num(e.speed);
    if (e.anim_mode == kAnimLoop) o.puts(" dongu"); else if (e.anim_mode == kAnimOnce) o.puts(" tek");   // ileri-geri varsayilan: yazilmaz
    o.ch('\n');
    if (e.anim_ctrl[0]) { o.puts("  animator "); o.str(e.anim_ctrl); o.ch('\n'); }   // A8: yalniz doluyken (eski sahneler ayni)
  }
  if (e.components & kSceneLight) {
    o.puts("  isik "); o.vec(e.light_color); o.ch(' '); o.num(e.light_intensity); o.ch(' '); o.num(e.light_radius);
    const char *lt = " nokta\n";
    if (e.light_type == SceneLightType::Directional) lt = " yonlu\n";
    else if (e.light_type == SceneLightType::Spot) lt = " spot\n";
    else if (e.light_type == SceneLightType::Rect) lt = " alan\n";
    else if (e.light_type == SceneLightType::Capsule) lt = " tup\n";
    else if (e.light_type == SceneLightType::Disk) lt = " disk\n";
    o.puts(lt);
    if (e.light_type == SceneLightType::Spot) {
      o.puts("  spot_koni "); o.num(e.light_spot_inner); o.ch(' '); o.num(e.light_spot_outer); o.ch('\n');
    } else if (e.light_type == SceneLightType::Rect || e.light_type == SceneLightType::Capsule || e.light_type == SceneLightType::Disk) {
      o.puts("  isik_boyut "); o.num(e.light_width); o.ch(' '); o.num(e.light_height); o.ch('\n');
    }
    if (e.light_godray) {
      o.puts("  isik_huzmesi acik "); o.num(e.light_godray_intensity); o.ch('\n');
    }
    // Varsayilan true; YALNIZ kapaliyken yazilir (bkz. `bayrak`) -- boylece
    // golge doksun diyen eski sahnelerin metni bayt bayt ayni kalir. Alan
    // scene_entity_equal'da KARSILASTIRILIYORDU ama hicbir yere yazilmiyordu:
    // editorde kapatip kaydeden kullanici dosyayi acinca yine acik buluyordu.
    if (!e.light_cast_shadow) o.puts("  isik_golge kapali\n");
  }
  if (e.components & kSceneBody) {
    o.puts("  govde ");
    if (e.shape == SceneShape::Box) { o.puts("kutu "); o.vec(e.half); }
    else { o.puts("kure "); o.num(e.radius); }
    o.puts(e.dynamic ? " dinamik" : " sabit");
    o.ch('\n');
    // Ayri satir, govde satirinin SONUNA jeton degil: eski sahneler bayt bayt
    // ayni kalir ve tetik olmayan govde icin hicbir sey yazilmaz.
    if (e.body_sensor) o.puts("  tetik\n");
  }
  if (e.components & kSceneCamera) {
    o.puts("  kamera "); o.num(e.cam_fov); o.ch(' '); o.num(e.cam_near); o.ch(' '); o.num(e.cam_far); o.ch('\n');
  }
  if (e.components & kSceneAudio) {
    o.puts("  ses \""); o.puts(e.audio_clip); o.puts("\" "); o.num(e.audio_volume); o.ch(' '); o.num(e.audio_pitch);
    o.puts(e.audio_loop ? " dongu" : " tek");
    o.puts(e.audio_spatial ? " uzamsal" : " 2b");
    o.ch('\n');
  }
  if (e.components & kSceneScript) {
    o.puts("  betik \""); o.puts(e.script_file); o.puts(e.script_enabled ? "\" etkin\n" : "\" kapali\n");
  }
  // Nesne ozellikleri (E3): betik satirinin HEMEN ardina (betik yoksa ayni
  // yere), ada gore SIRALI — dizi zaten sirali tutuluyor (scene_prop_set).
  // Bilesen bitine bagli DEGIL (scene.hpp). prop_count == 0 iken tek bayt
  // yazilmaz: ozelliksiz sahnelerin metni E3 oncesiyle bayt bayt ayni.
  // Tur basina SABIT SEKILLI satir: jeton sayisi tura bagli, satirin ic
  // yapisina degil (scene_check her satiri ayri olcer).
  for (uint32_t k = 0; k < e.prop_count && k < kSceneMaxProps; k++) {
    const SceneProp &p = e.props[k];
    if (p.type == kScenePropSayi) {
      o.puts("  ozellik_sayi "); o.str(p.name); o.ch(' '); o.num(p.v[0]); o.ch('\n');
    } else if (p.type == kScenePropTam) {
      o.puts("  ozellik_tam "); o.str(p.name); o.ch(' '); o.num((int32_t)p.v[0]); o.ch('\n');
    } else if (p.type == kScenePropBayrak) {
      o.puts("  ozellik_bayrak "); o.str(p.name); o.puts(p.v[0] != 0.0f ? " evet\n" : " hayir\n");
    } else if (p.type == kScenePropNokta) {
      o.puts("  ozellik_nokta "); o.str(p.name); o.ch(' ');
      o.num(p.v[0]); o.ch(' '); o.num(p.v[1]); o.ch(' '); o.num(p.v[2]); o.ch('\n');
    }
  }
  // --- PR #331 bilesenleri. Sira SABIT (yazici = kanonik bicim); bit sirasiyla
  // ayni gitmesi bilincli, yeni bir bilesen eklenince sona eklenir.
  if (e.components & kSceneCharacter) {
    o.puts("  karakter "); o.num(e.char_radius); o.ch(' '); o.num(e.char_height); o.ch(' ');
    o.num(e.char_mass); o.ch(' '); o.num(e.char_max_slope); o.ch('\n');
  }
  if (e.components & kSceneParticle) {
    o.puts("  partikul "); o.num(e.particle_spawn_rate); o.ch(' ');
    o.num(e.particle_lifetime_min); o.ch(' '); o.num(e.particle_lifetime_max); o.ch(' ');
    o.num(e.particle_size_start); o.ch(' '); o.num(e.particle_size_end); o.ch(' ');
    o.vec(e.particle_velocity); o.ch(' '); o.vec(e.particle_jitter); o.ch('\n');
    // Renk/yercekimi/billboard alanlari scene_entity_equal'da vardi, YAZICIDA
    // YOKTU: editorde ayarlanip kaydedilen deger geri okununca varsayilana
    // donuyordu (sessiz kayip). Varsayilandan farkliysa yazilir; boylece
    // mevcut .sahne dosyalarinin kanonik metni degismez.
    const SceneEntity kPd{};
    if (e.particle_color_start.x != kPd.particle_color_start.x || e.particle_color_start.y != kPd.particle_color_start.y ||
        e.particle_color_start.z != kPd.particle_color_start.z || e.particle_color_end.x != kPd.particle_color_end.x ||
        e.particle_color_end.y != kPd.particle_color_end.y || e.particle_color_end.z != kPd.particle_color_end.z) {
      o.puts("  partikul_renk "); o.vec(e.particle_color_start); o.ch(' '); o.vec(e.particle_color_end); o.ch('\n');
    }
    if (e.particle_gravity != kPd.particle_gravity || e.particle_billboard_type != kPd.particle_billboard_type) {
      o.puts("  partikul_fizik "); o.num(e.particle_gravity); o.ch(' '); o.num(e.particle_billboard_type); o.ch('\n');
    }
    if (e.particle_curl_strength != kPd.particle_curl_strength || e.particle_curl_freq != kPd.particle_curl_freq ||
        e.particle_drag != kPd.particle_drag || e.particle_collision != kPd.particle_collision ||
        e.particle_bounce != kPd.particle_bounce || e.particle_sub_on_death != kPd.particle_sub_on_death ||
        e.particle_ribbon != kPd.particle_ribbon) {
      o.puts("  partikul_teps "); o.num(e.particle_curl_strength); o.ch(' '); o.num(e.particle_curl_freq); o.ch(' ');
      o.num(e.particle_drag); o.ch(' '); o.num(e.particle_collision ? 1.0f : 0.0f); o.ch(' ');
      o.num(e.particle_bounce); o.ch(' '); o.num((float)e.particle_sub_on_death); o.ch(' ');
      o.num(e.particle_ribbon ? 1.0f : 0.0f); o.ch('\n');
    }
  }
  if (e.components & kSceneTerrain) {
    o.puts("  arazi "); o.num(e.terrain_width); o.ch(' '); o.num(e.terrain_height); o.ch(' ');
    o.num(e.terrain_cell); o.ch(' '); o.num(e.terrain_amp); o.ch(' '); o.num(e.terrain_freq); o.ch(' ');
    o.num(e.terrain_octaves); o.ch(' '); o.num(e.terrain_seed); o.ch('\n');
    if (e.terrain_sculpt >= 0) { o.puts("  arazi_yontma "); o.num(e.terrain_sculpt); o.ch('\n'); }
  }
  if (e.components & kSceneVoxel) {
    o.puts("  voksel "); o.num(e.voxel_size_x); o.ch(' '); o.num(e.voxel_size_y); o.ch(' ');
    o.num(e.voxel_size_z); o.ch(' '); o.num(e.voxel_cell); o.ch('\n');
  }
  if (e.components & kScenePoly) {
    o.puts("  cokgen "); o.num(e.poly_h); o.ch(' '); o.num(e.poly_n);
    for (uint32_t i = 0; i < e.poly_n && i < kScenePolyMaxPoints; i++) { o.ch(' '); o.num(e.poly_pts[2 * i]); o.ch(' '); o.num(e.poly_pts[2 * i + 1]); }
    o.ch('\n');
    // P2 duzenleme (2026-11-22): yalniz varsayilan OLMAYANLAR yazilir (eski sahne bayt bayt ayni)
    bool dy_var = false;
    for (uint32_t i = 0; i < e.poly_n && i < kScenePolyMaxPoints; i++) dy_var |= e.poly_dy[i] != 0.0f;
    if (dy_var) {
      o.puts("  cokgen_yukseklik "); o.num(e.poly_n);
      for (uint32_t i = 0; i < e.poly_n && i < kScenePolyMaxPoints; i++) { o.ch(' '); o.num(e.poly_dy[i]); }
      o.ch('\n');
    }
    for (uint32_t r = 0, b = 0; r < 4 && e.poly_hole_cnt[r] && b + e.poly_hole_cnt[r] <= 16; b += e.poly_hole_cnt[r], r++) {   // delik basina bir satir
      o.puts("  cokgen_delik "); o.num(e.poly_hole_cnt[r]);
      for (uint32_t i = b; i < b + e.poly_hole_cnt[r]; i++) { o.ch(' '); o.num(e.poly_hole[2 * i]); o.ch(' '); o.num(e.poly_hole[2 * i + 1]); }
      o.ch('\n');
    }
    if (e.poly_uv_scale != 1.0f || e.poly_uv_rot != 0.0f) {
      o.puts("  cokgen_uv "); o.num(e.poly_uv_scale); o.ch(' '); o.num(e.poly_uv_rot); o.ch('\n');
    }
  }
  if (e.components & kSceneWater) {
    o.puts("  su "); o.num(e.wave_length); o.ch(' '); o.num(e.wave_amplitude); o.ch(' ');
    o.num(e.wave_steepness); o.ch(' '); o.num(e.wave_speed); o.ch(' '); o.vec2(e.wave_direction); o.ch('\n');
  }
  if (e.components & kSceneWind) {
    o.puts("  ruzgar "); o.vec2(e.wind_direction); o.ch(' '); o.num(e.wind_strength); o.ch(' ');
    o.num(e.wind_gustiness); o.ch(' '); o.num(e.wind_gust_freq); o.ch(' '); o.num(e.wind_seed); o.ch('\n');
  }
  if (e.components & kSceneNavAgent) {
    o.puts("  ajan "); o.vec(e.ai_target); o.ch(' '); o.num(e.ai_speed); o.ch(' '); o.num(e.ai_turn_speed); o.ch('\n');
  }
  if (e.components & kSceneJoint) {
    o.puts("  eklem "); o.num(e.joint_target); o.ch(' '); o.vec(e.joint_axis); o.ch(' ');
    o.num(e.joint_limit_min); o.ch(' '); o.num(e.joint_limit_max); o.ch(' '); o.num(e.joint_motor_speed); o.ch('\n');
  }
  // Gokyuzu: bilesen biti "var mi"yi, tirnakli yol HANGISI oldugunu tasir.
  // Alan eklenmeden once yalniz bit yaziliyordu ve panelde secilen HDRI
  // kaydedilmiyordu (sessiz kayip). Yol bos olsa da tirnakli jeton YAZILIR:
  // kanonik bicim tek sekilli olsun, okuyucu iki ayri satir bicimi aramasin.
  if (e.components & kSceneSkybox) { o.puts("  gokyuzu "); o.str(e.skybox_asset); o.ch('\n'); }
  if (e.components & kSceneRefProbe) {
    o.puts("  yansima "); o.num(e.ref_probe_radius); o.ch(' '); o.num(e.ref_probe_intensity); o.ch('\n');
  }
  if (e.components & kSceneReverb) {
    o.puts("  yanki "); o.num(e.reverb_decay); o.ch(' '); o.num(e.reverb_room_size); o.ch('\n');
  }
  if (e.components & kSceneHealth) {
    o.puts("  can "); o.num(e.health_current); o.ch(' '); o.num(e.health_max); o.ch('\n');
  }
  if (e.components & kSceneAbility) {
    o.puts("  yetenek "); o.num(e.ability_id); o.ch(' '); o.num(e.ability_damage); o.ch(' '); o.num(e.ability_range); o.ch(' '); o.num(e.ability_cooldown); o.ch('\n');
  }
  if (e.components & kSceneInventory) o.puts("  envanter\n");
  o.puts("son\n");
}
} // namespace

// Esitlik veri modeli anlaminda: olmayan bilesenin alanlari veri DEGILDIR
// (dosyaya yazilmaz), karsilastirilmaz. Gunluk no-op tespiti de bunu kullanir.
PolyShape scene_poly_shape(const SceneEntity &e) {
  PolyShape s;
  s.xz = e.poly_pts; s.n = e.poly_n; s.h = e.poly_h; s.dy = e.poly_dy; s.hole = e.poly_hole; s.hole_n = e.poly_hole_n;
  s.uv_scale = e.poly_uv_scale; s.uv_rot_deg = e.poly_uv_rot;
  uint32_t r = 0;
  while (r < 4 && e.poly_hole_cnt[r]) r++;
  s.hole_counts = e.poly_hole_cnt; s.hole_rings = r;
  return s;
}

bool scene_poly_bool(const SceneDesc &d, uint32_t ia, uint32_t ib, PolyBoolOp op, SceneEntity *out, char *err, uint32_t err_cap) {
  auto fail = [&](const char *m) { if (err && err_cap) std::snprintf(err, err_cap, "%s", m); return false; };
  if (ia >= d.entity_count || ib >= d.entity_count || ia == ib) return fail("iki farkli varlik gerekli");
  const SceneEntity &ea = d.entities[ia], &eb = d.entities[ib];
  if (!(ea.components & kScenePoly) || !(eb.components & kScenePoly)) return fail("iki varlik da cokgen olmali");
  const Mat4 m = inverse(scene_entity_world_matrix(d, ia)) * scene_entity_world_matrix(d, ib);
  const Vec3 yukari = transform_dir(m, Vec3{0, 1, 0});
  const float yl = length(yukari);
  if (!(yl > 1e-6f) || std::fabs(yukari.x) > 1e-4f * yl || std::fabs(yukari.z) > 1e-4f * yl || !(yukari.y > 0))
    return fail("B, A'ya gore egik (yalniz Y ekseni donusu olabilir)");
  float bx[2 * kScenePolyMaxPoints], bh[32];
  auto tasi = [&](const float *src, uint32_t n, float *dst) {
    for (uint32_t i = 0; i < n; i++) {
      const Vec3 q = transform_point(m, Vec3{src[2 * i], 0.0f, src[2 * i + 1]});
      if (std::fabs(q.y) > 1e-4f * (1.0f + std::fabs(q.x) + std::fabs(q.z))) return false;
      dst[2 * i] = q.x;
      dst[2 * i + 1] = q.z;
    }
    return true;
  };
  if (!tasi(eb.poly_pts, eb.poly_n, bx) || !tasi(eb.poly_hole, eb.poly_hole_n, bh)) return fail("B'nin tabani A'nin taban duzleminde degil (yukseklik farki)");
  PolyShape A = scene_poly_shape(ea), B = scene_poly_shape(eb);
  B.xz = bx;
  B.hole = bh;
  PolyBoolOut o;
  if (!poly_bool(A, B, op, &o)) return fail(o.error);
  SceneEntity r = ea;
  r.poly_n = o.n;
  for (uint32_t i = 0; i < 2 * kScenePolyMaxPoints; i++) r.poly_pts[i] = i < 2 * o.n ? o.xz[i] : 0.0f;
  for (uint32_t i = 0; i < kScenePolyMaxPoints; i++) r.poly_dy[i] = 0.0f;
  r.poly_hole_n = o.hole_n;
  for (uint32_t i = 0; i < 32; i++) r.poly_hole[i] = i < 2 * o.hole_n ? o.hole[i] : 0.0f;
  for (uint32_t i = 0; i < 4; i++) r.poly_hole_cnt[i] = i < o.hole_rings ? o.hole_counts[i] : (uint8_t)0;
  *out = r;
  return true;
}

bool scene_entity_equal(const SceneEntity &a, const SceneEntity &b) {
  if (std::strcmp(a.name, b.name) != 0 || !veq(a.pos, b.pos) || !veq(a.rot_deg, b.rot_deg) || !veq(a.scale, b.scale) ||
      a.parent != b.parent || a.flags != b.flags || a.components != b.components)
    return false;
  const uint32_t c = a.components;
  if ((c & kSceneModel) && a.asset != b.asset) return false;
  // E13: modelsiz yuzeyin rengi de kaydedilir (`renk` satiri), yani esitlikte de olculur.
  if ((c & (kSceneModel | kSceneTerrain | kSceneVoxel | kSceneWater | kScenePoly)) && !veq(a.tint, b.tint)) return false;
  if ((c & kSceneAnim) && (a.clip != b.clip || !feq(a.phase, b.phase) || !feq(a.speed, b.speed) || a.anim_mode != b.anim_mode ||
                           std::strcmp(a.anim_ctrl, b.anim_ctrl) != 0)) return false;
  if ((c & kSceneLight) && (!veq(a.light_color, b.light_color) || !feq(a.light_intensity, b.light_intensity) || !feq(a.light_radius, b.light_radius) ||
                            a.light_type != b.light_type || !feq(a.light_spot_inner, b.light_spot_inner) || !feq(a.light_spot_outer, b.light_spot_outer) ||
                            !feq(a.light_width, b.light_width) || !feq(a.light_height, b.light_height) || a.light_cast_shadow != b.light_cast_shadow ||
                            a.light_godray != b.light_godray || !feq(a.light_godray_intensity, b.light_godray_intensity)))
    return false;
  if (c & kSceneBody) {
    if (a.shape != b.shape || a.dynamic != b.dynamic || a.body_sensor != b.body_sensor) return false;
    if (a.shape == SceneShape::Box ? !veq(a.half, b.half) : !feq(a.radius, b.radius)) return false;
  }
  if (c & kSceneCamera) {
    if (!feq(a.cam_fov, b.cam_fov) || !feq(a.cam_near, b.cam_near) || !feq(a.cam_far, b.cam_far)) return false;
  }
  if (c & kSceneAudio) {
    if (std::strcmp(a.audio_clip, b.audio_clip) != 0 || !feq(a.audio_volume, b.audio_volume) ||
        !feq(a.audio_pitch, b.audio_pitch) || a.audio_loop != b.audio_loop || a.audio_spatial != b.audio_spatial) return false;
  }
  if (c & kSceneScript) {
    if (std::strcmp(a.script_file, b.script_file) != 0 || a.script_enabled != b.script_enabled) return false;
  }
  // `ilkel` / `malzeme` bilesene bagli DEGIL (yazici da degere bakip yaziyor),
  // o yuzden kosulsuz karsilastirilir — yoksa bir malzeme degisikligi "no-op"
  // sayilir ve gunluge (geri al) hic girmezdi.
  if (a.primitive != b.primitive) return false;
  if (!feq(a.metallic, b.metallic) || !feq(a.roughness, b.roughness) || !feq(a.reflectance, b.reflectance) ||
      !veq(a.emissive, b.emissive) || !feq(a.emissive_strength, b.emissive_strength))
    return false;
  for (uint32_t k = 0; k < kMatTexSlots; k++)
    if (a.mat_tex[k] != b.mat_tex[k]) return false;
  if (!feq(a.mat_normal_scale, b.mat_normal_scale) || !feq(a.mat_occlusion, b.mat_occlusion)) return false;
  if (c & kSceneCharacter) {
    if (!feq(a.char_radius, b.char_radius) || !feq(a.char_height, b.char_height) || !feq(a.char_mass, b.char_mass) ||
        !feq(a.char_max_slope, b.char_max_slope))
      return false;
  }
  if (c & kSceneParticle) {
    if (!feq(a.particle_spawn_rate, b.particle_spawn_rate) || !feq(a.particle_lifetime_min, b.particle_lifetime_min) ||
        !feq(a.particle_lifetime_max, b.particle_lifetime_max) || !feq(a.particle_size_start, b.particle_size_start) ||
        !feq(a.particle_size_end, b.particle_size_end) || !veq(a.particle_velocity, b.particle_velocity) ||
        !veq(a.particle_jitter, b.particle_jitter) || !veq(a.particle_color_start, b.particle_color_start) ||
        !veq(a.particle_color_end, b.particle_color_end) || !feq(a.particle_gravity, b.particle_gravity) ||
        a.particle_billboard_type != b.particle_billboard_type ||
        !feq(a.particle_curl_strength, b.particle_curl_strength) || !feq(a.particle_curl_freq, b.particle_curl_freq) ||
        !feq(a.particle_drag, b.particle_drag) || a.particle_collision != b.particle_collision ||
        !feq(a.particle_bounce, b.particle_bounce) || a.particle_sub_on_death != b.particle_sub_on_death ||
        a.particle_ribbon != b.particle_ribbon)
      return false;
  }

  if (c & kSceneTerrain) {
    if (!feq(a.terrain_width, b.terrain_width) || !feq(a.terrain_height, b.terrain_height) ||
        !feq(a.terrain_cell, b.terrain_cell) || !feq(a.terrain_amp, b.terrain_amp) || !feq(a.terrain_freq, b.terrain_freq) ||
        a.terrain_octaves != b.terrain_octaves || a.terrain_seed != b.terrain_seed || a.terrain_sculpt != b.terrain_sculpt)
      return false;
  }
  if (c & kSceneVoxel) {
    if (a.voxel_size_x != b.voxel_size_x || a.voxel_size_y != b.voxel_size_y || a.voxel_size_z != b.voxel_size_z ||
        !feq(a.voxel_cell, b.voxel_cell))
      return false;
  }
  if (c & kScenePoly) {
    if (a.poly_n != b.poly_n || !feq(a.poly_h, b.poly_h)) return false;
    for (uint32_t i = 0; i < a.poly_n * 2 && i < 2 * kScenePolyMaxPoints; i++) if (!feq(a.poly_pts[i], b.poly_pts[i])) return false;
    for (uint32_t i = 0; i < a.poly_n && i < kScenePolyMaxPoints; i++) if (!feq(a.poly_dy[i], b.poly_dy[i])) return false;
    if (std::memcmp(a.poly_hole_cnt, b.poly_hole_cnt, 4) != 0) return false;
    if (a.poly_hole_n != b.poly_hole_n || !feq(a.poly_uv_scale, b.poly_uv_scale) || !feq(a.poly_uv_rot, b.poly_uv_rot)) return false;
    for (uint32_t i = 0; i < a.poly_hole_n * 2 && i < 32; i++) if (!feq(a.poly_hole[i], b.poly_hole[i])) return false;
  }
  if (c & kSceneWater) {
    if (!feq(a.wave_length, b.wave_length) || !feq(a.wave_amplitude, b.wave_amplitude) ||
        !feq(a.wave_steepness, b.wave_steepness) || !feq(a.wave_speed, b.wave_speed) ||
        !veq2(a.wave_direction, b.wave_direction))
      return false;
  }
  if (c & kSceneWind) {
    if (!veq2(a.wind_direction, b.wind_direction) ||
        !feq(a.wind_strength, b.wind_strength) || !feq(a.wind_gustiness, b.wind_gustiness) ||
        !feq(a.wind_gust_freq, b.wind_gust_freq) || a.wind_seed != b.wind_seed)
      return false;
  }
  if (c & kSceneNavAgent) {
    if (!veq(a.ai_target, b.ai_target) || !feq(a.ai_speed, b.ai_speed) || !feq(a.ai_turn_speed, b.ai_turn_speed)) return false;
  }
  if (c & kSceneJoint) {
    if (a.joint_target != b.joint_target || !veq(a.joint_axis, b.joint_axis) || !feq(a.joint_limit_min, b.joint_limit_min) ||
        !feq(a.joint_limit_max, b.joint_limit_max) || !feq(a.joint_motor_speed, b.joint_motor_speed))
      return false;
  }
  if (c & kSceneSkybox) {
    if (std::strcmp(a.skybox_asset, b.skybox_asset) != 0) return false;
  }
  if (c & kSceneRefProbe) {
    if (!feq(a.ref_probe_radius, b.ref_probe_radius) || !feq(a.ref_probe_intensity, b.ref_probe_intensity)) return false;
  }
  if (c & kSceneReverb) {
    if (!feq(a.reverb_decay, b.reverb_decay) || !feq(a.reverb_room_size, b.reverb_room_size)) return false;
  }
  if (c & kSceneHealth) {
    if (!feq(a.health_current, b.health_current) || !feq(a.health_max, b.health_max)) return false;
  }
  if (c & kSceneAbility) {
    if (a.ability_id != b.ability_id || !feq(a.ability_damage, b.ability_damage) ||
        !feq(a.ability_range, b.ability_range) || !feq(a.ability_cooldown, b.ability_cooldown))
      return false;
  }
  // kSceneInventory'nin alani yok: bilesenin VARLIGI tek veridir (components
  // zaten esitligin girisinde karsilastirildi). Yine de bitin burada ADI
  // gecmeli, yoksa scene_check "ESITLIK yok" der -- ve hakli olur: bileseni
  // esitlige hic sokmamak ile "alani yok" demek ayri seyler.
  if (c & kSceneInventory) { /* alansiz bilesen */ }
  // Ozellikler KOSULSUZ (bilesen bitinden bagimsiz veri, scene.hpp). Burada
  // olmasalardi yalniz bir ozellik degistiren duzenleme "no-op" sayilir,
  // gunluge girmez ve Ctrl+Z onu SESSIZCE atlardi (Tuzaklar 8x'in ikinci
  // yuzu). Dizi sirali tutuldugu icin sira sira karsilastirmak yeter.
  if (a.prop_count != b.prop_count) return false;
  for (uint32_t k = 0; k < a.prop_count && k < kSceneMaxProps; k++)
    if (!scene_prop_equal(a.props[k], b.props[k])) return false;
  return true;
}

// --- nesne ozellikleri (E3) ---------------------------------------------------
namespace {
// Tur basina kullanilan deger sayisi; gecersiz tur 0.
uint32_t prop_arity(uint32_t type) {
  switch (type) {
  case kScenePropSayi: case kScenePropTam: case kScenePropBayrak: return 1;
  case kScenePropNokta: return 3;
  default: return 0;
  }
}
// Sirali dizide `name`in yeri: bulunduysa *found = true ve indeksi, yoksa
// ekleme noktasi (ilk buyuk ad).
uint32_t prop_lower_bound(const SceneEntity &e, const char *name, bool *found) {
  const uint32_t n = e.prop_count < kSceneMaxProps ? e.prop_count : kSceneMaxProps;
  for (uint32_t k = 0; k < n; k++) {
    const int c = std::strcmp(e.props[k].name, name);
    if (c == 0) { *found = true; return k; }
    if (c > 0) { *found = false; return k; }
  }
  *found = false;
  return n;
}
} // namespace

bool scene_prop_name_ok(const char *name) {
  if (!name) return false;
  size_t n = 0;
  for (; name[n]; n++) {
    const char ch = name[n];
    const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
    if (!ok || n + 1 >= kScenePropNameLen) return false; // n+1 karakter NUL'a yer birakmali
  }
  return n > 0;
}

const SceneProp *scene_prop_find(const SceneEntity &e, const char *name) {
  if (!name) return nullptr;
  bool found = false;
  const uint32_t k = prop_lower_bound(e, name, &found);
  return found ? &e.props[k] : nullptr;
}

bool scene_prop_equal(const SceneProp &a, const SceneProp &b) {
  if (a.type != b.type || std::strcmp(a.name, b.name) != 0) return false;
  const uint32_t n = prop_arity(a.type);
  for (uint32_t i = 0; i < n; i++)
    if (!feq(a.v[i], b.v[i])) return false;
  return true;
}

bool scene_prop_set(SceneEntity &e, const char *name, uint32_t type, const float v[3]) {
  const uint32_t arity = prop_arity(type);
  if (!scene_prop_name_ok(name) || arity == 0 || !v) return false;
  // Kanonik deger: yazicinin bit-tam geri okuyabilecegi bicim. Reddedilen
  // hicbir deger diziye GIRMEZ (dosyaya yazilip geri okunamayan bir sahne
  // uretmek yerine burada durur).
  SceneProp p{};
  std::memcpy(p.name, name, std::strlen(name)); // ad_ok: < kScenePropNameLen, kuyruk {} ile sifir
  p.type = type;
  for (uint32_t i = 0; i < arity; i++) {
    if (!std::isfinite(v[i])) return false;
    p.v[i] = v[i];
  }
  if (type == kScenePropTam) {
    if (std::fabs(p.v[0]) > kScenePropTamMax || p.v[0] != std::trunc(p.v[0])) return false;
    p.v[0] = (float)(int32_t)p.v[0]; // -0 -> 0: yazici "0" yazar, geri okunan +0
  } else if (type == kScenePropBayrak) {
    p.v[0] = p.v[0] != 0.0f ? 1.0f : 0.0f;
  }
  bool found = false;
  const uint32_t k = prop_lower_bound(e, name, &found);
  if (found) { e.props[k] = p; return true; }
  if (e.prop_count >= kSceneMaxProps) return false; // dolu: SESSIZCE dusurme yok, cagiran sayar
  for (uint32_t j = e.prop_count; j > k; j--) e.props[j] = e.props[j - 1];
  e.props[k] = p;
  e.prop_count++;
  return true;
}

bool scene_prop_remove(SceneEntity &e, const char *name) {
  if (!name) return false;
  bool found = false;
  const uint32_t k = prop_lower_bound(e, name, &found);
  if (!found) return false;
  for (uint32_t j = k + 1; j < e.prop_count; j++) e.props[j - 1] = e.props[j];
  e.prop_count--;
  e.props[e.prop_count] = SceneProp{}; // bosalan yuva sifir: bayt karsilastiran yollar kalinti gormesin
  return true;
}

bool scene_world_equal(const SceneWorld &a, const SceneWorld &b) {
  return veq(a.sun_dir, b.sun_dir) && veq(a.ambient, b.ambient) && feq(a.sun_diffuse, b.sun_diffuse) &&
         veq(a.shadow_center, b.shadow_center) && feq(a.shadow_radius, b.shadow_radius) && feq(a.shadow_depth, b.shadow_depth) &&
         veq(a.cam_target, b.cam_target) && feq(a.cam_yaw, b.cam_yaw) && feq(a.cam_pitch, b.cam_pitch) && feq(a.cam_radius, b.cam_radius) &&
         a.godrays_enabled == b.godrays_enabled && feq(a.godray_density, b.godray_density) && feq(a.godray_weight, b.godray_weight) &&
         feq(a.godray_decay, b.godray_decay) && feq(a.godray_exposure, b.godray_exposure) && feq(a.time_of_day, b.time_of_day) &&
         feq(a.sky_turbidity, b.sky_turbidity) &&
         a.fog_enabled == b.fog_enabled && a.fog_type == b.fog_type && feq(a.fog_density, b.fog_density) &&
         feq(a.fog_start, b.fog_start) && feq(a.fog_end, b.fog_end) && feq(a.fog_height_falloff, b.fog_height_falloff) &&
         feq(a.fog_base_height, b.fog_base_height) && veq(a.fog_color, b.fog_color) && feq(a.fog_scattering, b.fog_scattering);
}


void scene_desc_reset(SceneDesc &d) {
  // SceneDesc ozel yikicisiz, sabit/referans uyesiz bir toplam (aggregate):
  // eski nesnenin omru biter, ayni adreste varsayilan kurulan yenisi baslar;
  // eski isaretciler/referanslar yeni nesneyi gosterir. Ayirma yok (placement).
  ::new (static_cast<void *>(&d)) SceneDesc{};
}

int32_t SceneDesc::add_asset(const char *path) {
  for (uint32_t i = 0; i < asset_count; i++)
    if (std::strcmp(assets[i], path) == 0) return (int32_t)i;
  if (asset_count >= kSceneMaxAssets || std::strlen(path) >= kScenePathLen) return -1;
  std::strcpy(assets[asset_count], path);
  return (int32_t)asset_count++;
}
int32_t SceneDesc::add_texture(const char *path) {
  for (uint32_t i = 0; i < texture_count; i++)
    if (std::strcmp(textures[i], path) == 0) return (int32_t)i;
  if (texture_count >= kSceneMaxTextures || std::strlen(path) >= kScenePathLen) return -1;
  std::strcpy(textures[texture_count], path);
  return (int32_t)texture_count++;
}
int32_t SceneDesc::find_entity(const char *name) const {
  for (uint32_t i = 0; i < entity_count; i++)
    if (std::strcmp(entities[i].name, name) == 0) return (int32_t)i;
  return -1;
}
bool SceneDesc::insert_entity(uint32_t at, const SceneEntity &e) {
  if (entity_count >= kSceneMaxEntities || at > entity_count) return false;
  // Ortaya ekleme: mevcut ebeveyn indeksleri kayar. SONA ekleme HICBIR SEYI
  // kaydirmaz — ayristirma sirasinda henuz olusmamis varliga bakan ileri
  // referanslar (parent >= entity_count) bozulmasin diye (bkz. baslik).
  if (at < entity_count)
    for (uint32_t i = 0; i < entity_count; i++)
      if (entities[i].parent >= (int32_t)at) entities[i].parent++;
  for (uint32_t i = entity_count; i > at; i--) entities[i] = entities[i - 1];
  entities[at] = e; // e.parent cagirandan geldigi gibi: yeni indeks uzayinda
  entity_count++;
  return true;
}
bool SceneDesc::remove_entity(uint32_t at) {
  if (at >= entity_count) return false;
  // 1. Cocuklar buyukbabaya (alt agac sessizce yok olmasin).
  const int32_t gp = entities[at].parent;
  for (uint32_t i = 0; i < entity_count; i++)
    if (entities[i].parent == (int32_t)at) entities[i].parent = gp;
  // 2. Kaydirma. gp > at ise 1. adimda verilen deger de burada duzelir; bu
  //    yuzden iki adim AYRI ve bu sirada.
  for (uint32_t i = 0; i < entity_count; i++)
    if (entities[i].parent > (int32_t)at) entities[i].parent--;
  for (uint32_t i = at + 1; i < entity_count; i++) entities[i - 1] = entities[i];
  entity_count--;
  return true;
}

size_t scene_write(const SceneDesc &d, char *buf, size_t cap) {
  Out o{buf, cap};
  o.puts("tulpar-sahne "); o.num((float)kSceneVersion); o.ch('\n');
  o.puts("isik-yon "); o.vec(d.sun_dir); o.ch('\n');
  o.puts("isik-ortam "); o.vec(d.ambient); o.ch('\n');
  o.puts("isik-gunes "); o.num(d.sun_diffuse); o.ch('\n');
  o.puts("golge "); o.vec(d.shadow_center); o.ch(' '); o.num(d.shadow_radius); o.ch(' '); o.num(d.shadow_depth); o.ch('\n');
  o.puts("kamera "); o.vec(d.cam_target); o.ch(' '); o.num(d.cam_yaw); o.ch(' '); o.num(d.cam_pitch); o.ch(' '); o.num(d.cam_radius); o.ch('\n');
  // Huzme (godray) ve gun/atmosfer: AYRISTIRICIDA dali vardi, yazicida YOKTU.
  // Editorde acilan godray kaydedilip geri okundugunda kapali geliyordu ve
  // scene_world_equal bu alanlari karsilastirdigi icin "kirli" bayragi hic
  // temizlenmiyordu. Varsayilandan farkliysa yazilir: mevcut .sahne metinleri
  // (ornegin tests/assets/editor.sahne) bayt bayt ayni kalir.
  {
    const SceneWorld kWd{};
    if (d.godrays_enabled != kWd.godrays_enabled || d.godray_density != kWd.godray_density ||
        d.godray_weight != kWd.godray_weight || d.godray_decay != kWd.godray_decay ||
        d.godray_exposure != kWd.godray_exposure) {
      o.puts("huzme "); o.puts(d.godrays_enabled ? "acik " : "kapali ");
      o.num(d.godray_density); o.ch(' '); o.num(d.godray_weight); o.ch(' ');
      o.num(d.godray_decay); o.ch(' '); o.num(d.godray_exposure); o.ch('\n');
    }
    if (d.time_of_day != kWd.time_of_day || d.sky_turbidity != kWd.sky_turbidity) {
      o.puts("zaman "); o.num(d.time_of_day); o.ch(' '); o.num(d.sky_turbidity); o.ch('\n');
    }
    if (d.fog_enabled != kWd.fog_enabled || d.fog_type != kWd.fog_type || d.fog_density != kWd.fog_density ||
        d.fog_start != kWd.fog_start || d.fog_end != kWd.fog_end || d.fog_height_falloff != kWd.fog_height_falloff ||
        d.fog_base_height != kWd.fog_base_height || d.fog_color.x != kWd.fog_color.x || d.fog_color.y != kWd.fog_color.y ||
        d.fog_color.z != kWd.fog_color.z || d.fog_scattering != kWd.fog_scattering) {
      o.puts("sis "); o.puts(d.fog_enabled ? "acik " : "kapali ");
      o.num((float)d.fog_type); o.ch(' '); o.num(d.fog_density); o.ch(' ');
      o.num(d.fog_start); o.ch(' '); o.num(d.fog_end); o.ch(' ');
      o.num(d.fog_height_falloff); o.ch(' '); o.num(d.fog_base_height); o.ch(' ');
      o.vec(d.fog_color); o.ch(' '); o.num(d.fog_scattering); o.ch('\n');
    }
  }
  for (uint32_t i = 0; i < d.asset_count; i++) { o.puts("kaynak "); o.str(d.assets[i]); o.ch('\n'); }
  for (uint32_t i = 0; i < d.texture_count; i++) { o.puts("doku "); o.str(d.textures[i]); o.ch('\n'); } // H4
  for (uint32_t i = 0; i < d.entity_count; i++) write_entity(o, d.entities[i]);
  o.finish();
  return o.len;
}

bool scene_parse(const char *text, size_t len, SceneDesc *out, SceneError *err) {
  scene_desc_reset(*out); // yigina gecici kurmadan (scene.hpp)
  Parser p{err};
  bool in_entity = false, header = false;
  SceneEntity cur{};
  // IKI AYRI maske (tek bir `seen` degil): bilesen bitleri ve bilesen OLMAYAN
  // satirlarin "gordum" bitleri. Tek maskede tutuldugunda kKonum (1<<8) ile
  // kSceneParticle AYNI bit olmustu — bir `konum` satiri varliga partikul
  // bileseni takiyordu. Ayirmak o sinifi kokten kapatir: `seen_comp` yalniz
  // gercek bilesenleri tasir ve dogrudan `components`a gider.
  uint32_t seen_comp = 0; // varligin bilesen bitleri (kScene*)
  uint32_t seen_keys = 0; // bilesen olmayan satirlar (yineleme yasak)
  enum : uint32_t {
    kKonum = 1u << 0, kDonus = 1u << 1, kOlcek = 1u << 2, kEbeveyn = 1u << 3,
    kBayrak = 1u << 4, kIlkel = 1u << 5, kMalzeme = 1u << 6, kMalzemeDoku = 1u << 7, kRenk = 1u << 8
  };
  // Ebeveyn satirlari: ILERI referans serbest oldugu icin gecerlilik ancak
  // dosya bitince olculebilir; hata yine de DOGRU satiri gostersin diye her
  // varligin "ebeveyn" satiri saklanir (0 = satir yok).
  static_assert(kSceneMaxEntities <= 4096, "parent_line yigin uzerinde");
  uint32_t parent_line[kSceneMaxEntities] = {0};
  uint32_t cur_parent_line = 0;
  size_t i = 0;
  while (i <= len) {
    size_t j = i;
    while (j < len && text[j] != '\n') j++;
    p.line++;
    Tok t[kMaxTok];
    bool bad = false;
    size_t n = split(text + i, j - i, t, &bad);
    i = j + 1;
    if (bad) return p.fail("tirnak kapanmadi ya da fazla jeton");
    if (n == 0) { if (j >= len) break; continue; }
    if (!header) {
      if (n != 2 || !tok_is(t[0], "tulpar-sahne")) return p.fail("baslik 'tulpar-sahne 1' bekleniyor");
      uint32_t v = 0;
      if (!p.uint(t[1], &v)) return false;
      if (v != kSceneVersion) return p.fail("desteklenmeyen sahne surumu");
      header = true;
      continue;
    }
    if (in_entity) {
      if (tok_is(t[0], "son")) {
        if (n != 1) return p.fail("'son' tek basina olmali");
        // `renk` yalniz modelsiz yuzeyde: model rengini `model` satiri tasir, iki kaynak birbirini sessizce ezmesin.
        if ((seen_keys & kRenk) && ((seen_comp & kSceneModel) || !(seen_comp & (kSceneTerrain | kSceneVoxel | kSceneWater | kScenePoly))))
          return p.fail("renk satiri yalniz modelsiz arazi/voksel/su/cokgende (model rengi model satirinda)");
        const uint32_t at = out->entity_count;
        if (!out->insert_entity(at, cur)) return p.fail("cok fazla varlik");
        parent_line[at] = cur_parent_line;
        in_entity = false;
        continue;
      }
      if (tok_is(t[0], "konum")) {
        if (n != 4 || (seen_keys & kKonum)) return p.fail("konum x y z (bir kez)");
        seen_keys |= kKonum;
        if (!p.vec(t + 1, &cur.pos)) return false;
      } else if (tok_is(t[0], "donus")) {
        if (n != 4 || (seen_keys & kDonus)) return p.fail("donus x y z (bir kez)");
        seen_keys |= kDonus;
        if (!p.vec(t + 1, &cur.rot_deg)) return false;
      } else if (tok_is(t[0], "olcek")) {
        if (n != 4 || (seen_keys & kOlcek)) return p.fail("olcek x y z (bir kez)");
        seen_keys |= kOlcek;
        if (!p.vec(t + 1, &cur.scale)) return false;
      } else if (tok_is(t[0], "ebeveyn")) {
        if (n != 2 || (seen_keys & kEbeveyn)) return p.fail("ebeveyn <indeks> (bir kez)");
        seen_keys |= kEbeveyn;
        uint32_t pi = 0;
        if (!p.uint(t[1], &pi)) return false;
        if (pi >= kSceneMaxEntities) return p.fail("ebeveyn indeksi sinir disi");
        cur.parent = (int32_t)pi;
        cur_parent_line = p.line; // gecerlilik dosya bitince olculur
      } else if (tok_is(t[0], "bayrak")) {
        if (n != 2 || (seen_keys & kBayrak)) return p.fail("bayrak <maske> (bir kez)");
        seen_keys |= kBayrak;
        uint32_t fl = 0;
        if (!p.uint(t[1], &fl)) return false;
        if (fl & ~(uint32_t)(kSceneHidden | kSceneLocked)) return p.fail("bilinmeyen bayrak biti");
        cur.flags = fl;
      } else if (tok_is(t[0], "model")) {
        if (seen_comp & kSceneModel) return p.fail("model (bir kez)");
        // Ikinci jeton AYIRICI olabilir: `kaynak` (glTF kaynak indeksi, yazicinin
        // kanonik bicimi) ya da `ilkel` (prosedurel yuva). Ayirici YOKSA satir
        // eski bicimdedir (`model 0 1 1 1`) ve kaynak indeksi olarak okunur —
        // boylece bu tarihten once yazilmis her .sahne dosyasi acilmaya
        // devam eder.
        size_t num_start = 1;
        bool is_prim = false;
        if (n >= 2 && tok_is(t[1], "ilkel")) { is_prim = true; num_start = 2; }
        else if (n >= 2 && tok_is(t[1], "kaynak")) { num_start = 2; }
        if (n != num_start + 4) return p.fail("model [kaynak|ilkel] <indeks> r g b (bir kez)");
        int32_t a = 0;
        // -1 serbest: varlik bir glTF kaynagina DEGIL, `ilkel` satirindaki
        // prosedurel mesh'e baglidir (SceneRuntime ilkeli kaynaga tercih eder).
        if (!p.sint(t[num_start], &a)) return false;
        if (is_prim) {
          if (a < 0) return p.fail("model ilkel yuvasi negatif olamaz");
          cur.primitive = a;
          seen_keys |= kIlkel; // ayri bir `ilkel` satiri ARTIK gelemez (ikisi ayni alan)
        } else {
          if (a < -1 || (a >= 0 && (uint32_t)a >= out->asset_count))
            return p.fail("model kaynak indeksi tanimsiz (kaynak satiri once gelmeli)");
          cur.asset = a;
        }
        if (!p.vec(t + num_start + 1, &cur.tint)) return false;
        seen_comp |= kSceneModel;
      } else if (tok_is(t[0], "ilkel")) {
        if (n != 2 || (seen_keys & kIlkel)) return p.fail("ilkel <yuva> (bir kez)");
        seen_keys |= kIlkel;
        if (!p.sint(t[1], &cur.primitive)) return false;
        if (cur.primitive < -1) return p.fail("ilkel yuvasi negatif olamaz (-1 = yok)");
      } else if (tok_is(t[0], "malzeme") || tok_is(t[0], "pbr")) {
        // `pbr`: ayni satirin eski/diger adi. Yazici `malzeme` uretir; okuma
        // tarafi ikisini de kabul eder ki iki dalda yazilmis dosyalar da
        // acilsin (jeton sayisi ve alan sirasi AYNI).
        if (n != 8 || (seen_keys & kMalzeme)) return p.fail("malzeme metalik puruz yansitma er eg eb siddet (bir kez)");
        seen_keys |= kMalzeme;
        if (!p.num(t[1], &cur.metallic) || !p.num(t[2], &cur.roughness) || !p.num(t[3], &cur.reflectance) ||
            !p.vec(t + 4, &cur.emissive) || !p.num(t[7], &cur.emissive_strength))
          return false;
      } else if (tok_is(t[0], "renk")) {
        if (n != 4 || (seen_keys & kRenk)) return p.fail("renk r g b (bir kez)");
        seen_keys |= kRenk;
        if (!p.vec(t + 1, &cur.tint)) return false;
      } else if (tok_is(t[0], "malzeme_doku")) {
        if (n != 7 || (seen_keys & kMalzemeDoku)) return p.fail("malzeme_doku renk normal orm isima normal_olcek ao (bir kez)");
        seen_keys |= kMalzemeDoku;
        for (uint32_t k = 0; k < kMatTexSlots; k++) {
          if (!p.sint(t[1 + k], &cur.mat_tex[k])) return false;
          if (cur.mat_tex[k] < -1 || (cur.mat_tex[k] >= 0 && (uint32_t)cur.mat_tex[k] >= out->texture_count))
            return p.fail("malzeme_doku indeksi tanimsiz (doku satiri once gelmeli)");
        }
        if (!p.num(t[5], &cur.mat_normal_scale) || !p.num(t[6], &cur.mat_occlusion)) return false;
        // Blob dogrulamasiyla AYNI aralik (scene_blob_open): metinde kabul edilen deger derlenince reddedilmesin.
        if (!(cur.mat_normal_scale >= -16.0f && cur.mat_normal_scale <= 16.0f) || !(cur.mat_occlusion >= 0.0f && cur.mat_occlusion <= 1.0f))
          return p.fail("malzeme_doku normal_olcek -16..16, ao 0..1");
      } else if (tok_is(t[0], "karakter")) {
        if (n != 5 || (seen_comp & kSceneCharacter)) return p.fail("karakter yaricap yukseklik kutle egim (bir kez)");
        if (!p.num(t[1], &cur.char_radius) || !p.num(t[2], &cur.char_height) || !p.num(t[3], &cur.char_mass) ||
            !p.num(t[4], &cur.char_max_slope))
          return false;
        seen_comp |= kSceneCharacter;
      } else if (tok_is(t[0], "partikul")) {
        if (seen_comp & kSceneParticle) return p.fail("partikul (bir kez)");
        // 12 jeton = yazicinin kanonik TEK satiri. 2 jeton = ayni bilesenin
        // cok satirli yazimi (`partikul hiz` + omur/boyut/hiz/dagilim); okuma
        // tarafi ikisini de alir, yazan taraf hep tek satir uretir.
        if (n != 12 && n != 2) return p.fail("partikul hiz [omur_min omur_max boy_bas boy_son vx vy vz jx jy jz]");
        if (!p.num(t[1], &cur.particle_spawn_rate)) return false;
        if (n == 12 &&
            (!p.num(t[2], &cur.particle_lifetime_min) || !p.num(t[3], &cur.particle_lifetime_max) ||
             !p.num(t[4], &cur.particle_size_start) || !p.num(t[5], &cur.particle_size_end) ||
             !p.vec(t + 6, &cur.particle_velocity) || !p.vec(t + 9, &cur.particle_jitter)))
          return false;
        seen_comp |= kSceneParticle;
      } else if ((seen_comp & kSceneParticle) && tok_is(t[0], "partikul_renk")) {
        if (n != 7) return p.fail("partikul_renk br bg bb sr sg sb");
        if (!p.vec(t + 1, &cur.particle_color_start) || !p.vec(t + 4, &cur.particle_color_end)) return false;
      } else if ((seen_comp & kSceneParticle) && tok_is(t[0], "partikul_fizik")) {
        if (n != 3) return p.fail("partikul_fizik yercekimi billboard");
        if (!p.num(t[1], &cur.particle_gravity) || !p.uint(t[2], &cur.particle_billboard_type)) return false;
      } else if ((seen_comp & kSceneParticle) && tok_is(t[0], "partikul_teps")) {
        if (n != 8) return p.fail("partikul_teps curl_str curl_freq drag coll bounce sub ribbon");
        float coll = 0.0f, sub = 0.0f, rib = 0.0f;
        if (!p.num(t[1], &cur.particle_curl_strength) || !p.num(t[2], &cur.particle_curl_freq) ||
            !p.num(t[3], &cur.particle_drag) || !p.num(t[4], &coll) ||
            !p.num(t[5], &cur.particle_bounce) || !p.num(t[6], &sub) ||
            !p.num(t[7], &rib))
          return false;
        cur.particle_collision = (coll > 0.5f);
        cur.particle_sub_on_death = (uint32_t)sub;
        cur.particle_ribbon = (rib > 0.5f);
      } else if ((seen_comp & kSceneParticle) && tok_is(t[0], "omur")) {
        // --- Cok satirli partikul yaziminin devam satirlari. YAZICI bunlari
        // URETMEZ (tek satir yazar); yalniz okunurlar ki o bicimde yazilmis
        // dosyalar alan kaybetmeden acilsin.
        if (n != 3) return p.fail("omur min max");
        if (!p.num(t[1], &cur.particle_lifetime_min) || !p.num(t[2], &cur.particle_lifetime_max)) return false;
      } else if ((seen_comp & kSceneParticle) && tok_is(t[0], "boyut")) {
        if (n != 3) return p.fail("boyut baslangic bitis");
        if (!p.num(t[1], &cur.particle_size_start) || !p.num(t[2], &cur.particle_size_end)) return false;
      } else if ((seen_comp & kSceneParticle) && tok_is(t[0], "hiz")) {
        if (n != 4) return p.fail("hiz x y z");
        if (!p.vec(t + 1, &cur.particle_velocity)) return false;
      } else if ((seen_comp & kSceneParticle) && tok_is(t[0], "dagilim")) {
        if (n != 4) return p.fail("dagilim x y z");
        if (!p.vec(t + 1, &cur.particle_jitter)) return false;
      } else if (tok_is(t[0], "arazi")) {
        if (n != 8 || (seen_comp & kSceneTerrain)) return p.fail("arazi en boy hucre genlik frekans oktav tohum (bir kez)");
        if (!p.num(t[1], &cur.terrain_width) || !p.num(t[2], &cur.terrain_height) || !p.num(t[3], &cur.terrain_cell) ||
            !p.num(t[4], &cur.terrain_amp) || !p.num(t[5], &cur.terrain_freq) || !p.sint(t[6], &cur.terrain_octaves) ||
            !p.uint(t[7], &cur.terrain_seed))
          return false;
        seen_comp |= kSceneTerrain;
      } else if (tok_is(t[0], "arazi_yontma")) {
        // `arazi` satirindan SONRA: yontma arazinin bir parcasi, tek basina anlamsiz.
        if (n != 2 || !(seen_comp & kSceneTerrain) || cur.terrain_sculpt >= 0) return p.fail("arazi_yontma kayit (arazi satirindan sonra, bir kez)");
        if (!p.sint(t[1], &cur.terrain_sculpt)) return false;
        if (cur.terrain_sculpt < 0 || cur.terrain_sculpt >= (int32_t)kSceneMaxTerrainSculpts) return p.fail("arazi_yontma kayit indeksi sinir disi");
      } else if (tok_is(t[0], "voksel")) {
        if (n != 5 || (seen_comp & kSceneVoxel)) return p.fail("voksel nx ny nz hucre (bir kez)");
        if (!p.uint(t[1], &cur.voxel_size_x) || !p.uint(t[2], &cur.voxel_size_y) || !p.uint(t[3], &cur.voxel_size_z) ||
            !p.num(t[4], &cur.voxel_cell))
          return false;
        seen_comp |= kSceneVoxel;
      } else if (tok_is(t[0], "cokgen")) {
        if (n < 3 || (seen_comp & kScenePoly)) return p.fail("cokgen yukseklik n x z x z ... (bir kez)");
        uint32_t pn = 0;
        if (!p.num(t[1], &cur.poly_h) || !p.uint(t[2], &pn)) return false;
        if (pn < 3 || pn > kScenePolyMaxPoints) return p.fail("cokgen nokta sayisi 3..32 olmali");
        if (n != 3 + 2 * (size_t)pn) return p.fail("cokgen: nokta sayisi ile x z cift sayisi uyusmuyor");
        if (!(cur.poly_h >= 0.0f) || cur.poly_h > 10000.0f) return p.fail("cokgen yuksekligi 0..10000 olmali");
        for (uint32_t i = 0; i < pn; i++)
          if (!p.num(t[3 + 2 * i], &cur.poly_pts[2 * i]) || !p.num(t[4 + 2 * i], &cur.poly_pts[2 * i + 1])) return false;
        if (!(poly_area(cur.poly_pts, pn) > 1e-9f)) return p.fail("cokgen alani sifir (ya da gecersiz nokta)");
        cur.poly_n = pn;
        seen_comp |= kScenePoly;
      } else if (tok_is(t[0], "cokgen_yukseklik")) {   // P2 duzenleme: nokta basina ust yukseklik farki (cokgen satirindan SONRA)
        uint32_t pn = 0;
        if (!(seen_comp & kScenePoly) || n < 2 || !p.uint(t[1], &pn) || pn != cur.poly_n || n != 2 + (size_t)pn)
          return p.fail("cokgen_yukseklik n dy... (cokgen satirindan sonra, n = cokgen nokta sayisi)");
        for (uint32_t i = 0; i < pn; i++) if (!p.num(t[2 + i], &cur.poly_dy[i])) return false;
        for (uint32_t i = 0; i < pn; i++)
          if (!std::isfinite(cur.poly_dy[i]) || std::fabs(cur.poly_dy[i]) > 10000.0f || (cur.poly_h > 0.0f && cur.poly_h + cur.poly_dy[i] < 0.0f))
            return p.fail("cokgen_yukseklik: ust tabanin altina iniyor ya da gecersiz");
      } else if (tok_is(t[0], "cokgen_delik")) {        // P2 duzenleme: delik (boolean fark); satir basina bir delik, en cok 4, toplam 16 nokta
        uint32_t hn = 0, r = 0;
        while (r < 4 && cur.poly_hole_cnt[r]) r++;
        if (!(seen_comp & kScenePoly) || n < 2 || !p.uint(t[1], &hn) || hn < 3 || r >= 4 || cur.poly_hole_n + hn > 16 || n != 2 + 2 * (size_t)hn)
          return p.fail("cokgen_delik n x z ... (cokgen satirindan sonra; en cok 4 delik, toplam 16 nokta)");
        for (uint32_t i = 0; i < 2 * hn; i++) if (!p.num(t[2 + i], &cur.poly_hole[2 * cur.poly_hole_n + i])) return false;
        cur.poly_hole_n += hn;
        cur.poly_hole_cnt[r] = (uint8_t)hn;
        if (!(poly_shape_area(scene_poly_shape(cur)) > 1e-9f)) return p.fail("cokgen_delik: delik cokgenin icinde degil, kesisiyor ya da alani sifir");
      } else if (tok_is(t[0], "cokgen_uv")) {
        if (!(seen_comp & kScenePoly) || n != 3 || !p.num(t[1], &cur.poly_uv_scale) || !p.num(t[2], &cur.poly_uv_rot))
          return p.fail("cokgen_uv olcek aci (cokgen satirindan sonra)");
        if (!(cur.poly_uv_scale > 0.0f) || cur.poly_uv_scale > 10000.0f || !std::isfinite(cur.poly_uv_rot)) return p.fail("cokgen_uv: olcek 0..10000, aci sonlu olmali");
      } else if (tok_is(t[0], "su")) {
        if (n != 7 || (seen_comp & kSceneWater)) return p.fail("su dalga_boyu genlik sivrilik hiz dx dy (bir kez)");
        if (!p.num(t[1], &cur.wave_length) || !p.num(t[2], &cur.wave_amplitude) || !p.num(t[3], &cur.wave_steepness) ||
            !p.num(t[4], &cur.wave_speed) || !p.vec2(t + 5, &cur.wave_direction))
          return false;
        seen_comp |= kSceneWater;
      } else if (tok_is(t[0], "ruzgar")) {
        if (n != 7 || (seen_comp & kSceneWind)) return p.fail("ruzgar dx dy siddet dalgalanma frekans tohum (bir kez)");
        if (!p.vec2(t + 1, &cur.wind_direction) || !p.num(t[3], &cur.wind_strength) || !p.num(t[4], &cur.wind_gustiness) ||
            !p.num(t[5], &cur.wind_gust_freq) || !p.uint(t[6], &cur.wind_seed))
          return false;
        seen_comp |= kSceneWind;
      } else if (tok_is(t[0], "ajan")) {
        if (n != 6 || (seen_comp & kSceneNavAgent)) return p.fail("ajan hx hy hz hiz donus_hizi (bir kez)");
        if (!p.vec(t + 1, &cur.ai_target) || !p.num(t[4], &cur.ai_speed) || !p.num(t[5], &cur.ai_turn_speed)) return false;
        seen_comp |= kSceneNavAgent;
      } else if (tok_is(t[0], "eklem")) {
        if (n != 8 || (seen_comp & kSceneJoint)) return p.fail("eklem hedef ax ay az alt ust motor (bir kez)");
        if (!p.sint(t[1], &cur.joint_target) || !p.vec(t + 2, &cur.joint_axis) || !p.num(t[5], &cur.joint_limit_min) ||
            !p.num(t[6], &cur.joint_limit_max) || !p.num(t[7], &cur.joint_motor_speed))
          return false;
        // Hedef indeksi ILERI referans olabilir (varlik henuz olusmadi), o
        // yuzden burada yalniz kaba sinir denetlenir; -1 = eklem serbest ucu.
        if (cur.joint_target < -1 || cur.joint_target >= (int32_t)kSceneMaxEntities)
          return p.fail("eklem hedef indeksi sinir disi");
        seen_comp |= kSceneJoint;
      } else if (tok_is(t[0], "gokyuzu")) {
        // n==2: yazicinin bicimi (tirnakli HDRI yolu). n==1: alan eklenmeden
        // once yazilmis dosyalar — bilesen takilir, yol bos kalir.
        if (n > 2 || (seen_comp & kSceneSkybox)) return p.fail("gokyuzu [\"dosya\"] (bir kez)");
        if (n == 2 && !p.str(t[1], cur.skybox_asset, sizeof cur.skybox_asset)) return false;
        seen_comp |= kSceneSkybox;
      } else if (tok_is(t[0], "yansima") || tok_is(t[0], "sonda")) {
        // `sonda`: ayni satirin diger adi (yalniz okunur; yazici `yansima` uretir).
        if (n != 3 || (seen_comp & kSceneRefProbe)) return p.fail("yansima yaricap siddet (bir kez)");
        if (!p.num(t[1], &cur.ref_probe_radius) || !p.num(t[2], &cur.ref_probe_intensity)) return false;
        seen_comp |= kSceneRefProbe;
      } else if (tok_is(t[0], "yanki")) {
        if (n != 3 || (seen_comp & kSceneReverb)) return p.fail("yanki sonumlenme oda_boyu (bir kez)");
        if (!p.num(t[1], &cur.reverb_decay) || !p.num(t[2], &cur.reverb_room_size)) return false;
        seen_comp |= kSceneReverb;
      } else if (tok_is(t[0], "can")) {
        if (n != 3 || (seen_comp & kSceneHealth)) return p.fail("can mevcut maks (bir kez)");
        if (!p.num(t[1], &cur.health_current) || !p.num(t[2], &cur.health_max)) return false;
        seen_comp |= kSceneHealth;
      } else if (tok_is(t[0], "yetenek")) {
        if (n != 5 || (seen_comp & kSceneAbility)) return p.fail("yetenek id hasar menzil bekleme (bir kez)");
        if (!p.uint(t[1], &cur.ability_id) || !p.num(t[2], &cur.ability_damage) || !p.num(t[3], &cur.ability_range) || !p.num(t[4], &cur.ability_cooldown)) return false;
        seen_comp |= kSceneAbility;
      } else if (tok_is(t[0], "envanter")) {
        if (n != 1 || (seen_comp & kSceneInventory)) return p.fail("envanter (bir kez)");
        seen_comp |= kSceneInventory;
      } else if (tok_is(t[0], "animasyon")) {
        if (n < 4 || n > 5 || (seen_comp & kSceneAnim)) return p.fail("animasyon klip faz hiz [dongu|tek] (bir kez)");
        if (!p.uint(t[1], &cur.clip) || !p.num(t[2], &cur.phase) || !p.num(t[3], &cur.speed)) return false;
        cur.anim_mode = 0;
        if (n == 5) {
          if (tok_is(t[4], "dongu")) cur.anim_mode = (uint8_t)kAnimLoop;
          else if (tok_is(t[4], "tek")) cur.anim_mode = (uint8_t)kAnimOnce;
          else return p.fail("animasyon kipi: dongu | tek (yazilmazsa ileri-geri)");
        }
        seen_comp |= kSceneAnim;
      } else if (tok_is(t[0], "animator")) {
        // A8: `animasyon` satirinin ARDINDAN (yazici sirasi); animasyonsuz varlikta anlamsiz -> hata (sessiz yok sayma degil).
        if (n != 2 || !(seen_comp & kSceneAnim) || cur.anim_ctrl[0]) return p.fail("animator \"dosya\" (animasyon satirindan sonra, bir kez)");
        if (!p.str(t[1], cur.anim_ctrl, sizeof cur.anim_ctrl)) return false;
      } else if (tok_is(t[0], "isik")) {
        // n==6: eski dosya (turu yok, varsayilan Nokta -- geriye donuk okunur).
        // n>=7: 7. token tur anahtar sozcugu ("nokta"/"yonlu"/"spot"/"alan"/"tup"/"disk").
        if (n < 6 || (seen_comp & kSceneLight)) return p.fail("isik r g b siddet yaricap [nokta|yonlu|spot|alan|tup|disk] (bir kez)");
        if (!p.vec(t + 1, &cur.light_color) || !p.num(t[4], &cur.light_intensity) || !p.num(t[5], &cur.light_radius)) return false;
        cur.light_type = SceneLightType::Point;
        if (n >= 7) {
          if (tok_is(t[6], "yonlu")) cur.light_type = SceneLightType::Directional;
          else if (tok_is(t[6], "nokta")) cur.light_type = SceneLightType::Point;
          else if (tok_is(t[6], "spot")) cur.light_type = SceneLightType::Spot;
          else if (tok_is(t[6], "alan")) cur.light_type = SceneLightType::Rect;
          else if (tok_is(t[6], "tup")) cur.light_type = SceneLightType::Capsule;
          else if (tok_is(t[6], "disk")) cur.light_type = SceneLightType::Disk;
          else return p.fail("isik turu nokta|yonlu|spot|alan|tup|disk olmali");
        }
        seen_comp |= kSceneLight;
      } else if (tok_is(t[0], "spot_koni")) {
        if (n != 3) return p.fail("spot_koni ic dis");
        if (!p.num(t[1], &cur.light_spot_inner) || !p.num(t[2], &cur.light_spot_outer)) return false;
      } else if (tok_is(t[0], "isik_boyut")) {
        if (n != 3) return p.fail("isik_boyut genislik yukseklik");
        if (!p.num(t[1], &cur.light_width) || !p.num(t[2], &cur.light_height)) return false;
      } else if (tok_is(t[0], "isik_golge")) {
        if (n != 2) return p.fail("isik_golge acik|kapali");
        cur.light_cast_shadow = !(tok_is(t[1], "kapali") || tok_is(t[1], "0"));
      } else if (tok_is(t[0], "isik_huzmesi")) {
        if (n < 2) return p.fail("isik_huzmesi acik|kapali [siddet]");
        cur.light_godray = tok_is(t[1], "acik") || tok_is(t[1], "etkin") || tok_is(t[1], "1");
        if (n >= 3) {
          if (!p.num(t[2], &cur.light_godray_intensity)) return false;
        }
      } else if (tok_is(t[0], "govde")) {
        if (seen_comp & kSceneBody) return p.fail("govde bir kez");
        const Tok *last = nullptr;
        if (n >= 2 && tok_is(t[1], "kutu")) {
          if (n != 6) return p.fail("govde kutu hx hy hz dinamik|sabit");
          cur.shape = SceneShape::Box;
          if (!p.vec(t + 2, &cur.half)) return false;
          last = &t[5];
        } else if (n >= 2 && tok_is(t[1], "kure")) {
          if (n != 4) return p.fail("govde kure yaricap dinamik|sabit");
          cur.shape = SceneShape::Sphere;
          if (!p.num(t[2], &cur.radius)) return false;
          last = &t[3];
        } else return p.fail("govde kutu|kure ...");
        if (tok_is(*last, "dinamik")) cur.dynamic = true;
        else if (tok_is(*last, "sabit")) cur.dynamic = false;
        else return p.fail("govde sonu dinamik|sabit");
        seen_comp |= kSceneBody;
      } else if (tok_is(t[0], "tetik")) {
        // Yazici `tetik`i govde satirinin HEMEN ardina yazar; once govde gelmeli.
        if (n != 1) return p.fail("tetik (arguman almaz)");
        if (!(seen_comp & kSceneBody)) return p.fail("tetik: once govde satiri");
        if (cur.dynamic) return p.fail("tetik govde dinamik olamaz (sabit yazin)");
        if (cur.body_sensor) return p.fail("tetik bir kez");
        cur.body_sensor = true;
      } else if (tok_is(t[0], "kamera")) {
        if (n != 4 || (seen_comp & kSceneCamera)) return p.fail("kamera fov yakin uzak (bir kez)");
        if (!p.num(t[1], &cur.cam_fov) || !p.num(t[2], &cur.cam_near) || !p.num(t[3], &cur.cam_far)) return false;
        // Blob v10 bu kurali OKURKEN de denetler (scene_blob_open); burada yakalanmazsa .sahne acilir ama
        // derlenmis oyun sahneyi hic yukleyemezdi — hata dogru yerde, satir numarasiyla.
        if (!(cur.cam_fov > 0.0f && cur.cam_fov < 180.0f) || !(cur.cam_near > 0.0f) || !(cur.cam_far > cur.cam_near))
          return p.fail("kamera: 0 < fov < 180 ve 0 < yakin < uzak olmali");
        seen_comp |= kSceneCamera;
      } else if (tok_is(t[0], "ses")) {
        if (n < 4 || (seen_comp & kSceneAudio)) return p.fail("ses \"klip\" ses_duzeyi perde [dongu|tek] [uzamsal|2b] (bir kez)");
        if (!p.str(t[1], cur.audio_clip, sizeof cur.audio_clip) || !p.num(t[2], &cur.audio_volume) || !p.num(t[3], &cur.audio_pitch)) return false;
        // Perde S1'den beri oyunda calar: aralik disi deger burada satir numarasiyla durur (derlenmis blob'da
        // scene_blob_open reddederdi — oyun sahneyi hic yukleyemezdi).
        if (!(cur.audio_pitch >= kSceneAudioPitchMin) || !(cur.audio_pitch <= kSceneAudioPitchMax))
          return p.fail("ses perdesi 0.1..4 olmali");
        if (n >= 5) cur.audio_loop = tok_is(t[4], "dongu");
        if (n >= 6) cur.audio_spatial = tok_is(t[5], "uzamsal");
        seen_comp |= kSceneAudio;
      } else if (tok_is(t[0], "betik")) {
        if (n < 2 || (seen_comp & kSceneScript)) return p.fail("betik \"dosya\" [etkin|kapali] (bir kez)");
        if (!p.str(t[1], cur.script_file, sizeof cur.script_file)) return false;
        if (n >= 3) cur.script_enabled = tok_is(t[2], "etkin");
        seen_comp |= kSceneScript;
      } else if (tok_is(t[0], "ozellik_sayi")) {
        if (n != 3) return p.fail("ozellik_sayi \"ad\" deger");
        // Nesne ozellikleri (E3): ayni anahtar YINELENEBILIR (her satir bir
        // ozellik); yinelenen AD, 17. ozellik ve gecersiz ad Parser::prop'ta
        // satir numarasiyla reddedilir. Tur basina sabit jeton sayisi (jeton
        // denetimi dal satirinin 3 satir icinde kalmali: scene_check oraya bakar).
        if (!p.prop(cur, t, kScenePropSayi)) return false;
      } else if (tok_is(t[0], "ozellik_tam")) {
        if (n != 3) return p.fail("ozellik_tam \"ad\" tamsayi");
        if (!p.prop(cur, t, kScenePropTam)) return false;
      } else if (tok_is(t[0], "ozellik_bayrak")) {
        if (n != 3) return p.fail("ozellik_bayrak \"ad\" evet|hayir");
        if (!p.prop(cur, t, kScenePropBayrak)) return false;
      } else if (tok_is(t[0], "ozellik_nokta")) {
        if (n != 5) return p.fail("ozellik_nokta \"ad\" x y z");
        if (!p.prop(cur, t, kScenePropNokta)) return false;
      } else return p.fail("varlik icinde bilinmeyen anahtar");
      cur.components = seen_comp & kSceneComponentMask;
      continue;
    }
    // ust duzey
    if (tok_is(t[0], "nesne")) {
      if (n != 2) return p.fail("nesne \"ad\"");
      cur = SceneEntity{};
      seen_comp = 0;
      seen_keys = 0;
      cur_parent_line = 0;
      if (!p.str(t[1], cur.name, sizeof cur.name)) return false;
      if (cur.name[0] == 0) return p.fail("varlik adi bos");
      in_entity = true;
    } else if (tok_is(t[0], "kaynak")) {
      if (n != 2) return p.fail("kaynak \"yol\"");
      char path[kScenePathLen];
      if (!p.str(t[1], path, sizeof path)) return false;
      if (path[0] == 0 || out->asset_count >= kSceneMaxAssets) return p.fail("kaynak bos ya da cok fazla kaynak");
      for (uint32_t k = 0; k < out->asset_count; k++)
        if (std::strcmp(out->assets[k], path) == 0) return p.fail("yinelenen kaynak");
      out->add_asset(path);
    } else if (tok_is(t[0], "doku")) { // H4: malzeme dokusu tablosu (kaynak gibi)
      if (n != 2) return p.fail("doku \"yol\"");
      char path[kScenePathLen];
      if (!p.str(t[1], path, sizeof path)) return false;
      if (path[0] == 0 || out->texture_count >= kSceneMaxTextures) return p.fail("doku bos ya da cok fazla doku");
      for (uint32_t k = 0; k < out->texture_count; k++)
        if (std::strcmp(out->textures[k], path) == 0) return p.fail("yinelenen doku");
      out->add_texture(path);
    } else if (tok_is(t[0], "isik-yon")) {
      if (n != 4 || !p.vec(t + 1, &out->sun_dir)) return n != 4 ? p.fail("isik-yon x y z") : false;
    } else if (tok_is(t[0], "isik-ortam")) {
      if (n != 4 || !p.vec(t + 1, &out->ambient)) return n != 4 ? p.fail("isik-ortam r g b") : false;
    } else if (tok_is(t[0], "isik-gunes")) {
      if (n != 2 || !p.num(t[1], &out->sun_diffuse)) return n != 2 ? p.fail("isik-gunes f") : false;
    } else if (tok_is(t[0], "golge")) {
      if (n != 6) return p.fail("golge cx cy cz yaricap derinlik");
      if (!p.vec(t + 1, &out->shadow_center) || !p.num(t[4], &out->shadow_radius) || !p.num(t[5], &out->shadow_depth)) return false;
    } else if (tok_is(t[0], "kamera")) {
      if (n != 7) return p.fail("kamera tx ty tz yaw pitch yaricap");
      if (!p.vec(t + 1, &out->cam_target) || !p.num(t[4], &out->cam_yaw) || !p.num(t[5], &out->cam_pitch) || !p.num(t[6], &out->cam_radius))
        return false;
    } else if (tok_is(t[0], "huzme")) {
      if (n != 6) return p.fail("huzme acik|kapali yogunluk agirlik sonum parlaklik");
      out->godrays_enabled = tok_is(t[1], "acik");
      if (!p.num(t[2], &out->godray_density) || !p.num(t[3], &out->godray_weight) ||
          !p.num(t[4], &out->godray_decay) || !p.num(t[5], &out->godray_exposure)) return false;
    } else if (tok_is(t[0], "zaman")) {
      if (n != 3) return p.fail("zaman saat bulaniklik");
      if (!p.num(t[1], &out->time_of_day) || !p.num(t[2], &out->sky_turbidity)) return false;
    } else if (tok_is(t[0], "sis")) {
      if (n != 12) return p.fail("sis acik|kapali tur yogunluk basla bitir yukseklik taban r g b sacilim");
      out->fog_enabled = tok_is(t[1], "acik");
      float ftype = 0;
      if (!p.num(t[2], &ftype) || !p.num(t[3], &out->fog_density) ||
          !p.num(t[4], &out->fog_start) || !p.num(t[5], &out->fog_end) ||
          !p.num(t[6], &out->fog_height_falloff) || !p.num(t[7], &out->fog_base_height) ||
          !p.vec(t + 8, &out->fog_color) || !p.num(t[11], &out->fog_scattering)) return false;
      out->fog_type = (uint32_t)ftype;
    } else if (tok_is(t[0], "son")) return p.fail("'son' varlik disinda");
    else return p.fail("bilinmeyen anahtar");
  }
  if (!header) return p.fail("bos dosya: baslik yok");
  if (in_entity) return p.fail("varlik 'son' ile kapanmadi");
  // Agac gecerliligi: SESSIZ degil. Bozuk bir ebeveyn zinciri kabul edilirse
  // dunya matrisi hesabi ya yanlis olur ya donguye girer; ikisi de burada
  // durur ve kullaniciya SATIR NUMARASIYLA soylenir.
  uint32_t bad = 0;
  if (!scene_tree_validate(*out, &bad)) {
    p.line = parent_line[bad] ? parent_line[bad] : 0;
    const int32_t pp = out->entities[bad].parent;
    char what[120];
    if (pp == (int32_t)bad) std::snprintf(what, sizeof what, "varlik kendi ebeveyni olamaz (\"%s\")", out->entities[bad].name);
    else if (pp < 0 || (uint32_t)pp >= out->entity_count)
      std::snprintf(what, sizeof what, "ebeveyn indeksi tanimsiz: %d (\"%s\")", pp, out->entities[bad].name);
    else
      std::snprintf(what, sizeof what, "ebeveyn dongusu ya da %u'dan derin zincir (\"%s\")", kSceneMaxDepth, out->entities[bad].name);
    return p.fail(what);
  }
  return true;
}

void scene_dir_of(const char *path, char *out, size_t cap) {
  const char *slash = std::strrchr(path, '/');
  if (!slash) { std::snprintf(out, cap, "."); return; }
  size_t n = (size_t)(slash - path);
  if (n == 0) n = 1; // "/x" -> "/"
  if (n >= cap) n = cap - 1;
  std::memcpy(out, path, n);
  out[n] = 0;
}

bool scene_load(Arena &scratch, const char *path, SceneDesc *out, SceneError *err) {
  FILE *f = std::fopen(path, "rb");
  if (!f) {
    if (err) { err->line = 0; std::snprintf(err->msg, sizeof err->msg, "dosya acilamadi: %s", path); }
    return false;
  }
  std::fseek(f, 0, SEEK_END);
  long sz = std::ftell(f);
  std::fseek(f, 0, SEEK_SET);
  if (sz < 0 || sz > (16 << 20)) { std::fclose(f); if (err) { err->line = 0; std::snprintf(err->msg, sizeof err->msg, "dosya boyutu gecersiz"); } return false; }
  char *buf = scratch.alloc_array<char>((size_t)sz + 1);
  if (!buf) { std::fclose(f); if (err) { err->line = 0; std::snprintf(err->msg, sizeof err->msg, "arena dolu"); } return false; }
  size_t got = std::fread(buf, 1, (size_t)sz, f);
  std::fclose(f);
  buf[got] = 0;
  return scene_parse(buf, got, out, err);
}

bool scene_save(Arena &scratch, const SceneDesc &d, const char *path, SceneError *err) {
  size_t need = scene_write(d, nullptr, 0) + 1;
  char *buf = scratch.alloc_array<char>(need);
  if (!buf) { if (err) { err->line = 0; std::snprintf(err->msg, sizeof err->msg, "arena dolu"); } return false; }
  scene_write(d, buf, need);
  FILE *f = std::fopen(path, "wb");
  if (!f) { if (err) { err->line = 0; std::snprintf(err->msg, sizeof err->msg, "dosya yazilamadi: %s", path); } return false; }
  const bool ok = std::fwrite(buf, 1, need - 1, f) == need - 1;
  std::fclose(f);
  if (!ok && err) { err->line = 0; std::snprintf(err->msg, sizeof err->msg, "yazma eksik: %s", path); }
  return ok;
}

Quat scene_euler_deg_quat(Vec3 deg) {
  const Quat qx = Quat::axis_angle({1, 0, 0}, deg.x * kDeg2Rad);
  const Quat qy = Quat::axis_angle({0, 1, 0}, deg.y * kDeg2Rad);
  const Quat qz = Quat::axis_angle({0, 0, 1}, deg.z * kDeg2Rad);
  return normalize(qz * qy * qx);
}
Quat scene_entity_rotation(const SceneEntity &e) { return scene_euler_deg_quat(e.rot_deg); }
Mat4 scene_entity_matrix(const SceneEntity &e) {
  return Mat4::translate(e.pos) * Mat4::rotate({0, 0, 1}, e.rot_deg.z * kDeg2Rad) * Mat4::rotate({0, 1, 0}, e.rot_deg.y * kDeg2Rad) *
         Mat4::rotate({1, 0, 0}, e.rot_deg.x * kDeg2Rad) * Mat4::scale(e.scale);
}

// --- sahne agaci (Faz E2) ----------------------------------------------------
namespace {
// Zinciri kok'e dogru yurur: out[0] = i, out[n-1] = kok. Donus adim sayisi
// (kok icin 1), 0 = BOZUK (sinir disi indeks, dongu ya da tavan asimi).
// Ozyineleme yok; tavan sayesinde dongude bile SONLU.
uint32_t chain_up(const SceneDesc &d, uint32_t i, uint32_t *out) {
  uint32_t n = 0;
  int32_t cur = (int32_t)i;
  while (cur >= 0) {
    if ((uint32_t)cur >= d.entity_count) return 0;
    if (n > kSceneMaxDepth) return 0; // derinlik kSceneMaxDepth -> n = tavan+1
    out[n++] = (uint32_t)cur;
    cur = d.entities[cur].parent;
  }
  return n;
}
// b (ve ustleri) a'ya ulasir mi — yani a, b'nin atasi mi / a == b mi.
// Yeniden ebeveynleme dongu testi: yeni ebeveyn cocugun altindaysa yasak.
// Bozuk zincir "evet" sayilir: supheli durumda REDDET.
bool reaches(const SceneDesc &d, uint32_t a, int32_t b) {
  uint32_t guard = 0;
  while (b >= 0) {
    if ((uint32_t)b >= d.entity_count) return true;
    if ((uint32_t)b == a) return true;
    if (++guard > kSceneMaxDepth + 1) return true;
    b = d.entities[b].parent;
  }
  return false;
}
// T*Rz*Ry*Rx*S ayristirmasi — scene_entity_matrix'in tersi, ImGuizmo'nun
// DecomposeMatrixToComponents'iyle ayni sozlesme (olcek = sutun boylari,
// Euler ZYX). Ayna (det < 0) TEK eksene, X'e yuklenir: isaret bir yere
// gitmek zorunda ve secimin belirlenimli olmasi kaynaktakiyle ayni eksen
// olmasindan onemli. Gimbal kilidinde (|sin b| ~ 1) Rx ile Rz ayrisamaz;
// X sifirlanip tum aci Z'ye verilir (tek cozum secilmis olur).
void decompose_trs(const Mat4 &m, Vec3 *pos, Vec3 *rot_deg, Vec3 *scale) {
  const Vec3 c0{m.m[0][0], m.m[0][1], m.m[0][2]};
  const Vec3 c1{m.m[1][0], m.m[1][1], m.m[1][2]};
  const Vec3 c2{m.m[2][0], m.m[2][1], m.m[2][2]};
  float s0 = length(c0);
  const float s1 = length(c1), s2 = length(c2);
  if (dot(c0, cross(c1, c2)) < 0) s0 = -s0;
  const float i0 = s0 != 0 ? 1.0f / s0 : 0.0f, i1 = s1 != 0 ? 1.0f / s1 : 0.0f, i2 = s2 != 0 ? 1.0f / s2 : 0.0f;
  const Vec3 r0 = c0 * i0, r1 = c1 * i1, r2 = c2 * i2;
  // Sutun-major: satir-sutun gosterimiyle R[sat][sut] = m[sut][sat].
  float sy = -r0.z; // -R[2][0]
  if (sy > 1.0f) sy = 1.0f;
  else if (sy < -1.0f) sy = -1.0f;
  const float ay = std::asin(sy);
  float ax, az;
  if (std::fabs(sy) > 0.999999f) {
    ax = 0.0f;
    az = std::atan2(-r1.x, r1.y); // b = ±90: yalniz (a ∓ c) olculebilir
  } else {
    ax = std::atan2(r1.z, r2.z);  // R[2][1], R[2][2]
    az = std::atan2(r0.y, r0.x);  // R[1][0], R[0][0]
  }
  const float kRad2Deg = 180.0f / 3.14159265358979f;
  *pos = {m.m[3][0], m.m[3][1], m.m[3][2]};
  *rot_deg = {ax * kRad2Deg, ay * kRad2Deg, az * kRad2Deg};
  *scale = {s0, s1, s2};
}
} // namespace

bool scene_tree_validate(const SceneDesc &d, uint32_t *bad_index) {
  uint32_t chain[kSceneMaxDepth + 2];
  for (uint32_t i = 0; i < d.entity_count; i++) {
    const int32_t p = d.entities[i].parent;
    const bool range_bad = p < -1 || (p >= 0 && (uint32_t)p >= d.entity_count);
    if (range_bad || p == (int32_t)i || chain_up(d, i, chain) == 0) {
      if (bad_index) *bad_index = i;
      return false;
    }
  }
  if (bad_index) *bad_index = 0;
  return true;
}

uint32_t scene_tree_depth(const SceneDesc &d, uint32_t i) {
  if (i >= d.entity_count) return 0;
  uint32_t chain[kSceneMaxDepth + 2];
  const uint32_t n = chain_up(d, i, chain);
  return n ? n - 1 : kSceneMaxDepth; // bozuk zincir: tavan (sessiz 0 degil)
}

Mat4 scene_entity_world_matrix(const SceneDesc &d, uint32_t i) {
  if (i >= d.entity_count) return Mat4::identity();
  const SceneEntity &e = d.entities[i];
  if (e.parent < 0) return scene_entity_matrix(e); // kokte BIT-TAM erken donus
  uint32_t chain[kSceneMaxDepth + 2];
  const uint32_t n = chain_up(d, i, chain);
  if (n == 0) return scene_entity_matrix(e); // bozuk zincir: yerelde kal
  Mat4 m = scene_entity_matrix(d.entities[chain[n - 1]]);
  for (uint32_t k = n - 1; k > 0; k--) m = m * scene_entity_matrix(d.entities[chain[k - 1]]);
  return m;
}

Quat scene_entity_world_rotation(const SceneDesc &d, uint32_t i) {
  if (i >= d.entity_count) return Quat::identity();
  const SceneEntity &e = d.entities[i];
  if (e.parent < 0) return scene_entity_rotation(e); // kokte BIT-TAM
  uint32_t chain[kSceneMaxDepth + 2];
  const uint32_t n = chain_up(d, i, chain);
  if (n == 0) return scene_entity_rotation(e);
  Quat q = scene_entity_rotation(d.entities[chain[n - 1]]);
  for (uint32_t k = n - 1; k > 0; k--) q = q * scene_entity_rotation(d.entities[chain[k - 1]]);
  return normalize(q);
}

Vec3 scene_entity_world_scale(const SceneDesc &d, uint32_t i) {
  if (i >= d.entity_count) return Vec3{1, 1, 1};
  const SceneEntity &e = d.entities[i];
  if (e.parent < 0) return e.scale; // kokte BIT-TAM
  uint32_t chain[kSceneMaxDepth + 2];
  const uint32_t n = chain_up(d, i, chain);
  if (n == 0) return e.scale;
  Vec3 s = d.entities[chain[n - 1]].scale;
  for (uint32_t k = n - 1; k > 0; k--) s = s * d.entities[chain[k - 1]].scale;
  return s;
}

void scene_prop_point_world(const SceneDesc &d, uint32_t i, const float local[3], float out[3]) {
  if (i >= d.entity_count) { out[0] = local[0]; out[1] = local[1]; out[2] = local[2]; return; }
  // Konum dunya MATRISINDEN (ebeveyn olcegi konumu dogru etkiler), donus
  // kuaterniyon zincirinden; varligin kendi olcegi ofsete UYGULANMAZ (scene.hpp).
  const Mat4 wm = scene_entity_world_matrix(d, i);
  const Vec3 r = rotate(scene_entity_world_rotation(d, i), Vec3{local[0], local[1], local[2]});
  out[0] = wm.m[3][0] + r.x;
  out[1] = wm.m[3][1] + r.y;
  out[2] = wm.m[3][2] + r.z;
}

void scene_prop_point_local(const SceneDesc &d, uint32_t i, const float world[3], float out_local[3]) {
  if (i >= d.entity_count) { out_local[0] = world[0]; out_local[1] = world[1]; out_local[2] = world[2]; return; }
  // point_world'un adimlari ters sirada: once dunya konumunu cikar, sonra
  // dunya donusunun TERSI (birim kuaterniyon: eslenik) ile dondur. Ebeveyn
  // zinciri iki yolda da AYNI fonksiyonlardan gelir (matris sutunu + donus
  // zinciri); birini "kendi donusu" ile kisaltmak cocuk varlikta noktayi
  // ebeveynin donusu kadar kaydirirdi (test_scene pozitif kontrolu).
  const Mat4 wm = scene_entity_world_matrix(d, i);
  const Vec3 rel{world[0] - wm.m[3][0], world[1] - wm.m[3][1], world[2] - wm.m[3][2]};
  const Vec3 l = rotate(conjugate(scene_entity_world_rotation(d, i)), rel);
  out_local[0] = l.x;
  out_local[1] = l.y;
  out_local[2] = l.z;
}

uint32_t scene_tree_order(const SceneDesc &d, int32_t *out, uint32_t cap) {
  // Acik yigin: her seviyede "su ana kadar taranan varlik indeksi". Sira
  // BELIRLENIMLI: kokler indeks sirasinda, cocuklar indeks sirasinda.
  int32_t st_parent[kSceneMaxDepth + 2];
  uint32_t st_scan[kSceneMaxDepth + 2];
  uint32_t n = 0, sp = 1;
  st_parent[0] = -1;
  st_scan[0] = 0;
  while (sp > 0) {
    const uint32_t top = sp - 1;
    bool descended = false;
    while (st_scan[top] < d.entity_count) {
      const uint32_t i = st_scan[top]++;
      if (d.entities[i].parent != st_parent[top]) continue;
      if (out && n < cap) out[n] = (int32_t)i;
      n++;
      // Tavan dolduysa bu dugumun cocuklarina INILMEZ ama kardes taramasi
      // SURER (break atilirsa geri kalan kardesler sessizce duserdi).
      if (sp <= kSceneMaxDepth) {
        st_parent[sp] = (int32_t)i;
        st_scan[sp] = 0;
        sp++;
        descended = true;
        break;
      }
    }
    if (!descended) sp--; // bu seviyede baska cocuk yok
  }
  return n;
}

bool scene_reparent_entity(const SceneDesc &d, uint32_t child, int32_t new_parent, SceneEntity *out) {
  if (!out || child >= d.entity_count) return false;
  if (new_parent < -1 || (new_parent >= 0 && (uint32_t)new_parent >= d.entity_count)) return false;
  if (new_parent == (int32_t)child) return false;
  if (new_parent >= 0 && reaches(d, child, new_parent)) return false; // dongu
  if (new_parent == d.entities[child].parent) {                      // istek yok: dokunma
    *out = d.entities[child];                                        // (ayristir/yeniden kur sapmasi olmasin)
    return true;
  }
  // Derinlik tavani: yeni derinlik + alt agacin yuksekligi tavani asamaz.
  const uint32_t base = new_parent < 0 ? 0u : scene_tree_depth(d, (uint32_t)new_parent) + 1u;
  const uint32_t cd = scene_tree_depth(d, child);
  uint32_t height = 0;
  for (uint32_t i = 0; i < d.entity_count; i++) {
    if (i == child || !reaches(d, child, (int32_t)i)) continue;
    const uint32_t dd = scene_tree_depth(d, i);
    if (dd > cd && dd - cd > height) height = dd - cd;
  }
  if (base + height > kSceneMaxDepth) return false;
  // Dunya donusumu korunur: yeni yerel = ters(dunya(yeni ebeveyn)) * dunya(cocuk).
  const Mat4 w = scene_entity_world_matrix(d, child);
  const Mat4 local = new_parent < 0 ? w : inverse(scene_entity_world_matrix(d, (uint32_t)new_parent)) * w;
  *out = d.entities[child];
  out->parent = new_parent;
  decompose_trs(local, &out->pos, &out->rot_deg, &out->scale);
  return true;
}

Mat4 scene_world_to_local_matrix(const SceneDesc &d, uint32_t i, const Mat4 &world) {
  if (i >= d.entity_count) return world;
  const int32_t p = d.entities[i].parent;
  if (p < 0 || (uint32_t)p >= d.entity_count) return world; // kok: dunya = yerel
  return inverse(scene_entity_world_matrix(d, (uint32_t)p)) * world;
}

bool scene_reparent(SceneDesc &d, uint32_t child, int32_t new_parent) {
  SceneEntity e{};
  if (!scene_reparent_entity(d, child, new_parent, &e)) return false;
  d.entities[child] = e;
  return true;
}

SceneBounds scene_entity_local_bounds(const SceneEntity &e, const SceneBounds *model) {
  SceneBounds b{{-0.15f, -0.15f, -0.15f}, {0.15f, 0.15f, 0.15f}}; // isaret kutusu (bos / isik)
  bool any = false;
  auto grow = [&](Vec3 lo, Vec3 hi) {
    if (!any) { b.lo = lo; b.hi = hi; any = true; return; }
    b.lo = {b.lo.x < lo.x ? b.lo.x : lo.x, b.lo.y < lo.y ? b.lo.y : lo.y, b.lo.z < lo.z ? b.lo.z : lo.z};
    b.hi = {b.hi.x > hi.x ? b.hi.x : hi.x, b.hi.y > hi.y ? b.hi.y : hi.y, b.hi.z > hi.z ? b.hi.z : hi.z};
  };
  // Prosedurel ilkelin glTF sinirlari YOKTUR (model == nullptr), bu yuzden
  // ureteclerin varsayilan olculerini kapsayan birim kutu kullanilir. Olmazsa
  // bir kapsul/simit yalniz 0.15'lik ISARET kutusuyla secilirdi: kullanici
  // nesnenin ustune tiklar, hicbir sey secilmez.
  // YAKLASIM: silindir/koni gibi bazi ureteclerin y ekseni 1 birime kadar
  // cikar; secim kutusu o durumda gercek geometriden kucuktur.
  if (e.components & kScenePoly) {   // P2: cokgenin gercek siniri (y 0..poly_h)
    float lx = 1e30f, lz = 1e30f, hx = -1e30f, hz = -1e30f;
    for (uint32_t i = 0; i < e.poly_n && i < kScenePolyMaxPoints; i++) {
      lx = std::fmin(lx, e.poly_pts[2 * i]); hx = std::fmax(hx, e.poly_pts[2 * i]);
      lz = std::fmin(lz, e.poly_pts[2 * i + 1]); hz = std::fmax(hz, e.poly_pts[2 * i + 1]);
    }
    float ust = e.poly_h > 0.0f ? e.poly_h : 0.0f, alt = 0.0f;   // P2 duzenleme: kose yuksekligi farki siniri buyutur
    for (uint32_t i = 0; i < e.poly_n && i < kScenePolyMaxPoints; i++) { const float y = (e.poly_h > 0.0f ? e.poly_h : 0.0f) + e.poly_dy[i]; ust = std::fmax(ust, y); alt = std::fmin(alt, y); }
    if (hx >= lx) grow({lx, alt, lz}, {hx, ust, hz});
  } else if ((e.components & kSceneModel) && e.primitive >= 0) grow({-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f});
  else if ((e.components & kSceneModel) && model) grow(model->lo, model->hi);
  if (e.components & kSceneBody) {
    if (e.shape == SceneShape::Box) grow(e.half * -1.0f, e.half);
    else grow({-e.radius, -e.radius, -e.radius}, {e.radius, e.radius, e.radius});
  }
  if (e.components & kSceneTerrain) {
    grow({0.0f, 0.0f, 0.0f}, {e.terrain_width * e.terrain_cell, e.terrain_amp, e.terrain_height * e.terrain_cell});
  }
  if (e.components & kSceneRefProbe) {
    const float r = e.ref_probe_radius;
    grow({-r, -r, -r}, {r, r, r});
  }
  if (e.components & kSceneReverb) {
    const float rx = e.reverb_room_size * 10.0f;
    const float ry = e.reverb_room_size * 6.0f;
    const float rz = e.reverb_room_size * 10.0f;
    grow({-rx, -ry, -rz}, {rx, ry, rz});
  }
  return b;
}
SceneBounds scene_world_bounds(const SceneBounds &local, const Mat4 &m) {
  SceneBounds w{{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}};
  for (int i = 0; i < 8; i++) {
    const Vec4 c = m * Vec4{i & 1 ? local.hi.x : local.lo.x, i & 2 ? local.hi.y : local.lo.y, i & 4 ? local.hi.z : local.lo.z, 1.0f};
    w.lo = {c.x < w.lo.x ? c.x : w.lo.x, c.y < w.lo.y ? c.y : w.lo.y, c.z < w.lo.z ? c.z : w.lo.z};
    w.hi = {c.x > w.hi.x ? c.x : w.hi.x, c.y > w.hi.y ? c.y : w.hi.y, c.z > w.hi.z ? c.z : w.hi.z};
  }
  return w;
}
bool scene_ray_aabb(Vec3 o, Vec3 d, const SceneBounds &b, float *t) {
  float tmin = 0.0f, tmax = 1e30f;
  const float os[3] = {o.x, o.y, o.z}, ds[3] = {d.x, d.y, d.z};
  const float lo[3] = {b.lo.x, b.lo.y, b.lo.z}, hi[3] = {b.hi.x, b.hi.y, b.hi.z};
  for (int i = 0; i < 3; i++) {
    if (std::fabs(ds[i]) < 1e-12f) {
      if (os[i] < lo[i] || os[i] > hi[i]) return false; // eksene paralel, dilim disinda
      continue;
    }
    const float inv = 1.0f / ds[i];
    float t0 = (lo[i] - os[i]) * inv, t1 = (hi[i] - os[i]) * inv;
    if (t0 > t1) { const float tmp = t0; t0 = t1; t1 = tmp; }
    if (t0 > tmin) tmin = t0;
    if (t1 < tmax) tmax = t1;
    if (tmin > tmax) return false;
  }
  if (t) *t = tmin;
  return true;
}
int32_t scene_pick(const SceneBounds *bounds, uint32_t n, Vec3 origin, Vec3 dir, float *t_out) {
  int32_t best = -1;
  float best_t = 1e30f;
  for (uint32_t i = 0; i < n; i++) {
    float t = 0;
    if (scene_ray_aabb(origin, dir, bounds[i], &t) && t < best_t) { best_t = t; best = (int32_t)i; }
  }
  if (t_out) *t_out = best_t;
  return best;
}

uint32_t scene_spawn_bodies(const SceneDesc &d, sim::Physics &ph, sim::BodyId *ids) { return scene_spawn_live(d, ph, ids, nullptr).bodies; }
SceneLiveStats scene_spawn_live(const SceneDesc &d, sim::Physics &ph, sim::BodyId *ids, sim::CharacterId *chars) {
  SceneLiveStats st;
  uint32_t n = 0;
  for (uint32_t i = 0; i < d.entity_count; i++) {
    const SceneEntity &e = d.entities[i];
    ids[i] = sim::BodyId{};
    if (chars) chars[i] = sim::CharacterId{};
    if (!(e.components & kSceneBody)) continue;
    if (chars && (e.components & kSceneCharacter)) { st.bodies_replaced++; continue; }
    // DUNYA donusumu: cocuk govde gorundugu yerde dogar. Kok varlikta bu
    // degerler yerel olanlarla bit-tam ayni (erken donus), yani duz sahnelerde
    // sim davranisi degismez.
    const Mat4 wm = scene_entity_world_matrix(d, i);
    const Vec3 wp{wm.m[3][0], wm.m[3][1], wm.m[3][2]};
    const Vec3 ws = scene_entity_world_scale(d, i);
    if (e.body_sensor) {
      if (e.shape == SceneShape::Box) ids[i] = ph.add_sensor_box(e.half * ws, wp, scene_entity_world_rotation(d, i));
      else ids[i] = ph.add_sensor_sphere(e.radius * ws.x, wp);
    } else if (e.shape == SceneShape::Box) ids[i] = ph.add_box(e.half * ws, wp, scene_entity_world_rotation(d, i), e.dynamic);
    else ids[i] = ph.add_sphere(e.radius * ws.x, wp, e.dynamic);
    if (ids[i].valid()) n++;
  }
  st.bodies = n;
  if (!chars) return st;
  for (uint32_t i = 0; i < d.entity_count; i++) {
    const SceneEntity &e = d.entities[i];
    if (!(e.components & kSceneCharacter)) continue;
    const Mat4 wm = scene_entity_world_matrix(d, i);
    sim::CharacterConfig cc;
    cc.radius = e.char_radius;
    cc.height = e.char_height;
    cc.mass = e.char_mass;
    cc.max_slope_deg = e.char_max_slope;
    cc.position = {wm.m[3][0], wm.m[3][1] - e.char_height * 0.5f, wm.m[3][2]};
    chars[i] = ph.add_character(cc);
    if (chars[i].valid()) st.characters++;
    else st.characters_failed++;
  }
  return st;
}
void scene_remove_bodies(sim::Physics &ph, sim::BodyId *ids, uint32_t n) { scene_remove_live(ph, ids, nullptr, n); }
void scene_remove_live(sim::Physics &ph, sim::BodyId *ids, sim::CharacterId *chars, uint32_t n) {
  for (uint32_t i = 0; i < n; i++) {
    if (ids[i].valid()) ph.remove(ids[i]);
    ids[i] = sim::BodyId{};
    if (chars) {
      if (chars[i].valid()) ph.remove_character(chars[i]);
      chars[i] = sim::CharacterId{};
    }
  }
}
Mat4 scene_character_matrix(const SceneDesc &d, uint32_t i, const sim::Physics &ph, sim::CharacterId c) {
  Mat4 m = scene_entity_world_matrix(d, i);
  const Vec3 f = ph.character_position(c);
  m.m[3][0] = f.x;
  m.m[3][1] = f.y + d.entities[i].char_height * 0.5f;
  m.m[3][2] = f.z;
  return m;
}
Mat4 scene_body_matrix(const SceneEntity &e, const sim::Physics &ph, sim::BodyId id) {
  return Mat4::translate(ph.position(id)) * to_mat4(ph.rotation(id)) * Mat4::scale(e.scale);
}

// --- islem gunlugu ---
bool SceneHistory::init(Arena &arena, uint32_t capacity) {
  ops_ = arena.alloc_array<SceneOp>(capacity);
  cap_ = ops_ ? capacity : 0;
  count_ = cursor_ = 0;
  return ops_ != nullptr;
}
bool SceneHistory::push(const SceneOp &op) {
  if (cap_ == 0) return false;
  count_ = cursor_; // yinele kuyrugu silinir
  if (count_ == cap_) {
    for (uint32_t i = 1; i < count_; i++) ops_[i - 1] = ops_[i];
    count_--;
  }
  ops_[count_++] = op;
  cursor_ = count_;
  return true;
}
bool SceneHistory::drop_oldest() {
  if (count_ > cursor_) { count_ = cursor_; return true; }
  if (cursor_ == 0) return false;
  for (uint32_t i = 1; i < count_; i++) ops_[i - 1] = ops_[i];
  count_--;
  cursor_--;
  return true;
}
bool SceneHistory::set_entity(SceneDesc &d, uint32_t i, const SceneEntity &after) {
  if (i >= d.entity_count || scene_entity_equal(d.entities[i], after)) return false;
  SceneOp op{};
  op.kind = SceneOp::Set; op.index = i; op.before = d.entities[i]; op.after = after;
  d.entities[i] = after;
  return push(op);
}
bool SceneHistory::add_entity(SceneDesc &d, const SceneEntity &e) {
  const uint32_t at = d.entity_count;
  if (!d.insert_entity(at, e)) return false;
  SceneOp op{};
  op.kind = SceneOp::Add; op.index = at; op.after = e;
  return push(op);
}
bool SceneHistory::remove_entity(SceneDesc &d, uint32_t i) {
  if (i >= d.entity_count) return false;
  SceneOp op{};
  op.kind = SceneOp::Remove; op.index = i; op.before = d.entities[i];
  // Cocuklar SILMEDEN ONCE isaretlenir: silme onlari buyukbabaya bagladigi
  // icin sonradan gercek buyukbaba cocuklarindan ayirt edilemezler.
  for (uint32_t k = 0; k < d.entity_count; k++)
    if (d.entities[k].parent == (int32_t)i) op.child_mask[k >> 5] |= 1u << (k & 31);
  d.remove_entity(i);
  return push(op);
}
bool SceneHistory::reparent(SceneDesc &d, uint32_t child, int32_t new_parent) {
  SceneEntity after{};
  if (!scene_reparent_entity(d, child, new_parent, &after)) return false;
  return set_entity(d, child, after); // tek Set islemi: geri alma bayt-tam
}
bool SceneHistory::set_world(SceneDesc &d, const SceneWorld &after) {
  if (scene_world_equal(d.world(), after)) return false;
  SceneOp op{};
  op.kind = SceneOp::World;
  op.world_before = d.world();
  op.world_after = after;
  d.set_world(after);
  return push(op);
}
bool SceneHistory::add_asset(SceneDesc &d, const char *path, int32_t *index) {
  if (index) *index = -1;
  if (!path) return false;
  const uint32_t n0 = d.asset_count;
  const int32_t a = d.add_asset(path);
  if (index) *index = a;
  if (a < 0 || (uint32_t)a < n0) return false; // sigmadi ya da zaten vardi: islem yok
  SceneOp op{};
  op.kind = SceneOp::Asset;
  op.index = (uint32_t)a;
  std::snprintf(op.asset_path, sizeof op.asset_path, "%s", path);
  return push(op);
}
bool SceneHistory::add_texture(SceneDesc &d, const char *path, int32_t *index) {
  if (index) *index = -1;
  if (!path) return false;
  const uint32_t n0 = d.texture_count;
  const int32_t a = d.add_texture(path);
  if (index) *index = a;
  if (a < 0 || (uint32_t)a < n0) return false;
  SceneOp op{};
  op.kind = SceneOp::Texture;
  op.index = (uint32_t)a;
  std::snprintf(op.asset_path, sizeof op.asset_path, "%s", path);
  return push(op);
}
bool SceneHistory::undo(SceneDesc &d) {
  if (cursor_ == 0) return false;
  const SceneOp &op = ops_[cursor_ - 1];
  switch (op.kind) {
  case SceneOp::Set: if (op.index >= d.entity_count) return false; d.entities[op.index] = op.before; break;
  case SceneOp::Add: if (!d.remove_entity(op.index)) return false; break;
  case SceneOp::Remove:
    if (!d.insert_entity(op.index, op.before)) return false;
    // insert_entity indeksleri eski uzaya geri tasidi; silmede buyukbabaya
    // kaydirilan cocuklar simdi yeniden bu dugume baglanir (child_mask).
    for (uint32_t k = 0; k < d.entity_count; k++)
      if (op.child_mask[k >> 5] & (1u << (k & 31))) d.entities[k].parent = (int32_t)op.index;
    break;
  case SceneOp::World: d.set_world(op.world_before); break;
  case SceneOp::Asset:
    // Yalniz SON kaynak ve onu kullanan varlik kalmamissa: aksi gunlugun
    // sahneyle ayristigi demek, tabloyu kaydirmak butun asset indekslerini bozardi.
    if (d.asset_count == 0 || op.index != d.asset_count - 1) return false;
    for (uint32_t k = 0; k < d.entity_count; k++)
      if (d.entities[k].asset == (int32_t)op.index) return false;
    d.assets[op.index][0] = 0;
    d.asset_count--;
    break;
  case SceneOp::Texture: // H4: Asset ile ayni kural (yalniz SON doku, basvuran varlik yoksa)
    if (d.texture_count == 0 || op.index != d.texture_count - 1) return false;
    for (uint32_t k = 0; k < d.entity_count; k++)
      for (uint32_t s = 0; s < kMatTexSlots; s++)
        if (d.entities[k].mat_tex[s] == (int32_t)op.index) return false;
    d.textures[op.index][0] = 0;
    d.texture_count--;
    break;
  }
  cursor_--;
  return true;
}
bool SceneHistory::redo(SceneDesc &d) {
  if (cursor_ >= count_) return false;
  const SceneOp &op = ops_[cursor_];
  switch (op.kind) {
  case SceneOp::Set: if (op.index >= d.entity_count) return false; d.entities[op.index] = op.after; break;
  case SceneOp::Add: if (!d.insert_entity(op.index, op.after)) return false; break;
  case SceneOp::Remove: if (!d.remove_entity(op.index)) return false; break;
  case SceneOp::World: d.set_world(op.world_after); break;
  case SceneOp::Asset:
    if (op.index != d.asset_count || d.add_asset(op.asset_path) != (int32_t)op.index) return false;
    break;
  case SceneOp::Texture:
    if (op.index != d.texture_count || d.add_texture(op.asset_path) != (int32_t)op.index) return false;
    break;
  }
  cursor_++;
  return true;
}

} // namespace tulpar::engine::content
