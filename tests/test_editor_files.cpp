// editor_files kapilari — sahne dosya islemleri: yol yardimcilari, dizin
// listesi, son dosyalar, dosya diyalogu ve onay kutusu.
//
// Her kapinin OLUMLU ve OLUMSUZ kontrolu var:
//  1) scene_path_with_extension: uzanti yoksa eklenir, VARSA eklenmez; kontrol:
//     ".sahneb" ".sahne" DEGILDIR, sigmayan yol HATA (sessiz kirpma yok).
//  2) Dizin listesi ADA GORE sirali ve once DIZINLER; kontrol: ".sahne"
//     suzgecinde bir ".png" GORUNMEZ ama suzgecsiz cagride GORUNUR.
//  3) Son dosyalar: yaz -> oku -> yaz BAYT BAYT ayni; tekrar eklenen yol ONE
//     tasinir (kopya olmaz); kontrol: FARKLI sira FARKLI bayt uretir.
//  4) Eksik dosya isaretlenir (menude soluk); kontrol: var olan dosya isaretsiz.
//  5) Kaydet kipinde uzerine yazma onayi YALNIZ dosya varken; kontrol: yeni ad
//     -> onay yok.
//  6) Diyalog gercek yazi tipi + tema ile cizilir (PPM -> PNG, BAKILIR);
//     olculen satir sayisi suzgecle daralir.
//  7) Onay kutusu (Kaydet / Kaydetme / Vazgec) cizilir ve UC dugme dondurur.
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <sys/stat.h>
#include <unistd.h>

#include "app/editor_files.hpp"
#include "platform/fs_ops.hpp"
#include "app/editor_ui.hpp"
#include "tests/editor_probe.hpp"
#include "platform/fs.hpp"
#include "tests/test.hpp"

#include <imgui.h>

using namespace tulpar::engine;
using namespace tulpar::engine::test;

namespace {

// Gecici agac: <tmp>/tul_dosya_XXXXXX/{alt_sahneler/, *.sahne, *.png}
struct TempTree {
  char root[512] = {0};
  bool ok = false;
};
bool touch(const char *dir, const char *name) {
  char p[1024];
  std::snprintf(p, sizeof p, "%s/%s", dir, name);
  FILE *f = std::fopen(p, "wb");
  if (!f) return false;
  std::fputs("x\n", f);
  std::fclose(f);
  return true;
}
bool make_tree(TempTree &t) {
  if (!tmp_mkdir(t.root, sizeof t.root, "tul_dosya")) return false;
  char sub[1024];
  std::snprintf(sub, sizeof sub, "%s/alt_sahneler", t.root);
  if (tulpar::engine::platform::fs_mkdir_one(sub) != 0) return false;
  // Kasten TERS sirada yaratilir: sonuc sirali cikiyorsa siralama GERCEKTEN
  // yapiliyor demektir (readdir sirasi dosya sistemine baglidir).
  t.ok = touch(t.root, "zemin.sahne") && touch(t.root, "arena.sahne") && touch(t.root, "bolum1.sahne") && touch(t.root, "kapak.png") &&
         touch(t.root, "notlar.txt");
  return t.ok;
}
// Derin agac: ozyinelemeli yurume icin. <tmp>/tul_agac_XXXXXX/
//   a.tpr
//   bir/b.tpr
//   bir/iki/c.tpr
//   bir/iki/uc/d.tpr
//   bir/gurultu.txt          <- suzgec kontrolu
// Dizinler ve dosyalar KASTEN ters/karisik sirada yaratilir.
struct DeepTree {
  char root[512] = {0};
  bool ok = false;
};
bool make_deep(DeepTree &t) {
  if (!tmp_mkdir(t.root, sizeof t.root, "tul_agac")) return false;
  char d1[1024], d2[1024], d3[1024];
  std::snprintf(d1, sizeof d1, "%s/bir", t.root);
  std::snprintf(d2, sizeof d2, "%s/bir/iki", t.root);
  std::snprintf(d3, sizeof d3, "%s/bir/iki/uc", t.root);
  if (tulpar::engine::platform::fs_mkdir_one(d1) != 0) return false;
  if (tulpar::engine::platform::fs_mkdir_one(d2) != 0) return false;
  if (tulpar::engine::platform::fs_mkdir_one(d3) != 0) return false;
  t.ok = touch(d3, "d.tpr") && touch(d2, "c.tpr") && touch(d1, "b.tpr") && touch(t.root, "a.tpr") && touch(d1, "gurultu.txt");
  return t.ok;
}
void rm_deep(const DeepTree &t) {
  if (!t.root[0]) return;
  char p[1024];
  const char *paths[5] = {"bir/iki/uc/d.tpr", "bir/iki/c.tpr", "bir/b.tpr", "a.tpr", "bir/gurultu.txt"};
  for (const char *f : paths) {
    std::snprintf(p, sizeof p, "%s/%s", t.root, f);
    std::remove(p);
  }
  const char *dirs[3] = {"bir/iki/uc", "bir/iki", "bir"};
  for (const char *d : dirs) {
    std::snprintf(p, sizeof p, "%s/%s", t.root, d);
    ::rmdir(p);
  }
  ::rmdir(t.root);
}
void rm_tree(const TempTree &t) {
  if (!t.root[0]) return;
  const char *files[5] = {"zemin.sahne", "arena.sahne", "bolum1.sahne", "kapak.png", "notlar.txt"};
  char p[1024];
  for (const char *f : files) {
    std::snprintf(p, sizeof p, "%s/%s", t.root, f);
    std::remove(p);
  }
  std::snprintf(p, sizeof p, "%s/alt_sahneler", t.root);
  ::rmdir(p);
  ::rmdir(t.root);
}
} // namespace

