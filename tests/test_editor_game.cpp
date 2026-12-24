// "Oyunu calistir" (app/editor_game): sahneyi yukleyen oyunu bulma, motorun
// eklenti paketini ve onu kullanabilen `tulpar`i bulma, oyunun ciktisini SATIR
// KAYBETMEDEN akitma. Gercek derleyici burada kosmaz; surec kapisinin kobayi
// engine_tests'in kendisi (TULPAR_TEST_SAHTE_DERLEYICI / _SAHTE_TULPAR kipleri).
// Gercek derleyiciyle uctan uca zincir: tools/tulpar_dogrula.sh (CI'da da).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(_WIN32)
#include <direct.h>
#include <windows.h> // CopyFileA (sahte tulpar.exe)
#else
#include <sys/stat.h>
#include <unistd.h> // symlink (sahte tulpar)
#endif

#include "app/editor_game.hpp"
#include "content/gltf.hpp"
#include "content/scene.hpp"
#include "core/memory/arena.hpp"
#include "platform/fs_ops.hpp"
#include "platform/paths.hpp"
#include "platform/process.hpp"
#include "platform/thread.hpp"
#include "tests/test.hpp"

using namespace tulpar::engine;

namespace {
void set_env(const char *k, const char *v) {
#if defined(_WIN32)
  _putenv_s(k, v ? v : "");
#else
  if (v) setenv(k, v, 1);
  else unsetenv(k);
#endif
}
bool alt_dizin(const char *p) {
#if defined(_WIN32)
  return ::_mkdir(p) == 0;
#else
  return ::mkdir(p, 0755) == 0;
#endif
}
bool self_exe(char *out, size_t cap) {
  char d[1024];
  if (!platform::exe_dir(d, sizeof d)) return false;
#if defined(_WIN32)
  const int n = std::snprintf(out, cap, "%s\\engine_tests.exe", d);
#else
  const int n = std::snprintf(out, cap, "%s/engine_tests", d);
#endif
  if (n <= 0 || (size_t)n >= cap) return false;
  FILE *f = std::fopen(out, "rb");
  if (!f) return false;
  std::fclose(f);
  return true;
}
struct Satirlar {
  char ilk[4][256] = {};
  uint32_t n = 0;
  size_t toplam = 0; // butun satirlarin toplam uzunlugu (bolunen uzun satir dahil)
  char son[256] = {0};
};
void topla(void *u, const char *line) {
  Satirlar &s = *static_cast<Satirlar *>(u);
  if (s.n < 4) std::snprintf(s.ilk[s.n], sizeof s.ilk[s.n], "%s", line);
  std::snprintf(s.son, sizeof s.son, "%s", line);
  s.toplam += std::strlen(line);
  s.n++;
}
} // namespace

ENGINE_TEST(editor_game_finds_the_game_that_loads_the_scene) {
  char kok[1024], sahne[1200];
  std::snprintf(kok, sizeof kok, "%s/tulpar", ENGINE_SOURCE_DIR);
  static char bul[8][content::kScenePathLen];
  static app::FileEntry tara[app::kFileListMax];
  static char metin[256 * 1024];
  struct Vaka { const char *sahne; const char *oyun; };
  // Gercek depo: her ornek sahne, onu yukleyen TEK oyuna cozulmeli.
  // arena ve salon1'i kopru testi de yukluyor; *.test.tpr sayilmamali.
  const Vaka vakalar[] = {{"examples/assets/betik_dagitimi.sahne", "examples/engine_betik_dagitimi.tpr"},
                          {"examples/assets/arena.sahne", "examples/engine_arena.tpr"},
                          {"examples/assets/salon1.sahne", "examples/engine_aksiyon.tpr"}};
  for (const Vaka &v : vakalar) {
    std::snprintf(sahne, sizeof sahne, "%s/%s", kok, v.sahne);
    const app::GameFindResult r = app::game_find_for_scene(kok, sahne, bul, 8, tara, app::kFileListMax, metin, sizeof metin);
    std::printf("    [bilgi] %s -> %u aday (%u .tpr tarandi)%s%s\n", v.sahne, r.count, r.scanned, r.count ? ": " : "", r.count ? bul[0] : "");
    CHECK(r.ok && r.count == 1 && !std::strcmp(bul[0], v.oyun));
  }
  // KONTROL: onek eslesmesi yok. "ena.sahneb" "arena.sahneb"in icinde geciyor
  // ama onundeki karakter 'r' — eslesmemeli.
  std::snprintf(sahne, sizeof sahne, "%s/examples/assets/ena.sahne", kok);
  const app::GameFindResult yok = app::game_find_for_scene(kok, sahne, bul, 8, tara, app::kFileListMax, metin, sizeof metin);
  std::printf("    [bilgi] KONTROL ena.sahne -> %u aday (0 olmali)\n", yok.count);
  CHECK(yok.ok && yok.count == 0);
  // KONTROL: tampona sigmayan dosya ATLANIR ve SAYILIR (yarim dosyada aramak
  // yanlis "yok" derdi). engine_aksiyon.tpr ~44 KB, 4 KB'lik tampona sigmaz.
  static char dar[4096];
  std::snprintf(sahne, sizeof sahne, "%s/examples/assets/salon1.sahne", kok);
  const app::GameFindResult b = app::game_find_for_scene(kok, sahne, bul, 8, tara, app::kFileListMax, dar, sizeof dar);
  std::printf("    [bilgi] KONTROL 4 KB tampon: %u aday, %u dosya buyuk diye atlandi\n", b.count, b.too_big);
  CHECK(b.count == 0 && b.too_big >= 1);
}

