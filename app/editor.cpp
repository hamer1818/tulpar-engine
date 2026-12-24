// engine_editor — masaustu editor (GLFW dlopen pencere) ya da headless.
//   engine_editor [--scene x.sahne] [--headless N --out x.ppm] [--size WxH] [--validation] [--komut anahtar]
//   engine_editor --surum                     surum + platform, cikar
//   engine_editor --guncelleme denetle|kur|android  editor ici guncelleme (android: A7 kiti), PENCERESIZ (app/editor_update.hpp)
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "app/editor_app.hpp"
#include "app/editor_fabrika.hpp"
#include "app/editor_masaustu.hpp"
#include "app/editor_update.hpp"
#include "content/image.hpp"
#include "core/build_info.hpp"
#include "platform/paths.hpp"
#include "platform/startup_report.hpp"
#include "platform/window.hpp"

using namespace tulpar::engine;

namespace {
const char *const *w_exts(void *user, uint32_t *n) { return static_cast<platform::Window *>(user)->required_instance_extensions(n); }
bool w_surface(void *user, rhi::VkApi &, VkInstance inst, VkSurfaceKHR *out) {
  void *s = nullptr;
  if (!static_cast<platform::Window *>(user)->create_surface((void *)inst, &s)) return false;
  *out = (VkSurfaceKHR)s;
  return true;
}
bool w_poll(void *user, uint32_t *w, uint32_t *h) {
  auto *win = static_cast<platform::Window *>(user);
  win->poll();
  win->framebuffer_size(w, h);
  return !win->should_close();
}
const platform::InputState *w_input(void *user) { return &static_cast<platform::Window *>(user)->input(); }
void w_window_size(void *user, uint32_t *w, uint32_t *h) { static_cast<platform::Window *>(user)->window_size(w, h); }
bool w_set_fullscreen(void *user, bool on) { return static_cast<platform::Window *>(user)->set_fullscreen(on); }
bool w_is_fullscreen(void *user) { return static_cast<platform::Window *>(user)->is_fullscreen(); }
void w_cancel_close(void *user) { static_cast<platform::Window *>(user)->cancel_close(); }
} // namespace