// --- 1) Uzanti zorlama ------------------------------------------------------
ENGINE_TEST(files_scene_path_with_extension_cases) {
  struct Case {
    const char *in;
    const char *want; // nullptr = false beklenir
  };
  const Case cases[] = {
      {"arena", "arena.sahne"},
      {"arena.sahne", "arena.sahne"},
      {"arena.SAHNE", "arena.SAHNE"},        // harf duyarsiz eslesme: kullanicinin yazdigi kalir
      {"arena.sahneb", "arena.sahneb.sahne"}, // KONTROL: ".sahneb" ".sahne" DEGIL
      {"arena.txt", "arena.txt.sahne"},
      {"/a/b/arena", "/a/b/arena.sahne"},
      {"", nullptr},     // bos ad
      {"/a/b/", nullptr} // dizin yolu: dosya adi yok
  };
  uint32_t ok = 0;
  char out[256];
  for (const Case &c : cases) {
    const bool r = app::scene_path_with_extension(c.in, ".sahne", out, sizeof out);
    const bool pass = c.want ? (r && std::strcmp(out, c.want) == 0) : !r;
    if (pass) ok++;
    else std::printf("    [bilgi] uyusmadi: \"%s\" -> %s \"%s\" (beklenen %s)\n", c.in, r ? "true" : "false", out, c.want ? c.want : "false");
  }
  // KONTROL: tampona sigmayan sonuc SESSIZ KIRPILMAZ, hata doner.
  char small[8];
  const bool tight = app::scene_path_with_extension("cok_uzun_bir_ad", ".sahne", small, sizeof small);
  std::printf("    [bilgi] uzanti: %u/%zu durum gecti; dar tampon (%zu bayt) -> %s, cikti \"%s\"\n", ok, sizeof cases / sizeof cases[0],
              sizeof small, tight ? "true (HATA)" : "false", small);
  CHECK(ok == sizeof cases / sizeof cases[0]);
  CHECK(!tight && small[0] == 0);
}

// --- Yol yardimcilari -------------------------------------------------------
ENGINE_TEST(files_path_helpers) {
  char out[256];
  CHECK(app::file_path_join("/a/b", "c.sahne", out, sizeof out) && std::strcmp(out, "/a/b/c.sahne") == 0);
  CHECK(app::file_path_join("/a/b/", "c.sahne", out, sizeof out) && std::strcmp(out, "/a/b/c.sahne") == 0); // cift '/' olmaz
  CHECK(app::file_path_join("/", "c.sahne", out, sizeof out) && std::strcmp(out, "/c.sahne") == 0);
  CHECK(app::file_path_parent("/a/b/c", out, sizeof out) && std::strcmp(out, "/a/b") == 0);
  CHECK(app::file_path_parent("/a", out, sizeof out) && std::strcmp(out, "/") == 0);
  CHECK(!app::file_path_parent("/", out, sizeof out)); // KONTROL: kokun ustu yok
  CHECK(std::strcmp(app::file_path_base("/a/b/c.sahne"), "c.sahne") == 0);
  CHECK(std::strcmp(app::file_path_base("c.sahne"), "c.sahne") == 0);
  char tiny[6];
  CHECK(!app::file_path_join("/a/b", "cok_uzun.sahne", tiny, sizeof tiny)); // sessiz kirpma yok
  std::printf("    [bilgi] yol yardimcilari: birlestir/ust/taban/tavan dortu de dogru\n");
}

// --- 2) Dizin listesi: sirali + suzgecli ------------------------------------
ENGINE_TEST(files_list_dir_is_sorted_and_filtered) {
  TempTree t;
  if (!make_tree(t)) { skip("gecici dizin yaratilamadi"); return; }
  static app::FileEntry items[app::kFileListMax];
  const app::FileListResult r = app::file_list_dir(t.root, ".sahne", items, app::kFileListMax);
  char names[512] = {0};
  for (uint32_t i = 0; i < r.count; i++) {
    std::strncat(names, items[i].dir ? "[" : "", sizeof names - std::strlen(names) - 1);
    std::strncat(names, items[i].name, sizeof names - std::strlen(names) - 1);
    std::strncat(names, items[i].dir ? "] " : " ", sizeof names - std::strlen(names) - 1);
  }
  // KONTROL: suzgecsiz cagri .png ve .txt'yi DE gosterir — yani suzgec
  // gercekten eliyor, dizin zaten bos degil.
  static app::FileEntry all[app::kFileListMax];
  const app::FileListResult ra = app::file_list_dir(t.root, nullptr, all, app::kFileListMax);
  bool png_filtered = true, png_unfiltered = false;
  for (uint32_t i = 0; i < r.count; i++)
    if (std::strcmp(items[i].name, "kapak.png") == 0) png_filtered = false;
  for (uint32_t i = 0; i < ra.count; i++)
    if (std::strcmp(all[i].name, "kapak.png") == 0) png_unfiltered = true;
  bool sorted = true;
  for (uint32_t i = 1; i < r.count; i++) {
    if (items[i - 1].dir && !items[i].dir) continue;            // dizin -> dosya gecisi
    if (!items[i - 1].dir && items[i].dir) sorted = false;      // dosya -> dizin OLMAZ
    else if (std::strcmp(items[i - 1].name, items[i].name) > 0) sorted = false;
  }
  std::printf("    [bilgi] listeleme: %u girdi (%u dizin), sirali %s -> %s\n", r.count, r.dirs, sorted ? "evet" : "HAYIR", names);
  std::printf("    [bilgi] KONTROL suzgecsiz: %u girdi, .png suzgecte %s / suzgecsiz %s\n", ra.count, png_filtered ? "yok" : "VAR",
              png_unfiltered ? "var" : "YOK");
  CHECK(r.ok && r.count == 4 && r.dirs == 1); // alt_sahneler + 3 .sahne
  CHECK(sorted);
  CHECK(std::strcmp(items[0].name, "alt_sahneler") == 0 && items[0].dir);
  CHECK(std::strcmp(items[1].name, "arena.sahne") == 0);
  CHECK(std::strcmp(items[2].name, "bolum1.sahne") == 0);
  CHECK(std::strcmp(items[3].name, "zemin.sahne") == 0);
  CHECK(png_filtered && png_unfiltered); // KONTROL
  CHECK(ra.count == 6);
  CHECK(r.truncated == 0);
  // KONTROL: olmayan dizin SESSIZ BOS degil, GORUNUR hata.
  const app::FileListResult bad = app::file_list_dir("/boyle/bir/dizin/yok", ".sahne", items, app::kFileListMax);
  std::printf("    [bilgi] KONTROL olmayan dizin: ok=%s, hata=\"%s\"\n", bad.ok ? "true (HATA)" : "false", bad.err);
  CHECK(!bad.ok && bad.err[0] != 0);
  rm_tree(t);
}