// Derleyici + eklenti paketi (K303): oyun kurulu `tulpar` ile, motorun eklenti
// paketiyle (TULPAR_EXT_PATH) derlenir. PATH'teki `tulpar` once SINANIR:
// eklentiyi tanimayan eski bir tulpar oyunu "Import dosyasi acilamadi
// 'engine'" diye dusururdu ve sebep editorde gorunmezdi.
ENGINE_TEST(editor_game_compiler_must_take_the_engine_extension) {
  char out[1024], why[768], exe[1100];
  if (!self_exe(exe, sizeof exe)) { test::skip("engine_tests'in kendi yolu bulunamadi (exe_dir)"); return; }
  char kok[512];
  CHECK(test::tmp_mkdir(kok, sizeof kok, "derleyici_ara"));
  // Paket: tulpar-ext.json yoksa YOK sayilir ve ne yapilacagi soylenir.
  char paket[700], bildirim[800];
  std::snprintf(paket, sizeof paket, "%s/tulpar-ext", kok);
  CHECK(!app::game_find_extension(kok, out, sizeof out, why, sizeof why));
  std::printf("    [bilgi] paket yok: \"%s\"\n", why);
  CHECK(std::strstr(why, "tulpar-ext") != nullptr && std::strstr(why, "cmake --build") != nullptr);
  CHECK(alt_dizin(paket));
  std::snprintf(bildirim, sizeof bildirim, "%s/tulpar-ext.json", paket);
  if (FILE *f = std::fopen(bildirim, "wb")) { std::fputs("{}\n", f); std::fclose(f); }
  CHECK(app::game_find_extension(kok, out, sizeof out, why, sizeof why) && !std::strcmp(out, paket));

  // Acik TULPAR_MOTOR_DERLEYICI: verilen program kullanilir (sinanmaz);
  // YOKSA sessizce baskasina gecilmez.
  set_env("TULPAR_MOTOR_DERLEYICI", "boyle_bir_derleyici_yok_4711");
  CHECK(!app::game_find_compiler(kok, paket, out, sizeof out, why, sizeof why));
  std::printf("    [bilgi] olmayan TULPAR_MOTOR_DERLEYICI: \"%s\"\n", why);
  CHECK(std::strstr(why, "TULPAR_MOTOR_DERLEYICI") != nullptr);
  set_env("TULPAR_MOTOR_DERLEYICI", exe);
  CHECK(app::game_find_compiler(kok, paket, out, sizeof out, why, sizeof why));
  set_env("TULPAR_MOTOR_DERLEYICI", nullptr);

  // PATH: sahte bir `tulpar` (bu ikilinin kendisi, TULPAR_TEST_SAHTE_TULPAR).
  char bin[700], sahte[800];
  std::snprintf(bin, sizeof bin, "%s/bin", kok);
  CHECK(alt_dizin(bin));
#if defined(_WIN32)
  std::snprintf(sahte, sizeof sahte, "%s\\tulpar.exe", bin);
  const bool kuruldu = CopyFileA(exe, sahte, FALSE) != 0;
#else
  std::snprintf(sahte, sizeof sahte, "%s/tulpar", bin);
  const bool kuruldu = ::symlink(exe, sahte) == 0;
#endif
  CHECK(kuruldu);
  const char *eski_path = std::getenv("PATH");
  static char path_yedek[8192];
  std::snprintf(path_yedek, sizeof path_yedek, "%s", eski_path ? eski_path : "");
  // PATH'te tulpar YOK: ne yapilacagini soyler. Standart kurulum yeri (HOME/.local/bin,
  // LOCALAPPDATA/Programs/Tulpar) de bos bir koke yoneltilir — yoksa bu makinedeki gercek
  // kurulum (~/.local/bin/tulpar) bulunur ve "yok" yolu hic sinanmazdi.
  const char *eski_home = std::getenv("HOME");
  const char *eski_la = std::getenv("LOCALAPPDATA");
  static char home_yedek[1024], la_yedek[1024];
  std::snprintf(home_yedek, sizeof home_yedek, "%s", eski_home ? eski_home : "");
  std::snprintf(la_yedek, sizeof la_yedek, "%s", eski_la ? eski_la : "");
  set_env("HOME", kok);
  set_env("LOCALAPPDATA", kok);
  set_env("PATH", kok);
  app::DerleyiciEksik eksik = app::DerleyiciEksik::Yok;
  CHECK(!app::game_find_compiler(kok, paket, out, sizeof out, why, sizeof why, &eksik));
  std::printf("    [bilgi] PATH'te tulpar yok: \"%s\"\n", why);
  CHECK(std::strstr(why, "PATH") != nullptr && std::strstr(why, "tulpar") != nullptr);
  CHECK(eksik == app::DerleyiciEksik::KuruluDegil);   // editor "Tulpar'i kur" penceresini acar
  {
    const char *av[8];
    CHECK(app::game_install_argv(eksik, nullptr, av, 8) >= 3);
    bool url = false;
    for (int i = 0; av[i]; i++) if (std::strstr(av[i], "https://tulparlang.dev/install.")) url = true;
    CHECK(url);
    CHECK(app::game_install_argv(app::DerleyiciEksik::Eski, nullptr, av, 8) == 0);   // yol yok -> kurulamaz
    CHECK(app::game_install_argv(app::DerleyiciEksik::Eski, "/x/tulpar", av, 8) == 2 && !std::strcmp(av[1], "update"));
    CHECK(app::game_install_argv(app::DerleyiciEksik::Yok, nullptr, av, 8) == 0);
  }
#if !defined(_WIN32)
  // POZITIF KONTROL (standart yer): PATH bos ama HOME/.local/bin/tulpar var -> bulunur ve sinanir.
  {
    char lb[800], lt[900];
    std::snprintf(lb, sizeof lb, "%s/.local", kok);
    CHECK(alt_dizin(lb));
    std::snprintf(lb, sizeof lb, "%s/.local/bin", kok);
    CHECK(alt_dizin(lb));
    std::snprintf(lt, sizeof lt, "%s/tulpar", lb);
    CHECK(::symlink(exe, lt) == 0);
    set_env("TULPAR_TEST_SAHTE_TULPAR", "1");
    eksik = app::DerleyiciEksik::KuruluDegil;
    CHECK(app::game_find_compiler(kok, paket, out, sizeof out, why, sizeof why, &eksik));
    std::printf("    [bilgi] standart yerdeki tulpar: %s\n", out);
    CHECK(std::strstr(out, ".local/bin/tulpar") != nullptr && eksik == app::DerleyiciEksik::Yok);
    set_env("TULPAR_TEST_SAHTE_TULPAR", nullptr);
    ::unlink(lt);
  }
#endif
  set_env("HOME", home_yedek[0] ? home_yedek : nullptr);
  set_env("LOCALAPPDATA", la_yedek[0] ? la_yedek : nullptr);
  // Sahte tulpar ONDE, eski PATH arkada: Windows'ta kopyalanan engine_tests.exe
  // MinGW DLL'lerini PATH'ten buluyor; PATH yalniz `bin` olunca sonda
  // STATUS_DLL_NOT_FOUND (0xC0000135) ile cikiyordu (olculdu, CI 2026-10-02).
  static char path_yeni[8192 + 800];
#if defined(_WIN32)
  std::snprintf(path_yeni, sizeof path_yeni, "%s;%s", bin, path_yedek);
#else
  std::snprintf(path_yeni, sizeof path_yeni, "%s:%s", bin, path_yedek);
#endif
  set_env("PATH", path_yeni);
  // Eklentiyi tanimayan (eski) tulpar: REDDEDILIR, sebep ve cozum yazilir.
  set_env("TULPAR_TEST_SAHTE_TULPAR", "0");
  CHECK(!app::game_find_compiler(kok, paket, out, sizeof out, why, sizeof why, &eksik));
  std::printf("    [bilgi] eski tulpar: \"%s\"\n", why);
  CHECK(std::strstr(why, "tulpar update") != nullptr && std::strstr(why, "cikis 2") != nullptr);
  CHECK(eksik == app::DerleyiciEksik::Eski && out[0]);   // "Guncelle" bu yolu kosturur
  // Taniyan tulpar: kabul edilir.
  set_env("TULPAR_TEST_SAHTE_TULPAR", "1");
  CHECK(app::game_find_compiler(kok, paket, out, sizeof out, why, sizeof why));
  std::printf("    [bilgi] eklentili tulpar: %s\n", out);
  set_env("TULPAR_TEST_SAHTE_TULPAR", nullptr);
  set_env("PATH", path_yedek);
}

