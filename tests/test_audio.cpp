// Ses (Faz 4 ilk dilim): karistirici belirlenimli ve olculebilir (RMS, tepe,
// bitis), null arka ucta cihaz callback'i gercekten kosuyor (kare sayisi
// artar; pozitif kontrol: sessiz karistiricinin tepesi 0), gercek cihaz varsa
// acilir (yoksa ATLANDI, gorunur).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <unistd.h>

#include "audio/clip.hpp"
#include "audio/device.hpp"
#include "audio/dsp.hpp"
#include "audio/mixer.hpp"
#include "audio/spatial.hpp"
#include "core/memory/alloc_gate.hpp"
#include "core/memory/arena.hpp"
#include "platform/thread.hpp"
#include "platform/time.hpp"
#include "sim/physics.hpp" // okluzyon isini: testler her katmani gorebilir
#include "tests/test.hpp"

using namespace tulpar::engine;
using namespace tulpar::engine::test;

ENGINE_TEST(audio_mixer_levels_are_deterministic) {
  static SystemArena sys;
  if (!sys.reserve(8u << 20, "audio")) { CHECK(false); return; }
  audio::Clip a, b;
  CHECK(audio::clip_sine(sys, 440.0f, 0.5f, 48000, 0.5f, &a));
  CHECK(audio::clip_sine(sys, 880.0f, 0.1f, 48000, 0.25f, &b));
  audio::Mixer mx;
  mx.init(48000, 2);
  static float out[4800 * 2];
  audio::VoiceHandle va = mx.play(&a, 1.0f, false);
  audio::VoiceHandle vb = mx.play(&b, 1.0f, false);
  CHECK(va.valid() && vb.valid());
  mx.render(out, 4800); // 100 ms: a + b (b tam bu blokta biter: 4800 kare = 0.1 s)
  double sum = 0;
  for (uint32_t i = 0; i < 4800; i++) sum += (double)out[i * 2] * out[i * 2];
  const double rms = std::sqrt(sum / 4800.0);
  audio::MixerStats st = mx.stats();
  std::printf("    [bilgi] 2 ses (0.5 + 0.25 genlik): RMS %.4f (beklenen ~%.4f), tepe %.3f, aktif %u, kare %llu\n", rms,
              std::sqrt(0.125 + 0.03125), st.peak, st.voices_active, (unsigned long long)st.frames_rendered);
  CHECK(std::fabs(rms - std::sqrt(0.125 + 0.03125)) < 0.01);
  CHECK(st.peak > 0.5f && st.peak <= 0.75f);
  CHECK(st.frames_rendered == 4800);
  mx.render(out, 4800); // b bitti: yalniz a
  st = mx.stats();
  CHECK(st.voices_active == 1);
  mx.stop(va);
  mx.render(out, 480);
  st = mx.stats();
  float peak_after = st.peak;
  CHECK(st.voices_active == 0 && peak_after == 0.0f);
  // Kanal kopyasi: mono klip her iki kanala.
  mx.play(&a, 0.5f, true);
  mx.render(out, 480);
  bool stereo_same = true;
  for (uint32_t i = 0; i < 480; i++) if (out[i * 2] != out[i * 2 + 1]) stereo_same = false;
  CHECK(stereo_same);
  // Sert sinir: 8 tam genlikli ses toplami [-1,1] disina cikmaz.
  audio::Clip loud;
  CHECK(audio::clip_sine(sys, 100.0f, 0.05f, 48000, 1.0f, &loud));
  mx.stop_all();
  for (int i = 0; i < 8; i++) mx.play(&loud, 1.0f, true);
  mx.render(out, 480);
  st = mx.stats();
  CHECK(st.peak <= 1.0f && st.voices_active == 8);
}

ENGINE_TEST(audio_null_device_runs_callbacks) {
  static SystemArena sys;
  if (!sys.reserve(8u << 20, "audio_dev")) { CHECK(false); return; }
  audio::Mixer mx;
  audio::AudioDevice dev;
  audio::DeviceConfig cfg;
  cfg.null_backend = true;
  bool ok = dev.init(mx, cfg);
  if (!ok) std::printf("    [bilgi] null cihaz: %s\n", dev.last_error());
  CHECK(ok);
  if (!ok) return;
  audio::Clip a;
  CHECK(audio::clip_sine(sys, 440.0f, 2.0f, mx.rate(), 0.5f, &a));
  // POZITIF KONTROL: ses yokken callback kosar ama tepe 0.
  platform::thread_sleep_us(150000);
  audio::MixerStats st0 = mx.stats();
  mx.play(&a, 1.0f, true);
  platform::thread_sleep_us(250000);
  audio::MixerStats st1 = mx.stats();
  std::printf("    [bilgi] null cihaz %s %u Hz %u kanal, periyot %u kare: sessiz %llu callback tepe %.2f -> sesli +%llu callback tepe %.2f\n",
              dev.info().backend, dev.info().sample_rate, dev.info().channels, dev.info().period_frames,
              (unsigned long long)st0.callbacks, st0.peak, (unsigned long long)(st1.callbacks - st0.callbacks), st1.peak);
  CHECK(st0.callbacks > 0 && st0.peak == 0.0f);
  CHECK(st1.callbacks > st0.callbacks && st1.peak > 0.4f);
  dev.shutdown();
}

// Geri bildirim #9: Android'de uygulama arka plana gecince AAudio akisi `started`
// kaliyordu. AudioDevice::pause/resume cihazi gercekten DURDURUYOR mu: duraklamada
// callback sayaci sabit, donuste yine artiyor; ikinci pause/resume zararsiz.
// KONTROL: duraklatmadan ayni bekleme callback sayacini artirir (olcu calisiyor).
ENGINE_TEST(audio_device_pause_stops_callbacks_resume_restarts) {
  audio::Mixer mx;
  audio::AudioDevice dev;
  audio::DeviceConfig cfg;
  cfg.null_backend = true;
  if (!dev.init(mx, cfg)) { std::printf("    [bilgi] null cihaz: %s\n", dev.last_error()); CHECK(false); return; }
  platform::thread_sleep_us(100000);
  const uint64_t c0 = mx.stats().callbacks;
  platform::thread_sleep_us(100000);
  const uint64_t c1 = mx.stats().callbacks; // KONTROL: duraklamasiz artar
  CHECK(dev.pause() && dev.paused() && dev.ok());
  CHECK(dev.pause()); // ikinci kez: zararsiz
  const uint64_t c2 = mx.stats().callbacks;
  platform::thread_sleep_us(150000);
  const uint64_t c3 = mx.stats().callbacks; // duraklamada sabit
  CHECK(dev.resume() && !dev.paused());
  CHECK(dev.resume());
  platform::thread_sleep_us(150000);
  const uint64_t c4 = mx.stats().callbacks;
  std::printf("    [bilgi] ses duraklatma: calisirken +%llu callback / 100 ms, durakliyken +%llu / 150 ms, donuste +%llu / 150 ms\n",
              (unsigned long long)(c1 - c0), (unsigned long long)(c3 - c2), (unsigned long long)(c4 - c3));
  CHECK(c1 > c0);
  CHECK(c3 == c2);
  CHECK(c4 > c3);
  dev.shutdown();
  CHECK(!dev.paused() && !dev.pause() && !dev.resume()); // kapali cihaz: false, cokme yok
}

