#include "app/editor_game.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "platform/fs_ops.hpp"
#include "platform/paths.hpp"
#include "platform/thread.hpp"
#include "platform/time.hpp"

namespace tulpar::engine::app {

bool game_motor_bagla(const char *proje, const char *motor_dizini, char *err, uint32_t err_cap) {
  if (err && err_cap) err[0] = 0;
  if (!proje || !*proje || !motor_dizini || !*motor_dizini) return true;
  char yol[1200];
  std::snprintf(yol, sizeof yol, "%s/tulpar.toml", proje);
  static char toml[16 * 1024];
  bool kesik = false;
  if (platform::fs_read_all(yol, toml, sizeof toml, &kesik) < 0) return true;   // fabrika projesi degil
  if (!std::strstr(toml, ".motor/")) return true;
  char hedef_ext[1200], bag[1200];
  std::snprintf(hedef_ext, sizeof hedef_ext, "%s/tulpar-ext", motor_dizini);
  if (platform::fs_kind(hedef_ext) != platform::FsKind::Dir) {
    if (err && err_cap) std::snprintf(err, err_cap, "motor dizininde tulpar-ext yok: %s", hedef_ext);
    return false;
  }
  // Bag zaten AYNI eklentiyi mi gosteriyor: .motor/tulpar-ext'in bildirimini karsilastir (yol esitligi
  // degil — /a/../b ya da junction ayni yeri baska yazar).
  std::snprintf(yol, sizeof yol, "%s/.motor/tulpar-ext/tulpar-ext.json", proje);
  char a[1200];
  std::snprintf(a, sizeof a, "%s/tulpar-ext.json", hedef_ext);
  static char b1[64 * 1024], b2[64 * 1024];
  const int64_t n1 = platform::fs_read_all(yol, b1, sizeof b1, &kesik);
  const int64_t n2 = platform::fs_read_all(a, b2, sizeof b2, &kesik);
  if (n1 >= 0 && n1 == n2 && std::memcmp(b1, b2, (size_t)n1) == 0) return true;
  std::snprintf(bag, sizeof bag, "%s/.motor", proje);
  if (!platform::fs_link_dir(motor_dizini, bag)) {
    if (err && err_cap)
      std::snprintf(err, err_cap, ".motor baglanamadi (%s -> %s, hata %d): projede tools/ortam.sh calistirin", bag, motor_dizini,
                    platform::fs_last_error());
    return false;
  }
  return true;
}

bool game_find_extension(const char *exe_dir, char *out, uint32_t cap, char *why, uint32_t why_cap) {
  if (!out || cap == 0) return false;
  out[0] = 0;
  if (why && why_cap) why[0] = 0;
  const char *env = std::getenv("TULPAR_MOTOR_EKLENTI");
  char aday[1024];
  int n;
  if (env && *env) n = std::snprintf(aday, sizeof aday, "%s", env);
  else n = std::snprintf(aday, sizeof aday, "%s/tulpar-ext", exe_dir ? exe_dir : ".");
  if (n <= 0 || (size_t)n >= sizeof aday) return false;
  char bildirim[1100];
  std::snprintf(bildirim, sizeof bildirim, "%s/tulpar-ext.json", aday);
  if (FILE *f = std::fopen(bildirim, "rb")) {
    std::fclose(f);
    if (std::snprintf(out, cap, "%s", aday) < (int)cap) return true;
  }
  if (why && why_cap)
    std::snprintf(why, why_cap,
                  "motorun Tulpar eklenti paketi yok (%s). Motoru derleyin (cmake --build yapi; paket yapi/tulpar-ext) "
                  "ya da TULPAR_MOTOR_EKLENTI verin",
                  bildirim);
  return false;
}

namespace {
// `tulpar --ext <paket> version` 0 ile cikiyor mu: derleyici yerel eklentiyi
// (K303) taniyor ve paketin bildirimi gecerli. Eski bir tulpar `--ext`i
// tanimaz ve paket yolunu kaynak dosya sanip duser. Ust sinir 5 s.
// Sonda gunlugu: kullanici ayar dizini (kurulu editorun dizini salt okunur olabilir: AppImage),
// bulunamazsa ikilinin dizini.
void sonda_gunlugu(const char *exe_dir, char *out, size_t cap) {
  char d[1024];
  if (platform::user_config_dir(d, sizeof d)) std::snprintf(out, cap, "%s/tulpar_eklenti_sonda.log", d);
  else std::snprintf(out, cap, "%s/tulpar_eklenti_sonda.log", exe_dir ? exe_dir : ".");
}
bool compiler_takes_extension(const char *comp, const char *ext_dir, const char *exe_dir, int *exit_code) {
  *exit_code = -1;
  char log[1100];
  sonda_gunlugu(exe_dir, log, sizeof log);
  const char *argv[] = {comp, "--ext", ext_dir, "version", nullptr};
  platform::ProcessSpec s;
  s.argv = argv;
  s.log_path = log;
  platform::Process p;
  char err[256];
  if (!platform::process_start(p, s, err, sizeof err)) return false;
  for (int i = 0; i < 5000; i++) {
    const platform::ProcessState st = platform::process_poll(p, exit_code);
    if (st == platform::ProcessState::Exited) return *exit_code == 0;
    if (st == platform::ProcessState::Failed) return false;
    platform::thread_sleep_us(1000);
  }
  platform::process_kill(p);
  for (int i = 0; i < 1000 && platform::process_poll(p, exit_code) == platform::ProcessState::Running; i++) platform::thread_sleep_us(1000);
  return false;
}
} // namespace

namespace {
// Kurulumcularin standart yeri (install.sh: ~/.local/bin; install.ps1 / Inno: %LOCALAPPDATA%\Programs\Tulpar).
bool standart_yerde(char *out, uint32_t cap) {
  char aday[1100];
#if defined(_WIN32)
  const char *la = std::getenv("LOCALAPPDATA");
  if (!la || !*la) return false;
  std::snprintf(aday, sizeof aday, "%s\\Programs\\Tulpar\\tulpar.exe", la);
#else
  const char *ev = std::getenv("HOME");
  if (!ev || !*ev) return false;
  std::snprintf(aday, sizeof aday, "%s/.local/bin/tulpar", ev);
#endif
  return platform::process_find_in_path(aday, out, cap);
}
} // namespace

int game_install_argv(DerleyiciEksik neden, const char *eski_yol, const char **argv, int argv_cap) {
  if (!argv || argv_cap < 7) return 0;
  int n = 0;
  if (neden == DerleyiciEksik::Eski) {
    if (!eski_yol || !*eski_yol) return 0;
    argv[n++] = eski_yol;
    argv[n++] = "update";
  } else if (neden == DerleyiciEksik::KuruluDegil) {
#if defined(_WIN32)
    argv[n++] = "powershell";
    argv[n++] = "-NoProfile";
    argv[n++] = "-ExecutionPolicy";
    argv[n++] = "Bypass";
    argv[n++] = "-Command";
    argv[n++] = "iwr -useb https://tulparlang.dev/install.ps1 | iex";
#else
    argv[n++] = "bash";
    argv[n++] = "-c";
    argv[n++] = "curl -fsSL https://tulparlang.dev/install.sh | bash";
#endif
  } else {
    return 0;
  }
  argv[n] = nullptr;
  return n;
}

bool game_find_compiler(const char *exe_dir, const char *ext_dir, char *out, uint32_t cap, char *why, uint32_t why_cap,
                        DerleyiciEksik *eksik) {
  if (eksik) *eksik = DerleyiciEksik::Yok;
  if (!out || cap == 0) return false;
  out[0] = 0;
  if (why && why_cap) why[0] = 0;
  const char *env = std::getenv("TULPAR_MOTOR_DERLEYICI");
  if (env && *env) {
    // Acikca istenen derleyici bulunamazsa SESSIZCE digerine gecilmez: kullanici
    // bunu sectiyse neden calismadigini bilmeli. Sinanmaz: kullanicinin secimi.
    if (platform::process_find_in_path(env, out, cap)) return true;
    if (why && why_cap) std::snprintf(why, why_cap, "TULPAR_MOTOR_DERLEYICI=%s bulunamadi ya da calistirilamaz", env);
    return false;
  }
  if (!platform::process_find_in_path("tulpar", out, cap) && !standart_yerde(out, cap)) {
    if (why && why_cap)
      std::snprintf(why, why_cap,
                    "PATH'te `tulpar` yok (standart kurulum yerinde de yok). TulparLang'i kurun (Oyun > Tulpar'\xC4\xB1 kur, "
                    "ya da https://tulparlang.dev) ya da TULPAR_MOTOR_DERLEYICI verin");
    if (eksik) *eksik = DerleyiciEksik::KuruluDegil;
    out[0] = 0;
    return false;
  }
  if (!ext_dir || !*ext_dir) return true;
  if (game_yol_engeli(out, ext_dir, nullptr, why, why_cap)) {   // sonda da duserdi, ama nedenini soylemeden
    if (eksik) *eksik = DerleyiciEksik::Eski;                   // guncel tulpar bu yolda derler: "Guncelle" onerilir
    return false;
  }
  int kod = -1;
  if (compiler_takes_extension(out, ext_dir, exe_dir, &kod)) return true;
  char sonda[1100];
  sonda_gunlugu(exe_dir, sonda, sizeof sonda);
  if (why && why_cap)
    std::snprintf(why, why_cap,
                  "PATH'teki tulpar (%s) motorun eklenti paketini kullanamiyor (`tulpar --ext %s version` cikis %d; "
                  "ayrinti %s). Yerel eklenti (--ext) destekli bir TulparLang gerekir: `tulpar update`",
                  out, ext_dir, kod, sonda);
  if (eksik) *eksik = DerleyiciEksik::Eski;   // out SILINMEZ: "Guncelle" bu yolu kosturur
  return false;
}

GameFindResult game_find_for_scene(const char *tulpar_root, const char *scene_path, char (*out)[content::kScenePathLen], uint32_t cap,
                                   FileEntry *scratch, uint32_t scratch_cap, char *text, uint32_t text_cap) {
  GameFindResult r{};
  if (!tulpar_root || !scene_path || !scratch || !text || text_cap < 2) return r;
  // Aranan: "<taban>.sahneb" — oyun sahneyi derlenmis blob olarak yukler
  // (sahne_yukle("examples/assets/betik_dagitimi.sahneb")). Tirnakla bitmesi
  // SART: "arena.sahneb" araninca "yeni_arena.sahneb" da eslesirdi; onundeki
  // karakter ayrica denetleniyor.
  const char *b = file_path_base(scene_path);
  char igne[160];
  const char *nokta = std::strrchr(b, '.');
  const int bn = nokta ? (int)(nokta - b) : (int)std::strlen(b);
  const int in = std::snprintf(igne, sizeof igne, "%.*s.sahneb\"", bn, b);
  if (in <= 0 || (size_t)in >= sizeof igne) return r;
  const FileTreeResult t = file_list_tree(tulpar_root, ".tpr", scratch, scratch_cap);
  r.ok = t.ok;
  if (!t.ok) return r;
  for (uint32_t i = 0; i < t.count; i++) {
    // `*.test.tpr` oyun degil: kopru testi de sahneleri yukler (arena, salon1)
    // ve sayilsaydi her sahne "iki aday" deyip gereksiz yere soru sorardi.
    const size_t nl = std::strlen(scratch[i].name);
    if (nl >= 9 && !std::strcmp(scratch[i].name + nl - 9, ".test.tpr")) continue;
    // Oyun fabrikasi sablonlari (tulpar/sablonlar/<tur>/oyun.tpr) oyun degil: {{...}} yer tutuculari
    // tasir, calistirilamaz. Sablon "arena.sahneb" yukledigi icin examples/assets/arena.sahne'nin
    // ikinci adayi oluyordu (editor_game_finds_the_game_that_loads_the_scene yakaladi, 2026-11-05).
    if (!std::strncmp(scratch[i].name, "sablonlar/", 10) || std::strstr(scratch[i].name, "/sablonlar/")) continue;
    char yol[kFilePathLen];
    if (!file_path_join(tulpar_root, scratch[i].name, yol, sizeof yol)) continue;
    FILE *f = std::fopen(yol, "rb");
    if (!f) continue;
    const size_t got = std::fread(text, 1, text_cap - 1, f);
    const bool fazla = got == text_cap - 1 && std::fgetc(f) != EOF;
    std::fclose(f);
    if (fazla) { r.too_big++; continue; } // yarim dosyada aramak yanlis "yok" derdi
    text[got] = 0;
    r.scanned++;
    bool eslesti = false;
    for (const char *p = std::strstr(text, igne); p && !eslesti; p = std::strstr(p + 1, igne))
      if (p == text || p[-1] == '"' || p[-1] == '/' || p[-1] == '\\') eslesti = true;
    if (!eslesti) continue;
    if (r.count < cap) std::snprintf(out[r.count], content::kScenePathLen, "%s", scratch[i].name);
    r.count++;
  }
  return r;
}

bool game_yol_engeli(const char *compiler, const char *ext_dir, const char *proje, char *err, uint32_t err_cap) {
  // Olcum (Tuzaklar 8fn): manifestsiz tulpar.exe TULPAR_EXT_PATH'te ASCII disi harfle her Windows'ta, proje yolunda ise harf sistem
  // sayfasinda yazilamiyorsa duser; soyledigi ("Cannot convert character sequence") kullaniciya bir sey anlatmaz.
  bool ascii = true;
  for (const char *c = ext_dir ? ext_dir : ""; *c; c++) if ((unsigned char)*c >= 0x80) ascii = false;
  if ((ascii && platform::process_yol_ansi(proje)) || platform::process_exe_utf8(compiler)) return false;
  if (err && err_cap)
    std::snprintf(err, err_cap,
                  "bu tulpar s\xC3\xBCr\xC3\xBCm\xC3\xBC T\xC3\xBCrk\xC3\xA7" "e karakterli yolda derleyemiyor: %s. `tulpar update` ile v3.49.2 ya da "
                  "yenisine g\xC3\xBCncelleyin (olmazsa https://tulparlang.dev adresinden kurun)",
                  ascii ? proje : ext_dir);
  return true;
}

namespace {
bool start_common(GameRun &r, const char *compiler, const char *ext_dir, const char *tulpar_root, const char *game_rel, const char *log_path,
                  uint32_t w, uint32_t h, bool embedded, char *err, uint32_t err_cap) {
  if (r.state == GameRunState::Running) {
    if (err && err_cap) std::snprintf(err, err_cap, "oyun zaten calisiyor: %s", r.game);
    return false;
  }
  if (game_yol_engeli(compiler, ext_dir, tulpar_root, err, err_cap)) {
    r.state = GameRunState::Failed;
    return false;
  }
  r.chan.close(); // onceki gomulu oynatmanin eslemesi (surec bitti, kanal kaldi)
  r = GameRun{};
  std::snprintf(r.log_path, sizeof r.log_path, "%s", log_path ? log_path : "");
  std::snprintf(r.game, sizeof r.game, "%s", game_rel ? game_rel : "");
  static char env_kanal[128];
  static char env_ext[2200];
  const char *env[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
  int ne = 0;
  if (ext_dir && *ext_dir) {
    // Eklenti paketi ONCE, kullanicinin kendi TULPAR_EXT_PATH'i arkasinda
    // (ayni adli eklentide ilk gelen kazanir — motorun paketi).
#if defined(_WIN32)
    const char ayrac = ';';
#else
    const char ayrac = ':';
#endif
    const char *onceki = std::getenv("TULPAR_EXT_PATH");
    const int n = (onceki && *onceki) ? std::snprintf(env_ext, sizeof env_ext, "TULPAR_EXT_PATH=%s%c%s", ext_dir, ayrac, onceki)
                                      : std::snprintf(env_ext, sizeof env_ext, "TULPAR_EXT_PATH=%s", ext_dir);
    if (n <= 0 || (size_t)n >= sizeof env_ext) {
      if (err && err_cap) std::snprintf(err, err_cap, "eklenti yolu cok uzun: %s", ext_dir);
      r.state = GameRunState::Failed;
      return false;
    }
    env[ne++] = env_ext;
  }
  if (embedded) {
    char cerr[256];
    if (!r.chan.create(w, h, cerr, sizeof cerr)) {
      if (err && err_cap) std::snprintf(err, err_cap, "gomulu kanal acilamadi: %s", cerr);
      r.state = GameRunState::Failed;
      return false;
    }
    std::snprintf(env_kanal, sizeof env_kanal, "%s=%s", platform::kGameChannelEnv, r.chan.name());
    env[ne++] = env_kanal;
    // Canli surucuyle oynayan bir OYUNCU var (tools/arayuz.py, MCP): gomulu oyun zaten pencere acmaz, ama ortamdaki
    // TULPAR_ENGINE_HEADLESS kit_oyun'a "kimse yok" der ve oyun OTOPILOTA gecer — basilan tuslar ise yaramaz, oyun kendi
    // kendine biter (Tuzaklar 8fk). Hoparlor yine acilmaz (NULL arka uc).
    if (const char *oy = std::getenv(kGomuluOyuncuEnv); oy && *oy && *oy != '0') {
      env[ne++] = "TULPAR_ENGINE_HEADLESS=";
      env[ne++] = "TULPAR_ENGINE_AUDIO_NULL=1";
    }
    r.embedded = true;
  }
  const char *argv[] = {compiler, game_rel, nullptr};
  platform::ProcessSpec s;
  s.argv = argv;
  s.cwd = tulpar_root;
  s.log_path = r.log_path[0] ? r.log_path : nullptr;
  s.env = ne ? env : nullptr;
  if (!platform::process_start(r.proc, s, err, err_cap)) {
    r.chan.close();
    r.state = GameRunState::Failed;
    return false;
  }
  r.chan.beat();
  r.state = GameRunState::Running;
  return true;
}
} // namespace

bool game_tool_start(GameRun &r, const char *const *argv, const char *cwd, const char *log_path, const char *etiket,
                     const char *const *env, char *err, uint32_t err_cap) {
  if (r.state == GameRunState::Running) {
    if (err && err_cap) std::snprintf(err, err_cap, "zaten calisiyor: %s", r.game);
    return false;
  }
  r.chan.close();
  r = GameRun{};
  std::snprintf(r.log_path, sizeof r.log_path, "%s", log_path ? log_path : "");
  std::snprintf(r.game, sizeof r.game, "%s", etiket ? etiket : (argv && argv[0] ? argv[0] : ""));
  platform::ProcessSpec s;
  s.argv = argv;
  s.cwd = cwd;
  s.log_path = r.log_path[0] ? r.log_path : nullptr;
  s.env = env;
  if (!platform::process_start(r.proc, s, err, err_cap)) {
    r.state = GameRunState::Failed;
    return false;
  }
  r.state = GameRunState::Running;
  return true;
}

bool game_run_start(GameRun &r, const char *compiler, const char *ext_dir, const char *tulpar_root, const char *game_rel,
                    const char *log_path, char *err, uint32_t err_cap) {
  return start_common(r, compiler, ext_dir, tulpar_root, game_rel, log_path, 0, 0, false, err, err_cap);
}
bool game_run_start_embedded(GameRun &r, const char *compiler, const char *ext_dir, const char *tulpar_root, const char *game_rel,
                             const char *log_path, uint32_t w, uint32_t h, char *err, uint32_t err_cap) {
  return start_common(r, compiler, ext_dir, tulpar_root, game_rel, log_path, w, h, true, err, err_cap);
}

namespace {
// Gunluge o ana kadar eklenenleri oku ve TAM satirlari ver. `hepsi`: surec
// bitti, sondaki yarim satiri da ver.
void drain(GameRun &r, void (*on_line)(void *, const char *), void *user, bool hepsi) {
  if (!r.log_path[0]) return;
  FILE *f = std::fopen(r.log_path, "rb");
  if (!f) return;
  if (std::fseek(f, r.log_off, SEEK_SET) != 0) { std::fclose(f); return; }
  // Kare basina ust sinir: gurultulu bir oyun editoru dondurmesin. Kalan bir
  // sonraki karede okunur (hepsi=true iken sinir yok: surec bitti, bosalt).
  char buf[8192];
  size_t toplam = 0;
  for (;;) {
    const size_t n = std::fread(buf, 1, sizeof buf, f);
    if (n == 0) break;
    r.log_off += (long)n;
    toplam += n;
    for (size_t i = 0; i < n; i++) {
      const char c = buf[i];
      if (c == '\r') continue;
      if (c == '\n' || r.part_len + 1 >= sizeof r.part) {
        r.part[r.part_len] = 0;
        if (on_line) on_line(user, r.part);
        r.lines++;
        r.part_len = 0;
        if (c == '\n') continue;
      }
      r.part[r.part_len++] = c;
    }
    if (!hepsi && toplam >= 64 * 1024) break;
  }
  std::fclose(f);
  if (hepsi && r.part_len) {
    r.part[r.part_len] = 0;
    if (on_line) on_line(user, r.part);
    r.lines++;
    r.part_len = 0;
  }
}
} // namespace

GameRunState game_run_poll(GameRun &r, void (*on_line)(void *, const char *), void *user) {
  if (r.state != GameRunState::Running) return r.state;
  if (r.embedded && r.chan.ok()) {
    r.chan.beat(); // "editor burada" — durursa oyun kendini kapatir
    // Oyun baglandi: ad artik gereksiz; iki taraf da coksa /dev/shm'de kalmasin.
    if (r.chan.child_state() != platform::GameChildState::None) r.chan.unlink();
    if (r.stop_ns && !r.killed && platform::now_ns() - r.stop_ns > kGameStopGraceNs) {
      platform::process_kill(r.proc);
      r.killed = true;
    }
  }
  int code = 0;
  const platform::ProcessState ps = platform::process_poll(r.proc, &code);
  if (ps == platform::ProcessState::Running) {
    drain(r, on_line, user, false);
    return r.state;
  }
  // Bitti: ONCE cikis kodu, sonra gunlugun kalani (sira onemli degil ama
  // bosaltma surecin YAZMAYI bitirdigi andan sonra olmali — o an bu an).
  drain(r, on_line, user, true);
  r.exit_code = code;
  r.state = ps == platform::ProcessState::Exited ? GameRunState::Finished : GameRunState::Failed;
  // Gomulu: esleme birakilir. Editor kanaldan gelen kareyi HEMEN kendi
  // hazirlama tamponuna kopyaliyor, yani kimse eslemeye isaretci tutmuyor.
  if (r.embedded) r.chan.close();
  return r.state;
}

bool game_run_stop(GameRun &r) {
  if (r.state != GameRunState::Running) return false;
  if (r.embedded && r.chan.ok() && !r.killed) {
    if (!r.stop_ns) r.stop_ns = platform::now_ns();
    r.chan.request_stop();
    return true;
  }
  return platform::process_kill(r.proc);
}

} // namespace tulpar::engine::app