ENGINE_TEST(editor_game_run_streams_every_line_and_the_exit_code) {
  char exe[1100];
  if (!self_exe(exe, sizeof exe)) { test::skip("engine_tests'in kendi yolu bulunamadi (exe_dir)"); return; }
  char kok[512], log[700], err[512];
  CHECK(test::tmp_mkdir(kok, sizeof kok, "oyun_kok"));
  std::snprintf(log, sizeof log, "%s/oyun.log", kok);
  set_env("TULPAR_TEST_SAHTE_DERLEYICI", "0");
  static app::GameRun r;
  r = app::GameRun{};
  set_env("TULPAR_EXT_PATH", nullptr);
  CHECK(app::game_run_start(r, exe, "/motor/paketi", kok, "examples/benim oyunum.tpr", log, err, sizeof err));
  Satirlar s;
  app::GameRunState st = app::GameRunState::Running;
  for (int i = 0; i < 10000 && st == app::GameRunState::Running; i++) {
    st = app::game_run_poll(r, topla, &s);
    platform::thread_sleep_us(1000);
  }
  set_env("TULPAR_TEST_SAHTE_DERLEYICI", nullptr);
  std::printf("    [bilgi] durum %d, cikis %d, %u satir, toplam %zu bayt, ilk \"%s\", son \"%s\"\n", (int)st, r.exit_code, s.n, s.toplam, s.ilk[0],
              s.son);
  CHECK(st == app::GameRunState::Finished);
  CHECK(r.exit_code == 5);
  // Oyun yolu TEK arguman (bosluklu), calisma dizini tulpar koku.
  CHECK(!std::strcmp(s.ilk[0], "oyun:examples/benim oyunum.tpr"));
  const char *uniq = std::strrchr(kok, '/');
  CHECK(!std::strncmp(s.ilk[1], "cwd:", 4) && uniq && std::strstr(s.ilk[1], uniq + 1));
  // Motorun eklenti paketi cocuga TULPAR_EXT_PATH ile ulasti (K303).
  CHECK(!std::strcmp(s.ilk[2], "ext:/motor/paketi"));
  // 1300'luk satir 511'lik parcalara BOLUNDU ama bayt KAYBOLMADI; satir sonu
  // gelmeyen son satir da surec bitince verildi.
  const size_t bekle = std::strlen(s.ilk[0]) + std::strlen(s.ilk[1]) + std::strlen(s.ilk[2]) + 1300 + std::strlen("son satir sonsuz");
  CHECK(s.toplam == bekle);
  CHECK(!std::strcmp(s.son, "son satir sonsuz"));
  // Bitti durumunda poll artik bir sey yapmaz (tekrar bildirim yok).
  const uint32_t n0 = s.n;
  CHECK(app::game_run_poll(r, topla, &s) == app::GameRunState::Finished && s.n == n0);
}

