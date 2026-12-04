// L6 CONTENT — TTF'ten glif atlasi (stb_truetype, yukleme aninda) ve UTF-8
// metin cizimi (renderer UI dortgenleri). Kapsam: ASCII + Latin-1 + Turkce
// harfler (ğ ı ş Ğ İ Ş) + tipografik noktalama (– — ‘ ’ “ ” • …; Geri bildirim
// #20). Aralik disindaki kod noktasi en yakin ASCII'ye esler (kFontAsciiFallback),
// o da yoksa '?' cizilir ve SAYILIR (missing_count) — sessiz '?' yok. Atlas RGBA8 (beyaz + alfa); (0,0) texeli beyaz opak
// (ui_rect bunu kullanir).
#pragma once
#include <cstdint>

#include "core/memory/arena.hpp"
#include "renderer/renderer.hpp"

namespace tulpar::engine::content {

// Kapsanan kod noktalari (ASCII + Latin-1 + Turkce + U+2010..U+2026 genel
// noktalama). Bitmap ve SDF atlaslari AYNI listeyi kullanir: iki yol
// karsilastirilabilir kalsin. tools/glyph_check.py bu tabloyu OKUR: Tulpar
// kaynaklarindaki her metin kod noktasi burada (ya da asagidaki esleme
// tablosunda) olmali ve paketlenen font (DejaVuSans) her birini icermeli.
// Atlas: 236 glif, 28 px x 2 oversample -> 1024 (kendiliginden katlanir).
constexpr uint32_t kFontRanges = 5;
constexpr uint32_t kFontRangeFirst[kFontRanges] = {32, 0xA0, 0x11E, 0x15E, 0x2010};
constexpr uint32_t kFontRangeCount[kFontRanges] = {95, 96, 20, 2, 23};
constexpr uint32_t kFontGlyphTotal = 95 + 96 + 20 + 2 + 23;
// Aralik disi -> en yakin ASCII (tek glif). Yalniz anlamin korundugu eslemeler;
// gerisi '?' (sayilir). glyph_check.py bu tabloyu da okur.
constexpr uint32_t kFontFallbackCount = 11;
constexpr uint32_t kFontAsciiFallback[kFontFallbackCount][2] = {
    {0x2032, '\''}, {0x2033, '"'}, {0x2039, '<'}, {0x203A, '>'}, {0x2212, '-'}, {0x2190, '<'},
    {0x2192, '>'}, {0x2248, '~'}, {0x2264, '<'}, {0x2265, '>'}, {0x2215, '/'}};

struct Glyph {
  float u0 = 0, v0 = 0, u1 = 0, v1 = 0; // atlas uv
  float xoff = 0, yoff = 0, w = 0, h = 0; // piksel, sol ust orijine gore
  float advance = 0;
};

// --- SDF (imzali uzaklik alani) atlasi ---------------------------------------
// Bitmap atlasin kapsama (coverage) degeri yerine KONTURA OLAN UZAKLIK durur:
// buyutuldugunde kenar bulanik ikili karisim degil, yeniden kurulabilen keskin
// bir egri olur. Shader tarafi BASKA bir katmanin isi (renderer): burada yalniz
// atlas uretilir ve shader'in ihtiyac duydugu iki sayi (on_edge, pixel_dist_scale)
// disari verilir — alpha = clamp(0.5 + (d - on_edge) * 255 / (pixel_dist_scale * fwidth_px)).
struct SdfAtlas {
  uint8_t *pixels = nullptr; // size*size, TEK kanal (Arena'da); on_edge = kontur
  uint32_t size = 0, padding = 0, glyph_count = 0;
  uint8_t on_edge = 128;        // konturun 8-bit degeri
  float pixel_dist_scale = 0;   // 1 piksellik uzaklik = kac 8-bit adim
  Glyph *glyphs = nullptr;      // kFontRange* sirasina gore ardisik
  float px = 0, line = 0, ascent = 0;
  uint32_t range_offset[kFontRanges] = {};
  const Glyph *glyph(uint32_t cp) const {
    if (!glyphs) return nullptr;
    for (uint32_t i = 0; i < kFontRanges; i++)
      if (cp >= kFontRangeFirst[i] && cp < kFontRangeFirst[i] + kFontRangeCount[i]) return &glyphs[range_offset[i] + (cp - kFontRangeFirst[i])];
    return nullptr;
  }
};
// TTF -> SDF atlas (CPU). Raf (shelf) paketleyici; sigmazsa atlas kenari
// ikiye katlanir (2048'e kadar). padding: glif cevresindeki uzaklik bandi
// (piksel) — buyutme oraninin yarisindan buyuk olmali, yoksa alan kirpilir.
// false: dosya okunamadi, arena dolu ya da glifler sigmadi.
bool font_build_sdf_atlas(Arena &arena, const char *ttf_path, float pixel_height, uint32_t atlas_size, uint32_t padding, SdfAtlas *out);

// SDF ATLAS DISK ONBELLEGI (G8). Kurulum stb'nin glif basina SDF hesabi yuzunden pahali (236 glif, 32 px, pay 8:
// 57,7 ms, 2026-12-04 RTX 5080 makinesinin CPU'su; telefonda katlari beklenir, OLCULMEDI). Atlas bir kez kurulur,
// `<cache_dir>/sdf_<anahtar>.bin`e yazilir. Anahtar: TTF ICERIGI + px + atlas kenari + pay + aralik tablolari + bicim
// surumu (FNV-1a 64), yani yazi tipi ya da ayar degisince eski dosya kendiliginden gecersiz. Okuma her alani dogrular
// (sihir, surum, anahtar, boyut tam esit, uv [0,1], sonlu sayilar); uymayan dosya REDDEDILIR ve atlas yeniden kurulup
// uzerine yazilir. Yazma gecici dosya + atomik yerine koyma.
enum class SdfCacheResult : uint8_t {
  Off = 0,      // cache_dir yok: kuruldu, yazilmadi
  Hit,          // diskten okundu
  Built,        // yoktu: kuruldu + yazildi
  Rejected,     // vardi ama gecersizdi (bozuk / baska anahtar): kuruldu + uzerine yazildi
  NotSaved,     // kuruldu ama yazilamadi (dizin yok / disk dolu) — atlas yine gecerli
};
const char *sdf_cache_result_name(SdfCacheResult r);
// cache_dir null/bos: font_build_sdf_atlas ile ayni. path_out (istege bagli): onbellek dosyasinin yolu.
bool font_sdf_atlas_cached(Arena &arena, const char *ttf_path, float pixel_height, uint32_t atlas_size, uint32_t padding,
                           const char *cache_dir, SdfAtlas *out, SdfCacheResult *res, char *path_out = nullptr, size_t path_cap = 0);

// SDF KALITE OLCUMU (CPU; GPU gerekmez). Ayni glifi ayni hedef cozunurlukte
// iki yolla yeniden kurar ve yuksek cozunurluklu GERCEK rasterle karsilastirir:
//   1. bitmap atlas: kapsama degeri bilineer buyutulur (bugunku yol),
//   2. SDF atlas: uzaklik bilineer ornekilir, kenar turev genisligiyle cozulur.
// edge_px = gecis bandindaki (0.25 < a < 0.75) piksel sayisi / gercek siluetin
// cevre uzunlugu — yani "kenar kac hedef piksele yayildi". Kucuk = keskin.
struct SdfQuality {
  float sdf_edge_px = 0, bitmap_edge_px = 0;
  float sdf_error = 0, bitmap_error = 0; // gercege gore yanlis siniflandirilan piksel orani
  uint32_t width = 0, height = 0, perimeter = 0;
  float magnify = 0, pixel_height = 0;
};
bool font_measure_sdf_quality(const char *ttf_path, uint32_t codepoint, float pixel_height, float magnify, uint32_t padding,
                              SdfQuality *out);

class Font {
public:
  // pixel_height: glif yuksekligi (piksel); atlas_size: kare atlas kenari.
  bool load(Arena &arena, renderer::Renderer &r, const char *ttf_path, float pixel_height, uint32_t atlas_size = 512);
  // SDF atlasi yukler (dortgen geometrisi ayni; DOKU ARTIK KAPSAMA DEGIL).
  // Cizim icin SDF'i cozen bir shader gerekir — sdf() true iken bitmap
  // shader'i kullanmak metni sismis/bulanik gosterir.
  // cache_dir verilirse atlas disk onbelleginden (font_sdf_atlas_cached); res neyin oldugunu soyler.
  bool load_sdf(Arena &arena, renderer::Renderer &r, const char *ttf_path, float pixel_height, uint32_t atlas_size = 1024,
                uint32_t padding = 8, const char *cache_dir = nullptr, SdfCacheResult *res = nullptr);
  bool sdf() const { return sdf_; }
  uint8_t sdf_on_edge() const { return sdf_on_edge_; }
  float sdf_pixel_dist_scale() const { return sdf_pixel_dist_scale_; }
  bool loaded() const { return atlas_.valid(); }
  renderer::MaterialHandle atlas() const { return atlas_; }
  float height() const { return px_; }
  float line_height() const { return line_; }
  float ascent() const { return ascent_; }
  const Glyph *glyph(uint32_t codepoint) const;
  // Cizilecek glif: aralikta yoksa ASCII eslemesi, o da yoksa '?' (SAYILIR).
  const Glyph *glyph_or_fallback(uint32_t codepoint) const;
  // '?' ile cizilen kod noktasi sayisi (text_width + draw cagrilari) ve ilki.
  uint32_t missing_count() const { return missing_; }
  uint32_t first_missing() const { return first_missing_; }
  float text_width(const char *utf8, float scale = 1.0f) const;
  // (x, y) metnin SOL UST kosesi. Renderer UI kuyruguna dortgen ekler.
  void draw(renderer::Renderer &r, float x, float y, const char *utf8, uint32_t rgba, float scale = 1.0f) const;
  static uint32_t decode_utf8(const char **p); // bir kod noktasi okur, *p ilerler

private:
  static constexpr uint32_t kRanges = kFontRanges;
  Glyph *glyphs_ = nullptr; // her aralik icin ardisik
  uint32_t range_first_[kRanges] = {kFontRangeFirst[0], kFontRangeFirst[1], kFontRangeFirst[2], kFontRangeFirst[3], kFontRangeFirst[4]};
  uint32_t range_count_[kRanges] = {kFontRangeCount[0], kFontRangeCount[1], kFontRangeCount[2], kFontRangeCount[3], kFontRangeCount[4]};
  mutable uint32_t missing_ = 0, first_missing_ = 0;
  uint32_t range_offset_[kRanges] = {};
  renderer::MaterialHandle atlas_{};
  float px_ = 0, line_ = 0, ascent_ = 0;
  uint32_t atlas_size_ = 0;
  bool sdf_ = false;
  uint8_t sdf_on_edge_ = 128;
  float sdf_pixel_dist_scale_ = 0;
};

} // namespace tulpar::engine::content
