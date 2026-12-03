#include "audio/device.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <miniaudio.h>

#if !defined(_WIN32)
#include <pthread.h>
#include <sched.h>
#endif

namespace tulpar::engine::audio {

namespace {
struct Impl {
  ma_context context;
  ma_device device;
  Mixer *mixer;
};
void data_callback(ma_device *dev, void *out, const void *, ma_uint32 frames) {
  Impl *im = static_cast<Impl *>(dev->pUserData);
  im->mixer->render(static_cast<float *>(out), frames);
}

// Ses thread'inin GERCEK zamanlama sinifini OKU (iddia degil olcum).
// miniaudio thread'i kendi acar; POSIX'te ma_thread == pthread_t.
void measure_thread_priority(ma_device &dev, DeviceInfo &info) {
  std::snprintf(info.thread_policy, sizeof info.thread_policy, "?");
  info.thread_priority = 0;
  info.thread_realtime = false;
#if !defined(_WIN32)
  pthread_t th = (pthread_t)dev.thread;
  if (th == (pthread_t)0) return; // arka uc kendi thread'ini yonetiyor
  int policy = 0;
  sched_param sp;
  std::memset(&sp, 0, sizeof sp);
  if (pthread_getschedparam(th, &policy, &sp) != 0) return;
  const char *name = "OTHER";
  if (policy == SCHED_FIFO) { name = "FIFO"; info.thread_realtime = true; }
  else if (policy == SCHED_RR) { name = "RR"; info.thread_realtime = true; }
#ifdef SCHED_IDLE
  else if (policy == SCHED_IDLE) name = "IDLE";
#endif
#ifdef SCHED_BATCH
  else if (policy == SCHED_BATCH) name = "BATCH";
#endif
  std::snprintf(info.thread_policy, sizeof info.thread_policy, "%s", name);
  info.thread_priority = sp.sched_priority;
#else
  (void)dev;
#endif
}
// Bu platformda sirayla denenen arka uclar (null haric). TEK KAYNAK: init de
// test de buradan okur. Platform dali audio/miniaudio_impl.c'deki MA_ENABLE_*
// dallariyla AYNI olmali; olmadigi gun ma_context_init "No backend" doner ve
// ses sessizce kapanir (Tuzaklar 8ey) — kapi `audio_platform_backends_are_compiled_in`.
uint32_t fill_platform_backends(ma_backend *b) {
  uint32_t n = 0;
#if defined(__ANDROID__)
  b[n++] = ma_backend_aaudio; b[n++] = ma_backend_opensl;
#elif defined(__APPLE__)
  b[n++] = ma_backend_coreaudio;
#elif defined(_WIN32)
  b[n++] = ma_backend_wasapi; b[n++] = ma_backend_dsound; b[n++] = ma_backend_winmm;
#else
  b[n++] = ma_backend_pulseaudio; b[n++] = ma_backend_alsa;
#endif
  return n;
}
} // namespace

uint32_t platform_backends(PlatformBackend *out, uint32_t cap) {
  ma_backend b[kMaxPlatformBackends];
  const uint32_t n = fill_platform_backends(b);
  for (uint32_t i = 0; i < n && i < cap; i++) {
    out[i].name = ma_get_backend_name(b[i]);
    out[i].compiled = ma_is_backend_enabled(b[i]) != 0;
  }
  return n;
}

bool backend_compiled(const char *name) {
  if (!name) return false;
  for (int i = 0; i <= (int)ma_backend_null; i++) {
    const ma_backend be = (ma_backend)i;
    if (std::strcmp(ma_get_backend_name(be), name) == 0) return ma_is_backend_enabled(be) != 0;
  }
  return false; // bilinmeyen ad
}

bool AudioDevice::init(Mixer &mixer, const DeviceConfig &cfg) {
  mixer_ = &mixer;
  Impl *im = static_cast<Impl *>(std::calloc(1, sizeof(Impl)));
  if (!im) { std::snprintf(err_, sizeof err_, "bellek"); return false; }
  im->mixer = &mixer;
  ma_backend backends[kMaxPlatformBackends];
  ma_uint32 nb = 0;
  if (cfg.null_backend) backends[nb++] = ma_backend_null;
  else nb = fill_platform_backends(backends);
  ma_context_config cc = ma_context_config_init();
  // Ses thread'i onceligi: varsayilan miniaudio'nun `highest`i; istenirse
  // gercek zamanli (SCHED_FIFO). Ayricalik yoksa miniaudio sessizce duser —
  // bu yuzden sonuc asagida OLCULUR (measure_thread_priority).
  cc.threadPriority = cfg.realtime_thread ? ma_thread_priority_realtime : ma_thread_priority_highest;
  ma_result r = ma_context_init(backends, nb, &cc, &im->context);
  if (r != MA_SUCCESS) { std::snprintf(err_, sizeof err_, "ma_context_init: %s", ma_result_description(r)); std::free(im); return false; }
  ma_device_config dc = ma_device_config_init(ma_device_type_playback);
  dc.playback.format = ma_format_f32;
  dc.playback.channels = cfg.channels;
  dc.sampleRate = cfg.sample_rate;
  dc.periodSizeInFrames = cfg.period_frames;
  dc.dataCallback = data_callback;
  dc.pUserData = im;
  r = ma_device_init(&im->context, &dc, &im->device);
  if (r != MA_SUCCESS) {
    std::snprintf(err_, sizeof err_, "ma_device_init: %s", ma_result_description(r));
    ma_context_uninit(&im->context);
    std::free(im);
    return false;
  }
  mixer.init(im->device.sampleRate, im->device.playback.channels);
  std::snprintf(info_.backend, sizeof info_.backend, "%s", ma_get_backend_name(im->context.backend));
  size_t nlen = 0;
  ma_device_get_name(&im->device, ma_device_type_playback, info_.name, sizeof info_.name, &nlen);
  info_.sample_rate = im->device.sampleRate;
  info_.channels = im->device.playback.channels;
  info_.period_frames = im->device.playback.internalPeriodSizeInFrames;
  r = ma_device_start(&im->device);
  measure_thread_priority(im->device, info_);
  if (r != MA_SUCCESS) {
    std::snprintf(err_, sizeof err_, "ma_device_start: %s", ma_result_description(r));
    ma_device_uninit(&im->device);
    ma_context_uninit(&im->context);
    std::free(im);
    return false;
  }
  impl_ = im;
  started_ = true;
  return true;
}

bool AudioDevice::pause() {
  if (!impl_) return false;
  if (paused_) return true;
  const ma_result r = ma_device_stop(&static_cast<Impl *>(impl_)->device);
  if (r != MA_SUCCESS) { std::snprintf(err_, sizeof err_, "ma_device_stop: %s", ma_result_description(r)); return false; }
  paused_ = true;
  return true;
}
bool AudioDevice::resume() {
  if (!impl_) return false;
  if (!paused_) return true;
  const ma_result r = ma_device_start(&static_cast<Impl *>(impl_)->device);
  if (r != MA_SUCCESS) { std::snprintf(err_, sizeof err_, "ma_device_start: %s", ma_result_description(r)); return false; }
  paused_ = false;
  return true;
}

void AudioDevice::shutdown() {
  if (!impl_) return;
  Impl *im = static_cast<Impl *>(impl_);
  ma_device_uninit(&im->device);
  ma_context_uninit(&im->context);
  std::free(im);
  impl_ = nullptr;
  started_ = false;
  paused_ = false;
}

} // namespace tulpar::engine::audio