// KAPI (Tuzaklar 8ey): bu platformun denedigi HER arka uc miniaudio'da derlenmis
// olmali. Donanim gerektirmez — "cihaz yok" ile "kod sesi hic acamiyor" burada
// ayrilir. 2026-12-03'e kadar Windows listesi PulseAudio + ALSA idi (#else dali);
// ikisi de Windows'ta derlenmez, ma_context_init "No backend" donuyordu ve asagidaki
// gercek cihaz kapisi her CI kosumunda "ses cihazi yok" diye ATLANDI — ortam eksigi
// gibi gorundu, kod hatasiydi.
// KONTROL: baska platformun arka ucu "derlenmemis" donmeli (olcum gercekten false
// gorebiliyor), bilinmeyen ad false, Null her yerde derlenmis.
ENGINE_TEST(audio_platform_backends_are_compiled_in) {
  audio::PlatformBackend pb[audio::kMaxPlatformBackends];
  const uint32_t n = audio::platform_backends(pb, audio::kMaxPlatformBackends);
  CHECK(n >= 1 && n <= audio::kMaxPlatformBackends);
  uint32_t derlenmis = 0;
  for (uint32_t i = 0; i < n && i < audio::kMaxPlatformBackends; i++) {
    std::printf("    [bilgi] arka uc %u: %s %s\n", i, pb[i].name ? pb[i].name : "?",
                pb[i].compiled ? "derlenmis" : "DERLENMEMIS -> bu platformda ses yok");
    CHECK(pb[i].name != nullptr);
    CHECK(pb[i].compiled);
    if (pb[i].compiled) derlenmis++;
    CHECK(!pb[i].name || std::strcmp(pb[i].name, "Null") != 0); // null gercek arka uc sayilmaz
  }
  CHECK(derlenmis == n);
  // KONTROLLER
  CHECK(audio::backend_compiled("Null"));
  CHECK(!audio::backend_compiled("boyle-bir-arka-uc-yok"));
#if defined(__ANDROID__)
  const char *yabanci = "WASAPI";
#else
  const char *yabanci = "AAudio";
#endif
  CHECK(!audio::backend_compiled(yabanci));
  std::printf("    [bilgi] kontrol: %s bu ikilide derlenmemis (beklenen)\n", yabanci);
}

ENGINE_TEST(audio_default_device_opens) {
  static SystemArena sys;
  if (!sys.reserve(8u << 20, "audio_real")) { CHECK(false); return; }
  audio::Mixer mx;
  audio::AudioDevice dev;
  audio::DeviceConfig cfg;
  if (!dev.init(mx, cfg)) {
    // Sebep atlama satirina GIRER: "No backend" (kod) ile "aygit yok" (ortam) CI
    // ozetinde ayni cumleye ezilmesin (Tuzaklar 8ey). Kod tarafi yukaridaki kapida.
    static char neden[192];
    std::snprintf(neden, sizeof neden, "ses cihazi acilamadi (%s) — gercek cihaz yolu kosmadi", dev.last_error());
    skip(neden);
    return;
  }
  // GENLIK BILEREK DUYULMAZ.
  //
  // Bu kapi GERCEK ses cihazini aciyor (Linux'ta PulseAudio) — null arka ucla
  // test etmek "ses calisiyor" demez, o yuzden gercek yol kosmali. Ama genlik
  // uzun sure 0.2 idi ve 440 Hz (la notasi) 0.3 saniye CALINIYORDU: takimi her
  // kosturan kisi kulakliginda bir bip duyuyordu (kullanici 2026-09-16'da
  // bildirdi; ajanlar da paralel kosturunca rastgele araliklarla geliyordu).
  //
  // Genlik bu kapinin OLCTUGU sey degil: iddialar "cihaz acildi + geri cagrimlar
  // akti + karistirici gercekten sinyal uretti". 0.0005 (~-66 dBFS) bunlarin
  // ucunu de aynen saglar, duyulmaz. SIFIR YAPILMADI: sifir genlikte tepe de 0
  // olurdu ve "karistirici sayisal sessizlik basiyor" durumu ile "karistirici
  // dogru calisiyor" durumu AYIRT EDILEMEZDI — kapi kor kalirdi.
  //
  // Duymak isteyen: TULPAR_ENGINE_TEST_AUDIBLE=1
  const char *audible = std::getenv("TULPAR_ENGINE_TEST_AUDIBLE");
  const float genlik = (audible && *audible && *audible != '0') ? 0.2f : 0.0005f;
  audio::Clip a;
  CHECK(audio::clip_sine(sys, 440.0f, 0.3f, mx.rate(), genlik, &a));
  // DONGULU CALIYOR — ve bu bir zevk meselesi degil, YARISI kapatiyor.
  //
  // `MixerStats::peak` SON render cagrisinin tepesidir (kumulatif degil,
  // mixer.hpp). Klip dongusuz calinca "olcum aninda klip hala caliyor mu"
  // sorusu cihazin ne kadar ONDEN tampon doldurduguna baglanir. CI macOS'un
  // sanal ses cihazi GERCEK ZAMANDAN HIZLI cekiyor: 200 ms uykuda 33 callback
  // x 480 = 15 840 kare (= 330 ms ses) render etti, yani 0,3 s'lik klip bitti
  // ve son render SESSIZDI -> tepe 0,00000 ve kapi kirmizi (2026-09-16).
  // Ayni kapi bir onceki kosumda 22 callback (220 ms) ile tepe 0,00050 verip
  // GECMISTI — yani "bazen dusen" bir kapiydi ve sebebi gurultu degil yaristi.
  //
  // Donguluyken son render her zaman sinyal tasir; cihazin hizi olcumu
  // etkilemez. Olcumden sonra susturuluyor.
  mx.play(&a, 1.0f, true);
  platform::thread_sleep_us(200000);
  audio::MixerStats st = mx.stats();
  mx.stop_all();
  std::printf("    [bilgi] cihaz %s '%s' %u Hz %u kanal periyot %u: %llu callback, %llu kare, tepe %.5f (genlik %.4f%s)\n",
              dev.info().backend, dev.info().name, dev.info().sample_rate, dev.info().channels, dev.info().period_frames,
              (unsigned long long)st.callbacks, (unsigned long long)st.frames_rendered, st.peak, genlik,
              (audible && *audible && *audible != '0') ? ", DUYULUR" : ", duyulmaz");
  CHECK(st.callbacks > 0);
  // Tepe > 0: karistirici sayisal sessizlik degil GERCEK sinyal uretti.
  // Genlik dusurulunce bu iddia ONEM KAZANDI — yoksa "sessiz cal, yesil gec"
  // yolu acik kalirdi.
  CHECK(st.peak > 0.0f);
  dev.shutdown();
}

// ============================================================================
// Faz 4 — uzamsal ses / DSP / okluzyon kapilari. Hepsi ANALITIK (beklenen deger
// hesaplanabilir) ve hepsinin POZITIF KONTROLU var: ayni yol, tek degisken
// kapali -> etki KAYBOLMALI. Tek degiskenli olcum icin ilgisiz ozellikler
// (sonum/panlama/golge) kapatiliyor.
// ============================================================================
namespace {
constexpr uint32_t kRate = 48000;
constexpr uint32_t kBlock = 4800; // 100 ms
float g_out[kBlock * 2];

double chan_rms(const float *buf, uint32_t frames, uint32_t ch, uint32_t c) {
  double s = 0;
  for (uint32_t f = 0; f < frames; f++) { const double v = buf[f * ch + c]; s += v * v; }
  return std::sqrt(s / (double)frames);
}
double buf_peak(const float *buf, uint32_t n) {
  double p = 0;
  for (uint32_t i = 0; i < n; i++) { const double a = buf[i] < 0 ? -buf[i] : buf[i]; if (a > p) p = a; }
  return p;
}
double db(double ratio) { return 20.0 * std::log10(ratio > 1e-12 ? ratio : 1e-12); }

// Bir 3B sesi baslatir, bir blok isinma (tek kutup gecici rejimi + rampa),
// sonraki bloktan kanal RMS'lerini olcer.
void render_spatial(audio::Mixer &mx, const audio::Clip &clip, const audio::SpatialParams &sp, double *l, double *r) {
  mx.stop_all();
  mx.render(g_out, kBlock);
  mx.play_3d(&clip, sp, 1.0f, true);
  mx.render(g_out, kBlock); // isinma
  mx.render(g_out, kBlock); // olcum
  if (l) *l = chan_rms(g_out, kBlock, 2, 0);
  if (r) *r = chan_rms(g_out, kBlock, 2, 1);
}
} // namespace

