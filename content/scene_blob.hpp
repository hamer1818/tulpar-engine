// L6 CONTENT — Derlenmis sahne (.sahneb): PLAN §6 "sahne bir blob + kod".
// Yazar formati (.sahne metni, SceneDesc) OFFLINE derlenir; runtime metni
// yorumlamaz, blob'u oldugu gibi belleğe alir ve isaretci uzerinden okur:
// ayirma yok, ayristirma yok, turetilmis veri (dunya matrisi, kuaterniyon,
// olcekli govde boyutu, isik konumu) derleme aninda hesaplanmistir; bilesen
// tablolari (cizim / animasyon / isik / govde) varlik taramasi gerektirmez.
//
// Surum 2 (Faz 6): basliga icerik butcesi (yerlesik kume = kaynak basina CPU/GPU
// bayt, tepe bellek) ve BAKE EDILMIS NAVMESH bolumu eklendi. Runtime bake
// YAPMAZ: Recast bake'i sahne derleyicisinin isidir (scene_compile), runtime
// yalniz blob'daki Detour verisini sorgular (SceneNav).
//
// Surum 3 (Faz 9): KUME (cluster) DAG bolumu — mesh basina kume agaci, her
// dugumde sinir kuresi + normal konisi + MUTLAK hata; GPU cull + indirect'in
// okudugu veri. Bake sahne derleyicisinde (content/cluster_dag.hpp); LOD cut
// secimi runtime'in (cull pass) isidir, blob'da SECIM yok, yalniz hata durur.
//
// Surum 4 (Faz 6): GI SONDA bolumu — sahne icin isima (irradiance) sondalari
// DERLEME aninda CPU isin izlemesiyle hesaplanir (content/gi.hpp), runtime
// hesaplamaz: yalniz dunya konumundan okur (content::SceneGi). Gosterim 6
// yonlu ambient cube; NEDEN'i gi.hpp basliginda.
//
// Yerlesim: kucuk-endian, tum alanlar 4 baytlik (u32 / f32 / i32) — 8 baytlik
// hizalama sarti yok, ozet iki u32. Bolumler 16 bayt hizali, dolgu 0. Ayni
// SceneDesc -> ayni baytlar (deterministik; kapi test_scene'de).
// Butunluk: magic, surum, endian isareti, toplam boyut, FNV-1a 64 ozeti
// (ozet alanindan sonraki tum baytlar), tablo sinirlari, dizin tutarliligi.
#pragma once
#include <cstddef>
#include <cstdint>

#include "content/particles.hpp"
#include "content/wind.hpp"
#include "content/scene.hpp"

