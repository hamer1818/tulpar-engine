#include "content/scene_runtime.hpp"
#include "content/poly.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>

#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

#include "content/gltf.hpp"
#include "content/hash.hpp"
#include "content/image.hpp"

namespace tulpar::engine::content {

namespace {
Vec3 v3(const float *f) { return {f[0], f[1], f[2]}; }
Quat q4(const float *f) { return {f[0], f[1], f[2], f[3]}; }

// Kayittaki malzeme alanlari -> renderer::PbrParams. Isima rengi YAZAR sRGB'si, siddet AYRI alan: renderer rengi
// dogrusala cevirip siddetle DOGRUSAL uzayda carpar (write_material_ubo) — editor de boyle verir. Eskiden burada
// siddet sRGB renge carpiliyordu (yorum "PbrParams'ta siddet yok" diyordu, bayatti): siddet 1 degilken oyunun
// isimasi editordekinden farkliydi (srgb_to_linear dogrusal degil; Tuzaklar 8fe).
renderer::PbrParams pbr_fields(float metallic, float roughness, float reflectance, const float *emissive, float strength) {
  renderer::PbrParams p;
  p.metallic = metallic;
  p.roughness = roughness;
  p.reflectance = reflectance;
  p.emissive = Vec3{emissive[0], emissive[1], emissive[2]};
  p.emissive_strength = strength;
  return p;
}
renderer::PbrParams pbr_of(const SceneBlobDraw &d) {
  return pbr_fields(d.metallic, d.roughness, d.reflectance, d.emissive, d.emissive_strength);
}
renderer::PbrParams pbr_of(const SceneBlobSurface &s) {
  return pbr_fields(s.metallic, s.roughness, s.reflectance, s.emissive, s.emissive_strength);
}

} // namespace

// --- v6 prosedurel mesh ureticileri -----------------------------------------
// Hepsi YUKLEME aninda, cagiranin arenasindan GECICI yer alarak calisir
// (mark/reset_to): mesh GPU'ya gittikten sonra CPU tarafi tamponlara ihtiyac
// yok. std::malloc DEGIL — motorun tek bellek kaynagi arena, ve AllocGate
// global ayirmalari sayiyor.
//
// ISIMSIZ ALANIN DISINDALAR (bildirimleri scene_runtime.hpp'de): EDITOR de
// ayni ucunu cagirir. Editor canli SceneDesc'ten onizleme cizer, SceneRuntime
// derlenmis blobtan; ikisi AYNI geometriyi uretmezse editorde gorulen sey
// oyunda cikan sey olmaz. PR #331 bu ureticileri editore ELLE kopyalamisti ve
// kopyadaki gerstner formulu YANLISTI (k * theta iki kez uygulaniyordu), yani
// editorun suyu derlenmis sahnenin suyundan baska dalgalaniyordu.

renderer::MeshHandle make_terrain_mesh(Arena &tmp, renderer::Renderer &r, const HeightmapConfig &cfg, const float *deltas) {
  if (cfg.width < 2 || cfg.height < 2) return renderer::MeshHandle{};
  const uint32_t nverts = cfg.width * cfg.height;
  float *heights = tmp.alloc_array<float>(nverts);
  renderer::Vertex *verts = tmp.alloc_array<renderer::Vertex>(nverts);
  if (!heights || !verts) return renderer::MeshHandle{};
  generate_heightmap(cfg, heights);
  if (deltas) {
    for (uint32_t j = 0; j < nverts; j++) {
      heights[j] += deltas[j];
    }
  }
  for (uint32_t z = 0; z < cfg.height; z++) {
    for (uint32_t x = 0; x < cfg.width; x++) {
      const uint32_t i = z * cfg.width + x;
      verts[i].pos = {(float)x * cfg.cell_size, heights[i], (float)z * cfg.cell_size};
      verts[i].uv = {(float)x / (float)(cfg.width - 1), (float)z / (float)(cfg.height - 1)};
      verts[i].nrm = {0, 1, 0}; // kenar halkasi: merkezi fark yok, yukari
    }
  }
  // Merkezi fark (Sobel degil): komsu yukseklik farkindan egim. Kenarlar
  // disarida birakildi cunku disarida komsu YOK; orada duz yukari kalir.
  for (uint32_t z = 1; z + 1 < cfg.height; z++) {
    for (uint32_t x = 1; x + 1 < cfg.width; x++) {
      const float hl = heights[z * cfg.width + x - 1], hr = heights[z * cfg.width + x + 1];
      const float hd = heights[(z - 1) * cfg.width + x], hu = heights[(z + 1) * cfg.width + x];
      verts[z * cfg.width + x].nrm = normalize(Vec3{hl - hr, 2.0f * cfg.cell_size, hd - hu});
    }
  }
  const uint32_t nindices = (cfg.width - 1) * (cfg.height - 1) * 6;
  uint32_t *indices = tmp.alloc_array<uint32_t>(nindices);
  if (!indices) return renderer::MeshHandle{};
  uint32_t k = 0;
  for (uint32_t z = 0; z + 1 < cfg.height; z++) {
    for (uint32_t x = 0; x + 1 < cfg.width; x++) {
      const uint32_t i0 = z * cfg.width + x, i1 = i0 + 1, i2 = (z + 1) * cfg.width + x, i3 = i2 + 1;
      indices[k++] = i0; indices[k++] = i2; indices[k++] = i1;
      indices[k++] = i1; indices[k++] = i2; indices[k++] = i3;
    }
  }
  return r.create_mesh(verts, nverts, indices, nindices);
}

bool update_terrain_mesh_vertices(Arena &tmp, renderer::Renderer &r, renderer::MeshHandle mesh, const HeightmapConfig &cfg, const float *deltas) {
  if (cfg.width < 2 || cfg.height < 2 || !mesh.valid()) return false;
  const uint32_t nverts = cfg.width * cfg.height;
  float *heights = tmp.alloc_array<float>(nverts);
  renderer::Vertex *verts = tmp.alloc_array<renderer::Vertex>(nverts);
  if (!heights || !verts) return false;
  generate_heightmap(cfg, heights);
  if (deltas) {
    for (uint32_t j = 0; j < nverts; j++) heights[j] += deltas[j];
  }
  for (uint32_t z = 0; z < cfg.height; z++) {
    for (uint32_t x = 0; x < cfg.width; x++) {
      const uint32_t i = z * cfg.width + x;
      verts[i].pos = {(float)x * cfg.cell_size, heights[i], (float)z * cfg.cell_size};
      verts[i].uv = {(float)x / (float)(cfg.width - 1), (float)z / (float)(cfg.height - 1)};
      verts[i].nrm = {0, 1, 0};
    }
  }
  for (uint32_t z = 1; z + 1 < cfg.height; z++) {
    for (uint32_t x = 1; x + 1 < cfg.width; x++) {
      const float hl = heights[z * cfg.width + x - 1], hr = heights[z * cfg.width + x + 1];
      const float hd = heights[(z - 1) * cfg.width + x], hu = heights[(z + 1) * cfg.width + x];
      verts[z * cfg.width + x].nrm = normalize(Vec3{hl - hr, 2.0f * cfg.cell_size, hd - hu});
    }
  }
  return r.update_mesh_vertices(mesh, verts, nverts);
}

// UYARI: blob'da voksel HUCRELERI yok, yalniz izgara boyu + hucre kenari
// (SceneBlobVoxel). Yani bu bir YER TUTUCU dolgu (izgaraya sigan kure) —
// gercek voksel verisi bicime girdiginde burasi onu okuyacak. Yer tutucu
// oldugu ACIKCA yazili olsun diye tek satirlik bir doldurma birakildi:
// sessizce bos bir mesh dondurmek "voksel calismiyor" hatasini gizlerdi.
renderer::MeshHandle make_voxel_mesh(Arena &tmp, renderer::Renderer &r, uint32_t nx, uint32_t ny, uint32_t nz, float cell) {
  if (!nx || !ny || !nz) return renderer::MeshHandle{};
  VoxelGrid grid;
  grid.nx = nx; grid.ny = ny; grid.nz = nz; grid.voxel_size = cell;
  uint8_t *cells = tmp.alloc_array<uint8_t>(nx * ny * nz);
  if (!cells) return renderer::MeshHandle{};
  const Vec3 c{nx * 0.5f, ny * 0.5f, nz * 0.5f};
  const float rad = nx * 0.5f;
  for (uint32_t z = 0; z < nz; z++)
    for (uint32_t y = 0; y < ny; y++)
      for (uint32_t x = 0; x < nx; x++)
        cells[(z * ny + y) * nx + x] = length(Vec3{(float)x - c.x, (float)y - c.y, (float)z - c.z}) < rad ? 1 : 0;
  grid.cells = cells;
  int16_t *mask = tmp.alloc_array<int16_t>(voxel_mesh_mask_capacity(grid));
  if (!mask) return renderer::MeshHandle{};
  const VoxelMeshCounts counts = count_voxel_mesh(grid, mask);
  if (counts.vertices == 0) return renderer::MeshHandle{};
  VoxelVertex *vv = tmp.alloc_array<VoxelVertex>(counts.vertices);
  uint32_t *indices = tmp.alloc_array<uint32_t>(counts.indices);
  renderer::Vertex *verts = tmp.alloc_array<renderer::Vertex>(counts.vertices);
  if (!vv || !indices || !verts) return renderer::MeshHandle{};
  build_voxel_mesh(grid, mask, vv, indices);
  for (uint32_t i = 0; i < counts.vertices; i++) {
    verts[i].pos = vv[i].pos;
    verts[i].nrm = vv[i].nrm;
    verts[i].uv = vv[i].uv;
  }
  return r.create_mesh(verts, counts.vertices, indices, counts.indices);
}

// Su yuzeyi: yer degistirme content/water_wave.hpp'nin DOGRULANMIS
// gerstner_displacement'indan geliyor (formulu burada yeniden turetmek, o
// dosyanin nokta nokta olculen testini atlamak olurdu). Normaller sonlu
// farkla: komsu tepelerin capraz carpimi — analitik turevi ikinci kez yazmak
// yerine tek kaynak (yer degistirme) uzerinden tutarli kalir.
renderer::MeshHandle make_water_mesh(Arena &tmp, renderer::Renderer &r, const GerstnerWave &wave) {
  constexpr uint32_t kN = 64;
  constexpr float kCell = 2.0f;
  const uint32_t nverts = kN * kN;
  renderer::Vertex *verts = tmp.alloc_array<renderer::Vertex>(nverts);
  if (!verts) return renderer::MeshHandle{};
  for (uint32_t z = 0; z < kN; z++) {
    for (uint32_t x = 0; x < kN; x++) {
      const float wx = ((float)x - kN * 0.5f) * kCell, wz = ((float)z - kN * 0.5f) * kCell;
      const Vec3 d = gerstner_displacement(wave, wx, wz, 0.0f);
      const uint32_t i = z * kN + x;
      verts[i].pos = {wx + d.x, d.y, wz + d.z};
      verts[i].uv = {(float)x / (float)(kN - 1), (float)z / (float)(kN - 1)};
      verts[i].nrm = {0, 1, 0};
    }
  }
  for (uint32_t z = 1; z + 1 < kN; z++) {
    for (uint32_t x = 1; x + 1 < kN; x++) {
      const Vec3 px = verts[z * kN + x + 1].pos - verts[z * kN + x - 1].pos;
      const Vec3 pz = verts[(z + 1) * kN + x].pos - verts[(z - 1) * kN + x].pos;
      Vec3 n = normalize(cross(pz, px));
      if (n.y < 0) n = n * -1.0f; // yukari bakan yari kure (dalga tepeleri kivrilmaz)
      verts[z * kN + x].nrm = n;
    }
  }
  const uint32_t nindices = (kN - 1) * (kN - 1) * 6;
  uint32_t *indices = tmp.alloc_array<uint32_t>(nindices);
  if (!indices) return renderer::MeshHandle{};
  uint32_t k = 0;
  for (uint32_t z = 0; z + 1 < kN; z++) {
    for (uint32_t x = 0; x + 1 < kN; x++) {
      const uint32_t i0 = z * kN + x, i1 = i0 + 1, i2 = (z + 1) * kN + x, i3 = i2 + 1;
      indices[k++] = i0; indices[k++] = i2; indices[k++] = i1;
      indices[k++] = i1; indices[k++] = i2; indices[k++] = i3;
    }
  }
  return r.create_mesh(verts, nverts, indices, nindices);
}

bool SceneRuntime::init(Arena &arena, renderer::Renderer &r, const SceneBlobView &view, const char *dir) {
  view_ = view;
  gi_.init(view); // probe yoksa ok()==false doner, apply_world duz ambient'a duser
  stats_ = SceneRuntimeStats{};
  bodies_live_ = false;
  for (uint32_t k = 0; k < kSceneMaxEntities; k++) hidden_[k] = undrawn_[k] = false; // yeni sahne: hepsi gorunur ve cizilir
  for (uint32_t k = 0; k < kSceneMaxEntities; k++) posed_[k] = false;  // ... ve yazarin yerinde
  // CIHAZ VAR MI? `init()` cagrilmamis bir Renderer gecerli bir nesnedir ama
  // GPU kaynagi yaratamaz. Motorun CPU tarafini olcen kapilar bilerek boyle
  // bir Renderer veriyor (test_scene_blob.cpp `scene_runtime_applies_baked_gi_ambient`
  // yalnizca `ambient()` degerini sinar). v6 ile bu fonksiyon ilkel mesh
  // tablosunu, prosedurel mesh'leri ve malzemeleri kurmaya basladi; kosulsuz
  // yapilinca o kapi `fault_addr: 0x48` ile cokuyordu (olculdu 2026-09-19) ve
  // yigin izi GI'yi isaret ettigi icin sebep tamamen yanlis yerde aranirdi.
  // Cihazsiz kosumda GPU tarafi ATLANIR, CPU tarafi (govdeler, parcacik havuzu,
  // GI, tutamac tablolarinin sifirlanmasi) aynen kurulur.
  const bool gpu = r.ready();
  body_ids_ = view.h->body_count ? arena.alloc_array<sim::BodyId>(view.h->body_count) : nullptr;
  poly_body_ = view.h->poly_count ? arena.alloc_array<sim::BodyId>(view.h->poly_count) : nullptr;
  if (view.h->poly_count && !poly_body_) return false;
  for (uint32_t i = 0; i < view.h->poly_count; i++) poly_body_[i] = sim::BodyId{};
  if (view.h->body_count && !body_ids_) return false;
  for (uint32_t i = 0; i < view.h->body_count; i++) body_ids_[i] = sim::BodyId{};
  const uint32_t nc = view.h->character_count;
  char_ids_ = nc ? arena.alloc_array<sim::CharacterId>(nc) : nullptr;
  char_body_ = nc ? arena.alloc_array<sim::BodyId>(nc) : nullptr;
  ent_char_ = view.h->entity_count ? arena.alloc_array<int32_t>(view.h->entity_count) : nullptr;
  if ((nc && (!char_ids_ || !char_body_)) || (view.h->entity_count && !ent_char_)) return false;
  for (uint32_t i = 0; i < view.h->entity_count; i++) ent_char_[i] = -1;
  for (uint32_t k = 0; k < nc; k++) {
    char_ids_[k] = sim::CharacterId{};
    char_body_[k] = sim::BodyId{};
    const uint32_t e = view.characters[k].entity;
    if (e < view.h->entity_count && ent_char_[e] < 0) ent_char_[e] = (int32_t)k; // blob dogrulamasi sinir disini zaten reddeder
  }
  pose_scratch_ = view.h->anim_count ? arena.alloc_array<PoseScratch>(1) : nullptr;
  if (view.h->anim_count && !pose_scratch_) return false;
  char path[1024];
  for (uint32_t i = 0; i < view.h->asset_count && i < kSceneMaxAssets; i++) {
    std::snprintf(path, sizeof path, "%s/%s", dir && *dir ? dir : ".", view.asset_path(i));
    models_[i] = Model{};
    ups_[i] = UploadedModel{};
    have_[i] = gpu && gltf_load(arena, path, &models_[i]) && upload_model(r, arena, models_[i], &ups_[i]);
    if (have_[i]) stats_.assets_loaded++;
    else if (!gpu) stats_.assets_failed++;  // cihaz yok: sayilir, suclanacak dosya yok
    else { stats_.assets_failed++; std::printf("[scene_runtime] kaynak yuklenemedi: %s (%s)\n", path, models_[i].error); }
  }
  // A8: animatorler (kodsuz). Modeli yuklenmemis varlik atlanir (cizilmiyor zaten); dosya/ayristirma/klip hatasi SAYILIR ve son
  // hatanin metni stats_.animator_error'da (kopru sahne yuklerken HATA basar) — sessiz "animasyon donuk" degil.
  animators_.clear();
  morph_.reset();
  for (uint32_t a = 0; a < kSceneMaxAssets; a++) morph_klip_[a] = a < view.h->asset_count && have_[a] && model_has_morph_clips(models_[a]);
  for (uint32_t i = 0; i < view.h->anim_count; i++) {
    const char *ctrl = view.anim_ctrl(i);
    if (!ctrl[0]) continue;
    const uint32_t ent = view.anims[i].entity;
    const int32_t dr = view.entities[ent].draw;
    const int32_t as = dr >= 0 ? view.draws[dr].asset : -1;
    if (as < 0 || (uint32_t)as >= kSceneMaxAssets || !have_[as]) continue;
    std::snprintf(path, sizeof path, "%s/%s", dir && *dir ? dir : ".", ctrl);
    sim::AnimatorError er;
    if (animators_.attach(ent, path, &models_[as], &er)) {
      stats_.animators++;
      // Kok hareketi (`durum ... kok`): dinamik govde ve karakterde fizik sahibi -> kapali; digerlerinde varligi tasir (update).
      const int32_t bi = view.entities[ent].body;
      const bool dinamik = bi >= 0 && (uint32_t)bi < view.h->body_count && view.bodies[bi].dynamic != 0;
      const bool karakter = ent_char_ && ent < view.h->entity_count && ent_char_[ent] >= 0;
      animators_.set_root_motion(ent, !dinamik && !karakter);
    } else {
      stats_.animators_failed++;
      if (er.line) std::snprintf(stats_.animator_error, sizeof stats_.animator_error, "%s satir %u: %s", ctrl, er.line, er.msg);
      else std::snprintf(stats_.animator_error, sizeof stats_.animator_error, "%s: %s", ctrl, er.msg);
    }
  }

  // --- v6: prosedurel bilesenler -------------------------------------------
  // Parcacik havuzu arenadan; init sonrasi ayirma yok (particles.hpp sozlesmesi).
  if (!particles_.init(arena, 4096, Vec3{0, -9.8f, 0})) return false;
  // H5: ruzgar (editor onizlemesiyle ayni kume: scene_wind_set_of). Ruzgarsiz sahnede isaretci bos kumeye bakar, dal kapali.
  scene_wind_set_of(view, &wind_);
  particles_.set_wind(&wind_);
  stats_.winds = wind_.n;
  stats_.winds_ignored = view.h->wind_count - wind_.n;
  particle_rng_ = Rng(kParticleSeed);
  // v9: alt yayici ayari yayici BASINA kalici bellekte -- Particle onun
  // isaretcisini tutuyor (olum aninda okur), yani yigin/kare omurlu olamaz.
  particle_sub_cfg_ = view.h->particle_count ? arena.alloc_array<ParticleEmitterConfig>(view.h->particle_count) : nullptr;
  if (view.h->particle_count && !particle_sub_cfg_) return false;
  // G3: betigin yayma hizi ezmesi (yayici basina; -1 = sahnedeki deger). Sahne yeniden yuklenince ezmeler kalkar.
  particle_rate_ = view.h->particle_count ? arena.alloc_array<float>(view.h->particle_count) : nullptr;
  if (view.h->particle_count && !particle_rate_) return false;
  stats_.particle_ribbons = 0;
  stats_.particles_burst = stats_.particles_burst_dropped = 0;
  for (uint32_t i = 0; i < view.h->particle_count; i++) {
    if (view.particles[i].flags & kSceneBlobParticleRibbon) stats_.particle_ribbons++;
    particle_sub_cfg_[i] = ParticleEmitterConfig{};
    particle_rate_[i] = -1.0f;
  }
  // Ilkel mesh tablosu SAHNE BASINA DEGIL, renderer basina bir kez: kopru
  // (eng_scene_load) ayni SceneRuntime'i bolum gecislerinde yeniden init
  // ediyor; kosulsuz kurmak her gecis icin 8 GPU mesh sizdirirdi.
  if (gpu && !prims_[kPrimCube].valid()) build_primitive_meshes(r, prims_);
  // Onceki sahnenin mesh'leri bu sahnede GECERSIZ: tutamaclari temizle, yoksa
  // yeni sahnede o varlik indeksinde eski arazi cizilir.
  for (uint32_t i = 0; i < kSceneMaxEntities; i++) {
    terrain_meshes_[i] = renderer::MeshHandle{};
    voxel_meshes_[i] = renderer::MeshHandle{};
    water_meshes_[i] = renderer::MeshHandle{};
    poly_meshes_[i] = renderer::MeshHandle{};
    entity_mats_[i] = renderer::MaterialHandle{};
  }

  // Buradan asagisi TAMAMEN GPU: prosedurel mesh'ler ve malzemeler. Cihazsiz
  // kosumda sahne CPU tarafiyla kurulmus sayilir (yukaridaki her sey yapildi).
  if (!gpu) return true;

  // Prosedurel mesh'ler: her biri arenanin GECICI ucundan calisir, sonra geri
  // sarilir — kalici olan yalniz GPU tarafi.
  const size_t tmp_mark = arena.mark();
  for (uint32_t i = 0; i < view.h->terrain_count; i++) {
    const SceneBlobTerrain &t = view.terrains[i];
    HeightmapConfig cfg;
    cfg.width = (uint32_t)t.width; cfg.height = (uint32_t)t.height;
    cfg.cell_size = t.cell; cfg.amplitude = t.amp; cfg.frequency = t.freq;
    cfg.octaves = t.octaves; cfg.seed = t.seed;
    terrain_meshes_[t.entity] = make_terrain_mesh(arena, r, cfg, view.terrain_sculpt(i)); // v15: yontma (yoksa nullptr)
    arena.reset_to(tmp_mark);
  }
  for (uint32_t i = 0; i < view.h->voxel_count; i++) {
    const SceneBlobVoxel &v = view.voxels[i];
    voxel_meshes_[v.entity] = make_voxel_mesh(arena, r, v.size_x, v.size_y, v.size_z, v.cell);
    arena.reset_to(tmp_mark);
  }
  for (uint32_t i = 0; i < view.h->water_count; i++) {
    const SceneBlobWater &w = view.waters[i];
    GerstnerWave wave;
    wave.steepness = w.steepness; wave.amplitude = w.amplitude; wave.wavelength = w.wavelength;
    wave.direction = {w.direction[0], w.direction[1]};
    wave.speed = w.speed;
    water_meshes_[w.entity] = make_water_mesh(arena, r, wave);
    arena.reset_to(tmp_mark);
  }
  stats_.polys = stats_.polys_failed = 0;
  if (view.h->poly_count) {
    renderer::Vertex *pv = arena.alloc_array<renderer::Vertex>(kPolyMaxVerts);
    uint32_t *pi = arena.alloc_array<uint32_t>(kPolyMaxVerts);
    if (!pv || !pi) return false;
    for (uint32_t k = 0; k < kPolyMaxVerts; k++) pi[k] = k; // çorba: sıralı indeks
    uint32_t used = 0;
    for (uint32_t i = 0; i < view.h->poly_count; i++) {
      const SceneBlobPoly &po = view.polys[i];
      const uint32_t nv = poly_soup(scene_blob_poly_shape(po), pv);
      if (!nv || po.entity >= kSceneMaxEntities) { stats_.polys_failed++; continue; }
      poly_soup_pad(pv, nv);
      renderer::MeshHandle &slot = poly_pool_[used];
      if (!(slot.valid() && r.update_mesh_vertices(slot, pv, kPolyMaxVerts))) slot = r.create_mesh(pv, kPolyMaxVerts, pi, kPolyMaxVerts);
      if (!slot.valid()) { stats_.polys_failed++; continue; }
      poly_meshes_[po.entity] = slot;
      used++;
      stats_.polys++;
    }
    if (used > poly_pool_n_) poly_pool_n_ = used;
    arena.reset_to(tmp_mark);
  }

  // Malzemeler de YUKLEME aninda: create_material kare icinde cagrilirsa
  // "kare basina 0 ayirma" kapisi duser. Havuz sahneler arasi kalici (8dc):
  // gecerli tutamac yeni PBR degeriyle yeniden kullanilir (hepsi varsayilan doku +
  // beyaz renk; yalniz UBO yazilir, descriptor degismez). set_material_pbr
  // reddederse (baska renderer / kapanis sonrasi bayat tutamac) yenisi kurulur.
  auto malzeme = [&](renderer::MaterialHandle &yuva, const renderer::PbrParams &p) -> renderer::MaterialHandle {
    if (yuva.valid() && r.set_material_pbr(yuva, p)) { stats_.materials_reused++; return yuva; }
    yuva = r.create_material(r.default_texture(), Vec3{1, 1, 1}, p);
    if (yuva.valid()) stats_.materials_created++; else stats_.materials_failed++;
    return yuva;
  };
  // H4 (v16): malzeme dokulari. Blob doku yuvasi basina sRGB (renk, isima) ve DOGRUSAL (normal, ORM) tutamac TEMBEL kurulur:
  // yalniz bir malzemenin istedigi bicim. Kurulamayan yuva gecersiz kalir -> o kanal varsayilan dokuyla (sessiz degil: sayilir).
  stats_.textures_loaded = stats_.textures_reused = stats_.textures_failed = 0;
  stats_.texture_error[0] = 0;
  renderer::TextureHandle tex_handle[kSceneMaxTextures][2] = {};
  bool tex_tried[kSceneMaxTextures][2] = {};
  auto doku = [&](int32_t ti, bool srgb) -> renderer::TextureHandle {
    if (ti < 0 || (uint32_t)ti >= view.h->texture_count || (uint32_t)ti >= kSceneMaxTextures) return {};
    const uint32_t s = srgb ? 1u : 0u;
    if (tex_tried[ti][s]) return tex_handle[ti][s];
    tex_tried[ti][s] = true;
    if (!gpu) { stats_.textures_failed++; return {}; } // cihaz yok: sayilir (kaynaklarla ayni)
    char tp[1024], er[160] = {0};
    std::snprintf(tp, sizeof tp, "%s/%s", dir && *dir ? dir : ".", view.texture_path((uint32_t)ti));
    ImageRgba img;
    if (!image_load_file(tp, &img, er, sizeof er)) {
      stats_.textures_failed++;
      std::snprintf(stats_.texture_error, sizeof stats_.texture_error, "%s: %s", view.texture_path((uint32_t)ti), er);
      return {};
    }
    const uint64_t hsh = content_fnv1a(img.px, (size_t)img.w * img.h * 4u);
    for (uint32_t c = 0; c < tex_cache_n_; c++) {
      const TexCacheEntry &ce = tex_cache_[c];
      if (ce.hash == hsh && ce.w == img.w && ce.h == img.h && ce.srgb == srgb && ce.tex.valid()) {
        image_free(img);
        stats_.textures_reused++;
        return tex_handle[ti][s] = ce.tex;
      }
    }
    renderer::TextureHandle th{};
    const uint32_t iw = img.w, ih = img.h; // image_free boyutu da sifirlar: onbellek anahtari ONCE alinir
    if (tex_cache_n_ < kTexCacheMax) th = r.create_texture(img.px, iw, ih, true, srgb);
    image_free(img);
    if (!th.valid()) {
      stats_.textures_failed++;
      std::snprintf(stats_.texture_error, sizeof stats_.texture_error, "%s: %s", view.texture_path((uint32_t)ti),
                    tex_cache_n_ >= kTexCacheMax ? "doku onbellegi dolu" : "renderer doku havuzu dolu");
      return {};
    }
    tex_cache_[tex_cache_n_++] = TexCacheEntry{hsh, iw, ih, srgb, th};
    stats_.textures_loaded++;
    return tex_handle[ti][s] = th;
  };
  // Malzemenin dokularini kayda gore kurar; kaydi olmayan (ya da onceki sahneden dokulu kalmis havuz yuvasi) VARSAYILANA doner.
  // Descriptor yalniz DEGISINCE yazilir: dokusuz sahnelerin yeniden yuklenmesi bugunku gibi yalniz UBO'ya dokunur.
  auto doku_bagla = [&](renderer::MaterialHandle m, const SceneBlobMaterial *ma) {
    if (!m.valid()) return;
    renderer::PbrTextures want{};
    renderer::TextureHandle alb = r.default_texture();
    if (ma) {
      const renderer::TextureHandle a = doku(ma->tex[kMatTexAlbedo], true);
      if (a.valid()) alb = a;
      want.normal = doku(ma->tex[kMatTexNormal], false);
      want.orm = doku(ma->tex[kMatTexOrm], false);
      want.emissive = doku(ma->tex[kMatTexEmissive], true);
      want.normal_scale = ma->normal_scale;
      want.occlusion_strength = want.orm.valid() ? ma->occlusion : 0.0f; // ORM yoksa AO da yok (renderer: 0 = occlusion YOK)
    }
    const renderer::PbrTextures cur = r.material_textures(m);
    if (cur.orm.id != want.orm.id || cur.normal.id != want.normal.id || cur.emissive.id != want.emissive.id ||
        cur.normal_scale != want.normal_scale || cur.occlusion_strength != want.occlusion_strength)
      r.set_material_textures(m, want);
    if (r.material_albedo(m).id != alb.id) r.set_material_albedo(m, alb);
  };
  uint32_t k = 0;
  for (uint32_t i = 0; i < view.h->draw_count; i++) {
    const SceneBlobDraw &d = view.draws[i];
    if (d.entity >= kSceneMaxEntities || (d.primitive < 0 && !poly_meshes_[d.entity].valid())) continue;
    if (k >= kSceneMaxEntities) { stats_.materials_failed++; continue; }
    entity_mats_[d.entity] = malzeme(mat_pool_[k], pbr_of(d));
    doku_bagla(entity_mats_[d.entity], view.material_of(d.entity));
    k++;
  }
  // v18 (E13): arazi / voksel / su / modelsiz cokgen VARLIGIN kendi malzemesiyle (renk + PBR; arazi ve cokgende dokular).
  // Editor ayni kuralla cizer. Eskiden tur basina sabit malzeme vardi (arazi gri 0,7): kart oyunda etkisizdi (8fe).
  // Model kaydi olan varligin malzemesi yukarida kuruldu (ayni degerler), yeniden kurulmaz.
  for (uint32_t i = 0; i < view.h->surface_count; i++) {
    const SceneBlobSurface &su = view.surfaces[i];
    if (su.entity >= kSceneMaxEntities || entity_mats_[su.entity].valid()) continue;
    if (k >= kSceneMaxEntities) { stats_.materials_failed++; continue; }
    entity_mats_[su.entity] = malzeme(mat_pool_[k++], pbr_of(su));
    // H4: voksel / suya doku UYGULANMAZ (editor de uygulamaz); yalniz arazi ve cokgen. nullptr havuz yuvasini temizler.
    const uint32_t c = view.entities[su.entity].components;
    doku_bagla(entity_mats_[su.entity], (c & (kSceneTerrain | kScenePoly)) ? view.material_of(su.entity) : nullptr);
  }
  // Yedek: yuzey kaydi kurulamayan (havuz dolu) varlik eski tur malzemesiyle cizilir (sayildi: materials_failed).
  if (view.h->terrain_count) {
    renderer::PbrParams p; p.metallic = 0.1f; p.roughness = 0.9f;
    terrain_mat_ = malzeme(terrain_pool_, p);
    doku_bagla(terrain_mat_, nullptr); // ortak arazi malzemesi hep dokusuz (havuz yuvasi onceki sahneden kalmis olabilir)
  }
  if (k > mat_pool_n_) mat_pool_n_ = k;
  if (view.h->voxel_count) {
    renderer::PbrParams p; p.metallic = 0.0f; p.roughness = 0.5f;
    voxel_mat_ = malzeme(voxel_pool_, p);
  }
  if (view.h->water_count) {
    renderer::PbrParams p; p.metallic = 0.1f; p.roughness = 0.1f;
    water_mat_ = malzeme(water_pool_, p);
  }
  if (view.h->poly_count) {
    renderer::PbrParams p; p.metallic = 0.0f; p.roughness = 0.8f;
    poly_mat_ = malzeme(poly_mat_pool_, p);
  }
  return true;
}

void SceneRuntime::update(float dt, const sim::Physics *ph) {
  if (dt <= 0) return;
  // A8: animatorler — hiz/dikey varligin BU adimdaki dunya konumundan (fizik / ezme / yazar), sonra durum makinesi.
  if (animators_.attached())
    for (uint32_t i = 0; i < view_.h->anim_count; i++) {
      const uint32_t ent = view_.anims[i].entity;
      if (!animators_.has(ent)) continue;
      const Mat4 m = entity_matrix(ent, ph);
      animators_.step(ent, Vec3{m.m[3][0], m.m[3][1], m.m[3][2]}, dt);
      // Kok hareketi: yerel (x, z) ilerleme varligin olcegi ve donusuyle dunyaya; ezme (set_pose) olarak uygulanir — cizim, isik, ses
      // hepsi birlikte tasinir. Sabit govdeli varlikta govde tasinmaz (ph const; kok hareketli varlik genelde govdesiz karakter modeli).
      float k[2];
      if (animators_.take_root_delta(ent, k)) {
        Vec3 pos;
        Quat rot;
        pose(ent, &pos, &rot);
        const SceneBlobEntity &se = view_.entities[ent];
        const Vec3 yerel{k[0] * se.scale[0], 0.0f, k[1] * se.scale[2]};
        set_pose(ent, pos + rotate(rot, yerel), rot, nullptr);
        stats_.root_motion_steps++;
      }
    }
  if (!view_.particles) return;
  // TEK, KALICI uretec (init'te sabit tohum), saat degil: ayni sahne + ayni
  // update dizisi her platformda AYNI parcacik dizisini verir (particles.hpp'nin
  // determinizm sozu). Eskiden her cagri `Rng(++kare)` kuruyordu: xorshift32'nin
  // kucuk tohumdan ILK cikisi ~tohum/16384 (tohum 1 -> 6.3e-5), yani asagidaki
  // "kesir olasiligi" testi binlerce kare boyunca hep tutuyordu ve saniyede 14
  // isteyen yayici 60 doguruyordu (olculdu 2026-10-07, RTX 5080: mesale 0.5-0.9 s
  // omurla ~10 yerine 43 canli parcacik; Geri bildirim #3 yeniden uretimi).
  Rng &rng = particle_rng_;
  for (uint32_t i = 0; i < view_.h->particle_count; i++) {
    const SceneBlobParticle &ep = view_.particles[i];
    const float rate = particle_rate_[i] >= 0.0f ? particle_rate_[i] : ep.spawn_rate; // G3: betik ezmesi
    if (!(rate > 0)) continue;
    // Tam sayi kismi + kesirli kismin OLASILIGI: saniyede 200 parcacik isteyen
    // bir yayici 60 fps'te karede 3.33 dogurur. Tek bir "rastgele < oran"
    // testi kare basina en fazla 1 ile sinirlar ve yuksek hizlari sessizce kirpar.
    const float want = rate * dt;
    uint32_t k = (uint32_t)want;
    if (rng.next_float() < want - (float)k) k++;
    if (!k) continue;
    const Mat4 m = entity_matrix(ep.entity, ph);
    particles_.emit(emitter_config(i, Vec3{m.m[3][0], m.m[3][1], m.m[3][2]}), k, rng);
  }
  // rng YALNIZ alt yayici dogarken cekilir: alt yayicisiz sahnede dizi v8'le ayni.
  particles_.update(dt, &rng);
}

ParticleEmitterConfig SceneRuntime::emitter_config(uint32_t i, Vec3 at) {
  const SceneBlobParticle &ep = view_.particles[i];
  // v9: renk / yercekimi / turbulans / carpisma / alt yayici -- editorle
  // AYNI cevirim (scene_particle_emitter). v8'e kadar burada yalniz bes alan
  // kopyalaniyordu ve oyunda her parcacik BEYAZDI (Geri bildirim #3).
  ParticleEmitterConfig cfg = scene_particle_emitter(ep, at);
  if (ep.sub_on_death) {
    particle_sub_cfg_[i] = scene_particle_sub_emitter(cfg);
    cfg.sub_emitter = &particles_;
    cfg.sub_emitter_cfg = &particle_sub_cfg_[i];
  }
  return cfg;
}

int32_t SceneRuntime::emitter_of(uint32_t entity) const {
  if (!view_.particles) return -1;
  for (uint32_t i = 0; i < view_.h->particle_count; i++)
    if (view_.particles[i].entity == entity) return (int32_t)i;
  return -1;
}

uint32_t SceneRuntime::burst(uint32_t entity, uint32_t count, const Vec3 *at, const sim::Physics *ph) {
  const int32_t i = emitter_of(entity);
  if (i < 0 || !count) return 0;
  Vec3 p;
  if (at) p = *at;
  else {
    const Mat4 m = entity_matrix(entity, ph);
    p = Vec3{m.m[3][0], m.m[3][1], m.m[3][2]};
  }
  // Ayni kalici uretec: patlatma dizisi de belirlenimli (ayni betik + ayni adimlar = ayni parcaciklar).
  const uint32_t n = particles_.emit(emitter_config((uint32_t)i, p), count, particle_rng_);
  stats_.particles_burst += n;
  stats_.particles_burst_dropped += count - n; // havuz dolu: sessiz degil, kopru da loglar
  return n;
}

bool SceneRuntime::set_emit_rate(uint32_t entity, float rate) {
  const int32_t i = emitter_of(entity);
  if (i < 0 || rate != rate) return false; // NaN reddedilir
  particle_rate_[i] = rate < 0.0f ? -1.0f : rate;
  return true;
}

float SceneRuntime::emit_rate(uint32_t entity) const {
  const int32_t i = emitter_of(entity);
  if (i < 0) return 0.0f;
  return particle_rate_[i] >= 0.0f ? particle_rate_[i] : view_.particles[i].spawn_rate;
}

bool SceneRuntime::wind_at(float x, float z, Vec2 *out) const {
  *out = sample_wind_set(wind_, x, z, particles_.wind_time());
  return wind_.n > 0;
}

renderer::Renderer::FogParams scene_world_fog(const SceneWorld &w) {
  using FM = renderer::Renderer::FogMode;
  renderer::Renderer::FogParams f;
  if (!w.fog_enabled) return f; // Off
  f.mode = w.fog_type == 0 ? FM::Linear : w.fog_type == 1 ? FM::Exp : w.fog_type == 2 ? FM::Exp2 : FM::Height;
  f.density = w.fog_density;
  f.start = w.fog_start;
  f.end = w.fog_end;
  f.height_falloff = w.fog_height_falloff;
  f.base_height = w.fog_base_height;
  f.color = w.fog_color;
  f.scattering = w.fog_scattering;
  return f;
}

void SceneRuntime::apply_world(renderer::Renderer &r) const {
  const SceneWorld w = view_.world();
  Vec3 ambient = w.ambient;
  if (gi_.ok()) {
    // Kaba ornek: sahne AABB'sinin ortasi, yukari bakan normal. Per-pixel
    // DEGIL (Tier 2 takip planinda) -- yine de duz sabitten daha dogru, ve
    // bake yoksa (ok()==false) bu dal hic girilmez, eski deger korunur.
    const Vec3 lo{view_.h->bounds_lo[0], view_.h->bounds_lo[1], view_.h->bounds_lo[2]};
    const Vec3 hi{view_.h->bounds_hi[0], view_.h->bounds_hi[1], view_.h->bounds_hi[2]};
    ambient = gi_.sample((lo + hi) * 0.5f, {0, 1, 0});
  }
  r.set_light(normalize(w.sun_dir), ambient, w.sun_diffuse);
  r.set_shadow_volume(w.shadow_center, w.shadow_radius, w.shadow_depth);
  r.set_fog(scene_world_fog(w)); // G5
}

uint32_t SceneRuntime::spawn(sim::Physics &ph) {
  if (bodies_live_) return stats_.bodies;
  uint32_t n = 0;
  stats_.characters = stats_.characters_failed = stats_.char_bodies_replaced = 0;
  for (uint32_t i = 0; i < view_.h->body_count; i++) {
    const SceneBlobBody &b = view_.bodies[i];
    // Karakterli varligin govdesi DOGURULMAZ: karakter onun yerini alir.
    // Editorun "Karakter Kontrolcusu" hazir nesnesi ikisini birden koyuyor
    // (editorun F5'i yalniz govde kostuyor); calisma zamaninda ikisi birden
    // olsaydi sanal karakter kendi kutusuyla ic ice dogardi. OLCULDU
    // (2026-09-24, kopru kapisi 4.5d, bu satir kapatilarak): 1.5 s x 2 m/s
    // yurume 3.00 m yerine 3.79 m cikti — ic ice dogan kutu karakteri itti.
    if (b.entity < view_.h->entity_count && ent_char_ && ent_char_[b.entity] >= 0) { stats_.char_bodies_replaced++; continue; }
    if (b.flags & kSceneBlobBodySensor) {
      if (b.shape == (uint32_t)SceneShape::Box) body_ids_[i] = ph.add_sensor_box(v3(b.half), v3(b.pos), q4(b.quat));
      else body_ids_[i] = ph.add_sensor_sphere(b.radius, v3(b.pos));
    } else if (b.shape == (uint32_t)SceneShape::Box) body_ids_[i] = ph.add_box(v3(b.half), v3(b.pos), q4(b.quat), b.dynamic != 0);
    else body_ids_[i] = ph.add_sphere(b.radius, v3(b.pos), b.dynamic != 0);
    if (body_ids_[i].valid()) n++;
  }
  for (uint32_t k = 0; k < view_.h->character_count; k++) {
    const SceneBlobCharacter &c = view_.characters[k];
    // Kapsul varligin yazar konumuna ORTALI (govde bileseni gibi); Jolt'un
    // karakteri AYAK tabanindan konumlanir -> yarim boy asagi.
    const Mat4 w = view_.entity_matrix(c.entity);
    sim::CharacterConfig cc;
    cc.radius = c.radius;
    cc.height = c.height;
    cc.mass = c.mass;
    cc.max_slope_deg = c.max_slope;
    cc.position = {w.m[3][0], w.m[3][1] - c.height * 0.5f, w.m[3][2]};
    char_ids_[k] = ph.add_character(cc); // gecersiz boyut / dolu havuz: gecersiz id (sim reddeder)
    if (!char_ids_[k].valid()) { stats_.characters_failed++; continue; }
    char_body_[k] = ph.character_body(char_ids_[k]);
    stats_.characters++;
  }
  // P2: çokgen çarpışması — dışbükey parçalar (içbükey L tek gövde olsaydı iç köşedeki boşluk dolu sayılırdı), DÜNYA uzayına
  // pişirilmiş statik gövde (ölçek dahil; set_pose bu gövdeyi TAŞIMAZ). Gövde bileşeni olan varlıkta kurulmaz: yazar
  // çarpışmayı orada açıkça seçmiş, ikisi üst üste binerdi. h = 0 (düz zemin) 5 cm kalınlığında aşağı doğru levha.
  stats_.poly_parts = stats_.poly_bodies_failed = 0;
  for (uint32_t i = 0; i < view_.h->poly_count; i++) {
    const SceneBlobPoly &po = view_.polys[i];
    if (po.entity >= view_.h->entity_count || view_.entities[po.entity].body >= 0) continue;
    // P2 duzenleme: delikli/egimli sekil — parca koseleri (x, ust y, z); taban y0 (duz zeminde 5 cm asagi levha)
    uint32_t part_n[kPolyMaxParts];
    static thread_local Vec3 part_pts[kPolyMaxPartVerts];
    const uint32_t np = poly_convex_parts(scene_blob_poly_shape(po), part_n, part_pts);
    if (!np) { stats_.poly_bodies_failed++; continue; }
    static thread_local Vec3 pts[2 * kPolyMaxPartVerts];
    uint32_t pn2[kPolyMaxParts];
    const Mat4 w = view_.entity_matrix(po.entity);
    uint32_t off = 0, o = 0;
    for (uint32_t k = 0; k < np; k++) {
      for (uint32_t j = 0; j < part_n[k]; j++) {
        const Vec3 q = part_pts[off + j];
        const float y0 = po.height > 0.0f ? 0.0f : q.y - 0.05f;
        pts[o++] = transform_point(w, Vec3{q.x, y0, q.z});
        pts[o++] = transform_point(w, q);
      }
      pn2[k] = 2 * part_n[k];
      off += part_n[k];
    }
    poly_body_[i] = ph.add_static_convex_parts(pts, pn2, np);
    if (!poly_body_[i].valid()) { stats_.poly_bodies_failed++; continue; }
    if (po.entity < kSceneMaxEntities && hidden_[po.entity]) ph.set_body_enabled(poly_body_[i], false);
    stats_.poly_parts += np;
    n++;
  }
  bodies_live_ = true;
  stats_.bodies = n;
  return n;
}
void SceneRuntime::despawn(sim::Physics &ph) {
  if (!bodies_live_) return;
  for (uint32_t i = 0; i < view_.h->body_count; i++) {
    if (body_ids_[i].valid()) ph.remove(body_ids_[i]);
    body_ids_[i] = sim::BodyId{};
  }
  for (uint32_t k = 0; k < view_.h->character_count; k++) {
    if (char_ids_[k].valid()) ph.remove_character(char_ids_[k]); // ic govdeyi de o kaldirir
    char_ids_[k] = sim::CharacterId{};
    char_body_[k] = sim::BodyId{};
  }
  for (uint32_t i = 0; i < view_.h->poly_count; i++) {
    if (poly_body_[i].valid()) ph.remove(poly_body_[i]);
    poly_body_[i] = sim::BodyId{};
  }
  stats_.characters = 0;
  bodies_live_ = false;
  stats_.bodies = 0;
}

Mat4 SceneRuntime::entity_matrix(uint32_t i, const sim::Physics *ph) const {
  const SceneBlobEntity &e = view_.entities[i];
  if (ph && bodies_live_ && ent_char_ && ent_char_[i] >= 0) {
    const int32_t k = ent_char_[i];
    if (char_ids_[k].valid()) {
      // Yazar donusumu (donus + olcek) korunur, yalniz ORTA nokta karakterden:
      // ayak + yarim boy. Karakter kipirdamadiysa yazar konumuyla ayni yer.
      Mat4 m = view_.entity_matrix(i);
      const Vec3 f = ph->character_position(char_ids_[k]);
      m.m[3][0] = f.x;
      m.m[3][1] = f.y + view_.characters[k].height * 0.5f;
      m.m[3][2] = f.z;
      return m;
    }
  }
  if (ph && bodies_live_ && e.body >= 0) {
    const SceneBlobBody &b = view_.bodies[e.body];
    const sim::BodyId id = body_ids_[e.body];
    if (b.dynamic && id.valid()) return Mat4::translate(ph->position(id)) * to_mat4(ph->rotation(id)) * Mat4::scale(v3(b.scale));
  }
  if (i < kSceneMaxEntities && posed_[i]) return Mat4::translate(pose_pos_[i]) * to_mat4(pose_rot_[i]) * Mat4::scale(v3(e.scale));
  return view_.entity_matrix(i);
}

void SceneRuntime::pose(uint32_t i, Vec3 *pos, Quat *rot) const {
  if (!view_.h || i >= view_.h->entity_count) { *pos = Vec3{}; *rot = Quat::identity(); return; }
  if (i < kSceneMaxEntities && posed_[i]) { *pos = pose_pos_[i]; *rot = pose_rot_[i]; return; }
  *pos = v3(view_.entities[i].pos);
  *rot = q4(view_.entities[i].quat);
}

bool SceneRuntime::set_pose(uint32_t i, Vec3 pos, Quat rot, sim::Physics *ph) {
  if (!view_.h || i >= view_.h->entity_count || i >= kSceneMaxEntities) return false;
  if (entity_dynamic(i) || (ent_char_ && ent_char_[i] >= 0)) return false; // fizik tasir
  rot = normalize(rot);
  const SceneBlobEntity &e = view_.entities[i];
  const int32_t bi = e.body;
  if (ph && bodies_live_ && bi >= 0 && (uint32_t)bi < view_.h->body_count && body_ids_[bi].valid()) {
    // Govdenin varliga gore YEREL yeri korunur (bugun govde varligin ortasinda; yarin kaydirma gelirse de dogru).
    const SceneBlobBody &b = view_.bodies[bi];
    const Quat qe = q4(e.quat);
    const Vec3 yerel = rotate(conjugate(qe), v3(b.pos) - v3(e.pos));
    const Vec3 bp = pos + rotate(rot, yerel);
    const Quat bq = normalize(rot * conjugate(qe) * q4(b.quat));
    const sim::BodyId id = body_ids_[bi];
    if (ph->is_sensor(id) ? !ph->move_sensor(id, bp, bq) : !ph->set_transform(id, bp, bq)) return false;
  }
  posed_[i] = true;
  pose_pos_[i] = pos;
  pose_rot_[i] = rot;
  return true;
}

sim::BodyId SceneRuntime::entity_body(uint32_t i) const {
  if (!bodies_live_ || i >= view_.h->entity_count) return sim::BodyId{};
  if (ent_char_ && ent_char_[i] >= 0) return char_body_[ent_char_[i]]; // karakterin ic govdesi
  const int32_t b = view_.entities[i].body;
  if (b < 0 || (uint32_t)b >= view_.h->body_count) return sim::BodyId{};
  return body_ids_[b];
}

sim::CharacterId SceneRuntime::entity_character(uint32_t i) const {
  if (!bodies_live_ || i >= view_.h->entity_count || !ent_char_ || ent_char_[i] < 0) return sim::CharacterId{};
  return char_ids_[ent_char_[i]];
}

bool SceneRuntime::entity_dynamic(uint32_t i) const {
  if (i >= view_.h->entity_count) return false;
  if (ent_char_ && ent_char_[i] >= 0) return false; // karakter: hizi girdiyle
  const int32_t b = view_.entities[i].body;
  return b >= 0 && (uint32_t)b < view_.h->body_count && view_.bodies[b].dynamic != 0;
}

bool SceneRuntime::set_hidden(uint32_t i, bool hidden, sim::Physics *ph) {
  if (!view_.h || i >= view_.h->entity_count || i >= kSceneMaxEntities) return false;
  hidden_[i] = hidden;
  const sim::BodyId b = entity_body(i);
  if (ph && b.valid() && bodies_live_) ph->set_body_enabled(b, !hidden);
  if (ph && bodies_live_)   // P2: çokgen gövdesi de (gizli çokgen çarpışmasın)
    for (uint32_t k = 0; k < view_.h->poly_count; k++)
      if (view_.polys[k].entity == i && poly_body_[k].valid()) ph->set_body_enabled(poly_body_[k], !hidden);
  return true;
}

void SceneRuntime::draw(renderer::Renderer &r, Vec3 cam_pos, float time_s, const sim::Physics *ph, Vec3 cam_forward,
                        float lod_depth_scale) {
  stats_.draws = 0;
  stats_.lights = 0;
  for (uint32_t k = 0; k <= kModelMaxLods; k++) stats_.lod[k] = 0;
  morph_.begin_frame();
  ModelLod lod;
  lod.camera_pos = cam_pos;
  lod.distance1 = 24.0f;
  lod.distance2 = 34.0f;
  lod.camera_forward = cam_forward;
  lod.depth_scale = lod_depth_scale;
  for (uint32_t i = 0; i < view_.h->draw_count; i++) {
    const SceneBlobDraw &d = view_.draws[i];
    if (d.entity < kSceneMaxEntities && (hidden_[d.entity] || undrawn_[d.entity])) continue;
    const SceneBlobEntity &e = view_.entities[d.entity];
    const Mat4 m = entity_matrix(d.entity, ph);
    // Prosedurel ilkel kaynaga TERCIH edilir: ikisi de doluysa varligi editorde
    // ilkel olarak gorduk demektir (bkz. content/primitives.hpp yuva tablosu).
    if (d.entity < kSceneMaxEntities && poly_meshes_[d.entity].valid()) {   // P2: çokgen, ilkelden ve kaynaktan önce
      if (entity_mats_[d.entity].valid()) { r.draw(poly_meshes_[d.entity], entity_mats_[d.entity], m, v3(d.tint)); stats_.draws++; }
      continue;
    }
    if (d.primitive >= 0 && (uint32_t)d.primitive < kPrimitiveSlotCount && prims_[d.primitive].valid() &&
        entity_mats_[d.entity].valid()) {
      r.draw(prims_[d.primitive], entity_mats_[d.entity], m, v3(d.tint));
      stats_.draws++;
      continue;
    }
    if (d.asset < 0 || (uint32_t)d.asset >= kSceneMaxAssets || !have_[d.asset]) continue;
    const Model &mdl = models_[d.asset];
    const UploadedModel *upp = &ups_[d.asset];
    // A5: morph — karisim listesi (animator ya da tek klip) yuz ifadesini de surer; kopya mesh'ler MorphPool'da (editorle ayni).
    if (e.anim >= 0 && morph_klip_[d.asset]) {
      PoseMixEntry me[sim::kAnimMaxEntries];
      uint32_t mn = 0;
      if (animators_.has(d.entity)) mn = animators_.mix(d.entity, me, sim::kAnimMaxEntries);
      else {
        const SceneBlobAnim &a = view_.anims[e.anim];
        if (a.clip < mdl.clip_count) { me[0] = {a.clip, scene_anim_time(a.mode, time_s * a.speed + a.phase, mdl.clips[a.clip].duration), 1.0f}; mn = 1; }
      }
      if (const UploadedModel *mu = morph_.frame(r, d.entity, d.asset, mdl, ups_[d.asset], me, mn)) upp = mu;
    }
    const UploadedModel &up = *upp;
    bool drew = false;
    if (e.anim >= 0 && pose_scratch_ && animators_.has(d.entity)) {   // A8: animator klip/faz/hiz alanlarini EZER
      ModelPose pose;
      if (animators_.pose(d.entity, *pose_scratch_, &pose)) {
        draw_model(r, mdl, up, m, v3(d.tint), &lod, nullptr, &pose);
        drew = true;
      }
    } else if (e.anim >= 0 && pose_scratch_) {
      const SceneBlobAnim &a = view_.anims[e.anim];
      if (a.clip < mdl.clip_count) {
        const float dur = mdl.clips[a.clip].duration;
        const float t = scene_anim_time(a.mode, time_s * a.speed + a.phase, dur); // editor onizlemesiyle AYNI fonksiyon
        ModelPose pose;
        if (model_pose_evaluate(mdl, a.clip, t, *pose_scratch_, &pose)) {
          draw_model(r, mdl, up, m, v3(d.tint), &lod, nullptr, &pose);   // A7: iskeletli LOD
          drew = true;
        }
      }
    }
    if (!drew) draw_model(r, mdl, up, m, v3(d.tint), &lod, stats_.lod);
    stats_.draws++;
  }
  for (uint32_t i = 0; i < view_.h->light_count; i++) {
    const SceneBlobLight &l = view_.lights[i];
    if (l.entity < kSceneMaxEntities && hidden_[l.entity]) continue;
    renderer::PointLight pl;
    const Mat4 m = entity_matrix(l.entity, ph);
    pl.pos = {m.m[3][0], m.m[3][1], m.m[3][2]};
    pl.radius = l.radius;
    pl.color = v3(l.color);
    pl.intensity = l.intensity;
    if (r.add_point_light(pl)) stats_.lights++;
  }
  // --- v6: prosedurel mesh'ler. Tablolar bossa hicbir sey degismez, yani
  // bilesensiz bir sahnenin kare cikisi v4 ile BIT-TAM ayni kalir.
  // v18 (E13): varligin kendi malzemesi + rengi (yuzey kaydi); kurulamadiysa eski tur malzemesi + sabit renk.
  // Gizlenen (eng_set_visible) varligin arazisi / vokseli / suyu da CIZILMEZ (eskiden yalniz modeller ve cokgen gizleniyordu).
  auto yuzey = [&](uint32_t ent, const renderer::MeshHandle &mesh, renderer::MaterialHandle yedek, Vec3 yedek_renk) {
    if (ent >= kSceneMaxEntities || hidden_[ent] || undrawn_[ent] || !mesh.valid()) return;
    const SceneBlobSurface *su = view_.surface_of(ent);
    if (su && entity_mats_[ent].valid()) r.draw(mesh, entity_mats_[ent], entity_matrix(ent, ph), v3(su->tint));
    else r.draw(mesh, yedek, entity_matrix(ent, ph), yedek_renk);
    stats_.draws++;
  };
  for (uint32_t i = 0; i < view_.h->terrain_count; i++)
    yuzey(view_.terrains[i].entity, terrain_meshes_[view_.terrains[i].entity], terrain_mat_, Vec3{0.7f, 0.7f, 0.7f});
  for (uint32_t i = 0; i < view_.h->voxel_count; i++)
    yuzey(view_.voxels[i].entity, voxel_meshes_[view_.voxels[i].entity], voxel_mat_, Vec3{0.8f, 0.8f, 0.8f});
  for (uint32_t i = 0; i < view_.h->poly_count; i++) {   // P2: model bileşeni olmayan çokgen (olan yukarıda kendi malzemesiyle)
    const uint32_t ent = view_.polys[i].entity;
    if (ent >= kSceneMaxEntities || view_.entities[ent].draw >= 0) continue;
    yuzey(ent, poly_meshes_[ent], poly_mat_, Vec3{0.75f, 0.75f, 0.75f});
  }
  for (uint32_t i = 0; i < view_.h->water_count; i++)
    yuzey(view_.waters[i].entity, water_meshes_[view_.waters[i].entity], water_mat_, Vec3{0.1f, 0.4f, 0.8f});
  // Parcaciklar kup ilkeliyle (prims_[kPrimParticle]); malzeme varsayilan —
  // her parcacik icin ayri malzeme tutmak kare icinde ayirma demek olurdu.
  if (prims_[kPrimParticle].valid()) {
    for (uint32_t i = 0; i < particles_.alive_count(); i++) {
      const Particle &p = particles_.particle(i);
      r.draw(prims_[kPrimParticle], Mat4::translate(p.pos) * Mat4::scale({p.size, p.size, p.size}), particles_.color(i));
      stats_.draws++;
    }
  }
}


// ===========================================================================
// SceneNav — blob'daki bake edilmis navmesh'in sorgu yuzu. Burada Recast YOK:
// veri sahne derleyicisinde (scene_compile) uretildi, runtime yalniz Detour ile
// sorguluyor. Arama kutusu / filtre / kismi yol islemi sim::NavMesh::find_path
// ile bire bir ayni — kapi (test_scene_blob) ikisinin AYNI yolu verdigini olcer.
// ===========================================================================
struct SceneNav::Impl {
  dtQueryFilter filter;
};

bool SceneNav::init(Arena &arena, const SceneBlobView &view, int max_nodes) {
  shutdown();
  if (!view.h || !view.has_nav()) return false;
  const uint32_t n = view.h->nav_size;
  // Detour tile'a baglanti kurarken veriyi DEGISTIRIR; blob salt okunur
  // olabilir (mmap'li pack), o yuzden tek seferlik kopya.
  void *data = arena.alloc(n, kSceneBlobAlign);
  void *impl_mem = arena.alloc(sizeof(Impl), alignof(Impl));
  if (!data || !impl_mem) return false;
  std::memcpy(data, view.nav, n);
  impl_ = new (impl_mem) Impl(); // alloc kurucu calistirmaz (Tuzaklar 8u)
  dtNavMesh *mesh = dtAllocNavMesh();
  if (!mesh) return false;
  // Bayrak 0: veri arenanin, Detour serbest birakmaz.
  if (dtStatusFailed(mesh->init(static_cast<unsigned char *>(data), (int)n, 0))) {
    dtFreeNavMesh(mesh);
    return false;
  }
  dtNavMeshQuery *q = dtAllocNavMeshQuery();
  if (!q || dtStatusFailed(q->init(mesh, max_nodes))) {
    if (q) dtFreeNavMeshQuery(q);
    dtFreeNavMesh(mesh);
    return false;
  }
  impl_->filter.setIncludeFlags(0xFFFF);
  impl_->filter.setExcludeFlags(0);
  mesh_ = mesh;
  query_ = q;
  polys_ = view.h->nav_polys;
  // Ozet init SONRASI alinir: dtNavMesh baglantilari tile verisinin ICINE yazar
  // (sim::NavMesh::data_hash da ayni noktadaki veriyi ozetler) — iki tarafin
  // bit-esitligi ancak boyle karsilastirilabilir.
  data_hash_ = content_fnv1a(data, n);
  return true;
}

void SceneNav::shutdown() {
  if (query_) dtFreeNavMeshQuery(static_cast<dtNavMeshQuery *>(query_));
  if (mesh_) dtFreeNavMesh(static_cast<dtNavMesh *>(mesh_));
  query_ = nullptr;
  mesh_ = nullptr;
  impl_ = nullptr; // arena bellegi: cagiranin
  polys_ = 0;
}

bool SceneNav::nearest_point(Vec3 p, Vec3 *out) const {
  if (!query_) return false;
  auto *q = static_cast<dtNavMeshQuery *>(query_);
  const float ext[3] = {2.0f, 4.0f, 2.0f};
  const float pos[3] = {p.x, p.y, p.z};
  dtPolyRef ref = 0;
  float nearest[3];
  if (dtStatusFailed(q->findNearestPoly(pos, ext, &impl_->filter, &ref, nearest)) || !ref) return false;
  *out = Vec3{nearest[0], nearest[1], nearest[2]};
  return true;
}

// sim::NavMesh::raycast'in birebir aynisi — SceneNav blob'daki ayni Detour
// verisini sorguladigi icin iki yolun ayni cevabi vermesi bir KAPI ile
// olculuyor (nav_scene_matches_sim). Kod kopyasi bilincli: iki sinif ayri
// katmanlarda (sim L2 / content L6) ve birbirine bagimli degil.
bool SceneNav::raycast(Vec3 from, Vec3 to, float *t_hit) const {
  if (t_hit) *t_hit = 1.0f;
  if (!query_) return false;
  auto *q = static_cast<dtNavMeshQuery *>(query_);
  const float ext[3] = {2.0f, 4.0f, 2.0f};
  const float s[3] = {from.x, from.y, from.z};
  const float e[3] = {to.x, to.y, to.z};
  dtPolyRef sref = 0;
  float sp[3];
  if (dtStatusFailed(q->findNearestPoly(s, ext, &impl_->filter, &sref, sp)) || !sref) return false;
  float t = 0, norm[3];
  dtPolyRef path[64];
  int npath = 0;
  if (dtStatusFailed(q->raycast(sref, sp, e, &impl_->filter, &t, norm, path, &npath, 64))) return false;
  if (t_hit) *t_hit = t > 1.0f ? 1.0f : t;
  return t < 1.0f; // t >= 1 (FLT_MAX): engel yok
}

int SceneNav::find_path(Vec3 from, Vec3 to, Vec3 *out, int max_points, bool *partial) const {
  if (!query_) return 0;
  auto *q = static_cast<dtNavMeshQuery *>(query_);
  const float ext[3] = {2.0f, 4.0f, 2.0f};
  const float s[3] = {from.x, from.y, from.z};
  const float e[3] = {to.x, to.y, to.z};
  dtPolyRef sref = 0, eref = 0;
  float sp[3], ep[3];
  q->findNearestPoly(s, ext, &impl_->filter, &sref, sp);
  q->findNearestPoly(e, ext, &impl_->filter, &eref, ep);
  if (!sref || !eref) return 0;
  dtPolyRef polys[256];
  int npolys = 0;
  const dtStatus st = q->findPath(sref, eref, sp, ep, &impl_->filter, polys, &npolys, 256);
  if (dtStatusFailed(st) || npolys == 0) return 0;
  bool part = (st & DT_PARTIAL_RESULT) != 0;
  float end[3] = {ep[0], ep[1], ep[2]};
  if (polys[npolys - 1] != eref) {
    q->closestPointOnPoly(polys[npolys - 1], ep, end, nullptr);
    part = true;
  }
  float straight[64 * 3];
  unsigned char flags[64];
  dtPolyRef refs[64];
  int n = 0;
  const int cap = max_points < 64 ? max_points : 64;
  q->findStraightPath(sp, end, polys, npolys, straight, flags, refs, &n, cap, 0);
  for (int i = 0; i < n; i++) out[i] = Vec3{straight[i * 3], straight[i * 3 + 1], straight[i * 3 + 2]};
  if (partial) *partial = part;
  return n;
}

} // namespace tulpar::engine::content