// KAPI: mesafe iki katina cikinca genlik yariya (-6 dB) — ters-kare enerji.
// KONTROL: distance_attenuation kapaliyken ayni iki mesafe ayni duzeyi verir.
ENGINE_TEST(audio_spatial_distance_attenuation_is_inverse_square) {
  static SystemArena sys;
  if (!sys.reserve(8u << 20, "audio_dist")) { CHECK(false); return; }
  audio::Clip sine;
  CHECK(audio::clip_sine(sys, 440.0f, 1.0f, kRate, 0.5f, &sine));
  audio::Mixer mx;
  mx.init(kRate, 2);
  audio::Listener lis; // konum 0, bakis -Z, yukari +Y
  mx.set_listener(lis);

  audio::SpatialParams sp;
  sp.min_distance = 1.0f;
  sp.max_distance = 1000.0f;
  sp.head_shadow = false; // tek degisken: sonum
  double l4 = 0, r4 = 0, l8 = 0, r8 = 0;
  sp.pos = Vec3{0, 0, -4};
  render_spatial(mx, sine, sp, &l4, &r4);
  sp.pos = Vec3{0, 0, -8};
  render_spatial(mx, sine, sp, &l8, &r8);
  const double ratio = l8 / (l4 > 0 ? l4 : 1e-9);
  std::printf("    [bilgi] sonum: d=4 RMS %.5f -> d=8 RMS %.5f = %.2f dB (beklenen -6.02 dB)\n", l4, l8, db(ratio));
  CHECK(l4 > 0.01);
  CHECK(std::fabs(db(ratio) + 6.02) < 0.3); // +-0.3 dB

  // POZITIF KONTROL: sonum kapali -> mesafe duzeyi DEGISTIRMEZ.
  sp.distance_attenuation = false;
  double c4 = 0, c8 = 0;
  sp.pos = Vec3{0, 0, -4};
  render_spatial(mx, sine, sp, &c4, nullptr);
  sp.pos = Vec3{0, 0, -8};
  render_spatial(mx, sine, sp, &c8, nullptr);
  std::printf("    [bilgi] kontrol (sonum kapali): d=4 %.5f, d=8 %.5f = %.3f dB (beklenen 0)\n", c4, c8,
              db(c8 / (c4 > 0 ? c4 : 1e-9)));
  CHECK(c4 > 0.01 && std::fabs(db(c8 / (c4 > 0 ? c4 : 1e-9))) < 0.05);

  // Pencere: max_distance'ta ve otesinde sessiz (klik olmadan kapanir).
  sp.distance_attenuation = true;
  sp.max_distance = 20.0f;
  sp.pos = Vec3{0, 0, -25};
  double lout = 0;
  render_spatial(mx, sine, sp, &lout, nullptr);
  CHECK(lout < 1e-6);
}

// KAPI: kaynak sagdayken sag kanal enerjisi soldan belirgin yuksek.
// KONTROL: kaynak tam ondeyken iki kanal esit (%5 icinde).
ENGINE_TEST(audio_spatial_panning_favors_the_near_ear) {
  static SystemArena sys;
  if (!sys.reserve(8u << 20, "audio_pan")) { CHECK(false); return; }
  audio::Clip sine;
  CHECK(audio::clip_sine(sys, 440.0f, 1.0f, kRate, 0.5f, &sine));
  audio::Mixer mx;
  mx.init(kRate, 2);
  mx.set_listener(audio::Listener{});

  audio::SpatialParams sp;
  sp.distance_attenuation = false; // tek degisken: panlama
  sp.head_shadow = false;
  double l = 0, r = 0;
  sp.pos = Vec3{10, 0, 0}; // tam sag (+X = cross(forward,up))
  render_spatial(mx, sine, sp, &l, &r);
  std::printf("    [bilgi] panlama sag: sol RMS %.5f, sag RMS %.5f (sabit guc: 0 / 0.3536)\n", l, r);
  CHECK(r > 0.3 && l < 0.02 * r);

  sp.pos = Vec3{-10, 0, 0}; // tam sol
  render_spatial(mx, sine, sp, &l, &r);
  CHECK(l > 0.3 && r < 0.02 * l);

  // POZITIF KONTROL: tam onde -> iki kanal esit (+-%5).
  sp.pos = Vec3{0, 0, -10};
  render_spatial(mx, sine, sp, &l, &r);
  const double diff = std::fabs(l - r) / (l > r ? l : r);
  std::printf("    [bilgi] kontrol (tam onde): sol %.5f, sag %.5f, fark %%%.3f\n", l, r, diff * 100.0);
  CHECK(l > 0.2 && diff < 0.05);
}

// KAPI: karsi kulakta YUKSEK frekans enerjisi dusuk (kafa golgesi — HRTF DEGIL).
// KONTROL: golge kapaliyken kulaklar arasi oran SAF panlama oranina esit.
ENGINE_TEST(audio_head_shadow_dims_the_far_ear_highs) {
  static SystemArena sys;
  if (!sys.reserve(16u << 20, "audio_shadow")) { CHECK(false); return; }
  audio::Clip hi, lo;
  CHECK(audio::clip_sine(sys, 6000.0f, 1.0f, kRate, 0.5f, &hi));
  CHECK(audio::clip_sine(sys, 200.0f, 1.0f, kRate, 0.5f, &lo));
  audio::Mixer mx;
  mx.init(kRate, 2);
  mx.set_listener(audio::Listener{});

  audio::SpatialParams sp;
  sp.distance_attenuation = false;
  sp.pos = Vec3{6, 0, -8}; // azimut x = +0.6: sag tarafta ama sol kanal hala sesli
  // Saf panlama orani (analitik): cos(theta)/sin(theta), theta=(0.6*0.5+0.5)*pi/2
  const double th = (0.6 * 0.5 + 0.5) * (3.14159265358979 * 0.5);
  const double pan_ratio = std::cos(th) / std::sin(th);

  double l_off = 0, r_off = 0, l_on = 0, r_on = 0;
  sp.head_shadow = false;
  render_spatial(mx, hi, sp, &l_off, &r_off);
  sp.head_shadow = true;
  render_spatial(mx, hi, sp, &l_on, &r_on);
  const double ratio_off = l_off / (r_off > 0 ? r_off : 1e-9);
  const double ratio_on = l_on / (r_on > 0 ? r_on : 1e-9);
  std::printf("    [bilgi] 6 kHz, azimut 0.6: golge KAPALI sol/sag %.4f (analitik panlama %.4f) -> golge ACIK %.4f (%.2f dB)\n",
              ratio_off, pan_ratio, ratio_on, db(ratio_on / ratio_off));
  CHECK(std::fabs(ratio_off - pan_ratio) < 0.03);      // KONTROL: kapaliyken saf panlama
  CHECK(ratio_on < 0.6 * ratio_off);                    // KAPI: karsi kulakta HF dustu
  CHECK(r_on > 0.9 * r_off);                            // yakin kulak bozulmadi

  // Ayni golge DUSUK frekansi neredeyse hic etkilemez (filtre HF'ye ozgu).
  double l_lo_off = 0, l_lo_on = 0;
  sp.head_shadow = false;
  render_spatial(mx, lo, sp, &l_lo_off, nullptr);
  sp.head_shadow = true;
  render_spatial(mx, lo, sp, &l_lo_on, nullptr);
  std::printf("    [bilgi] 200 Hz ayni golgede: sol %.5f -> %.5f (%.2f dB)\n", l_lo_off, l_lo_on,
              db(l_lo_on / (l_lo_off > 0 ? l_lo_off : 1e-9)));
  CHECK(l_lo_on > 0.9 * l_lo_off);
}

