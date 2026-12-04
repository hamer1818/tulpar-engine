// L6 APP — editor_multiedit: coklu secimde alan duzenlemesini yaymak.
//
// URETILMIS TABLO: tools/scene_check.py bu tablonun SceneEntity'nin TUM
// alanlarini kapsadigini denetler; yeni alan eklenip tabloya girmezse derleme
// kirmizi olur. Tabloyu elle degil, kapinin istedigi alanlari ekleyerek guncelle.
#include "app/editor_multiedit.hpp"

#include <cstddef>
#include <cstring>

namespace tulpar::engine::app {

namespace {
struct Leaf {
  size_t off, size;
  const char *name;
};
using content::SceneEntity;
// offsetof(T, a.b) GCC/Clang/MSVC'de destekli (ic ice uye tanimlayicisi).
const Leaf kLeaves[] = {
    {offsetof(SceneEntity, pos.x), sizeof(float), "pos.x"},
    {offsetof(SceneEntity, pos.y), sizeof(float), "pos.y"},
    {offsetof(SceneEntity, pos.z), sizeof(float), "pos.z"},
    {offsetof(SceneEntity, rot_deg.x), sizeof(float), "rot_deg.x"},
    {offsetof(SceneEntity, rot_deg.y), sizeof(float), "rot_deg.y"},
    {offsetof(SceneEntity, rot_deg.z), sizeof(float), "rot_deg.z"},
    {offsetof(SceneEntity, scale.x), sizeof(float), "scale.x"},
    {offsetof(SceneEntity, scale.y), sizeof(float), "scale.y"},
    {offsetof(SceneEntity, scale.z), sizeof(float), "scale.z"},
    {offsetof(SceneEntity, asset), sizeof(int32_t), "asset"},
    {offsetof(SceneEntity, primitive), sizeof(int32_t), "primitive"},
    {offsetof(SceneEntity, tint.x), sizeof(float), "tint.x"},
    {offsetof(SceneEntity, tint.y), sizeof(float), "tint.y"},
    {offsetof(SceneEntity, tint.z), sizeof(float), "tint.z"},
    {offsetof(SceneEntity, metallic), sizeof(float), "metallic"},
    {offsetof(SceneEntity, roughness), sizeof(float), "roughness"},
    {offsetof(SceneEntity, reflectance), sizeof(float), "reflectance"},
    {offsetof(SceneEntity, emissive.x), sizeof(float), "emissive.x"},
    {offsetof(SceneEntity, emissive.y), sizeof(float), "emissive.y"},
    {offsetof(SceneEntity, emissive.z), sizeof(float), "emissive.z"},
    {offsetof(SceneEntity, emissive_strength), sizeof(float), "emissive_strength"},
    // H4: doku yuvalari sahne GENELI tabloya bakar (SceneDesc::textures), baska varliga yayilmasi guvenli.
    {offsetof(SceneEntity, mat_tex), sizeof(SceneEntity::mat_tex), "mat_tex"},
    {offsetof(SceneEntity, mat_normal_scale), sizeof(float), "mat_normal_scale"},
    {offsetof(SceneEntity, mat_occlusion), sizeof(float), "mat_occlusion"},
    {offsetof(SceneEntity, clip), sizeof(uint32_t), "clip"},
    {offsetof(SceneEntity, phase), sizeof(float), "phase"},
    {offsetof(SceneEntity, speed), sizeof(float), "speed"},
    {offsetof(SceneEntity, anim_mode), sizeof(uint8_t), "anim_mode"},   // A1b: calma kipi (ileri-geri/dongu/tek)
    {offsetof(SceneEntity, anim_ctrl), sizeof(SceneEntity::anim_ctrl), "anim_ctrl"},   // A8: animator dosyasi
    {offsetof(SceneEntity, light_color.x), sizeof(float), "light_color.x"},
    {offsetof(SceneEntity, light_color.y), sizeof(float), "light_color.y"},
    {offsetof(SceneEntity, light_color.z), sizeof(float), "light_color.z"},
    {offsetof(SceneEntity, light_intensity), sizeof(float), "light_intensity"},
    {offsetof(SceneEntity, light_radius), sizeof(float), "light_radius"},
    {offsetof(SceneEntity, light_type), sizeof(content::SceneLightType), "light_type"},
    {offsetof(SceneEntity, light_spot_inner), sizeof(float), "light_spot_inner"},
    {offsetof(SceneEntity, light_spot_outer), sizeof(float), "light_spot_outer"},
    {offsetof(SceneEntity, light_width), sizeof(float), "light_width"},
    {offsetof(SceneEntity, light_height), sizeof(float), "light_height"},
    {offsetof(SceneEntity, light_cast_shadow), sizeof(bool), "light_cast_shadow"},
    {offsetof(SceneEntity, light_godray), sizeof(bool), "light_godray"},
    {offsetof(SceneEntity, light_godray_intensity), sizeof(float), "light_godray_intensity"},
    {offsetof(SceneEntity, shape), sizeof(content::SceneShape), "shape"},
    {offsetof(SceneEntity, half.x), sizeof(float), "half.x"},
    {offsetof(SceneEntity, half.y), sizeof(float), "half.y"},
    {offsetof(SceneEntity, half.z), sizeof(float), "half.z"},
    {offsetof(SceneEntity, radius), sizeof(float), "radius"},
    {offsetof(SceneEntity, dynamic), sizeof(bool), "dynamic"},
    {offsetof(SceneEntity, body_sensor), sizeof(bool), "body_sensor"},
    {offsetof(SceneEntity, cam_fov), sizeof(float), "cam_fov"},
    {offsetof(SceneEntity, cam_near), sizeof(float), "cam_near"},
    {offsetof(SceneEntity, cam_far), sizeof(float), "cam_far"},
    {offsetof(SceneEntity, audio_clip), sizeof(SceneEntity::audio_clip), "audio_clip"},
    {offsetof(SceneEntity, audio_volume), sizeof(float), "audio_volume"},
    {offsetof(SceneEntity, audio_pitch), sizeof(float), "audio_pitch"},
    {offsetof(SceneEntity, audio_loop), sizeof(bool), "audio_loop"},
    {offsetof(SceneEntity, audio_spatial), sizeof(bool), "audio_spatial"},
    {offsetof(SceneEntity, script_file), sizeof(SceneEntity::script_file), "script_file"},
    {offsetof(SceneEntity, script_enabled), sizeof(bool), "script_enabled"},
    {offsetof(SceneEntity, char_radius), sizeof(float), "char_radius"},
    {offsetof(SceneEntity, char_height), sizeof(float), "char_height"},
    {offsetof(SceneEntity, char_mass), sizeof(float), "char_mass"},
    {offsetof(SceneEntity, char_max_slope), sizeof(float), "char_max_slope"},
    {offsetof(SceneEntity, particle_spawn_rate), sizeof(float), "particle_spawn_rate"},
    {offsetof(SceneEntity, particle_lifetime_min), sizeof(float), "particle_lifetime_min"},
    {offsetof(SceneEntity, particle_lifetime_max), sizeof(float), "particle_lifetime_max"},
    {offsetof(SceneEntity, particle_size_start), sizeof(float), "particle_size_start"},
    {offsetof(SceneEntity, particle_size_end), sizeof(float), "particle_size_end"},
    {offsetof(SceneEntity, particle_velocity.x), sizeof(float), "particle_velocity.x"},
    {offsetof(SceneEntity, particle_velocity.y), sizeof(float), "particle_velocity.y"},
    {offsetof(SceneEntity, particle_velocity.z), sizeof(float), "particle_velocity.z"},
    {offsetof(SceneEntity, particle_jitter.x), sizeof(float), "particle_jitter.x"},
    {offsetof(SceneEntity, particle_jitter.y), sizeof(float), "particle_jitter.y"},
    {offsetof(SceneEntity, particle_jitter.z), sizeof(float), "particle_jitter.z"},
    {offsetof(SceneEntity, particle_color_start.x), sizeof(float), "particle_color_start.x"},
    {offsetof(SceneEntity, particle_color_start.y), sizeof(float), "particle_color_start.y"},
    {offsetof(SceneEntity, particle_color_start.z), sizeof(float), "particle_color_start.z"},
    {offsetof(SceneEntity, particle_color_end.x), sizeof(float), "particle_color_end.x"},
    {offsetof(SceneEntity, particle_color_end.y), sizeof(float), "particle_color_end.y"},
    {offsetof(SceneEntity, particle_color_end.z), sizeof(float), "particle_color_end.z"},
    {offsetof(SceneEntity, particle_gravity), sizeof(float), "particle_gravity"},
    {offsetof(SceneEntity, particle_billboard_type), sizeof(uint32_t), "particle_billboard_type"},
    {offsetof(SceneEntity, particle_curl_strength), sizeof(float), "particle_curl_strength"},
    {offsetof(SceneEntity, particle_curl_freq), sizeof(float), "particle_curl_freq"},
    {offsetof(SceneEntity, particle_drag), sizeof(float), "particle_drag"},
    {offsetof(SceneEntity, particle_collision), sizeof(bool), "particle_collision"},
    {offsetof(SceneEntity, particle_bounce), sizeof(float), "particle_bounce"},
    {offsetof(SceneEntity, particle_sub_on_death), sizeof(uint32_t), "particle_sub_on_death"},
    {offsetof(SceneEntity, particle_ribbon), sizeof(bool), "particle_ribbon"},
    {offsetof(SceneEntity, ai_target.x), sizeof(float), "ai_target.x"},
    {offsetof(SceneEntity, ai_target.y), sizeof(float), "ai_target.y"},
    {offsetof(SceneEntity, ai_target.z), sizeof(float), "ai_target.z"},
    {offsetof(SceneEntity, ai_speed), sizeof(float), "ai_speed"},
    {offsetof(SceneEntity, ai_turn_speed), sizeof(float), "ai_turn_speed"},
    {offsetof(SceneEntity, joint_target), sizeof(int32_t), "joint_target"},
    {offsetof(SceneEntity, joint_axis.x), sizeof(float), "joint_axis.x"},
    {offsetof(SceneEntity, joint_axis.y), sizeof(float), "joint_axis.y"},
    {offsetof(SceneEntity, joint_axis.z), sizeof(float), "joint_axis.z"},
    {offsetof(SceneEntity, joint_limit_min), sizeof(float), "joint_limit_min"},
    {offsetof(SceneEntity, joint_limit_max), sizeof(float), "joint_limit_max"},
    {offsetof(SceneEntity, joint_motor_speed), sizeof(float), "joint_motor_speed"},
    {offsetof(SceneEntity, terrain_width), sizeof(float), "terrain_width"},
    {offsetof(SceneEntity, terrain_height), sizeof(float), "terrain_height"},
    {offsetof(SceneEntity, terrain_cell), sizeof(float), "terrain_cell"},
    {offsetof(SceneEntity, terrain_amp), sizeof(float), "terrain_amp"},
    {offsetof(SceneEntity, terrain_freq), sizeof(float), "terrain_freq"},
    {offsetof(SceneEntity, terrain_octaves), sizeof(int32_t), "terrain_octaves"},
    {offsetof(SceneEntity, terrain_seed), sizeof(uint32_t), "terrain_seed"},
    {offsetof(SceneEntity, ref_probe_radius), sizeof(float), "ref_probe_radius"},
    {offsetof(SceneEntity, ref_probe_intensity), sizeof(float), "ref_probe_intensity"},
    {offsetof(SceneEntity, skybox_asset), sizeof(SceneEntity::skybox_asset), "skybox_asset"},
    {offsetof(SceneEntity, reverb_decay), sizeof(float), "reverb_decay"},
    {offsetof(SceneEntity, reverb_room_size), sizeof(float), "reverb_room_size"},
    {offsetof(SceneEntity, health_max), sizeof(float), "health_max"},
    {offsetof(SceneEntity, health_current), sizeof(float), "health_current"},
    {offsetof(SceneEntity, ability_id), sizeof(uint32_t), "ability_id"},
    {offsetof(SceneEntity, ability_damage), sizeof(float), "ability_damage"},
    {offsetof(SceneEntity, ability_range), sizeof(float), "ability_range"},
    {offsetof(SceneEntity, ability_cooldown), sizeof(float), "ability_cooldown"},
    {offsetof(SceneEntity, wave_length), sizeof(float), "wave_length"},
    {offsetof(SceneEntity, wave_amplitude), sizeof(float), "wave_amplitude"},
    {offsetof(SceneEntity, wave_steepness), sizeof(float), "wave_steepness"},
    {offsetof(SceneEntity, wave_speed), sizeof(float), "wave_speed"},
    {offsetof(SceneEntity, wave_direction.x), sizeof(float), "wave_direction.x"},
    {offsetof(SceneEntity, wave_direction.y), sizeof(float), "wave_direction.y"},
    {offsetof(SceneEntity, wind_direction.x), sizeof(float), "wind_direction.x"},
    {offsetof(SceneEntity, wind_direction.y), sizeof(float), "wind_direction.y"},
    {offsetof(SceneEntity, wind_strength), sizeof(float), "wind_strength"},
    {offsetof(SceneEntity, wind_gustiness), sizeof(float), "wind_gustiness"},
    {offsetof(SceneEntity, wind_gust_freq), sizeof(float), "wind_gust_freq"},
    {offsetof(SceneEntity, wind_seed), sizeof(uint32_t), "wind_seed"},
    {offsetof(SceneEntity, voxel_size_x), sizeof(uint32_t), "voxel_size_x"},
    {offsetof(SceneEntity, voxel_size_y), sizeof(uint32_t), "voxel_size_y"},
    {offsetof(SceneEntity, voxel_size_z), sizeof(uint32_t), "voxel_size_z"},
    {offsetof(SceneEntity, voxel_cell), sizeof(float), "voxel_cell"},
    {offsetof(SceneEntity, poly_n), sizeof(uint32_t), "poly_n"},
    {offsetof(SceneEntity, poly_h), sizeof(float), "poly_h"},
    {offsetof(SceneEntity, poly_pts), sizeof(SceneEntity::poly_pts), "poly_pts"},
    {offsetof(SceneEntity, poly_dy), sizeof(SceneEntity::poly_dy), "poly_dy"},
    {offsetof(SceneEntity, poly_hole_n), sizeof(uint32_t), "poly_hole_n"},
    {offsetof(SceneEntity, poly_hole), sizeof(SceneEntity::poly_hole), "poly_hole"},
    {offsetof(SceneEntity, poly_hole_cnt), sizeof(SceneEntity::poly_hole_cnt), "poly_hole_cnt"},
    {offsetof(SceneEntity, poly_uv_scale), sizeof(float), "poly_uv_scale"},
    {offsetof(SceneEntity, poly_uv_rot), sizeof(float), "poly_uv_rot"},
};
} // namespace

uint32_t multiedit_leaf_count() { return (uint32_t)(sizeof kLeaves / sizeof kLeaves[0]); }

namespace {
// Ozellik listesi: ADA GORE birlestirme (bkz. baslik). Yaprak tablosuna
// konamaz — props[k] baska varlikta baska ada karsilik gelir; bayt bayt
// kopyalamak hedefin kendi ozelliklerini silip ana secilininkini yazardi.
// tools/scene_check.py `props`/`prop_count` muafiyetini YALNIZ bu dosyanin
// KODUNDA (yorum sayilmaz) scene_prop_set ve scene_prop_remove cagrilari
// varsa verir; --oz-sinama bunun iki yonunu de sinar.
bool merge_props(const SceneEntity &before, const SceneEntity &after, SceneEntity *t, MultieditStats *st) {
  bool diff = before.prop_count != after.prop_count;
  for (uint32_t k = 0; !diff && k < after.prop_count && k < content::kSceneMaxProps; k++)
    diff = !content::scene_prop_equal(before.props[k], after.props[k]);
  if (!diff) return false;
  if (std::strcmp(t->script_file, after.script_file) != 0) {
    if (st) st->props_script_skipped++;
    return false;
  }
  bool changed = false;
  // 1. Kaldirilanlar: before'da var, after'da yok.
  for (uint32_t k = 0; k < before.prop_count && k < content::kSceneMaxProps; k++) {
    const char *name = before.props[k].name;
    if (content::scene_prop_find(after, name)) continue;
    if (content::scene_prop_remove(*t, name)) {
      changed = true;
      if (st) st->props_applied++;
    }
  }
  // 2. Eklenen / degisenler: after'da var, before'da yok ya da farkli.
  for (uint32_t k = 0; k < after.prop_count && k < content::kSceneMaxProps; k++) {
    const content::SceneProp &p = after.props[k];
    const content::SceneProp *was = content::scene_prop_find(before, p.name);
    if (was && content::scene_prop_equal(*was, p)) continue; // ana secilide degismedi
    const content::SceneProp *has = content::scene_prop_find(*t, p.name);
    if (has && content::scene_prop_equal(*has, p)) continue; // hedefte zaten ayni
    if (!content::scene_prop_set(*t, p.name, p.type, p.v)) {
      if (st) st->props_overflow++; // hedef dolu: sessiz dusurme yok, sayilir
      continue;
    }
    changed = true;
    if (st) st->props_applied++;
  }
  return changed;
}
} // namespace

bool multiedit_apply(const SceneEntity &before, const SceneEntity &after, SceneEntity *target, MultieditStats *stats) {
  const auto *b = reinterpret_cast<const unsigned char *>(&before);
  const auto *a = reinterpret_cast<const unsigned char *>(&after);
  auto *t = reinterpret_cast<unsigned char *>(target);
  bool changed = false;
  for (const Leaf &l : kLeaves) {
    if (std::memcmp(b + l.off, a + l.off, l.size) == 0) continue; // birincilde degismedi
    if (std::memcmp(t + l.off, a + l.off, l.size) == 0) continue; // hedefte zaten ayni
    std::memcpy(t + l.off, a + l.off, l.size);
    changed = true;
  }
  // Bit alanlari: EKLENEN ve KALDIRILAN bitler ayri uygulanir. Butun kelimeyi
  // kopyalamak hedefin KENDI bilesenlerini silerdi (Model'e Isik eklemek,
  // secimdeki Govdeli nesnenin Govdesini kaldirmamali).
  const uint32_t add_c = after.components & ~before.components, del_c = before.components & ~after.components;
  const uint32_t c = (target->components | add_c) & ~del_c;
  if (c != target->components) { target->components = c; changed = true; }
  const uint32_t add_f = after.flags & ~before.flags, del_f = before.flags & ~after.flags;
  const uint32_t f = (target->flags | add_f) & ~del_f;
  if (f != target->flags) { target->flags = f; changed = true; }
  // Ozellikler EN SONDA: betik yolu (bir yaprak) bu duzenlemede degistiyse
  // hedef artik yeni betigi tasiyor ve karsilastirma onunla yapilir.
  if (merge_props(before, after, target, stats)) changed = true;
  return changed;
}

} // namespace tulpar::engine::app