// --- 2b) Ozyinelemeli yurume -------------------------------------------------
// file_list_dir TEK KATMAN; `.tpr` dosyalari alt dizinlerde yasiyor. Bu kapi
// yurumenin GERCEKTEN indigini ve TAVANLARIN gercek oldugunu ayri ayri olcuyor
// — bir tavan "dekoratif" olursa (asildiginda sayilmadan devam ederse) bir gun
// sessizce yarim liste dondurur.
ENGINE_TEST(files_list_tree_walks_recursively_and_reports_caps) {
  DeepTree t;
  if (!make_deep(t)) { skip("gecici agac yaratilamadi"); return; }
  static app::FileEntry items[app::kFileListMax];

  const app::FileTreeResult r = app::file_list_tree(t.root, ".tpr", items, app::kFileListMax);
  char names[512] = {0};
  for (uint32_t i = 0; i < r.count; i++) {
    std::strncat(names, items[i].name, sizeof names - std::strlen(names) - 1);
    std::strncat(names, " ", sizeof names - std::strlen(names) - 1);
  }
  std::printf("    [bilgi] yurume: %u dosya, %u dizin acildi, kirpilan %u/%u/%u (cap/derinlik/kuyruk) -> %s\n", r.count, r.dirs_visited,
              r.truncated, r.depth_clipped, r.dirs_clipped, names);
  CHECK(r.ok && r.count == 4 && r.dirs_visited == 4);
  // OZYINELEME KANITI: '/' iceren bir ad, tek katmanin YAPISI GEREGI
  // uretemeyecegi sey.
  CHECK(std::strcmp(items[0].name, "a.tpr") == 0);
  CHECK(std::strcmp(items[1].name, "bir/b.tpr") == 0);
  CHECK(std::strcmp(items[2].name, "bir/iki/c.tpr") == 0);
  CHECK(std::strcmp(items[3].name, "bir/iki/uc/d.tpr") == 0);
  bool sirali = true;
  for (uint32_t i = 1; i < r.count; i++)
    if (std::strcmp(items[i - 1].name, items[i].name) >= 0) sirali = false;
  CHECK(sirali);
  CHECK(r.truncated == 0 && r.depth_clipped == 0 && r.dirs_clipped == 0 && r.dirs_failed == 0);
  // KONTROL: suzgec gercekten eliyor — agacta bir .txt VAR.
  bool txt_var = false;
  for (uint32_t i = 0; i < r.count; i++)
    if (std::strstr(items[i].name, ".txt")) txt_var = true;
  static app::FileEntry hepsi[app::kFileListMax];
  const app::FileTreeResult ra = app::file_list_tree(t.root, nullptr, hepsi, app::kFileListMax);
  bool txt_suzgecsiz = false;
  for (uint32_t i = 0; i < ra.count; i++)
    if (std::strstr(hepsi[i].name, ".txt")) txt_suzgecsiz = true;
  std::printf("    [bilgi] KONTROL suzgec: .txt suzgecte %s / suzgecsiz %s\n", txt_var ? "VAR (HATA)" : "yok", txt_suzgecsiz ? "var" : "YOK");
  CHECK(!txt_var && txt_suzgecsiz && ra.count == 5);

  // KONTROL: DERINLIK TAVANI gercek. max_depth=0 -> yalniz kok, ve inilmeyen
  // dizin SAYILIR. Tavan dekoratif olsaydi count yine 4 cikardi.
  const app::FileTreeResult d0 = app::file_list_tree(t.root, ".tpr", items, app::kFileListMax, 0);
  std::printf("    [bilgi] KONTROL derinlik 0: %u dosya, derinlikte kirpilan %u\n", d0.count, d0.depth_clipped);
  CHECK(d0.ok && d0.count == 1 && std::strcmp(items[0].name, "a.tpr") == 0 && d0.depth_clipped == 1);

  // KONTROL: CAP gercek VE kirpma SIRALAMADAN SONRA — tutulan iki dosya
  // sozluk sirasina gore ILK ikisi olmali, readdir ne verdiyse o degil.
  const app::FileTreeResult c2 = app::file_list_tree(t.root, ".tpr", items, 2);
  std::printf("    [bilgi] KONTROL cap 2: %u dosya (%s, %s), kirpilan %u\n", c2.count, items[0].name, items[1].name, c2.truncated);
  CHECK(c2.count == 2 && c2.truncated == 2);
  CHECK(std::strcmp(items[0].name, "a.tpr") == 0 && std::strcmp(items[1].name, "bir/b.tpr") == 0);

  // KONTROL: olmayan kok SESSIZ BOS degil, GORUNUR hata.
  const app::FileTreeResult yok = app::file_list_tree("/boyle/bir/dizin/yok", ".tpr", items, app::kFileListMax);
  std::printf("    [bilgi] KONTROL olmayan kok: ok=%s, hata=\"%s\"\n", yok.ok ? "true (HATA)" : "false", yok.err);
  CHECK(!yok.ok && yok.err[0] != 0 && yok.count == 0);

  rm_deep(t);

  // Depodaki GERCEK agac: kapinin sentetik agaca degil, is gorecegi veriye de
  // oturdugunu gosterir. Sayilar > ile: PR 6 buraya yeni .tpr ekleyecek.
  const app::FileTreeResult gercek = app::file_list_tree(ENGINE_SOURCE_DIR "/tulpar", ".tpr", items, app::kFileListMax);
  bool ic_ice = false;
  for (uint32_t i = 0; i < gercek.count; i++)
    if (std::strchr(items[i].name, '/')) ic_ice = true;
  std::printf("    [bilgi] gercek agac (tulpar/): %u .tpr, %u dizin, alt dizinde olan %s\n", gercek.count, gercek.dirs_visited,
              ic_ice ? "var" : "YOK");
  CHECK(gercek.ok && gercek.count >= 5 && ic_ice);
}