// Tuzaklar 8fn: manifestsiz derleyici Turkce yolda duser; editor bunu derleyicinin cokmesinden ONCE soyler.
ENGINE_TEST(editor_game_turkce_yolda_manifestsiz_derleyici_soylenir) {
  char exe[1100], err[700];
  if (!self_exe(exe, sizeof exe)) { test::skip("engine_tests'in kendi yolu bulunamadi (exe_dir)"); return; }
  const char *turkce = "C:/Users/\xC3\x87" "a\xC4\x9F" "r\xC4\xB1/tulpar-ext";
  CHECK(!app::game_yol_engeli(exe, turkce, ".", err, sizeof err)); // bizim ikililer UTF-8 konusur
#if defined(_WIN32)
  const char *cmd = std::getenv("COMSPEC"); // manifestinde activeCodePage yok
  CHECK(cmd && !platform::process_exe_utf8(cmd));
  CHECK(app::game_yol_engeli(cmd, turkce, ".", err, sizeof err) && std::strstr(err, turkce) && std::strstr(err, "tulpar update"));
  CHECK(!app::game_yol_engeli(cmd, "C:/motor/tulpar-ext", "C:/oyun", err, sizeof err)); // KONTROL: ASCII yol engellenmez
  static app::GameRun r;
  r = app::GameRun{};
  CHECK(!app::game_run_start(r, cmd, turkce, ".", "oyun.tpr", nullptr, err, sizeof err) && std::strstr(err, turkce));
#endif
}

