// L3 AUDIO — karistirici: sabit ses (voice) havuzu, oyun thread'inden kilitsiz
// SPSC komut halkasi, cihaz callback'inde render (0 ayirma, kilit yok).
// Klipler yukleme aninda PCM float'a cozulur (Arena).
//
// Faz 4 (uzamsal dilim): her ses 3B olabilir — dinleyici bazina gore mesafe
// sonumu + sabit-guc panlama + kafa golgesi (HRTF DEGIL, bkz. spatial.hpp) +
// okluzyon (DISARIDAN parametre; isin testi sim katmaninda). Ana yolda sabit
// kapasiteli DSP zinciri (dsp.hpp). Akis (stream) sonraki dilim.
//
// Perde (S1, 2026-12-04): ses basina calma hizi orani. Konum 32.32 sabit noktada ilerler; perde 1'de kesir hep
// 0 kalir ve ornek dogrudan okunur (eski cikisla BIT-AYNI, kapi: audio_pitch_one_is_bit_identical). Perde != 1'de
// komsu iki kare arasinda dogrusal ara deger (ucuz; yuksek perdede ornek atlama dolayisiyla aliasing olur —
// SFX icin kabul, muzik icin perde degistirilmez).
#pragma once
#include <atomic>
#include <cstdint>

#include "audio/dsp.hpp"
#include "audio/hrtf.hpp"
#include "audio/spatial.hpp"

namespace tulpar::engine::audio {

// Bellekte ornek bicimi (2026-10-13, yayin adimi 3): S16 klip F32'nin YARISI yer
// tutar. Oyunun 86 klibi + 2 muzik yuvasi f32'de ~79 MB'ti (hesap: 79 mono WAV
// 12.7 MB, tek seferlik muzik 17.7 MB, 2 x 64 s stereo yuva 49 MB). Kaynak 16 bit
// WAV ise S16 KAYIPSIZDIR: miniaudio s16->f32 donusumu x/32768 (karistiricinin
// carpaniyla ayni), cikis bit bit ayni (kapi: tests/test_audio.cpp).
enum class SampleFormat : uint8_t { F32, S16 };

struct Clip {
  const float *samples = nullptr;     // F32: interleaved, channels x frames
  const int16_t *samples16 = nullptr; // S16: ayni duzen (ikisinden biri dolu)
  uint32_t frames = 0;
  uint32_t channels = 1;              // 1 ya da 2
  uint32_t rate = 48000;
  bool has_data() const { return (samples || samples16) && frames != 0; }
  // i = kare * kanal + kanal_no. F32 yolu eskisiyle bit bit ayni.
  float at(uint64_t i) const { return samples ? samples[i] : (float)samples16[i] * (1.0f / 32768.0f); }
  uint64_t bytes() const { return (uint64_t)frames * channels * (samples ? 4u : 2u); }
};

struct VoiceHandle {
  uint32_t id = 0; // 0 = gecersiz; (nesil << 8) | yuva
  bool valid() const { return id != 0; }
};

struct MixerStats {
  uint64_t frames_rendered = 0;   // callback'te uretilen kare (stereo cift)
  uint64_t callbacks = 0;
  uint32_t voices_active = 0;
  uint32_t commands_dropped = 0;  // halka doluydu (sayilir, sessiz degil)
  float peak = 0;                 // son render'daki en buyuk |ornek|
  // SERT KIRPMA: son emniyet sinirinda |x| > 1 olup kesilen ornek sayisi
  // (birikimli). 0 degilse ses bozuluyor demektir: ana yola sinirlayici koy.
  uint64_t clipped_samples = 0;
  float peak_pre_max = 0;         // kirpmadan ONCEKI en buyuk |ornek| (birikimli tepe)
  uint32_t voices_spatial = 0;    // bunlarin kaci 3B
  uint32_t voices_hrtf = 0;       // bunlarin kaci HRTF ile (son blok)
  float peak_l = 0, peak_r = 0;   // son bloktaki kanal 0 / 1 tepesi (stereo yon olcusu)
  uint64_t hrtf_switches = 0;     // HRIR degisimi (capraz gecisli blok; birikimli)
  uint32_t pitch_rejected = 0;    // NaN / <= 0 perde istegi (1'e dondu; birikimli)
};

class Mixer {
public:
  static constexpr uint32_t kVoices = 32;
  static constexpr uint32_t kQueue = 256;
  // Perde siniri: editor 0,1..3 sunar; disi kenetlenir, NaN/<=0 = 1 (sayilir: MixerStats::pitch_rejected).
  static constexpr float kPitchMin = 0.1f, kPitchMax = 4.0f;
  void init(uint32_t out_rate, uint32_t out_channels) {
    rate_ = out_rate;
    channels_ = out_channels;
    hrtf::init(); // float tablo (188 KB statik) — cihaz callback'inden ONCE
  }
  // Oyun thread'i (tek uretici):
  VoiceHandle play(const Clip *clip, float gain = 1.0f, bool loop = false, float pitch = 1.0f);
  void stop(VoiceHandle v);
  void set_gain(VoiceHandle v, float gain);
  // Calma hizi orani (2 = bir oktav ince ve iki kat kisa). Blok sinirinda gecer (rampa yok).
  void set_pitch(VoiceHandle v, float pitch);
  static float clamp_pitch(float p) { return !(p > 0.0f) ? 1.0f : p < kPitchMin ? kPitchMin : p > kPitchMax ? kPitchMax : p; }
  void stop_all();

