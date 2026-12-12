// L6 CONTENT — Derlenmis sahnenin (SceneBlobView) runtime tuketicisi:
// kaynaklari yukler (glTF -> GPU), govdeleri fizige koyar, her kare cizim +
// isik tablolarini oldugu gibi renderer'a verir. Metin ayristirma yok, varlik
// taramasi yok (tablolar derlemede hazir), kare icinde ayirma yok.
// Editor bunu KULLANMAZ: editor canli veri modelinden (SceneDesc) cizer; bu
// sinif "sahne = blob + kod" tarafidir (engine_demo --scene).
#pragma once
#include <cstdint>

#include "content/gi.hpp"
#include "content/model.hpp"
#include "content/particles.hpp"
#include "content/primitives.hpp"
#include "content/morph_pool.hpp"
#include "content/scene_animators.hpp"
#include "content/scene_blob.hpp"
#include "content/terrain.hpp"
#include "content/voxel.hpp"
#include "content/water_wave.hpp"
#include "core/memory/arena.hpp"
#include "renderer/renderer.hpp"
#include "sim/physics.hpp"

namespace tulpar::engine::content {

// G5: sahnenin sis alanlari -> cizim modeli. Editorun 16 turu DORT modelle cizilir: 0 dogrusal, 1 ustel, 2 ustel kare,
// 3..15 yukseklik sisi (3'ten sonraki adlar renk/yogunluk hazirligidir, modelleri ayni). Kapali sis -> Off. Editor
// onizlemesi ve oyun (SceneRuntime::apply_world) AYNI fonksiyonu kullanir: ikisi ayrisamaz.
renderer::Renderer::FogParams scene_world_fog(const SceneWorld &w);

// --- Prosedurel mesh ureticileri (v6) ---------------------------------------
// SceneRuntime yukleme aninda, EDITOR ise varlik duzenlenince cagirir. ORTAK
// olmalari sart: editor canli SceneDesc'ten, runtime derlenmis blobtan cizer;
// geometri iki yerde ayri yazilirsa editorde gorulen sey oyunda cikan sey
// olmaz (PR #331'in editor kopyasindaki gerstner formulu yanlisti: k * theta
// iki kez uygulaniyordu).
//
// `tmp` GECICI alandir: cagiran mark() alir, cagriyi yapar, reset_to() ile
// geri sarar; kalici olan yalniz GPU tarafi. Yer yetmezse ya da olcu gecersizse
// GECERSIZ MeshHandle doner (cagiran valid() ile bakar) -- sessiz bos mesh yok.
renderer::MeshHandle make_terrain_mesh(Arena &tmp, renderer::Renderer &r, const HeightmapConfig &cfg, const float *deltas = nullptr);
bool update_terrain_mesh_vertices(Arena &tmp, renderer::Renderer &r, renderer::MeshHandle mesh, const HeightmapConfig &cfg, const float *deltas = nullptr);
renderer::MeshHandle make_voxel_mesh(Arena &tmp, renderer::Renderer &r, uint32_t nx, uint32_t ny, uint32_t nz, float cell);
renderer::MeshHandle make_water_mesh(Arena &tmp, renderer::Renderer &r, const GerstnerWave &wave);

// Blob'daki BAKE EDILMIS navmesh'in runtime yuzu: bake YOK, yalniz sorgu.
// Detour tile verisine baglanti kurarken YAZAR, bu yuzden blob (ya da mmap'li
// pack) baytlari once arenaya kopyalanir — tek seferlik, yukleme aninda.
// Sorgu yolunda ayirma yok (dugum havuzu init'te alinir; kapi 0 olcer).
class SceneNav {
public:
  bool init(Arena &arena, const SceneBlobView &view, int max_nodes = 2048);
  void shutdown();
  bool ok() const { return mesh_ != nullptr; }
  // Duz yol (kose noktalari); 0 = yol yok. sim::NavMesh::find_path ile ayni
  // ayarlar (arama kutusu, filtre, kismi yol islemi) — kapi ikisini karsilastirir.
  int find_path(Vec3 from, Vec3 to, Vec3 *out, int max_points, bool *partial = nullptr) const;
  bool nearest_point(Vec3 p, Vec3 *out) const;
  // Navmesh uzerinde dogru gorus (sim::NavMesh::raycast ile ayni sozlesme):
  // donus true = ENGEL VAR, t_hit carpma parametresi (0..1). Engel yoksa
  // false ve t_hit = 1. Yol bulmadan "su noktaya dumduz gidebilir miyim"
  // sorusu bu; yol arama maliyeti odenmez.
  bool raycast(Vec3 from, Vec3 to, float *t_hit) const;
  uint32_t polys() const { return polys_; }
  uint64_t data_hash() const { return data_hash_; }

private:
  struct Impl;
  Impl *impl_ = nullptr;
  void *mesh_ = nullptr;  // dtNavMesh*
  void *query_ = nullptr; // dtNavMeshQuery*
  uint32_t polys_ = 0;
  uint64_t data_hash_ = 0;
};

struct SceneRuntimeStats {
  uint32_t assets_loaded = 0, assets_failed = 0;
  uint32_t draws = 0, lights = 0, bodies = 0; // son kare / kurulum
  // Karakter bilesenli varliklar (kSceneCharacter) fizikte karakter olarak
  // dogar. `characters_failed`: gecersiz boyut (boy <= 2*yaricap) ya da havuz
  // dolu — sessiz degil, kopru hata olarak loglar. `char_bodies_replaced`:
  // ayni varlikta govde bileseni de vardi ve DOGURULMADI (karakter onun yerini
  // aliyor; ikisi birden olsaydi karakter kendi kutusuna takilirdi).
  uint32_t characters = 0, characters_failed = 0, char_bodies_replaced = 0;
  uint32_t lod[kModelMaxLods + 1] = {};       // son kare: LOD0/1/2 secim sayilari
  // v9: serit (ribbon) isteyen parcacik yayicisi. Editor seridi cizer, runtime
  // CIZMEZ (serit cizicisi yok) -- sessiz kayip olmasin diye sayilir, kopru
  // sahne yuklerken uyarir.
  uint32_t particle_ribbons = 0;
  // G3: betikten patlatilan parcacik / havuz dolu oldugu icin DOGMAYAN (istenen - doğan; sessiz degil).
  uint32_t particles_burst = 0, particles_burst_dropped = 0;
  // Malzeme havuzu (Tuzaklar 8dc): bu yuklemede yeni kurulan / onceki sahneden
  // yeniden kullanilan / kurulamayan (renderer malzeme havuzu dolu -> varlik
  // CIZILMEZ; kopru HATA basar) malzeme sayisi.
  uint32_t materials_created = 0, materials_reused = 0, materials_failed = 0;
  // P2 çokgen: mesh'i kurulan / kurulamayan (mesh havuzu dolu ya da geçersiz çokgen -> ÇİZİLMEZ), fizikteki dışbükey parça
  // toplamı ve gövdesi kurulamayan çokgen sayısı (sessiz değil: köprü uyarır).
  uint32_t polys = 0, polys_failed = 0, poly_parts = 0, poly_bodies_failed = 0;
  // A8 animatorler: baglanan / baglanamayan (dosya yok, bozuk satir, modelde olmayan klip, havuz dolu) + son hatanin metni.
  uint32_t animators = 0, animators_failed = 0;
  uint32_t root_motion_steps = 0;   // kok hareketiyle varligin tasindigi adim sayisi (sahne varligi, `durum ... kok`)
  char animator_error[192] = {0};
  // H4 malzeme dokulari (v16): GPU'ya kurulan / onceki yuklemeden (ayni icerik) yeniden kullanilan / kurulamayan (dosya yok,
  // bozuk, renderer doku havuzu ya da onbellek dolu -> o yuva VARSAYILAN dokuyla cizilir, kopru HATA basar) + son hatanin metni.
  // H5: sahnenin ruzgari: parcaciklari surukleyen bilesen sayisi / tavani (kWindSetMax) asan ya da gecersiz (sifir yon,
  // siddet <= 0) oldugu icin ETKISIZ kalan (kopru uyarir).
  uint32_t winds = 0, winds_ignored = 0;
  uint32_t textures_loaded = 0, textures_reused = 0, textures_failed = 0;
  char texture_error[192] = {0};
};

class SceneRuntime {
public:
  // Kaynak yollari `dir`e gore (sahne dosyasinin dizini). Yuklenemeyen kaynak
  // atlanir (rapor), sahne yine calisir. view'in bellegi yasamaya devam etmeli.
  bool init(Arena &arena, renderer::Renderer &r, const SceneBlobView &view, const char *dir);
  // Dunya isigi + golge hacmi renderer'a. GI bake edilmisse (SceneGi::ok())
  // duz SceneWorld.ambient yerine sahne sinirlarinin ORTASINDA orneklenen
  // probe degeri kullanilir (kaba -- kare basina TEK ornek, per-pixel DEGIL;
  // bkz. gi.hpp'nin runtime sorgu sozlesmesi). Bake yoksa davranis eskisiyle
  // BIT-TAM ayni (pozitif kontrol: gi_.ok() false doner). Sis (G5) da buradan: sissiz sahne onceki
  // sahnenin sisini KAPATIR (bolum gecisi).
  void apply_world(renderer::Renderer &r) const;
  // Varligin cizim malzemesi (model kaydi ya da v18 yuzey kaydindan); yoksa gecersiz. Testler renderer::material_pbr ile okur.
  renderer::MaterialHandle entity_material(uint32_t i) const { return i < kSceneMaxEntities ? entity_mats_[i] : renderer::MaterialHandle{}; }
  // Govdeler fizige (bir kez). Donus: eklenen govde.
  uint32_t spawn(sim::Physics &ph);
  void despawn(sim::Physics &ph);
  // Kare: modeller (LOD / animasyon), isiklar. ph null = yazar donusumu;
  // degilse dinamik govdeli varliklar sim'den.
  // cam_forward (birim bakis yonu) verilirse LOD gorus derinligiyle secilir
  // (ModelLod, Tuzaklar 8cy); {0,0,0} = eski oklid uzakligi.
  void draw(renderer::Renderer &r, Vec3 cam_pos, float time_s, const sim::Physics *ph, Vec3 cam_forward = {0, 0, 0},
            float lod_depth_scale = 1.0f);
  // Zaman bagimli sistemler (bugun yalniz parcacik yayicilari). draw()'dan AYRI
  // cagrilir: cizim saf olsun, simulasyon adimi cagirana ait olsun — headless
  // bir kapi update()'i N kez cagirip hic cizmeden sonucu olcebilsin diye.
  // Cagrilmazsa davranis eskisiyle BIT-TAM ayni (hic parcacik dogmaz).
  void update(float dt, const sim::Physics *ph = nullptr);
  const SceneBlobView &view() const { return view_; }
  SceneRuntimeStats stats() const { return stats_; }
  // Canli parcaciklar (salt okunur): kapilar rengin/yercekiminin blob'dan
  // GERCEKTEN geldigini cizmeden olcer.
  const ParticleSystem &particles() const { return particles_; }
  // G3 BETIKTEN PARCACIK: yayicinin GORUNUSU editorde tasarlanir (renk, omur, hiz, alt yayici — sahnedeki parcacik
  // bileseni), betik yalniz NE ZAMAN / NEREDE / NE KADAR der. emitter_of: varligin yayici tablosundaki yeri (-1 yok).
  // burst: varligin yayicisindan `count` parcacigi BIR ANDA dogurur, `at` verilirse orada (yoksa varligin su anki
  // konumunda); gercekten doganlarin sayisini dondurur (havuz dolunca az, stats'ta sayilir). Uretec sahneninkiyle ayni:
  // belirlenimli. set_emit_rate: surekli yaymanin hizini ezer (0 = sustur, <0 = sahnedeki degere don; NaN / yayicisiz
  // varlik false). Yogunluk 0 kaydedilen yayici kendiliginden hic yaymaz: yalniz betikten patlatilir.
  int32_t emitter_of(uint32_t entity) const;
  uint32_t burst(uint32_t entity, uint32_t count, const Vec3 *at, const sim::Physics *ph);
  bool set_emit_rate(uint32_t entity, float rate);
  float emit_rate(uint32_t entity) const; // gecerli hiz (ezme ya da sahne); yayicisiz 0
  // H5: sahne ruzgari (x,z) dunya noktasinda, parcaciklarin gordugu AYNI anda. false = sahnede ruzgar yok (vektor 0).
  bool wind_at(float x, float z, Vec2 *out) const;
  const Model *model(uint32_t asset) const { return asset < view_.h->asset_count && have_[asset] ? &models_[asset] : nullptr; }
  const UploadedModel *uploaded(uint32_t asset) const { return asset < view_.h->asset_count && have_[asset] ? &ups_[asset] : nullptr; }
  // Varligin bu karedeki dunya matrisi (sim'de ise oradan).
  Mat4 entity_matrix(uint32_t i, const sim::Physics *ph) const;
  // Varliga bagli fizik govdesi (yoksa ya da govdeler fizige girmediyse
  // gecersiz). Kopru bunu KUVVET uygulamak icin kullanir: sahne varliklari
  // yalniz okunabilir degil, itilebilir de olsun.
  sim::BodyId entity_body(uint32_t i) const;
  // Varligin govdesi dinamik mi (sabit govdeye kuvvet uygulanamaz). Karakter
  // DEGIL: onun hizi karakter girdisiyle verilir.
  bool entity_dynamic(uint32_t i) const;
  // Varligin karakteri (kSceneCharacter; fizikte degilse ya da dogamadiysa
  // gecersiz). SAHNE SOZLESMESI: kapsul varligin yazar konumuna ORTALANIR
  // (govde bileseni gibi); entity_matrix de kapsul merkezini verir. Koprunun
  // kendi karakteri (teng_spawn_character) ise AYAK tabanini kullanir.
  sim::CharacterId entity_character(uint32_t i) const;
  // Govdeler su an fizikte mi (spawn edildi, despawn edilmedi).
  bool bodies_live() const { return bodies_live_; }
  // VARLIK GIZLEME: gizli varlik cizilmez (model/ilkel), isigi eklenmez,
  // govdesi fizik dunyasindan cikar (ph verilirse). Geri gosterince hepsi
  // doner. Yikilan kale gibi "sahnede tasarlanmis ama oyunda yok olan"
  // parcalar icin; sahne yeniden yuklenince hepsi gorunur baslar.
  bool set_hidden(uint32_t i, bool hidden, sim::Physics *ph);
  bool hidden(uint32_t i) const { return i < kSceneMaxEntities && hidden_[i]; }
  // YALNIZ CIZIM GIZLEME: varlik cizilmez (model/ilkel/cokgen) ama govdesi fizikte KALIR (carpisir, isin gorur) ve
  // isigi eklenir. Oyun sahnedeki parcanin yerine kendi modelini cizerken (Kupler ile Kureler: cag kalesi) iskeletin
  // carpismasi bozulmasin diye; set_hidden govdeyi de cikarir. Sahne yeniden yuklenince hepsi cizilir.
  void set_undrawn(uint32_t i, bool undrawn) { if (i < kSceneMaxEntities) undrawn_[i] = undrawn; }
  bool undrawn(uint32_t i) const { return i < kSceneMaxEntities && undrawn_[i]; }
  // KONUM/DONUS EZMESI (U10 B4b; betikten sahne_konum_ver / sahne_dondur): varligin yazar donusumu yerine
  // (pos, rot) kullanilir; olcek yazarinki kalir. Cizim, isik, parcacik ve 3B ses entity_matrix'ten okudugu
  // icin hepsi birlikte tasinir. Sabit govde YERINDE isinlanir (ustundeki dinamik govdeleri itmez — hareketli
  // platform icin kinematik govde), tetik govdesi move_sensor ile tasinir. Dinamik govdeli varlik ve karakter
  // REDDEDILIR (false): onlari fizik tasir. Cocuklar BIRLIKTE GELMEZ (blob dunya matrisini pisirmis tutar,
  // ebeveyn bilgisi yok). Sahne yeniden yuklenince ezmeler kalkar.
  bool set_pose(uint32_t i, Vec3 pos, Quat rot, sim::Physics *ph);
  // Su anki konum/donus (ezme varsa o, yoksa yazarinki). Dinamik/karakter icin yazarinki: canlisi entity_matrix'te.
  void pose(uint32_t i, Vec3 *pos, Quat *rot) const;
  bool posed(uint32_t i) const { return i < kSceneMaxEntities && posed_[i]; }
  // A8: sahne animatorleri (salt okunur: gecerli durum adi, otomatik parametreler — kapi ve kopru gostergesi).
  const SceneAnimators &animators() const { return animators_; }
  SceneAnimators &animators() { return animators_; }   // kopru: betikten tetik / parametre
  const MorphPool &morph() const { return morph_; }   // A5: morph yuvasi / guncelleme sayaclari

private:
  SceneBlobView view_;
  Model models_[kSceneMaxAssets];
  UploadedModel ups_[kSceneMaxAssets];
  bool have_[kSceneMaxAssets] = {};
  sim::BodyId *body_ids_ = nullptr; // [body_count]
  bool bodies_live_ = false;
  // Karakterler: tablo indeksiyle (view_.characters), varliktan tabloya ent_char_.
  sim::CharacterId *char_ids_ = nullptr; // [character_count]
  sim::BodyId *char_body_ = nullptr;     // [character_count] ic govde (tetik/isin eslemesi)
  int32_t *ent_char_ = nullptr;          // [entity_count] -> tablo indeksi, -1 yok
  PoseScratch *pose_scratch_ = nullptr;
  SceneAnimators animators_;   // A8 (sabit diziler: ~100 KB; SceneRuntime hep statik/kalici omurlu)
  MorphPool morph_;            // A5: sahne varliklarinda morph (klip / animator karisimi); editorle AYNI sinif
  bool morph_klip_[kSceneMaxAssets] = {};   // kaynakta morph'lu mesh'i suren klip var mi (yuklemede)
  SceneRuntimeStats stats_;
  SceneGi gi_; // ok()==false (bake yok) ise apply_world eski davranista kalir
  // --- v6 bilesenleri -------------------------------------------------------
  // Diziler varlik indeksiyle adreslenir (blob kaydindaki `entity`), tablo
  // indeksiyle DEGIL: cizim dongusu varliktan mesh'e tek adimda gitsin diye.
  // Gecersiz MeshHandle (id 0xFFFFFFFF) "yok" demek — bu yuzden bu sinifin
  // KURUCUSU calismak zorunda; alloc_array_zeroed ile ayrilirsa id 0 olur ve
  // valid() yanlislikla true doner (Tuzaklar 8u).
  ParticleSystem particles_;
  WindSet wind_; // H5: init'te blob'dan (parcaciklar isaretciyle okur)
  static constexpr uint32_t kParticleSeed = 0x2545F491u;
  Rng particle_rng_{kParticleSeed}; // deterministik yayma: tek kalici uretec (init sifirlar)
  ParticleEmitterConfig *particle_sub_cfg_ = nullptr; // [particle_count] alt yayici ayari (v9)
  float *particle_rate_ = nullptr;                    // [particle_count] G3 betik hiz ezmesi (-1 = sahnedeki)
  ParticleEmitterConfig emitter_config(uint32_t i, Vec3 at); // yayici i'nin ayari `at`ta (alt yayici dahil)
  renderer::MeshHandle prims_[kPrimitiveSlotCount] = {};
  renderer::MeshHandle terrain_meshes_[kSceneMaxEntities] = {};
  renderer::MeshHandle voxel_meshes_[kSceneMaxEntities] = {};
  renderer::MeshHandle water_meshes_[kSceneMaxEntities] = {};
  // P2 çokgen: varlık indeksiyle mesh (havuzdan ödünç). Havuz SAHNELER ARASI KALICI (Tuzaklar 8dc'nin mesh karşılığı): her mesh
  // sabit kPolyMaxVerts köşeli çorba, yeniden yüklemede update_mesh_vertices ile üzerine yazılır — renderer'da mesh silme yok,
  // her yüklemede yenisini kurmak bölüm geçişlerinde havuzu tüketirdi.
  renderer::MeshHandle poly_meshes_[kSceneMaxEntities] = {};
  renderer::MeshHandle poly_pool_[kSceneMaxEntities] = {};
  uint32_t poly_pool_n_ = 0;
  sim::BodyId *poly_body_ = nullptr; // [poly_count] statik dışbükey gövde
  renderer::MaterialHandle poly_mat_{}, poly_mat_pool_{}; // model bileşeni OLMAYAN çokgen (gri)
  // Cizim kaydi basina PBR malzemesi (ilkel yolunda). YUKLEME aninda kurulur:
  // kare icinde create_material cagirmak ayirma demek olurdu.
  renderer::MaterialHandle entity_mats_[kSceneMaxEntities] = {};
  // Tur basina YEDEK malzeme (v18'den beri varliklar entity_mats_'ta kendi malzemesiyle; yedek yalniz havuz dolunca).
  renderer::MaterialHandle terrain_mat_{}, voxel_mat_{}, water_mat_{};
  // SAHNELER ARASI KALICI malzeme havuzu (Tuzaklar 8dc, 2026-10-09): renderer'da
  // malzeme silme yok; her yukleme cizim kaydi basina yeni malzeme kurunca savas
  // sahnesi (~96 malzeme) 4 bolum gecisinde 512'lik havuzu doldurdu ve sonraki
  // sahnenin varliklari SESSIZCE cizilmedi. Yeniden yuklemede ayni tutamaclar
  // yeni PBR degeriyle (set_material_pbr) tekrar kullanilir; havuz en buyuk
  // sahnenin cizim sayisi kadar buyur.
  renderer::MaterialHandle mat_pool_[kSceneMaxEntities] = {};
  uint32_t mat_pool_n_ = 0;
  renderer::MaterialHandle terrain_pool_{}, voxel_pool_{}, water_pool_{};
  // H4: malzeme dokusu onbellegi, SAHNELER ARASI KALICI (8dc'nin doku karsiligi: renderer'da doku silme yok). Anahtar YOL degil
  // ICERIK (FNV-1a + boyut + sRGB): ayni dosya bolum gecisinde yeni doku kurmaz, diskte degisen dosya ise yeni ozetle yenilenir.
  static constexpr uint32_t kTexCacheMax = 128;
  struct TexCacheEntry {
    uint64_t hash = 0;
    uint32_t w = 0, h = 0;
    bool srgb = false;
    renderer::TextureHandle tex{};
  };
  TexCacheEntry tex_cache_[kTexCacheMax] = {};
  uint32_t tex_cache_n_ = 0;
  bool hidden_[kSceneMaxEntities] = {};
  bool undrawn_[kSceneMaxEntities] = {};
  bool posed_[kSceneMaxEntities] = {};
  Vec3 pose_pos_[kSceneMaxEntities] = {};
  Quat pose_rot_[kSceneMaxEntities] = {};
};

} // namespace tulpar::engine::content