// --- 3/4) Son dosyalar ------------------------------------------------------
ENGINE_TEST(files_recent_roundtrip_is_byte_identical) {
  app::recent_clear();
  app::recent_push("/p/bir.sahne");
  app::recent_push("/p/iki.sahne");
  app::recent_push("/p/uc.sahne"); // en yeni ONCE: uc, iki, bir
  static char a[8192], b[8192], c[8192];
  const size_t na = app::recent_write(a, sizeof a);
  char file[512];
  tmp_template(file, sizeof file, "tul_son");
  const int fd = ::mkstemp(file);
  if (fd >= 0) ::close(fd);
  const bool saved = app::recent_save(file);
  app::recent_clear();
  const bool loaded = app::recent_load(file);
  const size_t nb = app::recent_write(b, sizeof b);
  const bool identical = na == nb && std::memcmp(a, b, na) == 0;
  // Tekillestirme: var olan yolu tekrar eklemek ONE TASIR, kopya yaratmaz.
  const uint32_t before = app::recent_count();
  app::recent_push("/p/bir.sahne");
  const uint32_t after = app::recent_count();
  const char *list[app::kRecentMax];
  const uint32_t n = app::recent_list(list, app::kRecentMax);
  const size_t nc = app::recent_write(c, sizeof c);
  const bool order_differs = !(nc == na && std::memcmp(a, c, na) == 0); // KONTROL
  std::printf("    [bilgi] son dosyalar: yaz %zu bayt, kaydet %s, yukle %s, yeniden yaz %zu bayt, BIT-TAM %s\n", na, saved ? "evet" : "HAYIR",
              loaded ? "evet" : "HAYIR", nb, identical ? "evet" : "HAYIR");
  std::printf("    [bilgi] tekillestirme: %u -> %u girdi, sira: ", before, after);
  for (uint32_t i = 0; i < n; i++) std::printf("%s%s", list[i], i + 1 < n ? " | " : "\n");
  std::printf("    [bilgi] KONTROL farkli sira farkli bayt: %s (%zu vs %zu bayt)\n", order_differs ? "evet" : "HAYIR", na, nc);
  CHECK(saved && loaded && identical);
  CHECK(before == 3 && after == 3);
  CHECK(n == 3 && std::strcmp(list[0], "/p/bir.sahne") == 0 && std::strcmp(list[1], "/p/uc.sahne") == 0);
  CHECK(order_differs); // KONTROL: olcum gercekten bayta bakiyor
  // Tavan: 10'dan fazlasi eklenince en eski duser.
  app::recent_clear();
  for (uint32_t i = 0; i < app::kRecentMax + 4; i++) {
    char p[64];
    std::snprintf(p, sizeof p, "/p/s%02u.sahne", i);
    app::recent_push(p);
  }
  const uint32_t capped = app::recent_count();
  const uint32_t n2 = app::recent_list(list, app::kRecentMax);
  std::printf("    [bilgi] tavan: %u yol eklendi -> %u girdi, en yeni \"%s\", en eski \"%s\"\n", app::kRecentMax + 4, capped, n2 ? list[0] : "-",
              n2 ? list[n2 - 1] : "-");
  CHECK(capped == app::kRecentMax);
  CHECK(n2 && std::strcmp(list[0], "/p/s13.sahne") == 0 && std::strcmp(list[n2 - 1], "/p/s04.sahne") == 0);
  std::remove(file);
  app::recent_clear();
}

ENGINE_TEST(files_recent_marks_missing_files) {
  TempTree t;
  if (!make_tree(t)) { skip("gecici dizin yaratilamadi"); return; }
  char real[1024];
  std::snprintf(real, sizeof real, "%s/arena.sahne", t.root);
  app::recent_clear();
  app::recent_push("/boyle/bir/sahne/yok.sahne");
  app::recent_push(real);
  const bool e0 = app::recent_exists(0), e1 = app::recent_exists(1);
  std::printf("    [bilgi] son dosyalar varlik: [0]=\"%s\" %s, [1]=\"%s\" %s\n", real, e0 ? "var" : "YOK", "/boyle/bir/sahne/yok.sahne",
              e1 ? "VAR" : "yok");
  CHECK(e0);  // var olan dosya
  CHECK(!e1); // KONTROL: olmayan dosya isaretli (menude soluk)
  // Silinince isaret degismeli (refresh gercekten olcuyor mu).
  std::remove(real);
  app::recent_refresh();
  const bool e0b = app::recent_exists(0);
  std::printf("    [bilgi] dosya silindikten sonra [0] %s\n", e0b ? "hala VAR (HATA)" : "yok");
  CHECK(!e0b);
  app::recent_clear();
  rm_tree(t);
}

// --- 5) Uzerine yazma onayi -------------------------------------------------
ENGINE_TEST(files_save_mode_asks_overwrite_only_when_file_exists) {
  TempTree t;
  if (!make_tree(t)) { skip("gecici dizin yaratilamadi"); return; }
  app::FileDialog d;
  std::snprintf(d.dir, sizeof d.dir, "%s", t.root);
  std::snprintf(d.ext, sizeof d.ext, ".sahne");
  d.mode = app::FileDialogMode::Kaydet;
  char target[1024];
  std::snprintf(d.name, sizeof d.name, "arena"); // uzanti zorlanip var olan dosyaya isaret eder
  const bool tp1 = app::file_dialog_target_path(d, target, sizeof target);
  const bool over1 = app::file_dialog_would_overwrite(d);
  char t1[1024];
  std::snprintf(t1, sizeof t1, "%s", target);
  std::snprintf(d.name, sizeof d.name, "yeni_bolum"); // KONTROL: olmayan dosya
  const bool tp2 = app::file_dialog_target_path(d, target, sizeof target);
  const bool over2 = app::file_dialog_would_overwrite(d);
  std::printf("    [bilgi] uzerine yazma: \"arena\" -> \"%s\" onay %s | KONTROL \"yeni_bolum\" -> \"%s\" onay %s\n", t1, over1 ? "evet" : "HAYIR",
              target, over2 ? "EVET (HATA)" : "hayir");
  CHECK(tp1 && tp2);
  CHECK(std::strstr(t1, "arena.sahne") != nullptr); // uzanti zorlandi
  CHECK(over1);
  CHECK(!over2); // KONTROL
  // Ac kipinde uzerine yazma diye bir sey YOKTUR.
  d.mode = app::FileDialogMode::Ac;
  CHECK(!app::file_dialog_would_overwrite(d));
  rm_tree(t);
}