  // --- 3B (uzamsal) yol ----------------------------------------------------
  // Dinleyici: 4 yuvali yayin (seqlock yerine sayac) — kilitsiz, beklemesiz.
  void set_listener(const Listener &l);
  Listener listener() const;
  VoiceHandle play_3d(const Clip *clip, const SpatialParams &sp, float gain = 1.0f, bool loop = false, float pitch = 1.0f);
  void set_spatial(VoiceHandle v, const SpatialParams &sp);
  void set_voice_position(VoiceHandle v, Vec3 pos);
  // Okluzyon 0..1 — isini UST KATMAN atar (audio L3, sim L4: include yasak).
  void set_occlusion(VoiceHandle v, float occlusion);

  // --- Ana yol DSP zinciri (bos baslar; bkz. dsp.hpp) ----------------------
  DspChain &dsp() { return dsp_; }
  const DspChain &dsp() const { return dsp_; }

  // Cihaz thread'i (tek tuketici): out[frames * channels], toplama (out once sifirlanir).
  void render(float *out, uint32_t frames);
  MixerStats stats() const;
  uint32_t rate() const { return rate_; }
  uint32_t channels() const { return channels_; }

private:
  enum class Cmd : uint8_t { Play, Stop, Gain, StopAll, Play3D, Spatial, Position, Occlusion, Pitch };
  struct Command {
    Cmd cmd;
    uint8_t slot;
    uint8_t loop;
    uint8_t pad;
    uint32_t gen;
    float gain;
    const Clip *clip;
    SpatialParams sp; // Play3D/Spatial: tamami; Position: sp.pos; Occlusion: sp.occlusion
    float pitch = 1.0f; // Play/Play3D/Pitch (kenetlenmis)
  };
  struct Voice {
    const Clip *clip = nullptr;
    uint64_t pos = 0;    // kare (tam kisim)
    uint32_t frac = 0;   // kare kesri (2^-32 birim); perde 1'de hep 0
    uint64_t step = 1ull << 32; // kare basina ilerleme, 32.32 (perde)
    float gain = 1.0f;
    bool loop = false;
    bool active = false;
    bool spatial = false;
    uint32_t gen = 0;
    SpatialParams sp{};
    // Cihaz thread'ine ait durum: blok icinde rampalanan kazanc + golge filtresi.
    float cur_l = 0, cur_r = 0;
    float lp_l = 0, lp_r = 0;
    hrtf::Voice h; // SpatialParams::hrtf: gecmis halkasi + secili HRIR
  };
  bool push(const Command &c);
  static uint64_t pitch_step(float p) { return (uint64_t)((double)clamp_pitch(p) * 4294967296.0 + 0.5); }
  // c kanalinin o anki ornegi: kesir 0 ise dogrudan (perde 1 yolu bit-ayni), degilse komsu kareyle dogrusal.
  static float tap(const Clip &cl, const Voice &v, uint32_t c) {
    const float a = cl.at(v.pos * cl.channels + c);
    if (v.frac == 0) return a;
    uint64_t n = v.pos + 1;
    if (n >= cl.frames) n = v.loop ? 0 : v.pos;
    const float b = cl.at(n * cl.channels + c);
    return a + (b - a) * ((float)v.frac * (1.0f / 4294967296.0f));
  }
  static float tap_mono(const Clip &cl, const Voice &v) {
    return cl.channels == 1 ? tap(cl, v, 0) : 0.5f * (tap(cl, v, 0) + tap(cl, v, 1));
  }
  static void advance(Voice &v) {
    if (v.step == (1ull << 32)) { v.pos++; return; }
    const uint64_t f = (uint64_t)v.frac + (v.step & 0xFFFFFFFFull);
    v.pos += (v.step >> 32) + (f >> 32);
    v.frac = (uint32_t)f;
  }
  void apply_spatial(Voice &v); // Play3D/Spatial sonrasi kazanclari tazele
  Voice voices_[kVoices];
  Command queue_[kQueue];
  std::atomic<uint32_t> head_{0}, tail_{0};
  uint32_t next_gen_[kVoices] = {};
  uint32_t alloc_cursor_ = 0;
  uint32_t rate_ = 48000, channels_ = 2;
  Listener listeners_[4];
  std::atomic<uint32_t> listener_ctr_{0};
  DspChain dsp_;
  std::atomic<uint64_t> frames_rendered_{0}, callbacks_{0};
  std::atomic<uint32_t> voices_active_{0}, dropped_{0}, voices_spatial_{0}, voices_hrtf_{0}, pitch_rejected_{0};
  std::atomic<uint64_t> hrtf_switches_{0};
  std::atomic<float> peak_{0}, peak_l_{0}, peak_r_{0};
  std::atomic<uint64_t> clipped_{0};
  std::atomic<float> peak_pre_max_{0};
};

} // namespace tulpar::engine::audio
