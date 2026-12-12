#include "content/terrain_sculpt.hpp"

#include <cstdio>
#include <cstring>

namespace tulpar::engine::content {

namespace {
constexpr uint32_t kSculptEndian = 0x01020304u;
bool fail(SceneError *err, const char *what, const char *path) {
  if (err) { err->line = 0; std::snprintf(err->msg, sizeof err->msg, "yontma: %s (%s)", what, path); }
  return false;
}
} // namespace

bool sculpt_path_for(const char *scene_path, char *out, size_t cap) {
  const size_t n = std::strlen(scene_path);
  const char *ext = ".sahne";
  const size_t el = std::strlen(ext);
  int w;
  if (n >= el && std::strcmp(scene_path + n - el, ext) == 0) w = std::snprintf(out, cap, "%.*s.yontma", (int)(n - el), scene_path);
  else w = std::snprintf(out, cap, "%s.yontma", scene_path);
  return w > 0 && (size_t)w < cap;
}

bool sculpt_nonzero(const float *deltas, uint32_t count) {
  if (!deltas) return false;
  for (uint32_t i = 0; i < count; i++)
    if (deltas[i] != 0.0f) return true;
  return false;
}

bool sculpt_file_save(const char *path, const SculptRecord *recs, uint32_t count, SceneError *err) {
  FILE *f = std::fopen(path, "wb");
  if (!f) return fail(err, "dosya yazilamadi", path);
  const uint32_t head[4] = {kSculptMagic, kSculptVersion, kSculptEndian, count};
  bool ok = std::fwrite(head, sizeof head, 1, f) == 1;
  for (uint32_t i = 0; ok && i < count; i++) {
    const bool bos = !recs[i].deltas || recs[i].width == 0 || recs[i].height == 0;
    const uint32_t wh[2] = {bos ? 0u : recs[i].width, bos ? 0u : recs[i].height};
    ok = std::fwrite(wh, sizeof wh, 1, f) == 1;
    const size_t n = (size_t)wh[0] * wh[1];
    if (ok && n) ok = std::fwrite(recs[i].deltas, sizeof(float), n, f) == n;
  }
  ok = (std::fclose(f) == 0) && ok;
  return ok ? true : fail(err, "yazma eksik", path);
}

bool sculpt_file_load(Arena &arena, const char *path, SculptRecord *recs, uint32_t cap, uint32_t *count, SceneError *err) {
  if (count) *count = 0;
  FILE *f = std::fopen(path, "rb");
  if (!f) return fail(err, "dosya acilamadi", path);
  uint32_t head[4] = {0, 0, 0, 0};
  bool ok = std::fread(head, sizeof head, 1, f) == 1;
  if (!ok || head[0] != kSculptMagic) { std::fclose(f); return fail(err, "yontma dosyasi degil", path); }
  if (head[1] != kSculptVersion) { std::fclose(f); return fail(err, "desteklenmeyen surum", path); }
  if (head[2] != kSculptEndian) { std::fclose(f); return fail(err, "bayt sirasi uyusmuyor", path); }
  if (head[3] > cap) { std::fclose(f); return fail(err, "kayit sayisi siniri asiyor", path); }
  for (uint32_t i = 0; i < head[3]; i++) {
    uint32_t wh[2] = {0, 0};
    if (std::fread(wh, sizeof wh, 1, f) != 1) { std::fclose(f); return fail(err, "kisa dosya (kayit basligi)", path); }
    recs[i] = SculptRecord{};
    if (wh[0] == 0 && wh[1] == 0) continue; // bos yuva
    if (wh[0] < 2 || wh[1] < 2 || wh[0] > kSculptMaxSide || wh[1] > kSculptMaxSide) { std::fclose(f); return fail(err, "kayit boyutu gecersiz", path); }
    const size_t n = (size_t)wh[0] * wh[1];
    float *d = arena.alloc_array<float>(n);
    if (!d) { std::fclose(f); return fail(err, "arena dolu", path); }
    if (std::fread(d, sizeof(float), n, f) != n) { std::fclose(f); return fail(err, "kisa dosya (farklar)", path); }
    recs[i].width = wh[0]; recs[i].height = wh[1]; recs[i].deltas = d;
  }
  // Fazladan bayt: baska bir yazarin dosyasi ya da bozulma — sessizce yok sayilmaz.
  const int fazla = std::fgetc(f);
  std::fclose(f);
  if (fazla != EOF) return fail(err, "dosya sonunda fazladan veri", path);
  if (count) *count = head[3];
  return true;
}

} // namespace tulpar::engine::content