// KAPI: alcak gecirgen acikken YUKSEK frekansli sinusun RMS'i duser, DUSUK
// frekanslininki neredeyse ayni kalir; limiter tepeyi sinirda tutar.
// KONTROL: her dugum icin "kapali" hali -> etki yok / tepe sinirin ustunde.
ENGINE_TEST(audio_dsp_chain_gain_lowpass_limiter) {
  static float buf[kBlock * 2];
  auto fill = [](float *b, float hz, float amp) {
    const float w = 2.0f * 3.14159265358979f * hz / (float)kRate;
    for (uint32_t f = 0; f < kBlock; f++) { const float s = amp * std::sin(w * (float)f); b[f * 2] = s; b[f * 2 + 1] = s; }
  };

  audio::DspChain ch;
  const int gain = ch.add_gain(0.5f);
  const int lp = ch.add_lowpass(2000.0f);
  const int lim = ch.add_limiter(0.5f);
  CHECK(gain == 0 && lp == 1 && lim == 2 && ch.count() == 3);
  uint8_t ord[8] = {0};
  CHECK(ch.order(ord, 8) == 3 && ord[0] == 0 && ord[1] == 1 && ord[2] == 2);

  // --- Kazanc: tek basina, tam olcum -----------------------------------------
  ch.set_enabled(lp, false);
  ch.set_enabled(lim, false);
  fill(buf, 200.0f, 0.4f);
  const double raw = chan_rms(buf, kBlock, 2, 0);
  ch.process(buf, kBlock, 2, kRate);
  const double after_gain = chan_rms(buf, kBlock, 2, 0);
  std::printf("    [bilgi] DSP kazanc 0.5: RMS %.5f -> %.5f (oran %.4f)\n", raw, after_gain, after_gain / raw);
  CHECK(std::fabs(after_gain / raw - 0.5) < 0.005);

  // --- Alcak gecirgen (2 kHz): 8 kHz duser, 100 Hz kalir ---------------------
  ch.set_enabled(gain, false);
  ch.set_enabled(lp, true);
  fill(buf, 8000.0f, 0.4f);
  ch.process(buf, kBlock, 2, kRate); // isinma
  fill(buf, 8000.0f, 0.4f);
  ch.process(buf, kBlock, 2, kRate);
  const double hi_on = chan_rms(buf, kBlock, 2, 0);
  fill(buf, 100.0f, 0.4f);
  ch.process(buf, kBlock, 2, kRate);
  fill(buf, 100.0f, 0.4f);
  ch.process(buf, kBlock, 2, kRate);
  const double lo_on = chan_rms(buf, kBlock, 2, 0);
  // KONTROL: ayni tampon, filtre kapali.
  ch.set_enabled(lp, false);
  fill(buf, 8000.0f, 0.4f);
  ch.process(buf, kBlock, 2, kRate);
  const double hi_off = chan_rms(buf, kBlock, 2, 0);
  fill(buf, 100.0f, 0.4f);
  ch.process(buf, kBlock, 2, kRate);
  const double lo_off = chan_rms(buf, kBlock, 2, 0);
  std::printf("    [bilgi] DSP alcak gecirgen 2 kHz: 8 kHz %.5f->%.5f (%.2f dB), 100 Hz %.5f->%.5f (%.2f dB)\n",
              hi_off, hi_on, db(hi_on / hi_off), lo_off, lo_on, db(lo_on / lo_off));
  CHECK(hi_on < 0.35 * hi_off); // KAPI: HF belirgin dustu
  CHECK(lo_on > 0.97 * lo_off); // KAPI: LF neredeyse ayni
  CHECK(hi_off > 0.2 && lo_off > 0.2);

  // --- Limiter: tepe sinirda ------------------------------------------------
  ch.set_enabled(lim, true);
  fill(buf, 300.0f, 0.9f);
  ch.process(buf, kBlock, 2, kRate);
  const double peak_on = buf_peak(buf, kBlock * 2);
  fill(buf, 300.0f, 0.9f);
  const double peak_raw = buf_peak(buf, kBlock * 2);
  ch.set_enabled(lim, false);
  ch.process(buf, kBlock, 2, kRate);
  const double peak_off = buf_peak(buf, kBlock * 2);
  std::printf("    [bilgi] DSP limiter (sinir 0.5): giris tepe %.3f -> acik %.4f, KONTROL kapali %.4f\n", peak_raw,
              peak_on, peak_off);
  CHECK(peak_on <= 0.5);       // KAPI
  CHECK(peak_off > 0.5);       // KONTROL: kapaliyken sinir asilir

  // --- Sira VERI: zinciri tersine cevir -------------------------------------
  const uint8_t rev[3] = {2, 1, 0};
  ch.set_order(rev, 3);
  CHECK(ch.order(ord, 8) == 3 && ord[0] == 2 && ord[1] == 1 && ord[2] == 0);
  ch.bypass_all();
  fill(buf, 8000.0f, 0.4f);
  ch.process(buf, kBlock, 2, kRate);
  CHECK(std::fabs(chan_rms(buf, kBlock, 2, 0) - hi_off) < 1e-6); // bos zincir dokunmaz

  // --- Karistiricinin ANA YOLUNA bagli mi? ----------------------------------
  static SystemArena sys;
  if (!sys.reserve(8u << 20, "audio_dsp")) { CHECK(false); return; }
  audio::Clip sine;
  CHECK(audio::clip_sine(sys, 440.0f, 1.0f, kRate, 0.5f, &sine));
  audio::Mixer mx;
  mx.init(kRate, 2);
  mx.play(&sine, 1.0f, true);
  mx.render(g_out, kBlock);
  const double bus_raw = chan_rms(g_out, kBlock, 2, 0);
  const int mg = mx.dsp().add_gain(0.25f);
  CHECK(mg >= 0);
  mx.render(g_out, kBlock);
  const double bus_dsp = chan_rms(g_out, kBlock, 2, 0);
  std::printf("    [bilgi] ana yol DSP (kazanc 0.25): RMS %.5f -> %.5f\n", bus_raw, bus_dsp);
  CHECK(std::fabs(bus_dsp / bus_raw - 0.25) < 0.005);
}

// KAPI: test KENDI fizik dunyasini kurar, dinleyici->kaynak isini atar; duvar
// varken okluzyon 1 ve ses enerjisi duser. KONTROL: duvar kaldirilinca isin
// iskalar, okluzyon 0 ve enerji DUSMEZ.
// Katman notu: audio (L3) sim'i (L4) include etmez — isin BURADA (test/uygulama
// tarafinda) atilir, sonuc set_occlusion ile ses kaynagina PARAMETRE verilir.
ENGINE_TEST(audio_occlusion_follows_a_physics_ray) {
  static SystemArena sys;
  if (!sys.reserve(32u << 20, "audio_occ")) { CHECK(false); return; }
  audio::Clip sine;
  CHECK(audio::clip_sine(sys, 440.0f, 1.0f, kRate, 0.5f, &sine));

  sim::Physics ph;
  sim::PhysicsConfig pcfg;
  pcfg.threads = 1;
  if (!ph.init(sys, pcfg)) { CHECK(false); return; }
  const Vec3 ear{0, 0, 0}, src{0, 0, -10};
  sim::BodyId wall = ph.add_box({4, 4, 0.5f}, {0, 0, -5}, Quat::identity(), false);
  CHECK(wall.valid());
  ph.step(1.0f / 60.0f); // genis faz agaci: yeni govde sorgulanabilsin

  sim::RayHit hit;
  const Vec3 to_src = src - ear;
  const float dist = length(to_src);
  const bool blocked = ph.raycast(ear, to_src, dist, &hit);
  std::printf("    [bilgi] okluzyon isini: engel %s, mesafe %.3f (beklenen 4.5), normal (%.2f %.2f %.2f)\n",
              blocked ? "VAR" : "yok", hit.distance, hit.normal.x, hit.normal.y, hit.normal.z);
  CHECK(blocked && std::fabs(hit.distance - 4.5f) < 0.02f);

  audio::Mixer mx;
  mx.init(kRate, 2);
  mx.set_listener(audio::Listener{});
  audio::SpatialParams sp;
  sp.pos = src;
  sp.distance_attenuation = false; // tek degisken: okluzyon
  sp.head_shadow = false;
  double open_l = 0;
  mx.stop_all();
  mx.render(g_out, kBlock);
  audio::VoiceHandle v = mx.play_3d(&sine, sp, 1.0f, true);
  CHECK(v.valid());
  mx.render(g_out, kBlock);
  mx.render(g_out, kBlock);
  open_l = chan_rms(g_out, kBlock, 2, 0);

  mx.set_occlusion(v, blocked ? 1.0f : 0.0f);
  mx.render(g_out, kBlock); // rampa + filtre isinmasi
  mx.render(g_out, kBlock);
  const double occ_l = chan_rms(g_out, kBlock, 2, 0);
  std::printf("    [bilgi] duvar VAR: RMS %.5f -> %.5f (%.2f dB)\n", open_l, occ_l, db(occ_l / open_l));
  CHECK(open_l > 0.05);
  CHECK(occ_l < 0.35 * open_l); // KAPI: zayifladi (kazanc 0.2 x alcak gecirgen)

  // --- POZITIF KONTROL: duvari kaldir -> isin iskalar, ses DUSMEZ -----------
  ph.remove(wall);
  ph.step(1.0f / 60.0f);
  sim::RayHit miss;
  const bool blocked2 = ph.raycast(ear, to_src, dist, &miss);
  std::printf("    [bilgi] duvar kaldirildi: engel %s\n", blocked2 ? "VAR (BEKLENMEDIK)" : "yok");
  CHECK(!blocked2);
  mx.set_occlusion(v, blocked2 ? 1.0f : 0.0f);
  mx.render(g_out, kBlock);
  mx.render(g_out, kBlock);
  const double clear_l = chan_rms(g_out, kBlock, 2, 0);
  std::printf("    [bilgi] kontrol (duvarsiz): RMS %.5f (acik hal %.5f, %.2f dB)\n", clear_l, open_l,
              db(clear_l / open_l));
  CHECK(clear_l > 0.98 * open_l);
  ph.shutdown();
}

