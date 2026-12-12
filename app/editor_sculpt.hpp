// Arazi yontmasinin SURUM havuzu (E12, 2026-12-04). Eskiden firca darbeleri ve damgalar varligin yontma yuvasini
// YERINDE degistiriyordu: gecmise yalniz ilk darbenin actigi yuva giriyordu, sonraki darbeler geri alinamiyordu.
// Simdi her darbe (fare basili kaldigi surece) ve her damga yeni bir SURUM acar: kaynak yuvanin kopyasi, varliga
// gecmis uzerinden baglanir. Geri al eski yuvaya doner; yinele, grup ve kaydet mevcut gecmis makinesiyle calisir.
// Bir yuva acildigi darbe bittikten sonra DEGISMEZ (gecmisteki her kayit kendi anini gosterir).
//
// Bellek: yuvalar arenadan (oturum boyu bosaltilmaz). Ne sahnede ne gecmiste (geri al + yinele) anilan yuva OLUdur ve
// tamponu yeterliyse yeniden kullanilir. Yer yoksa cagiran gecmisin en eskisini kirpar ve yeniden dener (GORUNUR).
#pragma once
#include <cstdint>

#include "content/scene.hpp"
#include "core/memory/arena.hpp"

namespace tulpar::engine::app {

struct TerrainSculptLayer {
  float *deltas = nullptr;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t version = 0;
};

struct SculptPool {
  // `.yontma` kayit siniri ile ayni: bellekteki yuva indeksi de bir sahne metnine (on yapim, pano) yazilabilir.
  static constexpr uint32_t kMax = content::kSceneMaxTerrainSculpts;
  TerrainSculptLayer layers[kMax] = {};
  uint32_t cap[kMax] = {}; // tamponun float kapasitesi (yeniden kullanimda izgara boyu degisebilir)
  uint32_t n = 0;
  uint32_t reused = 0;     // olu yuvanin yeniden kullanimi (birikimli, oturum)
  uint32_t allocated = 0;  // arenadan yeni tampon (birikimli, oturum)
  void reset() {
    for (uint32_t i = 0; i < kMax; i++) { layers[i] = TerrainSculptLayer{}; cap[i] = 0; }
    n = reused = allocated = 0;
  }
};

// Yuva sahnede ya da gecmiste (geri al VE yinele kayitlari) bir arazinin yontmasi olarak aniliyor mu.
bool sculpt_slot_live(const content::SceneDesc &d, const content::SceneHistory &h, int32_t slot);
// Yeni surum: `src` yuvasinin (src < 0 ya da gecersiz: sifir) w x h kopyasi olan YENI bir yuva. Yer sirasi: havuz bos
// yuvasi + arena; yoksa kapasitesi yeten OLU yuva (sahne ve gecmis disinda). Hicbiri yoksa -1 — cagiran gecmisi kirpip
// (SceneHistory::drop_oldest) yeniden dener.
int32_t sculpt_new_version(SculptPool &p, Arena &arena, const content::SceneDesc &d, const content::SceneHistory &h, int32_t src,
                           uint32_t w, uint32_t hgt);

} // namespace tulpar::engine::app