// --- 6) Diyalog cizimi (GORSEL) ---------------------------------------------
namespace {
struct DialogCtx {
  app::FileDialog dlg;
  uint32_t shown_last = 0;
  int action = -1;
};
void draw_dialog_probe(void *ctx, uint32_t frame) {
  auto *c = static_cast<DialogCtx *>(ctx);
  ImGuiIO &io = ImGui::GetIO();
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(io.DisplaySize);
  ImGui::Begin("Editor", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);
  ImGui::TextUnformatted("Tulpar Editor");
  ImGui::End();
  const app::FileDialogAction a = app::file_dialog_draw(c->dlg);
  if (a != app::FileDialogAction::None) c->action = (int)a;
  c->shown_last = c->dlg.shown;
  (void)frame;
}
struct ConfirmCtx {
  app::ConfirmState st;
  int result = -1;
};
void draw_confirm_probe(void *ctx, uint32_t frame) {
  auto *c = static_cast<ConfirmCtx *>(ctx);
  ImGuiIO &io = ImGui::GetIO();
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(io.DisplaySize);
  ImGui::Begin("Editor", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);
  ImGui::TextUnformatted("Tulpar Editor");
  ImGui::End();
  const app::ConfirmResult r = app::confirm_modal(c->st, "Sahne kaydedilmedi",
                                                  "\"arena.sahne\" dosyas\xC4\xB1nda kaydedilmemi\xC5\x9F de\xC4\x9Fi\xC5\x9Fiklikler var.\n"
                                                  "Yeni sahne a\xC3\xA7\xC4\xB1lmadan \xC3\xB6nce ne yap\xC4\xB1ls\xC4\xB1n?",
                                                  "Kaydet", "Vazge\xC3\xA7", "Kaydetme");
  if (r != app::ConfirmResult::None) c->result = (int)r;
  (void)frame;
}
} // namespace

ENGINE_TEST(files_dialog_draws_sorted_filtered_list) {
  TempTree t;
  if (!make_tree(t)) { skip("gecici dizin yaratilamadi"); return; }
  static DialogCtx c; // iki diyalog baglami ~140 KB: yigina sigmaz (CMake 128 KB cerceve kapisi)
  const bool opened = app::file_dialog_open(c.dlg, app::FileDialogMode::Ac, t.root, ".sahne", "Sahne a\xC3\xA7");
  c.dlg.sel = 1; // "arena.sahne" secili gorunsun
  EditorProbe p;
  p.width = 760;
  p.height = 480;
  p.frames = 3;
  char path[512];
  test_out_path(path, sizeof path, "dosya_diyalogu_ac.ppm");
  p.out_ppm = path;
  p.draw = draw_dialog_probe;
  p.ctx = &c;
  // Temizlik (gecici dizin) gerektigi icin makro degil, acik yazilmis kapi.
  const ProbeStatus st = editor_probe_render(p);
  if (probe_not_ok(st, p, __FILE__, __LINE__)) { rm_tree(t); return; }
  std::printf("    [bilgi] diyalog (Ac, .sahne): dizin \"%s\", %u satir cizildi, %u vertex, eylem %d\n", c.dlg.dir, c.shown_last, p.vertices,
              c.action);
  CHECK(opened && c.dlg.list.ok);
  CHECK(c.shown_last == 4); // alt_sahneler + 3 .sahne
  CHECK(c.action == -1);    // hicbir sey tiklanmadi: diyalog ACIK kalir
  CHECK(p.vertices > 500);

  // KONTROL: Kaydet kipi, suzgecsiz — ad kutusu ve DAHA COK satir cizilir.
  static DialogCtx c2;
  app::file_dialog_open(c2.dlg, app::FileDialogMode::Kaydet, t.root, ".sahne", "Farkl\xC4\xB1 kaydet");
  std::snprintf(c2.dlg.name, sizeof c2.dlg.name, "arena.sahne");
  c2.dlg.ask_overwrite = true; // uzerine yazma seridi goruntuye girsin
  std::snprintf(c2.dlg.path, sizeof c2.dlg.path, "%s/arena.sahne", t.root);
  EditorProbe p2;
  p2.width = 760;
  p2.height = 480;
  p2.frames = 3;
  char path2[512];
  test_out_path(path2, sizeof path2, "dosya_diyalogu_kaydet.ppm");
  p2.out_ppm = path2;
  p2.draw = draw_dialog_probe;
  p2.ctx = &c2;
  const ProbeStatus st2 = editor_probe_render(p2);
  if (probe_not_ok(st2, p2, __FILE__, __LINE__)) { rm_tree(t); return; }
  std::printf("    [bilgi] diyalog (Kaydet): ad \"%s\", %u satir, %u vertex (Ac: %u vertex)\n", c2.dlg.name, c2.shown_last, p2.vertices,
              p.vertices);
  CHECK(c2.shown_last == 4);
  CHECK(p2.vertices > p.vertices); // ad kutusu + uyari seridi EK cizim
  rm_tree(t);
}

// --- 7) Onay kutusu (GORSEL) ------------------------------------------------
ENGINE_TEST(files_confirm_modal_has_three_buttons) {
  ConfirmCtx c;
  c.st.open = true;
  EditorProbe p;
  p.width = 640;
  p.height = 360;
  p.frames = 3;
  char path[512];
  test_out_path(path, sizeof path, "onay_kutusu.ppm");
  p.out_ppm = path;
  p.draw = draw_confirm_probe;
  p.ctx = &c;
  PROBE_OR_RETURN(p);
  std::printf("    [bilgi] onay kutusu: acik %s, sonuc %d, %u vertex\n", c.st.open ? "evet" : "hayir", c.result, p.vertices);
  CHECK(c.st.open);    // tiklanmadi: acik kalir
  CHECK(c.result == -1);
  CHECK(p.vertices > 300);
  // KONTROL: kapali durumda hicbir sey cizilmez (vertex belirgin sekilde az).
  ConfirmCtx c2; // st.open = false
  EditorProbe p2;
  p2.width = 640;
  p2.height = 360;
  p2.frames = 3;
  p2.draw = draw_confirm_probe;
  p2.ctx = &c2;
  const ProbeStatus st2 = editor_probe_render(p2);
  if (probe_not_ok(st2, p2, __FILE__, __LINE__)) return;
  std::printf("    [bilgi] KONTROL kapali onay kutusu: %u vertex (acik: %u)\n", p2.vertices, p.vertices);
  CHECK(p2.vertices < p.vertices);
}