// KAPI: cihaz callback'i uzamsal ses + DSP zinciri koserken 0 ayirma.
// KONTROL: ayni pencerede bilincli bir `new` sayaci artirmali (sayac calisiyor).
ENGINE_TEST(audio_device_callback_allocates_nothing) {
  static SystemArena sys;
  if (!sys.reserve(8u << 20, "audio_alloc")) { CHECK(false); return; }
  audio::Mixer mx;
  audio::AudioDevice dev;
  audio::DeviceConfig cfg;
  cfg.null_backend = true;
  if (!dev.init(mx, cfg)) { std::printf("    [bilgi] null cihaz: %s\n", dev.last_error()); CHECK(false); return; }
  audio::Clip sine;
  CHECK(audio::clip_sine(sys, 440.0f, 1.0f, mx.rate(), 0.5f, &sine));
  mx.set_listener(audio::Listener{});
  audio::SpatialParams sp;
  sp.pos = Vec3{3, 0, -4};
  sp.occlusion = 0.4f;
  for (int i = 0; i < 8; i++) {
    sp.pos = Vec3{(float)i - 4.0f, 0, -4};
    mx.play_3d(&sine, sp, 0.1f, true);
  }
  mx.dsp().add_gain(0.8f);
  mx.dsp().add_lowpass(4000.0f);
  mx.dsp().add_limiter(0.7f);
  platform::thread_sleep_us(200000); // cihazin kendi kurulum ayirmalari bitsin
  const audio::MixerStats before = mx.stats();

  AllocGate::begin_frame();
  platform::thread_sleep_us(250000);
  const uint64_t allocs = AllocGate::end_frame();
  const audio::MixerStats after = mx.stats();

  // POZITIF KONTROL: sayac gercekten oluyor mu?
  AllocGate::begin_frame();
  int *p = new int(7);
  test::escape(p);
  delete p;
  platform::thread_sleep_us(50000);
  const uint64_t control = AllocGate::end_frame();

  std::printf("    [bilgi] callback %llu -> %llu (%llu blok), %u ses (%u 3B), tepe %.3f: pencerede %llu ayirma; kontrol %llu (>=1)\n",
              (unsigned long long)before.callbacks, (unsigned long long)after.callbacks,
              (unsigned long long)(after.callbacks - before.callbacks), after.voices_active, after.voices_spatial,
              after.peak, (unsigned long long)allocs, (unsigned long long)control);
  CHECK(after.callbacks > before.callbacks + 2); // gercekten render oldu (bos olcum degil)
  CHECK(after.voices_spatial == 8 && after.peak > 0.01f);
  CHECK(allocs == 0);
  CHECK(control >= 1);
  dev.shutdown();
}

// Ses thread'i onceligi: TAHMIN degil OLCUM (pthread_getschedparam). Ayricalik
// yoksa SCHED_FIFO alinamaz — o zaman bu gorunur sekilde raporlanir.
ENGINE_TEST(audio_device_thread_priority_is_measured) {
  audio::Mixer mx;
  audio::AudioDevice dev;
  audio::DeviceConfig cfg;
  cfg.null_backend = true;
  cfg.realtime_thread = true; // SCHED_FIFO iste
  if (!dev.init(mx, cfg)) { std::printf("    [bilgi] null cihaz: %s\n", dev.last_error()); CHECK(false); return; }
  const audio::DeviceInfo &di = dev.info();
  std::printf("    [bilgi] ses thread'i: politika %s, oncelik %d, gercek zamanli %s\n", di.thread_policy,
              di.thread_priority, di.thread_realtime ? "EVET" : "hayir");
  if (!di.thread_realtime) {
    skip("SCHED_FIFO alinamadi (RLIMIT_RTPRIO/CAP_SYS_NICE yok) — miniaudio NORMAL oncelige dustu; "
         "politika okundu, gercek zamanli sinif dogrulanmadi");
  }
  CHECK(di.thread_policy[0] != 0); // olcum YAPILDI (bos degil)
  dev.shutdown();
}

// Sert kirpma sayaci + ana yol sinirlayici: uc yuksek ses toplami (0.6 x 3)
// +-1'i asar ve karistiricinin emniyet sinirinda KESILIR — sayac bunu sayar
// (POZITIF KONTROL: sinirlayicisiz kosumda kirpilan > 0). Sinirlayici (tanh,
// tavan 0.95) acikken ayni toplam kirpilmaz ve tepe tavanin altinda kalir.
// Oyunda: yeni muzik + kalabalik efekt telefonda sert kirpabiliyordu.
static uint64_t kirpma_kosu(bool sinirla, float *tepe, float *on_tepe) {
  static SystemArena sys;
  if (sys.capacity() == 0 && !sys.reserve(8u << 20, "audio_kirp")) return 0;
  sys.reset();
  audio::Clip a, b, c;
  audio::clip_sine(sys, 220.0f, 0.2f, 48000, 0.6f, &a);
  audio::clip_sine(sys, 330.0f, 0.2f, 48000, 0.6f, &b);
  audio::clip_sine(sys, 440.0f, 0.2f, 48000, 0.6f, &c);
  audio::Mixer mx;
  mx.init(48000, 2);
  if (sinirla) mx.dsp().add_limiter(0.95f);
  mx.play(&a, 1.0f, false);
  mx.play(&b, 1.0f, false);
  mx.play(&c, 1.0f, false);
  static float out[4800 * 2];
  mx.render(out, 4800);
  const audio::MixerStats st = mx.stats();
  *tepe = st.peak;
  *on_tepe = st.peak_pre_max;
  return st.clipped_samples;
}
ENGINE_TEST(audio_master_limiter_prevents_hard_clipping) {
  float t0 = 0, o0 = 0, t1 = 0, o1 = 0;
  const uint64_t k0 = kirpma_kosu(false, &t0, &o0);
  const uint64_t k1 = kirpma_kosu(true, &t1, &o1);
  std::printf("    [bilgi] kirpma: sinirlayicisiz %llu ornek kesildi (ham tepe %.2f), sinirlayici 0.95 ile %llu (tepe %.3f)\n",
              (unsigned long long)k0, o0, (unsigned long long)k1, t1);
  CHECK(k0 > 0 && o0 > 1.0f);   // pozitif kontrol: gercekten kirpiyordu
  CHECK(k1 == 0 && t1 < 0.95f);
}