ENGINE_TEST(editor_game_stop_ends_a_running_game) {
  char exe[1100];
  if (!self_exe(exe, sizeof exe)) { test::skip("engine_tests'in kendi yolu bulunamadi (exe_dir)"); return; }
  char kok[512], log[700], err[512];
  CHECK(test::tmp_mkdir(kok, sizeof kok, "oyun_dur"));
  std::snprintf(log, sizeof log, "%s/oyun.log", kok);
  set_env("TULPAR_TEST_SAHTE_DERLEYICI", "20000"); // 20 s "oyun"
  static app::GameRun r;
  r = app::GameRun{};
  CHECK(app::game_run_start(r, exe, nullptr, kok, "x.tpr", log, err, sizeof err));
  set_env("TULPAR_TEST_SAHTE_DERLEYICI", nullptr);
  // KONTROL: calisirken ikinci baslatma reddedilir (iki oyun penceresi olmaz).
  CHECK(!app::game_run_start(r, exe, nullptr, kok, "x.tpr", log, err, sizeof err) && std::strstr(err, "zaten"));
  CHECK(app::game_run_poll(r, nullptr, nullptr) == app::GameRunState::Running);
  CHECK(app::game_run_stop(r));
  app::GameRunState st = app::GameRunState::Running;
  int ms = 0;
  for (; ms < 10000 && st == app::GameRunState::Running; ms++) {
    st = app::game_run_poll(r, nullptr, nullptr);
    platform::thread_sleep_us(1000);
  }
  std::printf("    [bilgi] durdurulan oyun %d ms'de bitti, cikis %d\n", ms, r.exit_code);
  CHECK(st == app::GameRunState::Finished && r.exit_code != 0 && ms < 5000);
}