namespace tulpar::engine::content {

constexpr uint32_t kSceneBlobMagic = 0x4E485354u;   // "TSHN" (LE)
// v9: PARCACIK kaydi tam (Geri bildirim #3). v6'nin SceneBlobParticle'i 48
// bayttaydi ve yalniz dogum hizi/omur/boyut/hiz/dagilim tasiyordu: `.sahne`nin
// `partikul_renk`, `partikul_fizik`, `partikul_teps` satirlari yazilip OKUNUYOR,
// editor onlarla cizdiriyordu ama derlenmis oyunda HICBIRI yoktu -- ilk gercek
// oyunun (Kupler ile Kurelerin Savasi, 2026-10-07) mesale ates turuncusu
// telefonda BEYAZDI, yercekimi -2 yerine sistemin -9.8'iydi. Kayit 112 bayta
// cikti (renk x2, yercekimi, turbulans, surtunme, carpisma/sekme, alt yayici,
// sekil, serit). Okuyani ayni degisiklikte: SceneRuntime kaydi
// scene_particle_emitter ile cevirir ve editor de AYNI fonksiyonu cagirir, yani
// editorde gorulen parcacik oyundakiyle tek kod yolundan gelir. Bu sinifin
// kapisi tools/scene_check.py "kismi tasima": bir bilesenin blob'a giren tek bir
// alani bile varsa yazicinin yazdigi BUTUN alanlari blob'a girmeli (ya da
// gerekcesiyle muaf yazilmali).
// v8: nesne OZELLIKLERI (E4) — editorde varliga verilen, betigin varsayilaninin
// USTUNE yazilmis degerler (can = 250, hiz = 5, devriye noktalari) artik
// derlenmis sahneye giriyor. v7'nin kurali burada da uygulandi: tablo, onu
// OKUYAN taraf (kopru: eng_scene_prop_*) ile AYNI degisiklikte geldi. E3'ten bu
// yana engine_sahnec ve editorun Derle'si "ozellikler .sahneb'ye girmiyor"
// uyarisi basiyordu; o uyari bu surumle kalkti. Baslik BUYUMEDI: v7'nin
// script_reserved0/1'i prop_count/prop_offset oldu (v7 notu tam bunu soyluyordu:
// "sonraki v7 alanlarinin yeri"). Ozet DEGISMEDI: FNV-1a 64 [header_size,
// total) araligini kapsiyor; yeni baslik alanlari da yeni tablo da o aralikta.
// Tablo plan_of'ta EN SONDA (betik tablosundan sonra): ozelliksiz bir sahnenin
// bolum ofsetleri ve toplam boyu v7'dekiyle ayni; degisen yalniz surum,
// prop_offset (bos tablo: blob sonu) ve ozet.
// v7: betik (.tpr) atamasi — editorde varliga atanan Tulpar betigi artik
// derlenmis sahneye giriyor ve oyun onu okuyabiliyor (eng_scene_script).
// YALNIZ betik: Camera/Audio tablolari bu yukseltmeye BINMEDI, cunku onlarin
// okuyan tarafi yok ve okuyani olmayan bir tablo yazmak "bloba yazilir,
// OKUNMAZ" durumunu uretir — v6'da tam boyle iki hata (wave_speed, char_mass)
// hayatta kalmisti. Okuyani olan tablo yazilir.
// v6: prosedurel/arkaplan bilesen tablolari (partikul, arazi, voksel, su,
// ruzgar, karakter); v5: SceneBlobDraw'a ilkel geometri + PBR malzemesi;
// v4: GI sonda izgarasi; v3: kume DAG; v2: yerlesik kume / navmesh.
// v5 ARA SURUM olarak atlanmadi — v5'i yazan bir .sahneb hic uretilmedi
// (bicim bu agacta v4'ten dogrudan v6'ya gecti), numara yalniz #331'in
// tarihcesiyle hizali kalsin diye tutuluyor.
// v10: KAMERA ve SES bilesenleri (EDITOR-UYGULAMA-PLANI U9, 2026-11-06). EDITOR-DURUM matrisinde
// "editorde calisir, oyunda kaybolur" / "hicbir yerde ses calmaz" diye duruyorlardi. v7 kurali
// korunuyor: tablolar OKUYANLARIYLA ayni degisiklikte geldi — kopru sahne yuklenince ilk kamerayi
// uygular (eng_scene_camera_use ile degisir), dongulu sesleri baslatir (eng_scene_sound_play tek
// seferlikleri calar). Basligin SONUNA dort u32 (16 hizali); tablolar plan_of'ta EN SONDA, yani
// kamerasiz/sessiz sahnenin bolum ofsetleri v9'dakiyle ayni. audio_pitch v19'a kadar TASINMIYORDU (mikserde
// perde yoktu; v19'da reserved0 -> pitch).
// v11 (A1b, 2026-11-13): SceneBlobAnim'e `mode` (calma kipi: ileri-geri / dongu / tek). 16 -> 20 bayt kayit; eski v10 blob'lar
// REDDEDILIR (surum kapisi) — .sahneb turetilmistir, engine_sahnec / editor Derle yeniden uretir.
// v12 (P2, 2026-11-14): cokgen tablosu (SceneBlobPoly: nokta sayisi, yukseklik, 32 nokta). Baslik SONUNA 4 u32 (16 B: hiza korunur);
// eski v11 blob'lar REDDEDILIR (surum kapisi) — .sahneb turetilmistir, engine_sahnec / editor Derle yeniden uretir.
// v13 (A8, 2026-11-16): SceneBlobAnim'e animator yolu (metin tablosu ofseti + uzunluk; 0 uzunluk = yok). 20 -> 28 bayt kayit.
// Okuyani ayni degisiklikte: SceneRuntime animatoru yukler ve hareketten 'hiz'/'dikey' besler (content/scene_animators.hpp).
// Eski v12 blob'lar REDDEDILIR (surum kapisi) — .sahneb turetilmistir, engine_sahnec / editor Derle yeniden uretir.
// v14 (P2 duzenleme, 2026-11-22): SceneBlobPoly 272 -> 544 bayt (kose yuksekligi, delik, doku olcegi/acisi). Eski v13 REDDEDILIR.
// v15 (H3, 2026-12-03): arazi YONTMASI. SceneBlobTerrain::reserved0 -> sculpt_offset (0 = yontma yok); farklar blob'un EN
// SONUNDA (arazi basina 16 hizali float[en*boy]). Okuyani ayni degisiklikte: SceneRuntime araziyi farklarla kurar. Eskiden
// yontma yalniz editor belleginde yasiyordu, oyunda (ve sahne yeniden acilinca) yoktu. Eski v14 REDDEDILIR.
// v16 (H4, 2026-12-04): malzeme DOKULARI. Doku yolu tablosu (SceneBlobTexture, metin tablosunda; sahne dizinine gore PNG/
// JPG) + varlik basina malzeme kaydi (SceneBlobMaterial: 4 yuva + normal olcegi + AO). Baslik SONUNA 4 u32. Okuyani ayni
// degisiklikte: SceneRuntime dokulari yukler, ilkel/cokgen/arazi malzemesine baglar. Eski v15 REDDEDILIR.
// v17 (G5, 2026-12-04): SIS. Dunya sis alanlari basligin SONUNA (48 B). Eskiden sis yalniz .sahne metninde ve editorde
// yasiyordu: blob'a girmedigi icin oyunda hic yoktu (scene_check dunya alanlarini denetlemiyordu, Tuzaklar 8fd).
// Okuyani ayni degisiklikte: SceneBlobView::world + SceneRuntime::apply_world -> Renderer::set_fog. Eski v16 REDDEDILIR.
// v18 (E13, 2026-12-04): YUZEY malzemesi tablosu (SceneBlobSurface; baslik SONUNA 4 u32). Okuyani ayni degisiklikte:
// SceneRuntime arazi/voksel/su/modelsiz cokgeni varligin kendi rengi + PBR'iyle cizer. Eski v17 REDDEDILIR.
// v19 (S1, 2026-12-04): SceneBlobAudio::reserved0 -> pitch (calma hizi orani, Mixer::kPitchMin..kPitchMax). Kayit boyu ayni;
// eski blob'larda alan 0'di ve 0 gecersiz perde oldugu icin surum artti (v18 REDDEDILIR, engine_sahnec yeniden uretir).
constexpr uint32_t kSceneBlobVersion = 19;
constexpr uint32_t kSceneBlobEndian = 0x01020304u;
constexpr uint32_t kSceneBlobAlign = 16;
constexpr uint32_t kGiBlobMaxProbes = 32768; // GI sonda tablosu ust siniri (dosya formati)

struct SceneBlobHeader {
  uint32_t magic, version, total_size, endian;
  uint32_t hash_lo, hash_hi; // FNV-1a 64: [hash_end, total_size)
  uint32_t header_size, reserved0;
  // dunya
  float sun_dir[3], sun_diffuse;
  float ambient[3], shadow_radius;
  float shadow_center[3], shadow_depth;
  float cam_target[3], cam_yaw;
  float cam_pitch, cam_radius, reserved1, reserved2;
  // tablolar: sayi + bayt ofseti (blob basindan; 16 hizali)
  uint32_t asset_count, asset_offset;   // SceneBlobAsset[]
  uint32_t entity_count, entity_offset; // SceneBlobEntity[]
  uint32_t draw_count, draw_offset;     // SceneBlobDraw[]   (model bilesenli varliklar)
  uint32_t anim_count, anim_offset;     // SceneBlobAnim[]   (animasyon bilesenli)
  uint32_t light_count, light_offset;   // SceneBlobLight[]  (isik bilesenli)
  uint32_t body_count, body_offset;     // SceneBlobBody[]   (govde bilesenli)
  uint32_t string_offset, string_size;  // NUL sonlu metinler (yollar, adlar)
  uint32_t reserved5, reserved6;
  float bounds_lo[3], reserved3;        // tum varliklarin dunya AABB'si (isaret kutusu dahil)
  float bounds_hi[3], reserved4;
  // --- v2: icerik butcesi (derleme aninda OLCULDU; runtime tahmin etmez) ---
  uint32_t resident_count, resident_offset; // SceneBlobResident[] (kaynak basina)
  uint32_t resident_cpu, resident_gpu;      // bayt: CPU (arena) / GPU (tampon + doku)
  uint32_t peak_transient, peak_bytes;      // en buyuk tek gecici blok / tepe = yerlesik + gecici
  uint32_t budget_flags, reserved7;         // bit0: en az bir kaynak olculemedi (sayilar eksik)
  // --- v2: navmesh (Recast bake, derleme aninda; 16 hizali bolum) ---
  uint32_t nav_offset, nav_size;            // Detour navmesh verisi (0 = bake yok)
  uint32_t nav_polys, nav_verts;
  uint32_t nav_tris, nav_flags;             // bake girdisi ucgen sayisi
  uint32_t nav_reserved0, nav_reserved1;
  float nav_agent_radius, nav_agent_height, nav_cell_size, nav_agent_climb;
  // --- v3: kume (cluster) DAG (offline bake; runtime yalniz okur) ---
  uint32_t dag_mesh_count, dag_mesh_offset;   // SceneBlobDagMesh[] (kaynak, mesh)
  uint32_t dag_node_count, dag_node_offset;   // SceneBlobDagNode[] (butun mesh'ler ardisik)
  uint32_t dag_index_count, dag_index_offset; // u32 mesh vertex indeksleri
  uint32_t dag_child_count, dag_child_offset; // u32 dugum dizinleri (global)
  uint32_t dag_levels, dag_device_class;      // en derin seviye sayisi; 0 dusuk / 1 orta / 2 yuksek
  uint32_t dag_reserved0, dag_reserved1;
  // --- v4: GI sondalari (offline bake; runtime yalniz okur) ---
  uint32_t gi_probe_count, gi_probe_offset; // SceneBlobGiProbe[] (esit arali izgara)
  uint32_t gi_dim[3], gi_flags;             // izgara boyutu (x,y,z); SceneGiFlagBits
  float gi_origin[3], gi_spacing;           // ILK sondanin merkezi + adim (dunya birimi)
  uint32_t gi_rays, gi_bounces;             // bake ayarlari (sonda basina isin, sicrama)
  uint32_t gi_valid, gi_reserved0;          // kati disinda kalan (gecerli) sonda sayisi
  uint32_t gi_reserved1, gi_reserved2;
  // --- v6: prosedurel / arkaplan bilesen tablolari -------------------------
  // Basligin SONUNA eklendi, ortasina degil: boylece v4 ve v6 blob'larinin ilk
  // N bayti ayni yerlesimde kalir ve bir hex dokumu karsilastirilabilir olur.
  uint32_t particle_count, particle_offset;   // SceneBlobParticle[]
  uint32_t terrain_count, terrain_offset;     // SceneBlobTerrain[]
  uint32_t voxel_count, voxel_offset;         // SceneBlobVoxel[]
  uint32_t water_count, water_offset;         // SceneBlobWater[]
  uint32_t wind_count, wind_offset;           // SceneBlobWind[]
  uint32_t character_count, character_offset; // SceneBlobCharacter[]
  // --- v7: betik tablosu ---------------------------------------------------
  // Yine SONA: v6 blob'larinin ilk N bayti ayni yerlesimde kaliyor.
  // v7'de burada iki `reserved` vardi: baslik 16 HIZALI olmak zorunda
  // (asagidaki static_assert) ve iki u32 eklemek hizayi bozuyordu. Bosluk
  // degildi, sonraki alanlarin yeriydi — v8 onlari kullandi (asagida).
  uint32_t script_count, script_offset;       // SceneBlobScript[]
  // --- v8: ozellik tablosu (v7'nin iki `script_reserved` alaninin yerinde) --
  uint32_t prop_count, prop_offset;           // SceneBlobProp[] ((varlik, ad) ile SIRALI)
  // --- v10: kamera + ses (SONA; dort u32 = 16 bayt, hiza korunur) -----------
  uint32_t camera_count, camera_offset;       // SceneBlobCamera[] (varlik sirasiyla)
  uint32_t audio_count, audio_offset;         // SceneBlobAudio[]  (varlik sirasiyla)
  // --- v12: cokgen (SONA; iki u32 + iki ayrilmis = 16 bayt, hiza korunur) ---
  uint32_t poly_count, poly_offset;           // SceneBlobPoly[] (varlik sirasiyla)
  uint32_t poly_reserved0, poly_reserved1;
  // --- v16: malzeme dokulari (H4) ---
  uint32_t texture_count, texture_offset;     // SceneBlobTexture[] (SceneDesc::textures sirasi)
  uint32_t material_count, material_offset;   // SceneBlobMaterial[] (varlik sirasiyla; yalniz dokulu varliklar)
  // --- v17: sis (G5). SceneWorld::fog_* HAM degerleri (editorun 16 turu dahil); cizim modeline esleme
  // content::scene_world_fog'da. 12 x 4 = 48 bayt, hiza korunur. ---
  uint32_t fog_type, fog_flags;               // fog_flags: kSceneBlobFogOn
  float fog_density, fog_scattering;
  float fog_start, fog_end, fog_height_falloff, fog_base_height;
  float fog_color[3], fog_reserved0;
  // --- v18: yuzey malzemesi (E13). Arazi / voksel / su ve modelsiz cokgen varliklarinin rengi + PBR'i. 16 bayt. ---
  uint32_t surface_count, surface_offset;     // SceneBlobSurface[] (varlik sirasiyla)
  uint32_t surface_reserved0, surface_reserved1;
};
constexpr uint32_t kSceneBlobFogOn = 1u;
constexpr uint32_t kSceneBlobFogKnownFlags = kSceneBlobFogOn;
// v10 kamera: konum/yon varligin DUNYA matrisinden (SceneBlobEntity::world; ileri -Z, yukari +Y —
// editorun Oyun sekmesi ve kamera govdesi cizimiyle ayni kural). fov DERECE (SceneEntity::cam_fov).
struct SceneBlobCamera {
  uint32_t entity;
  float fov_deg, znear, zfar;
}; // 16 bayt
// v10 ses: klip yolu metin tablosunda (sahne dizinine GORELI, .sahne'deki gibi).
constexpr uint32_t kSceneBlobAudioLoop = 1u;     // dongulu: sahne yuklenince baslar
constexpr uint32_t kSceneBlobAudioSpatial = 2u;  // 3B: varligin dunya konumundan calar
constexpr uint32_t kSceneBlobAudioKnownFlags = kSceneBlobAudioLoop | kSceneBlobAudioSpatial;
struct SceneBlobAudio {
  uint32_t entity;
  uint32_t clip, clip_len;   // metin ofseti + uzunluk (NUL haric)
  uint32_t flags;            // kSceneBlobAudio*
  float volume;
  float pitch;                          // v19: calma hizi orani 0,1..4 (kSceneAudioPitchMin/Max)
  uint32_t reserved1, reserved2;        // 0
}; // 32 bayt
// GI sondasi: 6 yonlu ambient cube + dogrudan gunes gorunurlugu.
// Yuz sirasi +X,-X,+Y,-Y,+Z,-Z; deger E(n)/pi, DOGRUSAL RGB (gi.hpp sozlesmesi).
struct SceneBlobGiProbe {
  float face[6][3];
  float sun_vis;  // 0..1 (dogrudan gunes isini tikali mi)
  uint32_t flags; // bit0: sonda KATI icinde -> gecersiz (interpolasyonda agirlik 0)
};
// Kaynak basina yerlesik kume: "bu sahneyi yuklemek kac bayt?" sorusunun
// derleme aninda OLCULMUS cevabi (tahmin degil: derleyici kaynagi bir kez
// yukler ve arenadan aldigi baytlari sayar).
struct SceneBlobResident {
  uint32_t asset;      // kaynak dizini
  uint32_t cpu_bytes;  // yuklemenin arenadan aldigi bayt (olculdu)
  uint32_t gpu_vertex, gpu_index, gpu_texture, gpu_clip; // GPU yerlesik (paketlenmis vertex, mip zinciri dahil)
  uint32_t transient;  // bu kaynagin en buyuk tek gecici blogu (staging)
  uint32_t flags;      // bit0: kaynak acilamadi (sayilar 0)
};
// Kume DAG dugumu: cull hacmi (sinir kuresi + normal konisi) + MUTLAK hata.
// Cizim kurali (runtime, cull pass): error <= t < parent_error. Ayni `group`
// degerine sahip kumeler AYNI parent_error'u tasir, yani birlikte gecerler —
// catlak ve popping ikisi de grup ici bolunmus gecisten dogar.
struct SceneBlobDagNode {
  float center[3], radius;        // sinir kuresi (frustum / occlusion cull)
  float cone_apex[3], cone_cutoff; // normal konisi: cos(aci/2) (backface cull)
  float cone_axis[3], error;      // bu kumeyi cizmenin hatasi (dunya birimi)
  float parent_error;             // ustunun hatasi (kok: sonsuz)
  uint32_t index_offset, index_count; // DAG indeks tablosunda (mesh vertex indeksi)
  uint32_t level;
  uint32_t child_offset, child_count; // DAG cocuk tablosunda (global dugum dizini)
  uint32_t group, reserved;
};
// Mesh basina DAG dilimi: tablolardaki araliklar.
struct SceneBlobDagMesh {
  uint32_t asset, mesh, levels, flags;
  uint32_t node_first, node_count;
  uint32_t index_first, index_count;
  uint32_t child_first, child_count;
  uint32_t vertex_count, reserved; // kaynak mesh vertex sayisi (indeks siniri)
};
struct SceneBlobAsset {
  uint32_t path;     // string ofseti (string_offset'e gore)
  uint32_t path_len; // NUL haric
  uint32_t reserved[2];
};
// SAHNE AGACI BURADA YOKTUR (Faz E2): `.sahne`'deki ebeveyn/cocuk iliskisi
// DERLEME aninda duzlestirilir — asagidaki alanlarin hepsi DUNYA uzayindadir
// (scene_entity_world_matrix / _rotation / _scale). Runtime zincir yurumez,
// blob'da bir `parent` alani tasimaya da gerek yoktur; bu yuzden kayit boyu ve
// blob surumu Faz E2'de DEGISMEDI. Kok varlikta dunya = yerel (bit-tam), yani
// hiyerarsisiz sahnelerin blob baytlari da degismedi.
struct SceneBlobEntity {
  float world[16];   // T*Rz*Ry*Rx*S zinciri, Mat4 yerlesimi (sutun-major), DUNYA
  float pos[3];      uint32_t components; // dunya matrisinin cevirisi
  float quat[4];     // scene_entity_world_rotation
  float scale[3];    uint32_t name; // dunya olcegi / string ofseti
  int32_t draw, anim, light, body;  // tablo dizinleri, -1 = bilesen yok
};
// v5'te 24 -> 52 bayt. `asset` ISARETLI oldu: prosedurel ilkelden cizilen bir
// varlikta glTF kaynagi YOKTUR (asset = -1, primitive >= 0), ve runtime ilkeli
// kaynaga TERCIH eder (bkz. SceneRuntime::draw).
struct SceneBlobDraw {
  uint32_t entity;
  int32_t asset;     // -1 = kaynak yok (ilkelden cizilir)
  int32_t primitive; // content/primitives.hpp yuvasi, -1 = yok
  float tint[3];
  float metallic, roughness, reflectance; // renderer::PbrParams ile birebir
  float emissive[3];
  float emissive_strength;
};
// v16: malzeme dokusu yolu (SceneBlobAsset ile ayni sekil; ayri tablo cunku runtime kaynaklari glTF diye yukler).
struct SceneBlobTexture {
  uint32_t path;     // metin tablosu ofseti
  uint32_t path_len; // NUL haric
  uint32_t reserved[2];
};
// v16: varligin malzeme dokulari. tex: SceneBlobTexture indeksi, -1 = yok (kMatTex* sirasi: renk, normal, ORM, isima).
struct SceneBlobMaterial {
  uint32_t entity;
  int32_t tex[4];
  float normal_scale, occlusion;
  uint32_t reserved;
}; // 32 bayt
static_assert(sizeof(SceneBlobMaterial) == 32, "v16 malzeme kaydi 32 bayt (dosya formati)");
// v18 (E13): model bileseni OLMADAN cizilen yuzeylerin (arazi, voksel, su, modelsiz cokgen) rengi + PBR'i. SceneBlobDraw'in
// malzeme alanlariyla ayni anlam (tint yazar rengi, isima siddeti ayri). Eskiden bu varliklar oyunda TUR BASINA sabit
// malzemeyle ciziliyordu (arazi gri 0,7), editor ise varligin rengiyle: kart oyunda etkisizdi (Tuzaklar 8fe).
struct SceneBlobSurface {
  uint32_t entity;
  float tint[3];
  float metallic, roughness, reflectance;
  float emissive[3];
  float emissive_strength;
  uint32_t reserved; // 0 (12 x 4 = 48 bayt, 16 hizali)
}; // 48 bayt
static_assert(sizeof(SceneBlobSurface) == 48, "v18 yuzey kaydi 48 bayt (dosya formati)");
struct SceneBlobAnim {
  uint32_t entity, clip;
  float phase, speed;
  uint32_t mode;   // v11: kAnimPingPong / kAnimLoop / kAnimOnce (content/scene.hpp)
  uint32_t ctrl, ctrl_len;   // v13: animator yolu (metin tablosu; ctrl_len 0 = animator yok)
};
struct SceneBlobLight {
  uint32_t entity; float pos[3]; // dunya konumu (matris cevirisi)
  float color[3], intensity;
  // reserved[0]: SceneLightType (0 Nokta, 1 Yonlu), float olarak (blob boyutunu
  // BUYUTMEMEK icin -- yeni alan degil, var olan bosluk yeniden kullanildi).
  float radius, reserved[3];
};
// flags bit0 = TETIK (sensor). Alan eskiden `reserved0`di ve yazar onu HEP
// sifirliyordu (SceneBlobBody bo{}), yani v7 bloblari surum yukseltmeden
// dogru okunur: eski blobda tetik yok. light_type ile ayni desen.
constexpr uint32_t kSceneBlobBodySensor = 1u;
struct SceneBlobBody {
  uint32_t entity, shape, dynamic, flags;
  float half[3], radius;        // OLCEKLI (yazar olcegi uygulanmis; sim'e giden deger)
  float pos[3], reserved1;
  float quat[4];
  float scale[3], reserved2;    // yazar olcegi (cizim matrisi icin)
};
// --- v6: prosedurel / arkaplan bilesen kayitlari ----------------------------
// Hepsi 16'nin kati (dosya formati kurali: her tablo 16 hizali baslar ve kayit
// boyu hizayi bozmamali). Bos `reserved` alanlari bilincli: sonraki alanlar
// surum yukseltmeden buraya oturur.
// v9: ilk 48 bayt v6'yla AYNI yerlesim (hex dokumu karsilastirilabilir kalsin);
// v9 alanlari SONA eklendi. `flags` bitleri kSceneBlobParticle*; bilinmeyen bit
// acilista REDDEDILIR (bozuk dosya sessizce "carpisma acik" okunmasin).
constexpr uint32_t kSceneBlobParticleCollision = 1u; // zemin (y=0) carpismasi + sekme
constexpr uint32_t kSceneBlobParticleRibbon = 2u;    // serit / kuyruk izi (editor cizer; runtime CIZMEZ, sayar)
constexpr uint32_t kSceneBlobParticleKnownFlags = kSceneBlobParticleCollision | kSceneBlobParticleRibbon;
constexpr uint32_t kSceneBlobParticleMaxSub = 64;    // olum aninda alt parcacik tavani (editor 0..50 verir)
struct SceneBlobParticle {
  uint32_t entity;
  float spawn_rate, lifetime_min, lifetime_max;
  float size_start, size_end;
  float velocity[3], jitter[3];
  // --- v9 ---
  float color_start[3], gravity;      // dogus rengi; yercekimi ivmesi (y, m/s^2)
  float color_end[3], curl_strength;  // olum rengi; curl turbulans siddeti
  float curl_freq, drag, bounce;      // turbulans frekansi; Stokes surtunmesi; sekme katsayisi
  uint32_t flags;                     // kSceneBlobParticle*
  uint32_t billboard;                 // SceneEntity::particle_billboard_type (ParticleEmitterConfig::shape)
  uint32_t sub_on_death;              // olumde alt parcacik sayisi (<= kSceneBlobParticleMaxSub)
  uint32_t reserved0, reserved1;      // 0: kayit 16'nin kati + sonraki alanlarin yeri
}; // 112 bayt

struct SceneBlobTerrain {
  uint32_t entity;
  // width/height IZGARA hucre sayisidir (float olarak tasinir, SceneEntity ile
  // ayni sozlesme); dunya boyu = (N-1) * cell.
  float width, height, cell, amp, freq;
  int32_t octaves;
  uint32_t seed;
  uint32_t sculpt_offset; // v15: yontma farklari (float[en*boy], 16 hizali, blob basindan); 0 = yontma yok
  uint32_t reserved1, reserved2, reserved3;
}; // 48 bayt

struct SceneBlobWater {
  uint32_t entity;
  float steepness, amplitude, wavelength;
  float direction[2];
  float speed; // Gerstner faz hizi (#331'in kaydinda YOKTU: sessiz kayipti)
  float reserved;
}; // 32 bayt

struct SceneBlobWind {
  uint32_t entity;
  float direction[2];
  float strength, gustiness, gust_freq;
  uint32_t seed;
  float reserved;
}; // 32 bayt

// v12 cokgen: SceneEntity::poly_* (XZ noktalari yerel uzayda, y=0 tabani). n 3..32, h >= 0 (0 = yalniz ust yuz). 272 bayt (16 hizali).
// v14 (P2 duzenleme, 2026-11-22): eski `reserved` = delik nokta sayisi; ust yukseklik farki, delik noktalari, doku olcegi/acisi eklendi.
struct SceneBlobPoly {
  uint32_t entity;
  uint32_t n;
  float height;
  uint32_t hole_n;      // 0 ya da 3..16
  float pts[64];
  float dy[32];
  float hole[32];
  float uv_scale, uv_rot;
  uint8_t hole_cnt[4];  // delik basina nokta (0 = yok; toplam = hole_n)
  uint32_t reserved;
}; // 544 bayt

struct SceneBlobVoxel {
  uint32_t entity;
  uint32_t size_x, size_y, size_z;
  float cell;
  uint32_t reserved[3];
}; // 32 bayt

// 16 bayt degil 32: #331'in kaydi yalniz (radius, height, step_height) tasiyor
// ve `step_height` alanina SceneEntity::char_max_slope yaziyordu — hem yanlis
// isimli hem de char_mass'i dusuruyordu. Dort alan da kayitta.
struct SceneBlobCharacter {
  uint32_t entity;
  float radius, height, mass;
  float max_slope;
  uint32_t reserved[3];
}; // 32 bayt
// v7 — varliga atanmis Tulpar betigi (.tpr).
//
// Yol METIN TABLOSUNDA yasar, kayitta DEGIL: tablo zaten var, zaten ozete
// giriyor ve zaten sinir denetimli (SceneBlobAsset::path ile ayni kalip).
// 128 baytlik satir ici bir alan kaydi 144 bayta cikarir ve varlik basina
// ~110 bayt bos dolgu tasirdi.
//
// `enabled` yerine `flags`: 31 bit bos kaliyor, yani sonraki bir betik
// bayragi (otomatik baslat, kare atlama) SURUM YUKSELTMEDEN buraya oturur.
struct SceneBlobScript {
  uint32_t entity;
  uint32_t path;     // metin tablosu ofseti
  uint32_t path_len; // NUL haric
  uint32_t flags;    // bit0: etkin (SceneEntity::script_enabled)
}; // 16 bayt

// v8 — nesne ozelligi (SceneEntity::props'un derlenmis hali).
//
// Ad KAYDIN ICINDE, metin tablosunda DEGIL. Metin tablosu muhasebesi
// (scene_blob.cpp plan_of) intern()'e sayilan bayta guveniyor ve eksik
// sayilirsa KOMSU bolumun ustune yaziyor — ozet de table_ok da bunu
// yakalayamiyor (v7'de belgelendi). Oraya varlik basina 16 kalem daha eklemek o
// riski buyuturdu; 24 baytlik sabit alan kendi sinirini tasiyor ve
// scene_blob_open onu KAYIT BASINA dogruluyor (NUL, karakter kumesi, kuyruk).
//
// Kayitlar (varlik dizini, ad) ile SIRALI ve ayni (varlik, ad) iki kez YOK:
// kopru varlik basina araligi yuklemede TEK geciste kurar, sorgu aralik icinde
// tarar (<= kSceneMaxProps kayit). Siralama/tekillik scene_blob_open'da olculur.
//
// `nokta` DUNYA uzayindadir: blob duzlestirilmis bir sahne (SceneBlobEntity ile
// ayni sozlesme), yerel ofset blob'a girmez. Deger scene_prop_point_world ile
// derlenir; runtime'in ustune yazilMAMIS bir noktayi ayni sonuca cevirmesi icin
// SceneBlobView::point_world var (bit-tam ayni islem sirasi).
// Turun kullanmadigi v bilesenleri SIFIR (+0, bit bit) — acilista olculur.
struct SceneBlobProp {
  uint32_t entity;                // varlik dizini (< entity_count)
  uint32_t type;                  // ScenePropType (kSceneProp*: 1..4)
  float v[3];                     // sayi / tam / bayrak: v[0]; nokta: DUNYA konumu
  char name[kScenePropNameLen];   // [a-z0-9_]{1,23} + NUL, NUL'dan sonrasi SIFIR
  uint32_t reserved;              // 0: kayit 16'nin kati + sonraki bir bayragin yeri
}; // 48 bayt

static_assert(sizeof(SceneBlobHeader) % kSceneBlobAlign == 0, "baslik 16 hizali");
static_assert(sizeof(SceneBlobResident) == 32, "yerlesik kaydi 32 bayt (dosya formati)");
static_assert(sizeof(SceneBlobDagNode) == 80 && sizeof(SceneBlobDagMesh) == 48, "DAG kayit boyutlari sabit (dosya formati)");
static_assert(sizeof(SceneBlobGiProbe) == 80, "GI sonda kaydi 80 bayt (dosya formati)");
static_assert(sizeof(SceneBlobEntity) == 128 && sizeof(SceneBlobLight) == 48 && sizeof(SceneBlobBody) == 80 &&
                  sizeof(SceneBlobAsset) == 16 && sizeof(SceneBlobDraw) == 52 && sizeof(SceneBlobAnim) == 28,
              "blob kayit boyutlari sabit (dosya formati)");
static_assert(sizeof(SceneBlobParticle) == 112 && sizeof(SceneBlobParticle) % kSceneBlobAlign == 0 && sizeof(SceneBlobTerrain) == 48 && sizeof(SceneBlobWater) == 32 &&
                  sizeof(SceneBlobWind) == 32 && sizeof(SceneBlobVoxel) == 32 && sizeof(SceneBlobCharacter) == 32,
              "v6 kayit boyutlari sabit (dosya formati)");
static_assert(sizeof(SceneBlobScript) == 16, "v7 betik kaydi 16 bayt (dosya formati)");
static_assert(sizeof(SceneBlobProp) == 48 && sizeof(SceneBlobProp) % kSceneBlobAlign == 0, "v8 ozellik kaydi 48 bayt (dosya formati)");
static_assert(sizeof(SceneBlobCamera) == 16 && sizeof(SceneBlobAudio) == 32, "v10 kamera/ses kayitlari (dosya formati)");
// v14 cokgen kaydinin sekli (isaretciler kayda bakar).
inline PolyShape scene_blob_poly_shape(const SceneBlobPoly &po) {
  PolyShape s;
  s.xz = po.pts; s.n = po.n; s.h = po.height; s.dy = po.dy; s.hole = po.hole; s.hole_n = po.hole_n; s.uv_scale = po.uv_scale; s.uv_rot_deg = po.uv_rot;
  uint32_t r = 0;
  while (r < 4 && po.hole_cnt[r]) r++;
  s.hole_counts = po.hole_cnt; s.hole_rings = r;
  return s;
}
static_assert(sizeof(SceneBlobPoly) == 544 && sizeof(SceneBlobPoly) % kSceneBlobAlign == 0, "v14 cokgen kaydi 544 bayt (dosya formati)");

// Acilmis blob: isaretciler blob'un icine bakar (kopya yok). Blob bellegi
// gorunumden uzun yasamali ve 16 hizali olmali.
struct SceneBlobView {
  const SceneBlobHeader *h = nullptr;
  const SceneBlobAsset *assets = nullptr;
  const SceneBlobEntity *entities = nullptr;
  const SceneBlobDraw *draws = nullptr;
  const SceneBlobAnim *anims = nullptr;
  const SceneBlobLight *lights = nullptr;
  const SceneBlobBody *bodies = nullptr;
  // v6 tablolari. Sayilari h->*_count'ta; tablo bossa isaretci yine blob'un
  // icini gosterir (ofset gecerli, sayi 0) — cagiran sayiya bakmali.
  const SceneBlobParticle *particles = nullptr;
  const SceneBlobTerrain *terrains = nullptr;
  const SceneBlobVoxel *voxels = nullptr;
  const SceneBlobWater *waters = nullptr;
  const SceneBlobWind *winds = nullptr;
  const SceneBlobCharacter *characters = nullptr;
  const SceneBlobScript *scripts = nullptr; // v7
  const SceneBlobProp *props = nullptr;     // v8 ((varlik, ad) ile sirali; bossa nullptr)
  const SceneBlobCamera *cameras = nullptr; // v10 (bossa nullptr)
  const SceneBlobAudio *audios = nullptr;   // v10 (bossa nullptr)
  const SceneBlobPoly *polys = nullptr;     // v12 (bossa nullptr)
  const SceneBlobTexture *textures = nullptr;   // v16 (bossa nullptr)
  const SceneBlobMaterial *materials = nullptr; // v16 (bossa nullptr; varlik sirasiyla)
  const SceneBlobSurface *surfaces = nullptr;   // v18 (bossa nullptr; varlik sirasiyla)
  const SceneBlobResident *residents = nullptr;
  const uint8_t *nav = nullptr; // bake edilmis Detour verisi (SALT OKUNUR; nav_size bayt)
  const SceneBlobDagMesh *dag_meshes = nullptr;
  const SceneBlobDagNode *dag_nodes = nullptr;
  const uint32_t *dag_indices = nullptr;
  const uint32_t *dag_children = nullptr;
  const SceneBlobGiProbe *gi_probes = nullptr;
  const char *strings = nullptr;
  const char *str(uint32_t off) const { return strings + off; }
  const char *asset_path(uint32_t i) const { return str(assets[i].path); }
  const char *entity_name(uint32_t i) const { return str(entities[i].name); }
  // i BETIK TABLOSU indeksi, varlik indeksi DEGIL (tabloda geri isaretci yok,
  // v6 tablolariyla ayni sozlesme).
  const char *script_path(uint32_t i) const { return str(scripts[i].path); }
  const char *anim_ctrl(uint32_t i) const { return anims[i].ctrl_len ? str(anims[i].ctrl) : ""; }   // v13: "" = animator yok
  const char *audio_clip(uint32_t i) const { return str(audios[i].clip); } // i SES TABLOSU indeksi
  const char *texture_path(uint32_t i) const { return str(textures[i].path); } // v16
  // v16: varligin malzeme kaydi ya da nullptr (tablo varlik sirasiyla; kucuk, yukleme aninda taranir).
  const SceneBlobMaterial *material_of(uint32_t entity) const {
    for (uint32_t k = 0; materials && k < h->material_count; k++)
      if (materials[k].entity == entity) return &materials[k];
    return nullptr;
  }
  // v18: varligin yuzey kaydi ya da nullptr (material_of ile ayni tarama).
  const SceneBlobSurface *surface_of(uint32_t entity) const {
    for (uint32_t k = 0; surfaces && k < h->surface_count; k++)
      if (surfaces[k].entity == entity) return &surfaces[k];
    return nullptr;
  }
  // v15: i ARAZI TABLOSU indeksi; nullptr = yontma yok. scene_blob_open sinirini olctu.
  const float *terrain_sculpt(uint32_t i) const {
    return terrains[i].sculpt_offset ? reinterpret_cast<const float *>(reinterpret_cast<const uint8_t *>(h) + terrains[i].sculpt_offset) : nullptr;
  }
  uint64_t hash() const { return ((uint64_t)h->hash_hi << 32) | h->hash_lo; }
  SceneWorld world() const;
  Mat4 entity_matrix(uint32_t i) const;
  // Varliga gore YEREL ofset -> DUNYA: dunya konumu (pos) + dunya donusu (quat)
  // x yerel; olcek UYGULANMAZ. scene_prop_point_world ile AYNI islem sirasi ve
  // AYNI girdiler (pos = dunya matrisinin cevirisi, quat =
  // scene_entity_world_rotation), yani sonuc onunla BIT-TAM ayni: ustune
  // yazilmis nokta (derleyici cevirdi) ile ustune yazilmamis varsayilan (runtime
  // cevirir) ayni kurala uyar. Sinir disi i: out = local.
  void point_world(uint32_t i, const float local[3], float out[3]) const;
  uint32_t nav_size() const { return h->nav_size; }
  bool has_nav() const { return nav != nullptr && h->nav_size > 0; }
  bool has_dag() const { return dag_meshes != nullptr && h->dag_mesh_count > 0; }
  bool has_gi() const { return gi_probes != nullptr && h->gi_probe_count > 0; }
};

// Derleyicinin urettigi EK bolumler (yerlesik kume + navmesh). Hepsi istege
// bagli: nullptr ile derlenen blob gecerlidir (sayilar 0, nav yok).
struct SceneBlobExtras {
  const SceneBlobResident *residents = nullptr;
  uint32_t resident_count = 0;
  uint32_t resident_cpu = 0, resident_gpu = 0, peak_transient = 0, peak_bytes = 0, budget_flags = 0;
  const void *nav_data = nullptr;
  uint32_t nav_size = 0, nav_polys = 0, nav_verts = 0, nav_tris = 0;
  float nav_agent_radius = 0, nav_agent_height = 0, nav_cell_size = 0, nav_agent_climb = 0;
  // v3: kume DAG (content/cluster_dag.hpp -> cluster_dag_bake)
  const SceneBlobDagMesh *dag_meshes = nullptr;
  const SceneBlobDagNode *dag_nodes = nullptr;
  const uint32_t *dag_indices = nullptr;
  const uint32_t *dag_children = nullptr;
  uint32_t dag_mesh_count = 0, dag_node_count = 0, dag_index_count = 0, dag_child_count = 0;
  uint32_t dag_levels = 0, dag_device_class = 0;
  // v15: arazi yontmasi, VARLIK indeksine gore (nullptr = yok). Isaretci varligin arazisinin
  // en*boy float'ina bakmali — scene_compile bunu dosyadan olculmus boyutla doldurur.
  const float *terrain_sculpt[kSceneMaxEntities] = {};
  // v4: GI sonda izgarasi (content/gi.hpp -> scene_gi_bake)
  const SceneBlobGiProbe *gi_probes = nullptr;
  uint32_t gi_probe_count = 0, gi_flags = 0, gi_rays = 0, gi_bounces = 0, gi_valid = 0;
  uint32_t gi_dim[3] = {0, 0, 0};
  float gi_origin[3] = {0, 0, 0};
  float gi_spacing = 0;
};

// SceneDesc -> blob. Donus: gereken boyut (snprintf gibi; cap yetmezse yazmaz).
size_t scene_blob_compile(const SceneDesc &d, void *buf, size_t cap);
size_t scene_blob_compile_ex(const SceneDesc &d, const SceneBlobExtras *x, void *buf, size_t cap);
// Butunluk denetimi + gorunum. Hata: err (satirsiz), false. data 16 hizali olmali.
bool scene_blob_open(const void *data, size_t size, SceneBlobView *out, SceneError *err);
// Dosya: derle + yaz / oku (arena, 16 hizali) + ac.
// v18 (E13): varligin yuzey kaydi (SceneBlobSurface) olur mu: arazi / voksel / su bileseni ya da MODELSIZ cokgen.
// Editor ayni kuralla cizer (varligin rengi + PBR'i), oyun kayittan: ikisi ayrisamaz.
bool scene_blob_has_surface(const SceneEntity &e);
bool scene_blob_save(Arena &scratch, const SceneDesc &d, const char *path, SceneError *err);
bool scene_blob_save_ex(Arena &scratch, const SceneDesc &d, const SceneBlobExtras *x, const char *path, SceneError *err);
bool scene_blob_load(Arena &arena, const char *path, SceneBlobView *out, SceneError *err);
// ".sahne" -> ".sahneb" (uzanti yoksa ekler). Donus false: sigmadi.
bool scene_blob_path_for(const char *scene_path, char *out, size_t cap);
uint64_t scene_blob_fnv1a(const void *data, size_t n, uint64_t seed = 0xcbf29ce484222325ull);

// --- Parcacik: TEK cevirim yolu (v9, Geri bildirim #3) ------------------------
// Yazar verisi (SceneEntity) -> blob kaydi -> yayici ayari. Derleyici ilkini,
// SceneRuntime ikincisini cagirir; EDITOR ikisini art arda cagirir. Boylece
// editorun canli onizlemesi ile derlenmis oyunun parcacigi ayni koddan gelir --
// v8'e kadar editor alanlari kendisi kopyaliyordu, runtime ise yarisini
// bilmiyordu (renk/yercekimi/turbulans oyunda yoktu).
void scene_blob_particle_of(const SceneEntity &e, uint32_t entity, SceneBlobParticle *out);
// Yayilim bicimi (halka / perde / huni / kure / isin) hiz ve dagilimdan
// cikarilir (editorun 2026 sezgisi, aynen). Alt yayici BAGLANMAZ: cagiran
// sub_on_death > 0 ise sub_emitter + scene_particle_sub_emitter'in sonucunu
// verir (isaretci cagiranin omrunde yasamali; Particle onu tutar).
ParticleEmitterConfig scene_particle_emitter(const SceneBlobParticle &p, Vec3 spawn_pos);
ParticleEmitterConfig scene_particle_sub_emitter(const ParticleEmitterConfig &parent);

// H5 ruzgar: varliktan blob kaydi (derleyici VE editor ayni ceviriyi kullanir) ve kayitlardan sahne ruzgar kumesi.
// scene_wind_set_of: kume once SIFIRLANIR; kSceneWind bitli her varlik (gecersiz yon/siddet sayilmaz, tavani asan
// set->dropped'a). Donus: kumeye giren ruzgar sayisi.
void scene_blob_wind_of(const SceneEntity &e, uint32_t entity, SceneBlobWind *out);
uint32_t scene_wind_set_of(const SceneBlobView &v, WindSet *set);
uint32_t scene_wind_set_of(const SceneDesc &d, WindSet *set);

} // namespace tulpar::engine::content