// --- S16 klip (yayin adimi 3, 2026-10-13) -------------------------------------
// Oyunun sesleri bellekte f32 yerine int16 durur: PCM bedeli YARI. Iddia (bizim kod):
// 16 bit kaynakli klip S16 yuklenince (1) arena payi F32'nin yarisi, (2) karistirici
// cikisi F32 klibinkiyle BIT BIT ayni (miniaudio s16->f32 = x/32768, Clip::at ayni
// carpan), mono ve stereo klipte, duz ve 3B yolda. POZITIF KONTROL: S16 tamponunda tek
// ornek 1 LSB oynatilinca cikis TAM o karede ayrisir — karsilastirma 1 LSB'yi goruyor.
namespace {
bool wav16_yaz(const char *path, uint32_t kanal, uint32_t kare, uint32_t hiz, float amp, float hz) {
  FILE *f = std::fopen(path, "wb");
  if (!f) return false;
  const uint32_t veri = kare * kanal * 2;
  auto u32 = [f](uint32_t v) { uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)}; std::fwrite(b, 1, 4, f); };
  auto u16 = [f](uint32_t v) { uint8_t b[2] = {(uint8_t)v, (uint8_t)(v >> 8)}; std::fwrite(b, 1, 2, f); };
  std::fwrite("RIFF", 1, 4, f); u32(36 + veri); std::fwrite("WAVEfmt ", 1, 8, f);
  u32(16); u16(1); u16(kanal); u32(hiz); u32(hiz * kanal * 2); u16(kanal * 2); u16(16);
  std::fwrite("data", 1, 4, f); u32(veri);
  for (uint32_t i = 0; i < kare; i++)
    for (uint32_t c = 0; c < kanal; c++) {
      // kanallar farkli faz: stereo yolun kanal karisikligi da gorunsun
      const float x = amp * std::sin(6.2831853f * hz * (float)i / (float)hiz + 1.3f * (float)c);
      u16((uint16_t)(int16_t)std::lround(x * 32767.0f));
    }
  std::fclose(f);
  return true;
}
} // namespace

ENGINE_TEST(audio_s16_clip_half_memory_bit_identical_mix) {
  static SystemArena sys;
  if (!sys.reserve(16u << 20, "audio s16")) { CHECK(false); return; }
  char dir[512], mono[600], stereo[600];
  CHECK(tmp_mkdir(dir, sizeof dir, "s16_klip"));
  std::snprintf(mono, sizeof mono, "%s/mono.wav", dir);
  std::snprintf(stereo, sizeof stereo, "%s/stereo.wav", dir);
  CHECK(wav16_yaz(mono, 1, 9600, 48000, 0.7f, 523.0f));
  CHECK(wav16_yaz(stereo, 2, 9600, 48000, 0.6f, 311.0f));
  char err[160];
  audio::Clip mf, ms, sf, ss;
  size_t a0 = sys.used();
  CHECK(audio::clip_load(sys, mono, 48000, 2, &mf, err, sizeof err, audio::SampleFormat::F32));
  size_t a1 = sys.used();
  CHECK(audio::clip_load(sys, mono, 48000, 2, &ms, err, sizeof err, audio::SampleFormat::S16));
  size_t a2 = sys.used();
  CHECK(audio::clip_load(sys, stereo, 48000, 2, &sf, err, sizeof err, audio::SampleFormat::F32));
  CHECK(audio::clip_load(sys, stereo, 48000, 2, &ss, err, sizeof err, audio::SampleFormat::S16));
  CHECK(mf.samples && !mf.samples16 && ms.samples16 && !ms.samples && ss.samples16);
  CHECK(ms.channels == 1 && ss.channels == 2 && ms.frames == 9600 && ss.frames == 9600);
  const size_t pf = a1 - a0, ps = a2 - a1;
  CHECK(ms.bytes() * 2 == mf.bytes() && ss.bytes() * 2 == sf.bytes());
  CHECK(ps * 2 <= pf + 64 && ps * 2 + 64 >= pf);
  // Karistir: ayni ses dizisi F32 klipleri ve S16 klipleriyle, sonra karsilastir.
  static float o_f[4096 * 2], o_s[4096 * 2];
  audio::SpatialParams sp{};
  sp.pos = {2.0f, 0.0f, 1.0f};
  auto karistir = [&](const audio::Clip &m, const audio::Clip &s, float *out) {
    audio::Mixer mx;
    mx.init(48000, 2);
    mx.play(&m, 0.4f, false); // toplam tepe < 1: sert kirpma farki gizlemesin
    mx.play(&s, 0.25f, true);
    mx.play_3d(&m, sp, 0.3f, false);
    mx.play_3d(&s, sp, 0.2f, false);
    mx.render(out, 4096);
  };
  karistir(mf, sf, o_f);
  karistir(ms, ss, o_s);
  uint32_t fark = 0;
  float tepe = 0;
  for (uint32_t i = 0; i < 4096 * 2; i++) { if (o_f[i] != o_s[i]) fark++; if (std::fabs(o_f[i]) > tepe) tepe = std::fabs(o_f[i]); }
  // POZITIF KONTROL: S16 mono klibin 1000. ornegi +1 LSB -> cikis 1000. karede ayrisir.
  int16_t *boz = const_cast<int16_t *>(ms.samples16);
  boz[1000] = (int16_t)(boz[1000] + 1);
  karistir(mf, ss, o_f);
  karistir(ms, ss, o_s);
  uint32_t fark_kontrol = 0, ilk = 0xFFFFFFFFu;
  for (uint32_t i = 0; i < 4096 * 2; i++) if (o_f[i] != o_s[i]) { fark_kontrol++; if (ilk == 0xFFFFFFFFu) ilk = i / 2; }
  std::printf("    [bilgi] s16 klip: arena f32 %zu B / s16 %zu B, karisim farki %u/%u ornek (tepe %.3f); +1 LSB kontrol: %u ornek, ilk kare %u\n", pf, ps,
              fark, 4096 * 2, tepe, fark_kontrol, ilk);
  CHECK(fark == 0 && tepe > 0.3f && tepe < 1.0f);
  CHECK(fark_kontrol >= 1 && ilk == 1000);
  std::remove(mono); std::remove(stereo); rmdir(dir);
}

// --- HRTF (audio/hrtf.hpp, MIT KEMAR compact; 2026-11-04) --------------------
namespace {
// Tek ornekli durtu: ilk karede 1, sonrasi 0 (loop yok). Kulak yanitlari
// dogrudan HRIR + gecikmeyi gosterir.
float g_durtu[4096];
audio::Clip durtu_klibi() {
  for (float &x : g_durtu) x = 0.0f;
  g_durtu[0] = 1.0f;
  audio::Clip c;
  c.samples = g_durtu;
  c.frames = 4096;
  c.channels = 1;
  c.rate = 48000;
  return c;
}
constexpr uint32_t kHB = 512;
float g_hout[kHB * 2];
void hrtf_yanit(audio::Mixer &mx, const audio::Clip &c, Vec3 pos, bool hrtf, float *l, float *r) {
  mx.stop_all();
  mx.render(g_hout, kHB);
  audio::SpatialParams sp;
  sp.pos = pos;
  sp.distance_attenuation = false;
  sp.hrtf = hrtf;
  mx.play_3d(&c, sp, 1.0f, false);
  mx.render(g_hout, kHB);
  for (uint32_t i = 0; i < kHB; i++) { l[i] = g_hout[i * 2]; r[i] = g_hout[i * 2 + 1]; }
}
// Baslangic: ilk |x| >= tepe*%10 ornegi (ITD'nin olagan olcusu; tepe yeri uzak
// kulagin yayvan yanitinda ITD'yi ~%33 buyuk gosterir — olculdu: 40 vs 30 ornek).
uint32_t baslangic(const float *x, uint32_t n) {
  float t = 0;
  for (uint32_t i = 0; i < n; i++) if (std::fabs(x[i]) > t) t = std::fabs(x[i]);
  for (uint32_t i = 0; i < n; i++) if (std::fabs(x[i]) >= 0.1f * t) return i;
  return 0;
}
uint32_t tepe_yeri(const float *x, uint32_t n) {
  uint32_t b = 0;
  for (uint32_t i = 1; i < n; i++) if (std::fabs(x[i]) > std::fabs(x[b])) b = i;
  return b;
}
double enerji(const float *x, uint32_t n) {
  double e = 0;
  for (uint32_t i = 0; i < n; i++) e += (double)x[i] * x[i];
  return e;
}
double fark(const float *a, const float *b, uint32_t n) {
  double d = 0, t = 0;
  for (uint32_t i = 0; i < n; i++) { d += (double)(a[i] - b[i]) * (a[i] - b[i]); t += (double)a[i] * a[i] + (double)b[i] * b[i]; }
  return t > 0 ? d / t : 0;
}
} // namespace