// Ornek sahneler ve oyunlar KAYNAKLARINI buluyor mu. Depo TulparLang'dan
// ayrilirken (#1) yalniz .sahne dosyalari tasindi, kaynaklari (checker_cube.gltf,
// sesler/altin.wav) geride kaldi. Oyun yine calisiyordu: govdeler vardi,
// carpisma calisiyordu, yalniz zemin, duvar ve sutunlar CIZILMIYORDU (kullanici,
// 2026-09-24: "haritayi goremiyorum, yalniz dusman kupler var"). Editor modelsiz
// govdeyi gri kutu cizdigi icin orada her sey yerinde gorunuyordu; koprunun
// "kaynak yuklenemedi" satiri da oyunun ciktisinda kayboluyordu.
//   1) tulpar/ altindaki her .sahne: kaynaklari sahnenin yaninda var mi.
//   2) her .tpr: "examples/assets/..." dizgi sabitleri tulpar/ altinda var mi
//      (oyunlar tulpar/ kokunden calisir).
ENGINE_TEST(editor_game_example_scenes_and_games_find_their_assets) {
  char kok[1024];
  std::snprintf(kok, sizeof kok, "%s/tulpar", ENGINE_SOURCE_DIR);
  static app::FileEntry liste[app::kFileListMax];
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(32u << 20, "ornek_kaynak");
  static content::SceneDesc d;
  uint32_t sahne = 0, kaynak = 0, eksik = 0, tpr = 0, atif = 0;
  auto var_mi = [](const char *yol) { // DOSYA: dizin sayilmaz (fopen Linux'ta dizini de acar)
    if (app::file_is_dir(yol)) return false;
    FILE *f = std::fopen(yol, "rb");
    if (!f) return false;
    std::fclose(f);
    return true;
  };
  const app::FileTreeResult ts = app::file_list_tree(kok, ".sahne", liste, app::kFileListMax);
  CHECK(ts.ok && !ts.truncated);
  for (uint32_t i = 0; i < ts.count; i++) {
    char yol[1200], dir[1200], k[1400];
    std::snprintf(yol, sizeof yol, "%s/%s", kok, liste[i].name);
    content::SceneError err{};
    sys.reset_to(0);
    if (!content::scene_load(sys, yol, &d, &err)) { std::printf("    FAIL %s okunamadi: %s\n", liste[i].name, err.msg); eksik++; continue; }
    sahne++;
    content::scene_dir_of(yol, dir, sizeof dir);
    for (uint32_t a = 0; a < d.asset_count; a++) {
      kaynak++;
      std::snprintf(k, sizeof k, "%s/%s", dir, d.assets[a]);
      if (!var_mi(k)) { std::printf("    FAIL %s: kaynak \"%s\" yok (%s)\n", liste[i].name, d.assets[a], k); eksik++; }
    }
  }
  const app::FileTreeResult tt = app::file_list_tree(kok, ".tpr", liste, app::kFileListMax);
  CHECK(tt.ok && !tt.truncated);
  static char metin[256 * 1024];
  for (uint32_t i = 0; i < tt.count; i++) {
    char yol[1200];
    std::snprintf(yol, sizeof yol, "%s/%s", kok, liste[i].name);
    FILE *f = std::fopen(yol, "rb");
    if (!f) continue;
    const size_t n = std::fread(metin, 1, sizeof metin - 1, f);
    std::fclose(f);
    metin[n] = 0;
    tpr++;
    for (const char *p = std::strstr(metin, "\"examples/assets/"); p; p = std::strstr(p + 1, "\"examples/assets/")) {
      const char *son = std::strchr(p + 1, '"');
      if (!son || son - p > 400) continue;
      char rel[512], k[1600];
      std::snprintf(rel, sizeof rel, "%.*s", (int)(son - p - 1), p + 1);
      // Derlenmis blob (.sahneb) turetilmis ve gitignore'lu: kaynagi (.sahne) aranir.
      const size_t rl = std::strlen(rel);
      if (rl > 7 && !std::strcmp(rel + rl - 7, ".sahneb")) rel[rl - 1] = 0;
      atif++;
      std::snprintf(k, sizeof k, "%s/%s", kok, rel);
      // "examples/assets/" + ad gibi ONEK: dizin olarak aranir. fopen dizini
      // Linux'ta acar, Windows'ta acmaz — dosya denetimiyle aransaydi kapi
      // platforma gore farkli cevap verirdi (Windows CI'da oyle oldu).
      const bool dizin = rel[0] && rel[std::strlen(rel) - 1] == '/';
      if (dizin ? !app::file_is_dir(k) : !var_mi(k)) { std::printf("    FAIL %s: \"%s\" yok\n", liste[i].name, rel); eksik++; }
    }
  }
  std::printf("    [bilgi] %u sahne / %u kaynak, %u .tpr / %u \"examples/assets/\" atfi, eksik %u\n", sahne, kaynak, tpr, atif, eksik);
  // KONTROL: tarama bir sey buldu — bos dizinde "0 eksik" hicbir sey kanitlamaz.
  CHECK(sahne >= 5 && kaynak >= 4 && atif >= 6);
  CHECK(eksik == 0);
}

