#include "app/editor_sculpt.hpp"

#include <cstring>

namespace tulpar::engine::app {

namespace {
bool refers(const content::SceneEntity &e, int32_t slot) {
  return (e.components & content::kSceneTerrain) && e.terrain_sculpt == slot;
}
} // namespace

bool sculpt_slot_live(const content::SceneDesc &d, const content::SceneHistory &h, int32_t slot) {
  if (slot < 0) return false;
  for (uint32_t i = 0; i < d.entity_count; i++)
    if (refers(d.entities[i], slot)) return true;
  // Set: once/sonra; Add: eklenen (after); Remove: silinen (before). Diger turlerin varlik alanlari bos (bilesen 0).
  for (uint32_t i = 0; i < h.count(); i++) {
    const content::SceneOp *op = h.op(i);
    if (refers(op->before, slot) || refers(op->after, slot)) return true;
  }
  return false;
}

int32_t sculpt_new_version(SculptPool &p, Arena &arena, const content::SceneDesc &d, const content::SceneHistory &h, int32_t src,
                           uint32_t w, uint32_t hgt) {
  if (w < 2 || hgt < 2) return -1;
  const uint32_t total = w * hgt;
  const TerrainSculptLayer *from = nullptr;
  if (src >= 0 && (uint32_t)src < p.n && p.layers[src].deltas && p.layers[src].width == w && p.layers[src].height == hgt)
    from = &p.layers[src];
  int32_t slot = -1;
  float *buf = nullptr;
  if (p.n < SculptPool::kMax) {
    buf = arena.alloc_array<float>(total);
    if (buf) {
      slot = (int32_t)p.n++;
      p.cap[slot] = total;
      p.allocated++;
    }
  }
  if (slot < 0) {
    // En kucuk yeten olu tampon: buyuk araziye ait tampon kucuk yontmaya harcanmasin.
    for (uint32_t i = 0; i < p.n; i++) {
      if (p.cap[i] < total || (int32_t)i == src || sculpt_slot_live(d, h, (int32_t)i)) continue;
      if (slot < 0 || p.cap[i] < p.cap[slot]) slot = (int32_t)i;
    }
    if (slot < 0) return -1;
    buf = p.layers[slot].deltas;
    p.reused++;
  }
  if (from) std::memcpy(buf, from->deltas, (size_t)total * sizeof(float));
  else std::memset(buf, 0, (size_t)total * sizeof(float));
  p.layers[slot] = TerrainSculptLayer{buf, w, hgt, p.layers[slot].version + 1};
  return slot;
}

} // namespace tulpar::engine::app