// --- Kullanici ayar dizini (EDITOR-UYGULAMA-PLANI U2) ---------------------------------------
namespace {
void ayar_env(const char *v) {
#if defined(_WIN32)
  _putenv_s("TULPAR_EDITOR_AYAR_DIZINI", v ? v : "");
#else
  if (v) setenv("TULPAR_EDITOR_AYAR_DIZINI", v, 1);
  else unsetenv("TULPAR_EDITOR_AYAR_DIZINI");
#endif
}
bool dosya_yaz(const char *p, const char *icerik) {
  std::FILE *f = std::fopen(p, "wb");
  if (!f) return false;
  std::fputs(icerik, f);
  std::fclose(f);
  return true;
}
bool dosya_oku(const char *p, char *buf, size_t cap) {
  std::FILE *f = std::fopen(p, "rb");
  if (!f) return false;
  const size_t n = std::fread(buf, 1, cap - 1, f);
  buf[n] = 0;
  std::fclose(f);
  return true;
}
} // namespace

ENGINE_TEST(editor_ayar_yolu_kullanici_dizinine_bir_kez_tasir) {
  char kok[512], ayar[600], eski[600], yol[700], buf[256];
  CHECK(test::tmp_mkdir(kok, sizeof kok, "ayar_kok"));
  std::snprintf(ayar, sizeof ayar, "%s/alt/ayarlar", kok);   // yok: mkdir -p ile yaratilmali
  std::snprintf(eski, sizeof eski, "%s/editor_layout.txt", kok);
  CHECK(dosya_yaz(eski, "eski duzen\n"));
  ayar_env(ayar);
  int goc = -1;
  CHECK(app::editor_ayar_yolu(yol, sizeof yol, "editor_layout.txt", eski, &goc));
  CHECK(goc == 1);                                           // kopyalandi
  CHECK(std::strncmp(yol, ayar, std::strlen(ayar)) == 0);    // yeni yer ayar dizininde
  CHECK(dosya_oku(yol, buf, sizeof buf) && std::strcmp(buf, "eski duzen\n") == 0);
  CHECK(dosya_oku(eski, buf, sizeof buf));                   // eski dosyaya dokunulmadi
  // Ikinci kez: yeni yerde var -> goc yok, uzerine yazilmaz.
  CHECK(dosya_yaz(yol, "yeni duzen\n"));
  CHECK(app::editor_ayar_yolu(yol, sizeof yol, "editor_layout.txt", eski, &goc));
  CHECK(goc == 0);
  CHECK(dosya_oku(yol, buf, sizeof buf) && std::strcmp(buf, "yeni duzen\n") == 0);
  // POZITIF KONTROL: ayar dizini KURULAMAZ (yolda dosya var) -> eski yola duser, goc 2.
  char bozuk[700];
  std::snprintf(bozuk, sizeof bozuk, "%s/dizin_degil", eski);   // eski bir DOSYA: altinda dizin olamaz
  ayar_env(bozuk);
  CHECK(app::editor_ayar_yolu(yol, sizeof yol, "editor_layout.txt", eski, &goc));
  CHECK(goc == 2);
  CHECK(std::strcmp(yol, eski) == 0);
  ayar_env(nullptr);
}

// U11 B3: okunur benzersiz ad. Bos sahnede taban aynen; sonra ilk bos numara; cogaltma sondaki " N"i atar;
// UTF-8 harfin ortasindan kesmez. KONTROL: sorgu yoksa (var = nullptr) her zaman taban.
namespace {
struct AdKume { const char *a[8]; int n; };
bool ad_var(void *u, const char *ad) {
  const AdKume *k = static_cast<const AdKume *>(u);
  for (int i = 0; i < k->n; i++) if (!std::strcmp(k->a[i], ad)) return true;
  return false;
}
} // namespace
ENGINE_TEST(editor_benzersiz_ad_with_control) {
  char o[32];
  AdKume bos{{}, 0};
  app::editor_benzersiz_ad("K\xC3\xBCp", ad_var, &bos, o, sizeof o);
  CHECK(!std::strcmp(o, "K\xC3\xBCp"));
  AdKume k{{"K\xC3\xBCp", "K\xC3\xBCp 2", "K\xC3\xBCp 4"}, 3};
  app::editor_benzersiz_ad("K\xC3\xBCp", ad_var, &k, o, sizeof o);
  CHECK(!std::strcmp(o, "K\xC3\xBCp 3"));                        // ilk bos numara
  app::editor_benzersiz_ad("K\xC3\xBCp 2", ad_var, &k, o, sizeof o);
  CHECK(!std::strcmp(o, "K\xC3\xBCp 3"));                        // cogaltma: "Kup 2 2" degil
  AdKume d{{"duvar_dogu"}, 1};
  app::editor_benzersiz_ad("duvar_dogu", ad_var, &d, o, sizeof o);
  CHECK(!std::strcmp(o, "duvar_dogu 2"));
  // Uzun Turkce ad: 32 bayta sigar, "ş" (2 bayt) ortasindan kesilmez.
  AdKume u{{"\xC5\x9F\xC5\x9F\xC5\x9F\xC5\x9F\xC5\x9F\xC5\x9F\xC5\x9F\xC5\x9F\xC5\x9F\xC5\x9F\xC5\x9F\xC5\x9F\xC5\x9F"}, 1};
  app::editor_benzersiz_ad(u.a[0], ad_var, &u, o, sizeof o);
  CHECK(std::strlen(o) < sizeof o && (std::strlen(o) - 2) % 2 == 0 && o[std::strlen(o) - 2] == ' ');
  // KONTROL: sorgu yok -> taban.
  app::editor_benzersiz_ad("K\xC3\xBCp", nullptr, nullptr, o, sizeof o);
  CHECK(!std::strcmp(o, "K\xC3\xBCp"));
}

