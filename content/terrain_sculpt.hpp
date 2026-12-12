// L6 CONTENT — Arazi yontma yan dosyasi (`<sahne>.yontma`, YAPILACAKLAR H3, Tuzaklar 8fa).
//
// NEDEN YAN DOSYA: editorun fircasi arazi izgarasinin her noktasina bir yukseklik farki yazar
// (izgara 512x512'ye kadar: 1 MB). SceneDesc sabit boyutlu ve kopyalanir (geri al kayitlari,
// pano), bu veri ona sigmaz. Sahne metni yalniz "bu arazi kacinci kayit" der
// (`arazi_yontma N`, SceneEntity::terrain_sculpt); farklar burada. `.sahneb` gibi sahnenin
// yaninda durur ama TURETILMIS DEGIL: kaynak dosyadir (silinirse yontma kaybolur).
// Oyun bu dosyayi OKUMAZ: sahne derleyicisi (scene_compile) farklari blob'a gomer.
//
// Bicim (kucuk-endian, 4 bayt hizali):
//   baslik  : magic 'TYNT', surum, endian (0x01020304), kayit sayisi
//   kayit   : genislik, yukseklik (izgara NOKTA sayisi, SceneEntity::terrain_width/height ile
//             ayni sozlesme), sonra genislik*yukseklik float (satir-major, z*genislik+x)
// Bos kayit (0x0) gecerlidir: "bu yuvada yontma yok".
#pragma once
#include <cstddef>
#include <cstdint>

#include "core/memory/arena.hpp"
#include "content/scene.hpp"

namespace tulpar::engine::content {

constexpr uint32_t kSculptMagic = 0x544E5954u; // "TYNT"
constexpr uint32_t kSculptVersion = 1;
constexpr uint32_t kSculptMaxSide = 512; // editor siniri (content/reflect.hpp "Genislik" 4..512)

struct SculptRecord {
  uint32_t width = 0, height = 0;
  const float *deltas = nullptr; // width*height; 0x0 kayitta nullptr
};

// ".sahne" -> ".yontma" (uzanti yoksa ekler). false: sigmadi.
bool sculpt_path_for(const char *scene_path, char *out, size_t cap);
// Herhangi bir fark sifirdan farkli mi (bos yontma kaydedilmez).
bool sculpt_nonzero(const float *deltas, uint32_t count);
// Dosyaya yaz (scene_save gibi dogrudan; kisa yazma HATA doner).
bool sculpt_file_save(const char *path, const SculptRecord *recs, uint32_t count, SceneError *err);
// Oku: farklar `arena`dan; `recs` cap kayitlik. Bozuk/kisa dosya HATA (sessizce sifir degil).
bool sculpt_file_load(Arena &arena, const char *path, SculptRecord *recs, uint32_t cap, uint32_t *count, SceneError *err);

} // namespace tulpar::engine::content