// Ornek sahnelerde GORUNEN model ile CARPISAN kutu ayni yerde mi. Kullanici
// (2026-09-24): "yerin icine girmis ana karakter ve dusman karakterler".
// Sahneler govdeyi varligin konumunda MERKEZLI kurar (`govde kutu 0.5 ...`),
// model ise kendi pivotuyla cizilir. checker_cube.gltf'in dugumu +0.5 y
// otelenmis (test/demo icin: kup y=0'da yere otursun) — sahnede her model
// carpisma kutusunun olcek.y * 0.5 USTUNDE cizildi: zemin yarim metre yukarida,
// karakterler onun "icinde". Kapi: model+kutu govdeli her varlikta modelin
// sinir kutusu (varlik uzayinda) govdenin kutusuyla ortusmeli.
ENGINE_TEST(editor_game_example_scene_models_sit_on_their_colliders) {
  char kok[1024];
  std::snprintf(kok, sizeof kok, "%s/tulpar", ENGINE_SOURCE_DIR);
  static app::FileEntry liste[app::kFileListMax];
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(64u << 20, "ornek_ortusme");
  static content::SceneDesc d;
  static content::Model m[content::kSceneMaxAssets];
  bool yuklu[content::kSceneMaxAssets];
  uint32_t olculen = 0, kayik = 0;
  float en_kotu = 0;
  char en_kotu_ad[160] = "-";
  const app::FileTreeResult ts = app::file_list_tree(kok, ".sahne", liste, app::kFileListMax);
  CHECK(ts.ok);
  for (uint32_t i = 0; i < ts.count; i++) {
    char yol[1200], dir[1200], k[1400];
    std::snprintf(yol, sizeof yol, "%s/%s", kok, liste[i].name);
    sys.reset_to(0);
    content::SceneError err{};
    if (!content::scene_load(sys, yol, &d, &err)) continue; // okunamayan sahneyi kaynak kapisi sayar
    content::scene_dir_of(yol, dir, sizeof dir);
    for (uint32_t a = 0; a < d.asset_count; a++) {
      std::snprintf(k, sizeof k, "%s/%s", dir, d.assets[a]);
      m[a] = content::Model{};
      yuklu[a] = content::gltf_load(sys, k, &m[a]);
    }
    for (uint32_t e = 0; e < d.entity_count; e++) {
      const content::SceneEntity &x = d.entities[e];
      if (!(x.components & content::kSceneModel) || !(x.components & content::kSceneBody) || x.shape != content::SceneShape::Box) continue;
      if (x.asset < 0 || (uint32_t)x.asset >= d.asset_count || !yuklu[x.asset]) continue;
      const content::Model &mm = m[x.asset];
      // Varlik uzayinda (olcekten once): govde merkezde, yari boyu `half`.
      const Vec3 c = (mm.bounds_min + mm.bounds_max) * 0.5f;
      const Vec3 yb = (mm.bounds_max - mm.bounds_min) * 0.5f;
      // Metre cinsinden kayma: olcekle carpilmis merkez farki + yari boy farki.
      const float dx = std::fabs(c.x) * x.scale.x + std::fabs(yb.x - x.half.x) * x.scale.x;
      const float dy = std::fabs(c.y) * x.scale.y + std::fabs(yb.y - x.half.y) * x.scale.y;
      const float dz = std::fabs(c.z) * x.scale.z + std::fabs(yb.z - x.half.z) * x.scale.z;
      const float kay = dx > dy ? (dx > dz ? dx : dz) : (dy > dz ? dy : dz);
      olculen++;
      if (kay > 0.01f) {
        kayik++;
        if (kay > en_kotu) {
          en_kotu = kay;
          std::snprintf(en_kotu_ad, sizeof en_kotu_ad, "%s/%s (model merkezi y %+.2f, olcek y %.2f)", liste[i].name, x.name, (double)c.y,
                        (double)x.scale.y);
        }
      }
    }
  }
  std::printf("    [bilgi] model+kutu govdeli %u varlik: %u tanesinde gorunen model carpisma kutusundan kayik, en kotu %.2f m: %s\n", olculen, kayik,
              (double)en_kotu, en_kotu_ad);
  CHECK(olculen >= 20); // KONTROL: olcum bos degil (dort sahne, zemin + duvar + sutun + kasa)
  CHECK(kayik == 0);
}

