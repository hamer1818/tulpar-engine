// L6 BRIDGE — platform host sozlesmesi (kopru cekirdegi ile masaustu/Android
// hostlari arasinda). Masaustu: desktop_host.cpp (platform::Window, GLFW dlopen).
// Android: android_host.cpp (NativeActivity, native_app_glue). Cekirdek
// (engine_api.cpp) yalniz bu arayuzu gorur.
#pragma once
#include <cstdint>

#include <vulkan/vulkan.h>

#include "platform/touch.hpp"
#include "platform/window.hpp"
#include "rhi/vk_api.hpp"

namespace tulpar::engine::bridge {

enum class HostPoll : uint8_t { Run, NoWindow, WindowChanged, Quit };

// Sistem tuslari ve yasam dongusu (Android host'u doldurur; masaustunde yok).
struct HostSystem {
  uint32_t back_presses = 0; // birikimli geri basisi (bridge/android_lifecycle.hpp BackKeyLatch)
  bool back_down = false;
  // Uygulama arka planda (Android APP_CMD_PAUSE .. APP_CMD_RESUME). Cekirdek
  // gecisi kare basinda gorur ve sesi durdurur/surdurur (Geri bildirim #9).
  bool paused = false;
  uint32_t low_memory = 0; // APP_CMD_LOW_MEMORY sayisi
  // Guvenli alan (Geri bildirim #17): ekran centigi (DisplayCutout) pencerenin
  // ICINE dusuyorsa kenar basina bosluk, PENCERE pikselinde; `inset_w/h` olcunun
  // alindigi pencere boyu (cekirdek mantiksal boya olcekler). Centik yoksa ya da
  // sistem pencereyi centikten uzak tutuyorsa (varsayilan tema) hepsi 0.
  int32_t inset_l = 0, inset_t = 0, inset_r = 0, inset_b = 0;
  uint32_t inset_w = 0, inset_h = 0;
  // HATA AYIKLAMA HIZLI SARMA: yalniz hata ayiklanabilir (debug) APK'da host
  // `debug.tulpar.hiz` ozelligini okur (kare basina degil, ~yarim saniyede bir:
  // oturum ortasinda `setprop debug.tulpar.hiz 1` ile normal hiza donulur).
  // 0 = yok (yayin derlemesi ya da ozellik bos): cekirdek dokunmaz.
  float debug_speed = 0.0f;
};

struct BridgeHost {
  void *user = nullptr;
  const char *const *(*instance_extensions)(void *user, uint32_t *count) = nullptr;
  bool (*create_surface)(void *user, rhi::VkApi &api, VkInstance instance, VkSurfaceKHR *out) = nullptr;
  HostPoll (*poll)(void *user, uint32_t *w, uint32_t *h) = nullptr;
  const platform::TouchState *(*touch)(void *user) = nullptr;   // null = dokunmatik yok
  const platform::InputState *(*input)(void *user) = nullptr;   // null = klavye/fare yok
  void (*close)(void *user) = nullptr;
  const HostSystem *(*system)(void *user) = nullptr; // null = sistem tusu / yasam dongusu yok
  // Geri tusunu OYUNA bagla (Geri bildirim #8): true iken host olayi TUKETIR,
  // sistem etkinligi kapatmaz. Oyun geri tusunu ilk sordugunda cekirdek kurar.
  void (*back_to_game)(void *user, bool on) = nullptr;
  // Metin girisi (WoE M3, 2026-11-08). soft_keyboard: ekran klavyesini ac/kapat (null = fiziksel klavye
  // varsayilir, masaustu). text_chars: son cagridan beri yazilan kod noktalarini cikarir (8 = silme,
  // 10 = enter); null ise cekirdek InputState::chars + tus kenarlarini kullanir (masaustu).
  void (*soft_keyboard)(void *user, bool on) = nullptr;
  uint32_t (*text_chars)(void *user, uint32_t *out, uint32_t cap) = nullptr;
};

// Teshis raporu (yayin adimi 6, teng_report_*): host rapor DIZININI (cokme
// raporlariyla ayni), cihaz tanimini ve varsa metin paylasim yolunu verir
// (Android: ACTION_SEND secicisi; oyuncu hedefi secer, ag yok). Masaustu
// cagirmaz: dizin TULPAR_ENGINE_RAPOR ya da ".", cihaz uname, paylasim yok.
// dir == nullptr: raporu kapatir (testler).
void bridge_report_host(const char *dir, const char *device, bool (*share_text)(const char *subject, const char *text));
// Cokme raporu ek govdesinin aynisini fd'ye yazar (surum, cihaz, son log
// satirlari; async-signal-safe). Testler icin disari acik.
void bridge_report_crash_extra(int fd);

// Ag (teng_net_wifi_lock): Android host WifiManager.MulticastLock al/birak yolunu
// verir (yayin paketlerini suzen Wi-Fi surucusu icin). Masaustu cagirmaz: kilit
// gerekmez, teng_net_wifi_lock 1 doner. nullptr: kapat (testler).
void bridge_net_host(bool (*wifi_lock)(bool on));

// Yerel bildirim (teng_notify, WoE M6): Android host bildirim cubuguna yazma + izin (POST_NOTIFICATIONS)
// yolunu verir. Masaustu cagirmaz: teng_notify bilgi satiri yazar, sayar ve 1 doner. nullptr: kapat (testler).
void bridge_notify_host(bool (*post)(const char *title, const char *text, int id), int (*permission)(bool request));
// Zamanli bildirim (teng_notify_at/_cancel/_due, KOPRU §15.1): Android host AlarmManager yolunu verir (Java
// sinifi dev.tulparlang.engine.ZamanliBildirim; APK'da yoksa at 0). Masaustu vermez: motor kendi tablosunda
// tutar (bildirim cubugu yok; penceresiz dogrulama icin). nullptr: kapat (testler).
// at: 1 kuruldu / 0 hata; cancel: id < 0 hepsi, iptal edilen sayi (-1 hata); due: kalan sn, yoksa -1.
void bridge_notify_sched_host(int (*at)(const char *title, const char *text, int id, int delay_s),
                              int (*cancel)(int id), int (*due)(int id));
// Testler: masaustu zamanli tablosunun saati (duvar sn). 0 = gercek saat.
void bridge_notify_test_clock(long long now_s);

// Baglanti ac (teng_open_url): Android host Intent(ACTION_VIEW) yolunu verir. Masaustu vermez: teng_open_url
// bilgi satiri yazar ve 0 doner (oyun adresi ekranda gosterir). nullptr: kapat (testler).
void bridge_url_host(bool (*open_url)(const char *url));

// Google ile giris (teng_google_*, KOPRU §16): Android host Credential Manager yolunu verir (Java sinifi
// dev.tulparlang.engine.GoogleGiris; APK'da yoksa start -1). Masaustu vermez. nullptr: kapat (testler).
void bridge_google_host(int (*start)(const char *client), int (*poll)(char *tok, size_t tcap, char *err, size_t ecap), void (*reset)());

// Google Play Oyunlar (teng_pgs_*, KOPRU §17): Android host Play Games Services v2 yolunu verir (Java sinifi
// dev.tulparlang.engine.PlayOyunlar; APK'da yoksa signin -1). open: data nullptr = oku, degilse yaz.
// Masaustu vermez. nullptr: kapat (testler).
void bridge_pgs_host(int (*signin)(int interactive), int (*poll_signin)(char *player, size_t pcap, char *err, size_t ecap),
                     int (*open)(const char *name, const char *data, const char *desc, int progress),
                     int (*poll_op)(char *data, size_t dcap, char *err, size_t ecap), void (*op_reset)());

// Play uygulama ici degerlendirme (teng_review_*, KOPRU §17.1): Android host In-App Review akisini verir (Java
// sinifi dev.tulparlang.engine.PlayDegerlendirme; APK'da yoksa start -1). poll: 1 suruyor, 2 bitti, 4 hata.
// Masaustu vermez. nullptr: kapat (testler).
void bridge_review_host(int (*start)(), int (*poll)(char *err, size_t ecap));

// Para test saglayicisi (teng_ads_init/teng_iap_init "test") izni. Masaustunde
// varsayilan ACIK; Android'de KAPALI ve host yalniz hata ayiklanabilir APK'da acar:
// yayin APK'sinda sahte reklam/bedava satin alma oyuncuya gorunmesin.
void bridge_store_test_allowed(bool on);

// Platform dosyasi saglar. false: pencere acilamadi (sebep err'e, cap bayt).
bool bridge_host_open(BridgeHost *out, const char *title, uint32_t w, uint32_t h, char *err, size_t err_cap);
void bridge_host_close(BridgeHost *h);

// Testler: teng_init'in penceresini platform yerine bu acar (pencere olaylarini
// kurulumun ORTASINDA verebilen sahte host; Tuzaklar 8fj). nullptr: platforma don.
void bridge_host_test_open(bool (*open)(BridgeHost *out));

} // namespace tulpar::engine::bridge