// KAPI: HRTF uc ipucunu tasiyor —
//  (1) ITD: tam sagdaki kaynakta SOL kulak gec (0.4-0.75 ms, insan kafasi ~0.65 ms)
//      ve (2) ILD: sag kulak enerjisi >= 6 dB fazla;
//  (3) AYNA: tam soldaki kaynagin sol kulagi, tam sagdakinin sag kulagiyla BIT AYNI;
//  (4) ON/ARKA: onde ve arkada yanit FARKLI (kepce renklendirmesi). POZITIF KONTROL:
//      ayni iki konum panlama yolunda (hrtf kapali) AYNI — eski yol bunu ayiramiyordu;
//  (5) YUKSEKLIK: ustteki kaynak ondekinden farkli;
//  (6) konum degisince capraz gecis sayilir, kesik yok (blok basi atlama yok).
ENGINE_TEST(audio_hrtf_itd_ild_mirror_front_back) {
  audio::Mixer mx;
  mx.init(48000, 2);
  mx.set_listener(audio::Listener{}); // bakis -Z, sag +X, yukari +Y
  const audio::Clip c = durtu_klibi();
  static float rl[kHB], rr[kHB], ll[kHB], lr[kHB], fl[kHB], fr[kHB], bl[kHB], br[kHB], ul[kHB], ur[kHB];
  hrtf_yanit(mx, c, {10, 0, 0}, true, rl, rr);
  hrtf_yanit(mx, c, {-10, 0, 0}, true, ll, lr);
  const int itd = (int)baslangic(rl, kHB) - (int)baslangic(rr, kHB);
  const int itd_tepe = (int)tepe_yeri(rl, kHB) - (int)tepe_yeri(rr, kHB);
  const double ild_db = 10.0 * std::log10(enerji(rr, kHB) / std::max(enerji(rl, kHB), 1e-30));
  std::printf("    [bilgi] tam sag: ITD (baslangic) %d ornek = %.3f ms (tepeden %d), ILD %.1f dB\n", itd, itd / 48.0, itd_tepe, ild_db);
  CHECK(itd >= 19 && itd <= 36);
  CHECK(ild_db >= 6.0);
  bool ayna = true;
  for (uint32_t i = 0; i < kHB; i++) if (ll[i] != rr[i] || lr[i] != rl[i]) ayna = false;
  CHECK(ayna);
  hrtf_yanit(mx, c, {0, 0, -10}, true, fl, fr);
  hrtf_yanit(mx, c, {0, 0, 10}, true, bl, br);
  const double onarka = fark(fl, bl, kHB) + fark(fr, br, kHB);
  hrtf_yanit(mx, c, {0, 10, -0.01f}, true, ul, ur);
  const double ust = fark(fl, ul, kHB) + fark(fr, ur, kHB);
  static float pfl[kHB], pfr[kHB], pbl[kHB], pbr[kHB];
  hrtf_yanit(mx, c, {0, 0, -10}, false, pfl, pfr);
  hrtf_yanit(mx, c, {0, 0, 10}, false, pbl, pbr);
  const double pan_onarka = fark(pfl, pbl, kHB) + fark(pfr, pbr, kHB);
  std::printf("    [bilgi] on/arka farki: HRTF %.3f, panlama %.6f (KONTROL); ust/on farki %.3f; on yanit L/R enerji %.2f dB\n",
              onarka, pan_onarka, ust, 10.0 * std::log10(enerji(fl, kHB) / std::max(enerji(fr, kHB), 1e-30)));
  CHECK(onarka > 0.05);
  CHECK(pan_onarka < 1e-9);
  CHECK(ust > 0.05);
  // Onde iki kulak simetrik (+-1.5 dB): KEMAR compact simetrik kumedir.
  CHECK(std::fabs(10.0 * std::log10(enerji(fl, kHB) / std::max(enerji(fr, kHB), 1e-30))) < 1.5);
}

// KAPI: hareket eden kaynakta HRIR degisimi capraz gecisle — kesik yok.
// 440 Hz sinus, kaynak her blokta 10 derece donuyor (4 tur). Olculen: ardisik
// ornek farkinin en buyugu, SABIT kaynaktaki en buyuk farkin 1.6 katini gecmez
// (kesik olsaydi blok basinda sinusun genligi kadar sicrama olurdu); degisim
// sayaci > 0 (gecis gercekten oldu). Bedel: 8 HRTF sesi x 1 s olculur (bilgi).
ENGINE_TEST(audio_hrtf_moving_source_crossfades_without_clicks) {
  static SystemArena sys;
  if (!sys.reserve(8u << 20, "audio_hrtf_hareket")) { CHECK(false); return; }
  audio::Clip sine;
  CHECK(audio::clip_sine(sys, 440.0f, 1.0f, 48000, 0.5f, &sine));
  audio::Mixer mx;
  mx.init(48000, 2);
  mx.set_listener(audio::Listener{});
  audio::SpatialParams sp;
  sp.distance_attenuation = false;
  sp.hrtf = true;
  sp.pos = {10, 0, 0};
  auto en_buyuk_sicrama = [&](bool don) {
    mx.stop_all();
    mx.render(g_hout, kHB);
    audio::VoiceHandle v = mx.play_3d(&sine, sp, 1.0f, true);
    mx.render(g_hout, kHB);
    float onceki_l = g_hout[(kHB - 1) * 2], onceki_r = g_hout[(kHB - 1) * 2 + 1];
    double en = 0;
    for (int b = 0; b < 144; b++) {
      if (don) {
        const float a = (float)b * 10.0f * 3.14159265f / 180.0f;
        mx.set_voice_position(v, {10.0f * std::sin(a), 0, -10.0f * std::cos(a)});
      }
      mx.render(g_hout, kHB);
      for (uint32_t i = 0; i < kHB; i++) {
        const double dl = std::fabs(g_hout[i * 2] - onceki_l), dr = std::fabs(g_hout[i * 2 + 1] - onceki_r);
        if (dl > en) en = dl;
        if (dr > en) en = dr;
        onceki_l = g_hout[i * 2];
        onceki_r = g_hout[i * 2 + 1];
      }
    }
    return en;
  };
  const double sabit = en_buyuk_sicrama(false);
  const uint64_t sw0 = mx.stats().hrtf_switches;
  const double donen = en_buyuk_sicrama(true);
  const uint64_t sw = mx.stats().hrtf_switches - sw0;
  std::printf("    [bilgi] en buyuk ardisik fark: sabit %.4f, donen %.4f (%.2fx); HRIR degisimi %llu blok\n", sabit, donen,
              donen / sabit, (unsigned long long)sw);
  CHECK(sw > 50);
  CHECK(donen < sabit * 1.6);
  // Bedel: 8 ses x 1 s (48000 kare).
  mx.stop_all();
  mx.render(g_hout, kHB);
  for (int k = 0; k < 8; k++) {
    sp.pos = {10.0f * std::sin(k * 0.7f), 0, -10.0f * std::cos(k * 0.7f)};
    mx.play_3d(&sine, sp, 0.1f, true);
  }
  const uint64_t a0 = AllocGate::total_allocations();
  const uint64_t t0 = platform::now_ns();
  for (int b = 0; b < 48000 / (int)kHB; b++) mx.render(g_hout, kHB);
  const double ns = (double)(platform::now_ns() - t0);
  const uint64_t ayirma = AllocGate::total_allocations() - a0;
  std::printf("    [bilgi] HRTF render ayirmasi: %llu\n", (unsigned long long)ayirma);
  CHECK(ayirma == 0);
  std::printf("    [bilgi] bedel: 8 HRTF sesi x %u kare: %.2f ms -> %.1f ns / ses-kare (%.2f%% tek cekirdek, gercek zamana gore)\n",
              (48000 / kHB) * kHB, ns / 1e6, ns / (8.0 * (48000 / kHB) * kHB), ns / 1e9 * 100.0);
}