// U11 B5: model ice aktarma. .glb tek dosya; .gltf goreli bagimliliklariyla (alt klasor dahil); data: ve ../ atlanir;
// ayni adli model REDDEDILIR (ezilmez); yanlis uzanti reddedilir. KONTROL: bagimliligi olmayan kaynakta kopya yine olur.
ENGINE_TEST(editor_model_ice_aktar_with_control) {
  char kok[512], kay[700], hed[700], y[900], h[1100], err[400];
  CHECK(test::tmp_mkdir(kok, sizeof kok, "ice_aktar"));
  std::snprintf(kay, sizeof kay, "%s/kaynak", kok);
  std::snprintf(hed, sizeof hed, "%s/hedef", kok);
  std::snprintf(y, sizeof y, "%s/doku", kay);
  CHECK(platform::fs_mkdir_p(y) && platform::fs_mkdir_p(hed));
  auto yaz = [](const char *p, const char *m) { if (std::FILE *f = std::fopen(p, "wb")) { std::fputs(m, f); std::fclose(f); } };
  auto var = [](const char *p) { struct stat sb; return ::stat(p, &sb) == 0; };
  std::snprintf(y, sizeof y, "%s/top.glb", kay); yaz(y, "glTF");
  std::snprintf(y, sizeof y, "%s/ev.gltf", kay);
  yaz(y, "{\"buffers\":[{\"uri\": \"ev.bin\"}],\"images\":[{\"uri\":\"doku/renk.png\"},{\"uri\":\"data:image/png;base64,AA\"},{\"uri\":\"../disari.png\"}]}");
  std::snprintf(y, sizeof y, "%s/ev.bin", kay); yaz(y, "BIN");
  std::snprintf(y, sizeof y, "%s/doku/renk.png", kay); yaz(y, "PNG");
  std::snprintf(y, sizeof y, "%s/top.glb", kay);
  CHECK(app::editor_model_ice_aktar(y, hed, h, sizeof h, err, sizeof err));
  CHECK(std::strstr(h, "/hedef/top.glb") != nullptr);
  std::snprintf(y, sizeof y, "%s/ev.gltf", kay);
  CHECK(app::editor_model_ice_aktar(y, hed, h, sizeof h, err, sizeof err));
  char p[1100];
  std::snprintf(p, sizeof p, "%s/ev.bin", hed); CHECK(var(p));
  std::snprintf(p, sizeof p, "%s/doku/renk.png", hed); CHECK(var(p));
  std::snprintf(p, sizeof p, "%s/../disari.png", hed); CHECK(!var(p));
  // Ayni ad: reddedilir, mevcut dosya ezilmez.
  CHECK(!app::editor_model_ice_aktar(y, hed, h, sizeof h, err, sizeof err) && std::strstr(err, "zaten var"));
  // Yanlis uzanti.
  std::snprintf(y, sizeof y, "%s/ev.bin", kay);
  CHECK(!app::editor_model_ice_aktar(y, hed, h, sizeof h, err, sizeof err) && std::strstr(err, ".glb"));
  std::printf("    [bilgi] ice aktar: glb + gltf (bin + doku/renk.png), data: ve ../ atlandi, ayni ad reddi: %s\n", err[0] ? "var" : "?");
  // BUYUK .gltf (2026-11-16, Fab "Mike" 5,4 MB): "uri"ler dosyanin 4 MB'tan SONRAKI kisminda — eskiden sabit 4 MB tampon onlari hic
  // gormuyordu, .bin kopyalanmiyordu. 5 MB dolgu + sonda buffers/images.
  std::snprintf(y, sizeof y, "%s/buyuk.gltf", kay);
  if (std::FILE *f = std::fopen(y, "wb")) {
    std::fputs("{\"asset\":{\"version\":\"2.0\",\"extras\":\"", f);
    static char dolgu[1 << 20];
    std::memset(dolgu, 'x', sizeof dolgu);
    for (int k = 0; k < 5; k++) std::fwrite(dolgu, 1, sizeof dolgu, f);
    std::fputs("\"},\"buffers\":[{\"uri\":\"buyuk.bin\"}],\"images\":[{\"uri\":\"doku/buyuk.png\"}]}", f);
    std::fclose(f);
  }
  std::snprintf(y, sizeof y, "%s/buyuk.bin", kay); yaz(y, "BIN");
  std::snprintf(y, sizeof y, "%s/doku/buyuk.png", kay); yaz(y, "PNG");
  std::snprintf(y, sizeof y, "%s/buyuk.gltf", kay);
  CHECK(app::editor_model_ice_aktar(y, hed, h, sizeof h, err, sizeof err));
  std::snprintf(p, sizeof p, "%s/buyuk.bin", hed); CHECK(var(p));
  // Madde 4: .fbx de ice aktarilir (dogrudan yuklenir; KONTROL yukarida: .bin gibi model olmayan uzanti reddediliyor)
  std::snprintf(y, sizeof y, "%s/Walking.FBX", kay); yaz(y, "FBX");
  CHECK(app::editor_model_ice_aktar(y, hed, h, sizeof h, err, sizeof err));
  std::snprintf(p, sizeof p, "%s/Walking.FBX", hed); CHECK(var(p));
  std::snprintf(p, sizeof p, "%s/doku/buyuk.png", hed); CHECK(var(p));
}

// M1: "kaynak eklenemedi" artık NEDENİNİ söyler (eskiden yalnız dosya adı): kaynak tablosu dolu (16) / varlık tavanı (256) / bilinmiyor.
// Kontrol: tabloda ZATEN olan kaynak "dolu" nedenini üretmez; dolu değilse "bilinmiyor".
ENGINE_TEST(editor_kaynak_eklenemedi_nedenini_soyler) {
  using namespace tulpar::engine;
  static content::SceneDesc d;
  content::scene_desc_reset(d);
  char ad[32], neden[300];
  for (uint32_t i = 0; i < content::kSceneMaxAssets; i++) { std::snprintf(ad, sizeof ad, "m%u.gltf", i); CHECK(d.add_asset(ad) == (int32_t)i); }
  CHECK(d.add_asset("fazla.gltf") == -1);                                  // tablo gerçekten dolu
  char sayi[32];
  std::snprintf(sayi, sizeof sayi, "%u model", content::kSceneMaxAssets);
  app::editor_add_asset_neden(d, "fazla.gltf", neden, sizeof neden);
  CHECK(std::strstr(neden, sayi) != nullptr);                                // nedeni sayıyla söyler
  app::editor_add_asset_neden(d, "m3.gltf", neden, sizeof neden);
  CHECK(std::strstr(neden, sayi) == nullptr);                                // var olan kaynak "dolu" değil (kontrol)
  content::scene_desc_reset(d);
  app::editor_add_asset_neden(d, "x.gltf", neden, sizeof neden);
  CHECK(std::strstr(neden, "bilinmiyor") != nullptr);
  d.entity_count = content::kSceneMaxEntities;
  app::editor_add_asset_neden(d, "x.gltf", neden, sizeof neden);
  CHECK(std::strstr(neden, "256") != nullptr);
}