int main(int argc, char **argv) {
  // Pencere, Vulkan ve sahne ACILMADAN once: surum sorgusu ve komut satirindan
  // guncelleme. Ag'a YALNIZ kullanici --guncelleme verince cikilir.
  // Oyun fabrikasi (docs/FABRIKA.md, EDITOR-UYGULAMA-PLANI U3): pencere/Vulkan ACILMADAN.
  //   engine_editor --yeni-oyun <dizin> --kimlik k --onek K --tr "Ad" --en "Name" [--paket p] [--tur arena] [--yon landscape]
  //   engine_editor --kimlik-oner "Oyun Adı"     -> "kimlik ONEK" (formun otomatik doldurmasiyla ayni kural)
  for (int i = 1; i < argc; i++) {
    if (!std::strcmp(argv[i], "--kimlik-oner") && i + 1 < argc) {
      char k[40], o[16];
      if (!app::fabrika_kimlik_oner(argv[i + 1], k, sizeof k) || !app::fabrika_onek_oner(k, o, sizeof o)) {
        std::fprintf(stderr, "kimlik onerilemedi: '%s'\n", argv[i + 1]);
        return 2;
      }
      std::printf("%s %s\n", k, o);
      return 0;
    }
    if (!std::strcmp(argv[i], "--yeni-oyun") && i + 1 < argc) {
      app::FabrikaIstek r;
      r.dizin = argv[i + 1];
      for (int j = 1; j + 1 < argc; j++) {
        const char *a = argv[j], *v = argv[j + 1];
        if (!std::strcmp(a, "--kimlik")) r.kimlik = v;
        else if (!std::strcmp(a, "--onek")) r.onek = v;
        else if (!std::strcmp(a, "--tr")) r.tr = v;
        else if (!std::strcmp(a, "--en")) r.en = v;
        else if (!std::strcmp(a, "--paket")) r.paket = v;
        else if (!std::strcmp(a, "--tur")) r.tur = v;
        else if (!std::strcmp(a, "--yon")) r.yon = v;
      }
      const app::FabrikaSonuc s = app::fabrika_uret(r);
      if (!s.ok) { std::fprintf(stderr, "HATA: %s\n", s.hata); return 2; }
      std::printf("iskelet: %s (tur %s, paket %s, onek %s, %u dosya)\n", r.dizin, r.tur, s.paket, r.onek, s.dosya);
      if (!s.motor) std::fprintf(stderr, "UYARI: .motor baglanamadi: projede TULPAR_ENGINE_DIR=<motor> tools/ortam.sh\n");
      return 0;
    }
  }
  for (int i = 1; i < argc; i++) {
    // Masaustu kaydi (U7b): menu girdisi + ikon + .sahne turu, PENCERESIZ. XDG_DATA_HOME ile yonlenir.
    if (!std::strcmp(argv[i], "--masaustu-kaydet")) {
      const app::MasaustuSonuc s = app::masaustu_kaydet(i + 1 < argc ? argv[i + 1] : nullptr, true);
      if (!s.ok) { std::fprintf(stderr, "HATA: %s\n", s.hata); return s.desteklenmiyor ? 3 : 2; }
      std::printf("masaustu: %u dosya %s altina yazildi (%s)\n", s.dosya, s.veri_dizini, app::kMasaustuKimlik);
      return 0;
    }
    if (!std::strcmp(argv[i], "--surum")) return app::update_cli_version();
    if (!std::strcmp(argv[i], "--guncelleme")) return app::update_cli(i + 1 < argc ? argv[i + 1] : nullptr);
  }
  app::EditorOptions o;
  o.argc = argc;
  o.argv = argv;
  for (int i = 1; i < argc; i++) {
    if (!std::strcmp(argv[i], "--headless") && i + 1 < argc) o.headless_frames = (uint32_t)std::atoi(argv[++i]);
    else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) o.out_path = argv[++i];
    else if (!std::strcmp(argv[i], "--size") && i + 1 < argc) { unsigned w = 0, h = 0; if (std::sscanf(argv[++i], "%ux%u", &w, &h) == 2) { o.width = w; o.height = h; } }
    else if (!std::strcmp(argv[i], "--validation")) o.validation = true;
    else if (!std::strcmp(argv[i], "--scene") && i + 1 < argc) o.scene_path = argv[++i];
    else if (!std::strcmp(argv[i], "--komut") && i + 1 < argc) o.command = argv[++i];
    else if (!std::strcmp(argv[i], "--ux-rapor") && i + 1 < argc) o.ux_rapor = argv[++i];
    else if (!std::strcmp(argv[i], "--karsilama")) o.karsilama = true;
    else if (!std::strcmp(argv[i], "--kip") && i + 1 < argc) o.kip = argv[++i];
    else if (!std::strcmp(argv[i], "--tur")) o.tur = true;
    else if (!std::strcmp(argv[i], "--kapisiz")) o.kapisiz = true;
    else if (!std::strcmp(argv[i], "--surucu") && i + 1 < argc) o.surucu = argv[++i];
    else if (!std::strcmp(argv[i], "--surucu-canli") && i + 1 < argc) { o.surucu = argv[++i]; o.surucu_canli = true; }
    else if (!std::strcmp(argv[i], "--surucu-dizin") && i + 1 < argc) o.surucu_dizin = argv[++i];
    else if (!std::strcmp(argv[i], "--arac") && i + 1 < argc) o.arac = argv[++i];
    else if (!std::strcmp(argv[i], "--yardim") && i + 1 < argc) o.yardim = argv[++i];
    else if (!std::strcmp(argv[i], "--tur-adim") && i + 1 < argc) { o.tur = true; o.tur_adim = std::atoi(argv[++i]); }
    else if (!std::strcmp(argv[i], "--karsilama-yeni") && i + 1 < argc) { o.karsilama_yeni = argv[++i]; o.karsilama = true; }
    else if (!std::strcmp(argv[i], "--kod") && i + 1 < argc) o.kod_dosyasi = argv[++i];
    else if (!std::strcmp(argv[i], "--proje") && i + 1 < argc) o.kod_proje = argv[++i];
    else if (!std::strcmp(argv[i], "--kutuphane") && i + 1 < argc) o.kod_kutuphane = argv[++i];
    else if (!std::strncmp(argv[i], "-psn_", 5)) continue;   // macOS Finder'in surec numarasi
    else if (argv[i][0] != '-' && argv[i][0] && !o.scene_path) o.scene_path = argv[i];   // dosya yoneticisi: `engine_editor X.sahne`
    else {
      // Eskiden SESSIZCE yok sayiliyordu: `--headles 3` pencere aciyor, `engine_editor oyun.sahne` (masaustu kaydinin
      // cift tikla calistirdigi bicim) baska bir sahneyi aciyordu. Cikis 0 oldugu icin bir betik/ajan fark edemiyordu.
      std::fprintf(stderr, "engine_editor: %s: %s\n", argv[i][0] == '-' ? "bilinmeyen secenek ya da eksik deger" : "fazla arguman", argv[i]);
      return 2;
    }
  }
  if (std::getenv("TULPAR_ENGINE_VK_VALIDATION")) o.validation = true;
  // Surucu her zaman penceresiz (pencere acmadan dogrulama) ve yerlesik kapilar KOSMAZ (sahte tiklama
  // karelerine karisirlar); kare sayisi sinir degil — surucu `cik` der.
  if (o.surucu) { if (!o.headless_frames) o.headless_frames = 1; o.kapisiz = true; }
  if (o.headless_frames > 0) return app::editor_run(o, nullptr);
  platform::Window win;
  platform::WindowConfig wc;
  // Baslikta surum: kullanici hangi paketi calistirdigini gorur (hata
  // bildiriminde ilk soru). Kaynak derlemesinde surum bos, baslik eskisi gibi.
  char title[64];
  const char *surum = build_version();
  std::snprintf(title, sizeof title, surum[0] ? "Tulpar Editor %s" : "Tulpar Editor", surum);
  if (o.kod_dosyasi) { // bagimsiz kod penceresi: baslikta dosya adi (gorev cubugunda ayirt edilsin)
    const char *ad = o.kod_dosyasi;
    for (const char *q = o.kod_dosyasi; *q; q++) if (*q == '/' || *q == '\\') ad = q + 1;
    std::snprintf(title, sizeof title, "%.40s \xE2\x80\x94 Tulpar Kod", ad);
  }
  wc.width = o.width; wc.height = o.height; wc.title = title;
  // Masaustu kimligi + pencere ikonu (U7b). Ikon bulunamazsa pencere ikonsuz acilir, sebep stderr'de.
  wc.app_id = app::kMasaustuKimlik;
  content::ImageRgba ikon;
  {
    char yol[1024], e[256];
    if (platform::asset_path(yol, sizeof yol, app::kEditorIkonu) && content::image_load_file(yol, &ikon, e, sizeof e)) {
      wc.icon_rgba = ikon.px; wc.icon_w = ikon.w; wc.icon_h = ikon.h;
    } else {
      std::fprintf(stderr, "[editor] pencere ikonu yuklenemedi: %s\n", yol);
    }
  }
  // AppImage ilk acilista (ya da tasindiysa) kendini menuye/dosya turune kaydeder: AppImage tek
  // dosya, kurulum adimi yok — kullanici onu calistirinca "uygulama" olmali (K3).
  if (std::getenv("APPIMAGE")) {
    char exe[1024];
    if (app::masaustu_exe(exe, sizeof exe) && !app::masaustu_kayitli(exe)) {
      const app::MasaustuSonuc s = app::masaustu_kaydet(exe, true);
      if (s.ok) std::printf("[editor] masaustu kaydi: %u dosya (%s)\n", s.dosya, s.veri_dizini);
      else std::fprintf(stderr, "[editor] masaustu kaydi yapilamadi: %s\n", s.hata);
    }
  }
  // Hata IKI yere: stderr (degismedi) + <ikili dizini>/engine_hata.log.
  // .exe'ye cift tiklayan kullanici konsolu goremez; gunluk onun icin.
  if (!win.open(wc)) { platform::startup_failure("pencere: %s", win.last_error()); return 1; }
  app::EditorHost host;
  host.user = &win;
  host.instance_extensions = w_exts;
  host.create_surface = w_surface;
  host.poll = w_poll;
  host.input = w_input;
  host.window_size = w_window_size;
  host.set_fullscreen = w_set_fullscreen;
  host.is_fullscreen = w_is_fullscreen;
  host.cancel_close = w_cancel_close;
  int rc = app::editor_run(o, &host);
  win.close();
  content::image_free(ikon);
  return rc;
}
