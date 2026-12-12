// L6 CONTENT — Prosedurel ruzgar alani (500 madde listesi #472 "Wind
// Animation" — rhi/shaders/foliage.vert'in ("bu oturumda yazildi, kablolama
// BEKLIYOR" notuyla) ihtiyac duydugu CPU-tarafi ruzgar orneklemesi: shader
// bir "zaman" alani + vertex basina ruzgar-agirligi bekliyordu, bu fonksiyon
// gelecekte o alanlari BESLEYECEK ruzgar VEKTORUNU dunya konumu+zamana gore
// hesaplar). core/math/noise.hpp'nin (fbm_2d) DOGRUDAN tuketicisi.
#pragma once
#include "core/math/vec.hpp"

namespace tulpar::engine::content {

struct WindField {
  Vec2 direction{1, 0};    // ANA ruzgar yonu, NORMALIZE EDILMIS OLMALI (cagiran saglar)
  float strength = 1.0f;   // temel ruzgar siddeti (dunya birimi/saniye cinsinden bukulme olcegi)
  float gustiness = 0.5f;  // [0,1]: ani ruzgar (gust) varyasyon MIKTARI
  float gust_frequency = 0.3f; // gurultunun dunya-uzayi orneklemesi icin frekans
  uint32_t seed = 0;
};

// world_x,world_z: orneklenen dunya konumu. t: zaman (saniye, MONOTON
// ARTAN). Donus: o nokta/zamandaki ruzgar VEKTORU (yon*siddet, dunya XZ
// duzleminde). gustiness=0 -> HER ZAMAN TAM olarak direction*strength
// (gurultudan bagimsiz, testlerde dogrudan kanitlanir).
Vec2 sample_wind(const WindField &wind, float world_x, float world_z, float t);

// --- Sahnenin ruzgari (H5, 2026-12-04) ---------------------------------------
// Sahnedeki ruzgar bilesenlerinin TOPLAMI. Ruzgar bileseni KONUMSUZDUR (alan butun sahneyi kaplar); birden cok ruzgar
// vektorel toplanir. Editor onizlemesi ve SceneRuntime AYNI kumeyi (scene_blob.hpp scene_wind_set) ve ayni ornekleyiciyi
// kullanir: editorde gorulen surukleme oyunda da olur.
constexpr uint32_t kWindSetMax = 8;
struct WindSet {
  WindField f[kWindSetMax];
  uint32_t n = 0;
  uint32_t dropped = 0; // kKWindSetMax'i asan ruzgar bileseni (SESSIZ degil: cagiran soyler)
  // Yon normalize edilir; sifir yon ya da siddet <= 0 / sonlu olmayan deger ruzgar degildir (false, sayilmaz).
  bool add(Vec2 direction, float strength, float gustiness, float gust_frequency, uint32_t seed);
};
// Toplam ruzgar vektoru (bos kume: 0).
Vec2 sample_wind_set(const WindSet &w, float world_x, float world_z, float t);
// Parcacigin yatay hizi ruzgar hizina bu oranla (1/s) yaklasir: v_xz += (ruzgar - v_xz) * min(1, k*dt). Sinirli (hiz
// ruzgari asmaz), dt'ye kararli; 1.5/s = ~0.7 s'de farkin %63'u kapanir (duman/yaprak icin gozle secildi, 2026-12-04).
constexpr float kParticleWindCoupling = 1.5f;

} // namespace tulpar::engine::content
