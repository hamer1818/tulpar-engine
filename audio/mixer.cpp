#include "audio/mixer.hpp"

#include <cmath>
#include <cstring>

namespace tulpar::engine::audio {

bool Mixer::push(const Command &c) {
  const uint32_t h = head_.load(std::memory_order_relaxed);
  const uint32_t t = tail_.load(std::memory_order_acquire);
  if (h - t >= kQueue) { dropped_.fetch_add(1, std::memory_order_relaxed); return false; }
  queue_[h % kQueue] = c;
  head_.store(h + 1, std::memory_order_release);
  return true;
}

VoiceHandle Mixer::play(const Clip *clip, float gain, bool loop, float pitch) {
  if (!clip || !clip->has_data()) return VoiceHandle{};
  // Yuva secimi uretici tarafinda (yuva "gen" ile dogrulanir; tuketici eski
  // nesil komutu yok sayar). Dolu havuzda en eski yuva geri kazanilir.
  const uint32_t slot = alloc_cursor_++ % kVoices;
  const uint32_t gen = ++next_gen_[slot];
  if (!(pitch > 0.0f)) pitch_rejected_.fetch_add(1, std::memory_order_relaxed);
  Command c{Cmd::Play, (uint8_t)slot, (uint8_t)(loop ? 1 : 0), 0, gen, gain, clip, SpatialParams{}, clamp_pitch(pitch)};
  if (!push(c)) return VoiceHandle{};
  return VoiceHandle{(gen << 8) | slot};
}

VoiceHandle Mixer::play_3d(const Clip *clip, const SpatialParams &sp, float gain, bool loop, float pitch) {
  if (!clip || !clip->has_data()) return VoiceHandle{};
  const uint32_t slot = alloc_cursor_++ % kVoices;
  const uint32_t gen = ++next_gen_[slot];
  if (!(pitch > 0.0f)) pitch_rejected_.fetch_add(1, std::memory_order_relaxed);
  Command c{Cmd::Play3D, (uint8_t)slot, (uint8_t)(loop ? 1 : 0), 0, gen, gain, clip, sp, clamp_pitch(pitch)};
  if (!push(c)) return VoiceHandle{};
  return VoiceHandle{(gen << 8) | slot};
}

void Mixer::stop(VoiceHandle v) {
  if (!v.valid()) return;
  Command c{Cmd::Stop, (uint8_t)(v.id & 0xFF), 0, 0, v.id >> 8, 0, nullptr, SpatialParams{}};
  push(c);
}

void Mixer::set_gain(VoiceHandle v, float gain) {
  if (!v.valid()) return;
  Command c{Cmd::Gain, (uint8_t)(v.id & 0xFF), 0, 0, v.id >> 8, gain, nullptr, SpatialParams{}};
  push(c);
}

void Mixer::set_pitch(VoiceHandle v, float pitch) {
  if (!v.valid()) return;
  if (!(pitch > 0.0f)) pitch_rejected_.fetch_add(1, std::memory_order_relaxed);
  Command c{Cmd::Pitch, (uint8_t)(v.id & 0xFF), 0, 0, v.id >> 8, 0, nullptr, SpatialParams{}, clamp_pitch(pitch)};
  push(c);
}

void Mixer::set_spatial(VoiceHandle v, const SpatialParams &sp) {
  if (!v.valid()) return;
  Command c{Cmd::Spatial, (uint8_t)(v.id & 0xFF), 0, 0, v.id >> 8, 0, nullptr, sp};
  push(c);
}

void Mixer::set_voice_position(VoiceHandle v, Vec3 pos) {
  if (!v.valid()) return;
  SpatialParams sp;
  sp.pos = pos;
  Command c{Cmd::Position, (uint8_t)(v.id & 0xFF), 0, 0, v.id >> 8, 0, nullptr, sp};
  push(c);
}

void Mixer::set_occlusion(VoiceHandle v, float occlusion) {
  if (!v.valid()) return;
  SpatialParams sp;
  sp.occlusion = clampf(occlusion, 0.0f, 1.0f);
  Command c{Cmd::Occlusion, (uint8_t)(v.id & 0xFF), 0, 0, v.id >> 8, 0, nullptr, sp};
  push(c);
}

void Mixer::stop_all() {
  Command c{Cmd::StopAll, 0, 0, 0, 0, 0, nullptr, SpatialParams{}};
  push(c);
}

// Dinleyici yayini: 4 yuvali halka + tek atomik sayac. Uretici bir sonraki
// yuvaya yazip sayaci artirir; tuketici sayaci okuyup o yuvayi okur. Yazicinin
// okuyucunun yuvasini ezmesi icin 4 yayin gerekir (kare basi 1 yayin, callback
// basi 1 okuma) — kilit yok, bekleme yok.
void Mixer::set_listener(const Listener &l) {
  const uint32_t c = listener_ctr_.load(std::memory_order_relaxed);
  listeners_[(c + 1) & 3] = l;
  listener_ctr_.store(c + 1, std::memory_order_release);
}

Listener Mixer::listener() const {
  const uint32_t c = listener_ctr_.load(std::memory_order_acquire);
  return listeners_[c & 3];
}

void Mixer::apply_spatial(Voice &v) {
  const uint32_t c = listener_ctr_.load(std::memory_order_acquire);
  const SpatialGains g = spatial_compute(listeners_[c & 3], v.sp);
  v.cur_l = g.gain_l * v.gain;
  v.cur_r = g.gain_r * v.gain;
}

void Mixer::render(float *out, uint32_t frames) {
  // Komutlari tuket.
  uint32_t t = tail_.load(std::memory_order_relaxed);
  const uint32_t h = head_.load(std::memory_order_acquire);
  while (t != h) {
    const Command &c = queue_[t % kQueue];
    switch (c.cmd) {
    case Cmd::Play:
    case Cmd::Play3D: {
      Voice &v = voices_[c.slot];
      v.clip = c.clip; v.pos = 0; v.frac = 0; v.step = pitch_step(c.pitch); v.gain = c.gain; v.loop = c.loop != 0; v.active = true; v.gen = c.gen;
      v.spatial = (c.cmd == Cmd::Play3D);
      v.sp = c.sp;
      v.lp_l = 0; v.lp_r = 0;
      v.h.reset();
      // Baslangicta rampa yok: hedef kazanc dogrudan (aksi halde ilk blok
      // sifirdan rampalanir ve analitik kapi yaniltir).
      if (v.spatial) apply_spatial(v); else { v.cur_l = v.gain; v.cur_r = v.gain; }
      break;
    }
    case Cmd::Stop: if (voices_[c.slot].gen == c.gen) voices_[c.slot].active = false; break;
    case Cmd::Gain:
      if (voices_[c.slot].gen == c.gen) voices_[c.slot].gain = c.gain;
      break;
    case Cmd::Pitch:
      if (voices_[c.slot].gen == c.gen) voices_[c.slot].step = pitch_step(c.pitch);
      break;
    case Cmd::Spatial:
      if (voices_[c.slot].gen == c.gen) { voices_[c.slot].sp = c.sp; voices_[c.slot].spatial = true; }
      break;
    case Cmd::Position:
      if (voices_[c.slot].gen == c.gen) { voices_[c.slot].sp.pos = c.sp.pos; voices_[c.slot].spatial = true; }
      break;
    case Cmd::Occlusion:
      if (voices_[c.slot].gen == c.gen) { voices_[c.slot].sp.occlusion = c.sp.occlusion; voices_[c.slot].spatial = true; }
      break;
    case Cmd::StopAll: for (uint32_t i = 0; i < kVoices; i++) voices_[i].active = false; break;
    }
    t++;
  }
  tail_.store(t, std::memory_order_release);

  const uint32_t ch = channels_;
  std::memset(out, 0, sizeof(float) * frames * ch);
  // Dinleyiciyi blok basinda BIR kez oku (blok icinde sabit).
  const uint32_t lc = listener_ctr_.load(std::memory_order_acquire);
  const Listener lst = listeners_[lc & 3];
  uint32_t active = 0, spatial_n = 0, hrtf_n = 0;
  uint64_t hrtf_sw = 0;
  float peak = 0;
  for (uint32_t vi = 0; vi < kVoices; vi++) {
    Voice &v = voices_[vi];
    if (!v.active || !v.clip) continue;
    active++;
    const Clip &cl = *v.clip;
    if (v.spatial && ch >= 2 && v.sp.hrtf) {
      // HRTF: sonum + okluzyon spatial_compute'tan (panlama/kafa golgesi KAPALI:
      // ikisi HRIR'in icinde), yon olculmus HRIR'den. Kazanc blok boyunca
      // rampalanir; HRIR degisirse eski -> yeni capraz gecer (audio/hrtf.hpp).
      spatial_n++;
      hrtf_n++;
      SpatialParams sp2 = v.sp;
      sp2.panning = false;
      sp2.head_shadow = false;
      const SpatialGains g = spatial_compute(lst, sp2);
      const float tg = g.gain_l * v.gain;
      const float dg = frames ? (tg - v.cur_l) / (float)frames : 0.0f;
      const float oc = shadow_coeff(g.shadow_l, rate_); // yalniz okluzyon golgesi
      const hrtf::Choice nc = hrtf::choose_dir(v.sp.pos - lst.pos, lst.forward, lst.up);
      const bool gecis = v.h.primed && nc != v.h.cur;
      if (gecis) hrtf_sw++;
      const hrtf::Choice eski = v.h.cur;
      const float inv = frames ? 1.0f / (float)frames : 0.0f;
      float gk = v.h.primed ? v.cur_l : tg;
      for (uint32_t f = 0; f < frames; f++) {
        if (v.pos >= cl.frames) {
          if (!v.loop) { v.active = false; break; }
          v.pos %= cl.frames; // perde > 1 sonu asabilir; perde 1'de pos == frames -> 0 (eskisi gibi)
        }
        float m = tap_mono(cl, v) * gk;
        if (oc < 1.0f) { v.lp_l += oc * (m - v.lp_l); m = v.lp_l; } else { v.lp_l = m; }
        v.h.hist[v.h.w & (hrtf::kHist - 1)] = m;
        v.h.w++;
        float L, R;
        hrtf::ear_pair(v.h, nc, &L, &R);
        if (gecis) {
          float L0, R0;
          hrtf::ear_pair(v.h, eski, &L0, &R0);
          const float a = (float)(f + 1) * inv;
          L = L0 + (L - L0) * a;
          R = R0 + (R - R0) * a;
        }
        out[f * ch + 0] += L;
        out[f * ch + 1] += R;
        for (uint32_t c = 2; c < ch; c++) out[f * ch + c] += 0.5f * (L + R);
        if (v.h.primed) gk += dg;
        advance(v);
      }
      v.h.cur = nc;
      v.h.primed = true;
      v.cur_l = tg; v.cur_r = tg;
      continue;
    }
    if (v.spatial && ch >= 2) {
      spatial_n++;
      const SpatialGains g = spatial_compute(lst, v.sp);
      const float tl = g.gain_l * v.gain, tr = g.gain_r * v.gain;
      // Kazanc blok boyunca dogrusal rampalanir (fermuar gurultusu olmasin);
      // filtre katsayisi blok basinda yerine oturur.
      const float dl = frames ? (tl - v.cur_l) / (float)frames : 0.0f;
      const float dr = frames ? (tr - v.cur_r) / (float)frames : 0.0f;
      const float cl_coef = shadow_coeff(g.shadow_l, rate_);
      const float cr_coef = shadow_coeff(g.shadow_r, rate_);
      float gl = v.cur_l, gr = v.cur_r;
      for (uint32_t f = 0; f < frames; f++) {
        if (v.pos >= cl.frames) {
          if (!v.loop) { v.active = false; break; }
          v.pos %= cl.frames; // perde > 1 sonu asabilir; perde 1'de pos == frames -> 0 (eskisi gibi)
        }
        const float mono = tap_mono(cl, v);
        float L = mono * gl, R = mono * gr;
        if (cl_coef < 1.0f) { v.lp_l += cl_coef * (L - v.lp_l); L = v.lp_l; } else { v.lp_l = L; }
        if (cr_coef < 1.0f) { v.lp_r += cr_coef * (R - v.lp_r); R = v.lp_r; } else { v.lp_r = R; }
        out[f * ch + 0] += L;
        out[f * ch + 1] += R;
        for (uint32_t c = 2; c < ch; c++) out[f * ch + c] += 0.5f * (L + R);
        gl += dl; gr += dr;
        advance(v);
      }
      v.cur_l = tl; v.cur_r = tr;
      continue;
    }
    if (v.spatial) {
      // Mono cikis: panlama anlamsiz, sabit-guc toplam kazanc = sonum.
      spatial_n++;
      const SpatialGains g = spatial_compute(lst, v.sp);
      const float gm = std::sqrt(g.gain_l * g.gain_l + g.gain_r * g.gain_r) * v.gain;
      const float sh = g.shadow_l > g.shadow_r ? g.shadow_l : g.shadow_r;
      const float coef = shadow_coeff(sh, rate_);
      for (uint32_t f = 0; f < frames; f++) {
        if (v.pos >= cl.frames) {
          if (!v.loop) { v.active = false; break; }
          v.pos %= cl.frames; // perde > 1 sonu asabilir; perde 1'de pos == frames -> 0 (eskisi gibi)
        }
        const float mono = tap_mono(cl, v);
        float m = mono * gm;
        if (coef < 1.0f) { v.lp_l += coef * (m - v.lp_l); m = v.lp_l; } else { v.lp_l = m; }
        for (uint32_t c = 0; c < ch; c++) out[f * ch + c] += m;
        advance(v);
      }
      v.cur_l = gm; v.cur_r = gm;
      continue;
    }
    // Kazanc degisimi (set_gain, M3) blok boyunca dogrusal rampalanir: muzik
    // sonumlemesinde basamak "tik"i olmasin. Degisim yoksa adim 0 ve kazanc tam
    // v.gain (eski cikisla bit-ayni).
    const float g_hedef = v.gain;
    const float g_adim = frames && v.cur_l != g_hedef ? (g_hedef - v.cur_l) / (float)frames : 0.0f;
    float gk = g_adim != 0.0f ? v.cur_l : g_hedef;
    for (uint32_t f = 0; f < frames; f++) {
      if (v.pos >= cl.frames) {
        if (!v.loop) { v.active = false; break; }
        v.pos %= cl.frames;
      }
      if (cl.channels == 1) {
        const float m = tap(cl, v, 0) * gk;
        for (uint32_t c = 0; c < ch; c++) out[f * ch + c] += m;
      } else {
        for (uint32_t c = 0; c < ch; c++) out[f * ch + c] += tap(cl, v, c < cl.channels ? c : 0) * gk;
      }
      gk += g_adim;
      advance(v);
    }
    v.cur_l = g_hedef; v.cur_r = g_hedef;
  }
  // Bloktan sonra hala aktif olanlar (tam blok sinirinda biten ses sayilmaz).
  active = 0;
  spatial_n = 0;
  for (uint32_t vi = 0; vi < kVoices; vi++) {
    Voice &v = voices_[vi];
    if (v.active && v.clip && !v.loop && v.pos >= v.clip->frames) v.active = false;
    if (v.active) { active++; if (v.spatial) spatial_n++; }
  }
  // Ana yol DSP zinciri (bos ise dokunmaz) — sert sinirdan ONCE.
  dsp_.process(out, frames, ch, rate_);
  uint32_t kirpilan = 0;
  float on_tepe = 0, pk_l = 0, pk_r = 0;
  for (uint32_t i = 0; i < frames * ch; i++) {
    float x = out[i];
    const float ham = x < 0 ? -x : x;
    if (ham > on_tepe) on_tepe = ham;
    if (x > 1.0f) { x = 1.0f; kirpilan++; } else if (x < -1.0f) { x = -1.0f; kirpilan++; } // son emniyet siniri (limiter DSP dugumu)
    out[i] = x;
    const float a = x < 0 ? -x : x;
    if (a > peak) peak = a;
    if (ch >= 2) {
      const uint32_t k = i % ch;
      if (k == 0 && a > pk_l) pk_l = a;
      else if (k == 1 && a > pk_r) pk_r = a;
    }
  }
  if (kirpilan) clipped_.fetch_add(kirpilan, std::memory_order_relaxed);
  if (on_tepe > peak_pre_max_.load(std::memory_order_relaxed)) peak_pre_max_.store(on_tepe, std::memory_order_relaxed);
  frames_rendered_.fetch_add(frames, std::memory_order_relaxed);
  callbacks_.fetch_add(1, std::memory_order_relaxed);
  voices_active_.store(active, std::memory_order_relaxed);
  voices_spatial_.store(spatial_n, std::memory_order_relaxed);
  voices_hrtf_.store(hrtf_n, std::memory_order_relaxed);
  if (hrtf_sw) hrtf_switches_.fetch_add(hrtf_sw, std::memory_order_relaxed);
  peak_.store(peak, std::memory_order_relaxed);
  peak_l_.store(pk_l, std::memory_order_relaxed);
  peak_r_.store(pk_r, std::memory_order_relaxed);
}

MixerStats Mixer::stats() const {
  MixerStats s;
  s.frames_rendered = frames_rendered_.load(std::memory_order_relaxed);
  s.callbacks = callbacks_.load(std::memory_order_relaxed);
  s.voices_active = voices_active_.load(std::memory_order_relaxed);
  s.commands_dropped = dropped_.load(std::memory_order_relaxed);
  s.peak = peak_.load(std::memory_order_relaxed);
  s.clipped_samples = clipped_.load(std::memory_order_relaxed);
  s.peak_pre_max = peak_pre_max_.load(std::memory_order_relaxed);
  s.voices_spatial = voices_spatial_.load(std::memory_order_relaxed);
  s.voices_hrtf = voices_hrtf_.load(std::memory_order_relaxed);
  s.peak_l = peak_l_.load(std::memory_order_relaxed);
  s.peak_r = peak_r_.load(std::memory_order_relaxed);
  s.hrtf_switches = hrtf_switches_.load(std::memory_order_relaxed);
  s.pitch_rejected = pitch_rejected_.load(std::memory_order_relaxed);
  return s;
}

} // namespace tulpar::engine::audio