// E6: isletim sisteminden birakilan goruntu / ses projeye KOPYALANIR (kaynak yerinde kalir). Ayni icerik yeniden kullanilir,
// ayni adli FARKLI dosya ezilmez ("_2"), uzun ad tavana (ses klibi 32) UTF-8 harf sinirinda kisaltilir, uzanti korunur;
// bosluk '_' olur. Tur sinifi buyuk/kucuk harf duyarsiz. KONTROL: farkli icerik gercekten farkli dosyaya gider (ilk dosya ayni kalir).
ENGINE_TEST(editor_dosya_ice_aktar_with_control) {
  using app::BirakTuru;
  CHECK(app::editor_birak_turu("/a/b/Zemin.PNG") == BirakTuru::Goruntu && app::editor_birak_turu("x.jpeg") == BirakTuru::Goruntu);
  CHECK(app::editor_birak_turu("C:\\s\\Ruzgar.WAV") == BirakTuru::Ses && app::editor_birak_turu("m.mp3") == BirakTuru::Ses &&
        app::editor_birak_turu("m.flac") == BirakTuru::Ses);
  CHECK(app::editor_birak_turu("ev.GLTF") == BirakTuru::Model && app::editor_birak_turu("a.tpr") == BirakTuru::Betik);
  CHECK(app::editor_birak_turu("not.txt") == BirakTuru::Yok && app::editor_birak_turu("ogg.ogg") == BirakTuru::Yok &&
        app::editor_birak_turu("png") == BirakTuru::Yok && app::editor_birak_turu("") == BirakTuru::Yok);
  char kok[512], kay[700], proje[700], y[900], rel[128], err[400];
  CHECK(test::tmp_mkdir(kok, sizeof kok, "dosya_aktar"));
  std::snprintf(kay, sizeof kay, "%s/kaynak", kok);
  std::snprintf(proje, sizeof proje, "%s/proje", kok);
  CHECK(platform::fs_mkdir_p(kay) && platform::fs_mkdir_p(proje));
  auto yaz = [](const char *p, const char *m) { if (std::FILE *f = std::fopen(p, "wb")) { std::fputs(m, f); std::fclose(f); } };
  auto oku = [](const char *p, char *o, size_t n) { o[0] = 0; if (std::FILE *f = std::fopen(p, "rb")) { o[std::fread(o, 1, n - 1, f)] = 0; std::fclose(f); } };
  char p[1100], ic[64];
  // Ilk kopya: bosluk '_' olur, dokular/ yaratilir, kaynak yerinde.
  std::snprintf(y, sizeof y, "%s/Tas Zemin.png", kay); yaz(y, "BIR");
  bool ayni = true;
  CHECK(app::editor_dosya_ice_aktar(y, proje, "dokular", rel, sizeof rel, &ayni, err, sizeof err) && !ayni && !std::strcmp(rel, "dokular/Tas_Zemin.png"));
  std::snprintf(p, sizeof p, "%s/%s", proje, rel); oku(p, ic, sizeof ic); CHECK(!std::strcmp(ic, "BIR"));
  oku(y, ic, sizeof ic); CHECK(!std::strcmp(ic, "BIR"));
  // Ayni icerik tekrar: yeniden kullanilir, yeni dosya yok.
  CHECK(app::editor_dosya_ice_aktar(y, proje, "dokular", rel, sizeof rel, &ayni, err, sizeof err) && ayni && !std::strcmp(rel, "dokular/Tas_Zemin.png"));
  std::snprintf(p, sizeof p, "%s/dokular/Tas_Zemin_2.png", proje); CHECK(::access(p, F_OK) != 0);
  // KONTROL: ayni ad, FARKLI icerik -> "_2"; ilk dosya ezilmez.
  yaz(y, "IKI");
  CHECK(app::editor_dosya_ice_aktar(y, proje, "dokular", rel, sizeof rel, &ayni, err, sizeof err) && !ayni && !std::strcmp(rel, "dokular/Tas_Zemin_2.png"));
  std::snprintf(p, sizeof p, "%s/dokular/Tas_Zemin.png", proje); oku(p, ic, sizeof ic); CHECK(!std::strcmp(ic, "BIR"));
  std::snprintf(p, sizeof p, "%s/dokular/Tas_Zemin_2.png", proje); oku(p, ic, sizeof ic); CHECK(!std::strcmp(ic, "IKI"));
  // Ses klibi tavani 32: "sesler/" + uzun Turkce ad kisaltilir, uzanti kalir, UTF-8 harfi bolunmez. Ad, kok tavaninin (20 bayt)
  // 'c'nin (2 bayt) ORTASINA dusecegi sekilde secildi: geri adim olmasa yarim harf kalirdi.
  std::snprintf(y, sizeof y, "%s/R\xC3\xBCzgar\xC4\xB1n u\xC4\x9Fultus\xC3\xA7u gece.wav", kay); yaz(y, "RIFF");
  char srel[32];
  CHECK(app::editor_dosya_ice_aktar(y, proje, "sesler", srel, sizeof srel, &ayni, err, sizeof err));
  const size_t sl = std::strlen(srel);
  CHECK(sl <= 31 && sl > 12 && !std::strncmp(srel, "sesler/R", 8) && !std::strcmp(srel + sl - 4, ".wav"));
  CHECK(!std::strcmp(srel, "sesler/R\xC3\xBCzgar\xC4\xB1n_u\xC4\x9Fultus.wav"));
  bool utf8_tam = true; // kesilen yerden once tamamlanmamis cok baytli harf yok
  for (size_t i = 0; i + 4 < sl; i++) {
    const unsigned char c = (unsigned char)srel[i];
    const int uz = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
    for (int k = 1; k < uz; k++) utf8_tam = utf8_tam && i + (size_t)k < sl - 4 && (((unsigned char)srel[i + k]) & 0xC0) == 0x80;
  }
  CHECK(utf8_tam);
  std::snprintf(p, sizeof p, "%s/%s", proje, srel); oku(p, ic, sizeof ic); CHECK(!std::strcmp(ic, "RIFF"));
  // Yok olan kaynak / bos alt dizin reddedilir.
  std::snprintf(y, sizeof y, "%s/yok.png", kay);
  CHECK(!app::editor_dosya_ice_aktar(y, proje, "dokular", rel, sizeof rel, &ayni, err, sizeof err) && std::strstr(err, "bulunamad"));
  CHECK(!app::editor_dosya_ice_aktar(y, proje, "", rel, sizeof rel, &ayni, err, sizeof err));
  std::printf("    [bilgi] dosya ice aktar: bosluk->_, ayni icerik yeniden, farkli icerik _2, uzun ses adi -> %s\n", srel);
}