// Fabrika projesinin .motor bagi (game_motor_bagla). Arayuz surucusuyle bulundu (2026-11-06):
// editorde Yeni oyun -> F5, tulpar.toml'daki .motor/tulpar-ext yokken derleyicide "eklenti
// bulunamadi" ile dustu. Windows'ta CI bu testle sembolik bag / junction yolunu da kosar.
ENGINE_TEST(game_motor_bagi_kurulur_yenilenir_ezmez) {
  char kok[512];
  CHECK(test::tmp_mkdir(kok, sizeof kok, "motor_bagi"));
  char p[700], m1[700], m2[700], y[900];
  std::snprintf(p, sizeof p, "%s/proje", kok);
  std::snprintf(m1, sizeof m1, "%s/motor1", kok);
  std::snprintf(m2, sizeof m2, "%s/motor2", kok);
  std::snprintf(y, sizeof y, "%s/tulpar-ext", m1);
  CHECK(platform::fs_mkdir_p(y));
  std::snprintf(y, sizeof y, "%s/tulpar-ext/tulpar-ext.json", m1);
  CHECK(platform::fs_write_all(y, "{\"m\":1}", 7));
  std::snprintf(y, sizeof y, "%s/tulpar-ext", m2);
  CHECK(platform::fs_mkdir_p(y));
  std::snprintf(y, sizeof y, "%s/tulpar-ext/tulpar-ext.json", m2);
  CHECK(platform::fs_write_all(y, "{\"m\":2}", 7));
  CHECK(platform::fs_mkdir_p(p));
  char e[700], bag_json[900];
  std::snprintf(bag_json, sizeof bag_json, "%s/.motor/tulpar-ext/tulpar-ext.json", p);
  char b[64];
  bool kesik = false;
  // Kontrol: tulpar.toml yok / .motor gecmiyor -> dokunulmaz.
  CHECK(app::game_motor_bagla(p, m1, e, sizeof e));
  CHECK(platform::fs_read_all(bag_json, b, sizeof b, &kesik) < 0);
  std::snprintf(y, sizeof y, "%s/tulpar.toml", p);
  CHECK(platform::fs_write_all(y, "[ext]\npaths = [\"ext\"]\n", 22));
  CHECK(app::game_motor_bagla(p, m1, e, sizeof e));
  CHECK(platform::fs_read_all(bag_json, b, sizeof b, &kesik) < 0);
  // Fabrika toml'u: bag kurulur, .motor/tulpar-ext motor1'in paketidir.
  const char *toml = "[ext]\npaths = [\".motor/tulpar-ext\"]\n";
  CHECK(platform::fs_write_all(y, toml, std::strlen(toml)));
  CHECK(app::game_motor_bagla(p, m1, e, sizeof e));
  if (e[0]) std::printf("    hata: %s\n", e);
  CHECK(platform::fs_read_all(bag_json, b, sizeof b, &kesik) == 7 && !std::memcmp(b, "{\"m\":1}", 7));
  CHECK(app::game_motor_bagla(p, m1, e, sizeof e));   // ayni: dokunmaz
  // Eski bag (baska motor) yenilenir.
  CHECK(app::game_motor_bagla(p, m2, e, sizeof e));
  CHECK(platform::fs_read_all(bag_json, b, sizeof b, &kesik) == 7 && !std::memcmp(b, "{\"m\":2}", 7));
  // Motorda tulpar-ext yoksa false + sebep.
  CHECK(!app::game_motor_bagla(p, kok, e, sizeof e) && std::strstr(e, "tulpar-ext"));
  // Bag DEGIL, gercek bir .motor dizini: EZILMEZ (kullanicinin icerigi silinmez).
  char gercek[900];
  std::snprintf(gercek, sizeof gercek, "%s/proje2", kok);
  std::snprintf(y, sizeof y, "%s/.motor", gercek);
  CHECK(platform::fs_mkdir_p(y));
  std::snprintf(y, sizeof y, "%s/.motor/benim.txt", gercek);
  CHECK(platform::fs_write_all(y, "x", 1));
  std::snprintf(y, sizeof y, "%s/tulpar.toml", gercek);
  CHECK(platform::fs_write_all(y, toml, std::strlen(toml)));
  CHECK(!app::game_motor_bagla(gercek, m1, e, sizeof e));
  std::snprintf(y, sizeof y, "%s/.motor/benim.txt", gercek);
  CHECK(platform::fs_kind(y) == platform::FsKind::File);
  platform::fs_remove_tree(kok);
}