// --- Perde (S1, 2026-12-04) -----------------------------------------------------------------------
// Rampa klibi x[i] = i / N: dogrusal ara deger rampada TAM dogrudur, yani perde p'de f. karenin beklenen degeri p*f/N.
// Perde 1 yolu eskisiyle bit-ayni olmali (kesir hic olusmaz, ornek dogrudan okunur).
namespace perde {
constexpr uint32_t kN = 4800;
alignas(16) static float g_rampa[kN];
alignas(16) static float g_stereo[kN * 2];
audio::Clip rampa() {
  for (uint32_t i = 0; i < kN; i++) g_rampa[i] = (float)i / (float)kN;
  audio::Clip c;
  c.samples = g_rampa; c.frames = kN; c.channels = 1; c.rate = 48000;
  return c;
}
audio::Clip stereo() {
  for (uint32_t i = 0; i < kN; i++) { g_stereo[2 * i] = std::sin(0.013f * (float)i) * 0.7f; g_stereo[2 * i + 1] = std::cos(0.029f * (float)i) * 0.3f; }
  audio::Clip c;
  c.samples = g_stereo; c.frames = kN; c.channels = 2; c.rate = 48000;
  return c;
}
} // namespace perde

ENGINE_TEST(audio_pitch_one_is_bit_identical) {
  const audio::Clip r = perde::rampa(), s = perde::stereo();
  static float out[perde::kN * 2];
  audio::Mixer mx;
  mx.init(48000, 2);
  // Varsayilan, acik 1.0 ve set_pitch(1): uc yol da ornegi DOGRUDAN verir (kazanc 1: carpma bit korur).
  for (int yol = 0; yol < 3; yol++) {
    const audio::VoiceHandle v = yol == 1 ? mx.play(&r, 1.0f, false, 1.0f) : mx.play(&r, 1.0f, false);
    if (yol == 2) mx.set_pitch(v, 1.0f);
    mx.render(out, perde::kN);
    bool ayni = true;
    for (uint32_t f = 0; f < perde::kN; f++) ayni = ayni && !std::memcmp(&out[2 * f], &perde::g_rampa[f], 4) && !std::memcmp(&out[2 * f + 1], &perde::g_rampa[f], 4);
    CHECK(ayni);
  }
  mx.play(&s, 1.0f, false);
  mx.render(out, perde::kN);
  bool st = true;
  for (uint32_t i = 0; i < perde::kN * 2; i++) st = st && !std::memcmp(&out[i], &perde::g_stereo[i], 4);
  CHECK(st);
  CHECK(mx.stats().pitch_rejected == 0);
}

ENGINE_TEST(audio_pitch_changes_rate_and_interpolates) {
  const audio::Clip r = perde::rampa();
  static float out[perde::kN * 4 * 2];
  constexpr uint32_t N = perde::kN;
  // (1) Perde 0,5: iki kat uzun, deger f/(2N) — ara deger kesirli karelerde olculur.
  {
    audio::Mixer mx;
    mx.init(48000, 2);
    mx.play(&r, 1.0f, false, 0.5f);
    mx.render(out, 2 * N - 2);
    float hata = 0;
    for (uint32_t f = 0; f < 2 * N - 2; f++) hata = std::max(hata, std::fabs(out[2 * f] - 0.5f * (float)f / (float)N));
    const uint32_t aktif_once = mx.stats().voices_active;
    mx.render(out, 4);
    std::printf("    [bilgi] perde 0.5: en buyuk rampa hatasi %.2e, %u kare sonra aktif %u -> %u\n", (double)hata, 2 * N - 2, aktif_once,
                mx.stats().voices_active);
    CHECK(hata < 2e-6f && aktif_once == 1 && mx.stats().voices_active == 0);
    // KONTROL: tek kesirli kare (f = 1) ara degeri 0.5/N; ara deger olmasaydi 0 olurdu.
    mx.play(&r, 1.0f, false, 0.5f);
    mx.render(out, 2);
    CHECK(std::fabs(out[2] - 0.5f / (float)N) < 1e-9f && out[2] > 0.0f);
  }
  // (2) Perde 2 ve 1,5: sure N/p (yukari yuvarlanir), deger p*f/N.
  for (float p : {2.0f, 1.5f}) {
    audio::Mixer mx;
    mx.init(48000, 2);
    mx.play(&r, 1.0f, false, p);
    const uint32_t sure = (uint32_t)std::ceil((double)N / (double)p);
    mx.render(out, sure - 1);
    float hata = 0;
    for (uint32_t f = 0; f < sure - 1; f++) hata = std::max(hata, std::fabs(out[2 * f] - p * (float)f / (float)N));
    const uint32_t aktif = mx.stats().voices_active;
    mx.render(out, 2);
    CHECK(hata < 2e-6f && aktif == 1 && mx.stats().voices_active == 0);
  }
  // (3) Calarken degisim: 1000 kare perde 1, sonra 2 -> sonraki iki ornek 1000/N, 1002/N.
  {
    audio::Mixer mx;
    mx.init(48000, 2);
    const audio::VoiceHandle v = mx.play(&r, 1.0f, false);
    mx.render(out, 1000);
    mx.set_pitch(v, 2.0f);
    mx.render(out, 2);
    CHECK(out[0] == 1000.0f / (float)N && out[2] == 1002.0f / (float)N);
  }
  // (4) Dongu perde 3 (tam sayi: kesir yok): her kare x[(3f) mod N] — sonu asan konum dogru sarar.
  {
    audio::Mixer mx;
    mx.init(48000, 2);
    mx.play(&r, 1.0f, true, 3.0f);
    mx.render(out, 4 * N);
    bool sarar = true;
    for (uint32_t f = 0; f < 4 * N; f++) sarar = sarar && out[2 * f] == perde::g_rampa[(3u * f) % N];
    CHECK(sarar && mx.stats().voices_active == 1);
  }
  // (5) Kenetleme ve red: 100 -> 4 (N/4 karede biter); NaN ve -1 -> 1 ve sayilir.
  {
    audio::Mixer mx;
    mx.init(48000, 2);
    mx.play(&r, 1.0f, false, 100.0f);
    mx.render(out, N / 4 - 1);
    const uint32_t a = mx.stats().voices_active;
    mx.render(out, 2);
    CHECK(a == 1 && mx.stats().voices_active == 0);
    CHECK(audio::Mixer::clamp_pitch(std::nanf("")) == 1.0f && audio::Mixer::clamp_pitch(0.01f) == audio::Mixer::kPitchMin);
    mx.play(&r, 1.0f, false, std::nanf(""));
    const audio::VoiceHandle v = mx.play(&r, 1.0f, false);
    mx.set_pitch(v, -1.0f);
    CHECK(mx.stats().pitch_rejected == 2);
    mx.render(out, N - 1);
    CHECK(mx.stats().voices_active == 2); // ikisi de perde 1: N karede biter, N-1'de canli
  }
  // (6) 3B ses de perdeyi izler (uzamsal dongu ayni ilerlemeyi kullanir).
  {
    audio::Mixer mx;
    mx.init(48000, 2);
    audio::Listener l;
    mx.set_listener(l);
    audio::SpatialParams sp;
    sp.pos = Vec3{0, 0, -1};
    mx.play_3d(&r, sp, 1.0f, false, 2.0f);
    mx.render(out, N / 2 - 1);
    const uint32_t a = mx.stats().voices_active;
    mx.render(out, 2);
    CHECK(a == 1 && mx.stats().voices_active == 0);
  }
}
