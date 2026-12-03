/* miniaudio govdesi (vendored, MIT-0). Yalniz gereken: cihaz + WAV/FLAC/MP3 kod cozme.
   Motor karistiricisi bizim (audio/mixer.cpp): miniaudio'nun engine/node graph'i yok. */
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MA_NO_RESOURCE_MANAGER
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS
#define MA_ENABLE_NULL
#if defined(__ANDROID__)
#define MA_ENABLE_AAUDIO   /* dusuk gecikme (API 26+); libaaudio dlopen */
#define MA_ENABLE_OPENSL   /* yedek */
#elif defined(__APPLE__)
#define MA_ENABLE_COREAUDIO
#elif defined(_WIN32)
/* WASAPI -> DirectSound -> WinMM. Bu dal 2026-12-03'e kadar YOKTU: Windows #else'e
   dusuyor, yalniz PulseAudio + ALSA aciliyordu (ikisi de Windows'ta derlenmez) ve
   ma_context_init "No backend" donuyordu -> oyun ve editor SESSIZ (Tuzaklar 8ey).
   Uclu de runtime'da LoadLibrary ile yuklenir; ek link kutuphanesi gerekmez. */
#define MA_ENABLE_WASAPI
#define MA_ENABLE_DSOUND
#define MA_ENABLE_WINMM
#else
#define MA_ENABLE_PULSEAUDIO
#define MA_ENABLE_ALSA
#endif
#include <miniaudio.h>
