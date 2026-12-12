// L4 SIMULATION — Fizik: Jolt (vendored) uzerine ince sarmalayici. Jolt
// tipleri disari SIZMAZ (plan A5: soyutlama degil, sinir). Sabit adim,
// belirlenimli (JPH_CROSS_PLATFORM_DETERMINISTIC, FMA kapali). Butun
// kapasiteler init'te (govde, cift, temas, gecici bellek); Jolt'un ayirmalari
// sayilir (custom allocator kancasi) — adim icinde 0 iddiasi test edilir.
#pragma once
#include <cstdint>

#include "core/jobs/job_system.hpp"
#include "core/math/vec.hpp"
#include "core/memory/arena.hpp"

namespace tulpar::engine::sim {

struct PhysicsConfig {
  uint32_t max_bodies = 1024;
  uint32_t max_body_pairs = 1024;
  uint32_t max_contacts = 1024;
  // Bir karede tutulacak TEMAS OLAYI sayisi. Halka dolarsa olaylar DUSER ve
  // `contact_overflow()` artar — sessizce kirpilmaz; kirpilma gorunur olmazsa
  // oyun "carpma gelmedi" sanip yanlis mantik kurar.
  uint32_t max_contact_events = 256;
  // Bir karede tutulacak TETIK (sensor) giris/cikis olayi. Ayni sozlesme:
  // dolarsa duser ve `sensor_overflow()` sayar.
  uint32_t max_sensor_events = 128;
  uint32_t temp_bytes = 8u << 20; // Jolt gecici ayirici (adim ici yigin)
  uint32_t threads = 0;           // Jolt thread havuzu icin (jobs == nullptr ise): 0 = donanim-1
  JobSystem *jobs = nullptr;      // verilirse Jolt job'lari BIZIM fiber job sisteminde kosar
  uint32_t max_jolt_jobs = 1024;  // Jolt Job havuzu (jobs != nullptr)
  Vec3 gravity = {0, -9.81f, 0};
  uint32_t max_characters = 8; // kinematik karakter slotu (bkz. CharacterConfig)
};

struct BodyId {
  uint32_t v = 0xFFFFFFFFu;
  bool valid() const { return v != 0xFFFFFFFFu; }
};

// Isin testi sonucu. distance: origin'den carpma noktasina (dir normalize
// edilir). Ses okluzyonu bunu kullanir: dinleyici -> kaynak isini bir govdeye
// carparsa arada engel var demektir (bkz. audio/spatial.hpp katman notu).
struct RayHit {
  BodyId body{};
  float distance = 0;
  Vec3 point{};
  Vec3 normal{};
};

// TEMAS OLAYI. Oyun tarafinin en cok istedigi sey "neye carptim": kopru
// bugune kadar bunu yalnizca SORGUYLA (isin/ortusme) verebiliyordu, cunku
// bugunku FFI callback tasimyor. Cozum callback degil KUYRUK: fizik adiminda
// olusan temaslar sabit boy bir halkaya yazilir, oyun kareyi cizerken okur.
//
// `speed`: temas noktasindaki GORELI hizin normal boyu (m/s). "Sert carpma mi"
// sorusunun cevabi bu; Jolt manifoldu itkiyi vermiyor, ama goreli hiz cozumden
// ONCE dogru buyuklugu tasiyor ve belirlenimli.
struct ContactEvent {
  BodyId a{}, b{};
  Vec3 point{};  // dunya uzayinda temas noktasi
  Vec3 normal{}; // a'dan b'ye bakan yuzey normali
  float speed = 0;
};

// TETIK OLAYI. Bir govde bir sensorun (tetik hacmi) ICINE girdi ya da CIKTI.
// Carpisma degil: sensor carpisma TEPKISI uretmez, icinden gecilir.
// `step` olayin oldugu fizik adiminin sirasi: Jolt geri cagrimlari is
// parcaciklarindan BELIRSIZ sirada gelir, tuketici (step, sensor, other)
// ile siralayip belirlenimli sira elde eder — ayni adimda bir cift hem girip
// hem cikamaz, adimlar arasi sira ise kronolojik kalir.
struct SensorEvent {
  BodyId sensor{}, other{};
  uint32_t step = 0;
  bool enter = false;
};

// --- Karakter denetleyicisi tipleri (PR #322'den) -------------------------
// Jolt'un `CharacterVirtual`i (third_party/jolt, MIT) — kutuphane zaten
// vendored'di ama baglanmamisti. "Sanal": karakter rijit govde DEGIL, carpisma
// cozumu sweep + kaydir. Rijit govdeli karakter rampalarda kayar, basamaklara
// takilir ve kuvvetle itilince kontrolu kaybeder.
struct CharacterId {
  uint32_t v = 0xFFFFFFFFu;
  bool valid() const { return v != 0xFFFFFFFFu; }
};

enum class GroundState : uint8_t {
  OnGround,      // zeminde, serbest hareket
  OnSteepGround, // cok dik yamac: tirmanamaz, kaymasi beklenir
  NotSupported,  // bir seye degiyor ama tasinmiyor -> dusmeli
  InAir,         // havada
};

struct CharacterConfig {
  float radius = 0.3f;
  // TOPLAM boy: ayak tabanindan tepeye. Kapsul yarim-silindiri buradan
  // cikarilir, bu yuzden `height` > 2*radius OLMALIDIR; degilse
  // add_character gecersiz kimlik doner (Jolt'un assert'ine dusmek yerine).
  float height = 1.8f;
  float max_slope_deg = 50.0f;
  float mass = 70.0f;
  // Cikilabilecek basamak yuksekligi (ExtendedUpdate'in merdiven yurumesi).
  float step_up = 0.4f;
  float jump_speed = 4.0f;
  Vec3 position = {0, 0, 0};
};

struct PhysicsStats {
  uint32_t bodies = 0;
  uint64_t allocs_total = 0;    // Jolt allocator kancasindan
  uint64_t allocs_last_step = 0;
  uint64_t frees_total = 0;
};

class Physics {
public:
  bool init(Arena &arena, const PhysicsConfig &cfg);
  void shutdown();
  bool ok() const { return impl_ != nullptr; }

  BodyId add_box(Vec3 half_extent, Vec3 pos, Quat rot, bool dynamic);
  BodyId add_sphere(float radius, Vec3 pos, bool dynamic);
  // STATIK dışbükey parçalar (P2 çokgen): her parça part_n[k] noktalık bir dışbükey gövde (noktalar art arda `pts`'te,
  // DÜNYA uzayında; gövde orijinde, birim dönüşle kurulur). Tek parça ConvexHull, çok parça StaticCompound tek gövde.
  // Yalnız yükleme anında (Jolt şekil kurulumu ayırır); bozuk parça (düzlemsel/<4 nokta) varsa geçersiz id döner.
  BodyId add_static_convex_parts(const Vec3 *pts, const uint32_t *part_n, uint32_t parts);
  // KINEMATIK govde (Geri bildirim #11): hareket ettirilir, dinamik govdeleri
  // ITER ve onlarla carpisir, ama kuvvet/yercekimi/carpma onu etkilemez (sonsuz
  // kutle). Hareketli katmanda (MOVING). Hareket move_kinematic ile (hiz
  // turetilir: itme dogru), ya da set_linear_velocity ile sabit hiz.
  BodyId add_kinematic_box(Vec3 half_extent, Vec3 pos, Quat rot);
  BodyId add_kinematic_sphere(float radius, Vec3 pos);
  bool is_kinematic(BodyId id) const; // sensor DEGIL (sensor de Jolt'ta kinematik)
  // Isinla, YERINDE: govde silinip yeniden KURULMAZ (kimlik, sekil ayni; ayirma
  // yok). Sabit ve kinematik govde icin; kinematikte hiz sifirlanir. Dinamik ve
  // sensor govdede false (dinamik: cagiran yeniden kurar; sensor: move_sensor).
  bool set_transform(BodyId id, Vec3 pos, Quat rot);
  // Kinematik: bir SONRAKI step(dt)'nin sonunda (pos, rot)'ta olacak hizi verir
  // (Jolt MoveKinematic). Hiz adimdan sonra KALIR: duracaksa cagiran sifirlar.
  bool move_kinematic(BodyId id, Vec3 pos, Quat rot, float dt);
  // TETIK (sensor) hacmi: carpisma tepkisi YOK, icine giren/cikan hareketli
  // govdeler sensor_event olarak gelir. KINEMATIK ve hep UYANIK kurulur,
  // statik degil: Jolt'ta statik sensor yalniz AKTIF govdeleri gorur ve icinde
  // UYUYAN bir govde icin "cikti" uretir (Body::SetIsSensor notu) — oyuncu
  // durunca "bolgeden cikti" demek olurdu. OLCULDU (2026-09-23, kapi
  // physics_sensor_reports_enter_exit_without_response, sensoru gecici olarak
  // Static yapip): zemine inip uyuyan top icin "yatak: cikis 1" — sahte cikis.
  // Kinematik + uyanik ile 0. Kendi nesne katmaninda: statik
  // govdeleri ve baska sensorleri gormez (zemin "bolgeye girdi" demez).
  // Isin testi sensorleri ATLAR (gorunmez bir hacim gorus hattini kesmez);
  // karakterlere ise CARPAR (ic govde) — dinamik kure oyuncuya carpan
  // gorus hatti mantigi karakter oyuncuda da ayni calissin.
  BodyId add_sensor_box(Vec3 half_extent, Vec3 pos, Quat rot);
  BodyId add_sensor_sphere(float radius, Vec3 pos);
  bool is_sensor(BodyId id) const;
  // Govdenin Jolt INDEKSI: kimligin yuva kismi, sira numarasi olmadan; her
  // zaman < max_bodies(). Silinen govdenin indeksi YENI bir govdeye gecebilir
  // (sira numarasi farkli olur), yani indeks tek basina kimlik DEGIL: indeksle
  // tutulan bir tablo tam kimligi (BodyId::v) de saklayip karsilastirmali.
  // Kopru carpisma/tetik olayindaki govdeden varligini bununla O(1) buluyor.
  // Gecersiz kimlik ya da kurulmamis fizik: 0xFFFFFFFF.
  uint32_t body_index(BodyId id) const;
  uint32_t max_bodies() const; // init'teki PhysicsConfig::max_bodies (0: kurulmamis)
  // Sensoru TASI (isinla). Govdeyi silip yeniden kurmak DEGIL: o yol icerde
  // DURAN her govde icin sahte bir "girdi" uretir (yeni sensor onu yeni gelmis
  // gorur — olculdu, kapi physics_sensor_move_keeps_contacts). Tasima temaslari
  // korur; yalniz gercekten sinirdan gecenler olay uretir. Sensor degilse false.
  bool move_sensor(BodyId id, Vec3 pos, Quat rot);
  void remove(BodyId id);

  // --- Carpisma gruplari (Geri bildirim #25) -----------------------------
  // Oyunun "kim kime carpar" tablosu: govde bir GRUBA (0..kCollisionGroups-1)
  // girer, iki grubun govdeleri tabloda kapali ciftse HIC temas kurmaz (genis
  // fazda elenir: tepki yok, temas/tetik olayi yok). Ornek: bir takimin
  // mermisi kendi birliklerinin icinden gecer, dusmana ve zemine carpar.
  // Grup 0 VARSAYILAN (hicbir sey atanmamis govde; sahne govdeleri, zemin);
  // tablo baslangicta HEPSI ACIK, yani grup atamayan oyun eskisiyle ayni.
  // (0, 0) cifti KAPATILAMAZ: iki grupsuz govdede Jolt suzgeci hic sormaz.
  // Jolt GroupFilter uzerinden: suzgec saf bir tablo okumasi (belirlenimli,
  // ayirmasiz). Isin testi gruplari GORMEZ (secme her govdeyi bulur).
  // Gecersiz kimlik / sinir disi grup: false. Gruplar adim ARASINDA degisir;
  // yeni kurallar bir sonraki step()'te gecerli.
  static constexpr uint32_t kCollisionGroups = 16;
  // DONME KILIDI (Geri bildirim #26): dinamik govde oteleme serbest, donme
  // YOK (Jolt EAllowedDOFs, kutle ozellikleri yeniden kurulur). Kilitlenince
  // govde dik konuma doner ve acisal hizi sifirlanir. Ornek: ustune govdesiz
  // kafa/kalkan modeli tasiyan birlik — govde devrilirse parcalar onunla
  // donmez ve ICINE gecer. Dinamik olmayan / gecersiz govde: false.
  bool lock_rotation(BodyId id, bool lock);
  // Govdeyi fizik dunyasindan CIKAR / geri koy (Jolt RemoveBody/AddBody):
  // kimlik ve sekil korunur, cikmis govde carpismaz, isin testine girmez,
  // tetik/temas uretmez. Sahne varligini gizlemek (yikilan kale) icin.
  bool set_body_enabled(BodyId id, bool enabled);
  bool body_enabled(BodyId id) const;
  bool rotation_locked(BodyId id) const;
  bool set_collision_group(BodyId id, uint32_t group);
  uint32_t collision_group(BodyId id) const; // gecersizde 0
  bool set_groups_collide(uint32_t a, uint32_t b, bool collide);
  bool groups_collide(uint32_t a, uint32_t b) const;

  void step(float dt, int collision_steps = 1);
  // DUNYAYI SIFIRDAN KUR (A6, 2026-10-18): Jolt PhysicsSystem yikilip ayni
  // yapilandirmayla yeniden kurulur; govde indeksleri ve SIRA NUMARALARI, temas
  // onbellegi, temas/tetik halkalari "hic govde eklenmemis" haline doner. Neden:
  // ayni govdeler ayni sirayla eklenince bile Jolt kimligi (indeks + sira no)
  // GECMISE bagli (bos yuva listesinin sirasi, yuva basina sira no) ve kopru
  // carpisma/tetik olaylarini bu kimlige gore SIRALIYOR — bolum N'in sonucu
  // onceki bolumlerde kac govde kuruldugu/silindigine bagli cikiyordu.
  // Kosul: dunyada HIC govde ve karakter yok (yoksa false, hicbir sey degismez).
  // Carpisma grubu tablosu ve yercekimi KORUNUR (oyunun ayari, govde degil).
  // Ayirma: Jolt'un kendi ayiricisi (kare DISINDA cagrilmali); arena'ya dokunmaz.
  bool reset_world();

  // Isin testi (Jolt NarrowPhaseQuery). Govdeler eklendikten SONRA en az bir
  // step() gerekir (genis faz agaci orada guncellenir), yoksa yeni govde
  // bulunmayabilir. Adimlamayi/durumu DEGISTIRMEZ: salt okunur sorgu, altin
  // ozet etkilenmez. dir sifir uzunlukluysa ya da max_distance <= 0 ise false.
  // `ignore`: bu govde YOK sayilir (Jolt IgnoreSingleBodyFilter). Kendi
  // govdesinin icinden baslayan isin (zemin denetimi, gorus hatti) icin;
  // kopru skip_id'yi her turde bununla atliyor (eski yaklasik yol ve neden
  // kaldirildigi: bridge/engine_api.cpp teng_raycast).
  bool raycast(Vec3 origin, Vec3 dir, float max_distance, RayHit *hit = nullptr, BodyId ignore = BodyId{}) const;
  // F2 SUPURME (Jolt CastShape): sekil `origin`den (merkez) `dir` yonunde `max_distance` boyunca kaydirilir, ILK dokunus
  // doner. Isin "nokta kacti mi" der, supurme "bu kalinliktaki sey gecer mi": dar aralikta isin gecer, kure takilir;
  // kilic savurma, mermi kalinligi, kameranin duvara girmemesi. RayHit: distance = merkezin dokunana kadar aldigi yol
  // (baslangicta zaten degiyorsa 0), point = dokunma noktasi (carpilan yuzeyde), normal = carpilan yuzeyin sekle
  // bakan normali. Sensorler ve `ignore` yok sayilir; raycast gibi en az bir step() sonrasi gecerli, salt okunur.
  // Sekil yiginda kurulur (Jolt'a ayirma yok — stats().allocs_total degismez). Gecersiz boyut/yon/mesafe: false.
  bool sphere_cast(Vec3 origin, Vec3 dir, float radius, float max_distance, RayHit *hit = nullptr, BodyId ignore = BodyId{}) const;
  bool box_cast(Vec3 origin, Vec3 dir, Vec3 half_extent, Quat rot, float max_distance, RayHit *hit = nullptr,
                BodyId ignore = BodyId{}) const;

  // --- Karakter ------------------------------------------------------
  // Gecersiz yapilandirmada (height <= 2*radius, radius <= 0, havuz dolu)
  // GECERSIZ kimlik doner -- sessizce bozuk bir karakter YARATMAZ.
  CharacterId add_character(const CharacterConfig &cfg);
  void remove_character(CharacterId id);

  // Kare basina girdi; step() icinde uygulanir.
  // `desired_horizontal_velocity`in YUKARI bileseni YOK SAYILIR: dikey hiz
  // yercekimi ve ziplamaya aittir, girdiye degil (aksi halde oyuncu
  // havada surekli yukari "yuruyebilirdi").
  // `jump` KENAR-TETIKLI: uygulandigi kare tuketilir, basili tutmak
  // zincirleme ziplama yapmaz.
  void set_character_input(CharacterId id, Vec3 desired_horizontal_velocity, bool jump);

  // Ic govde (tetik ve isin testi icin karakterin dunyadaki izi). Karakter
  // basina BIR govde daha: stats().bodies bunu da sayar.
  BodyId character_body(CharacterId id) const;
  // Isinla: konum + ic govde, hiz SIFIR.
  void set_character_position(CharacterId id, Vec3 pos);
  void set_character_jump_speed(CharacterId id, float speed);

  Vec3 character_position(CharacterId id) const;
  Vec3 character_velocity(CharacterId id) const;
  GroundState character_ground_state(CharacterId id) const;
  bool character_grounded(CharacterId id) const;
  // Karakterin bastigi zeminin normali (havadayken yukari yonu).
  Vec3 character_ground_normal(CharacterId id) const;

  Vec3 position(BodyId id) const;
  Quat rotation(BodyId id) const;
  Vec3 linear_velocity(BodyId id) const;
  void set_linear_velocity(BodyId id, Vec3 v);
  bool is_active(BodyId id) const;

  // --- Temas olaylari ---------------------------------------------------
  // `step()` sirasinda DOLDURULUR (Jolt geri cagrimlari is parcaciklarindan
  // gelir; halkaya yazma atomik). Kendiliginden TEMIZLENMEZ: cagiran her kare
  // `clear_contacts()` cagirir, boylece bir karede birden fazla adim atilsa da
  // olaylar birikir ve hicbiri kaybolmaz.
  uint32_t contact_count() const;
  ContactEvent contact(uint32_t i) const;
  uint32_t contact_overflow() const; // halkaya sigmayip DUSEN olay sayisi
  void clear_contacts(); // tetik olaylarini da temizler (ayni kare sozlesmesi)

  // --- Tetik olaylari ---------------------------------------------------
  // Temas halkasiyla ayni yasam dongusu: step() doldurur, clear_contacts()
  // bosaltir. Sensor ile hareketli govde temaslari TEMAS halkasina GIRMEZ
  // (bir bolgeden gecmek carpmak degil).
  uint32_t sensor_event_count() const;
  SensorEvent sensor_event(uint32_t i) const;
  uint32_t sensor_overflow() const;

  // Belirlenimlilik olcusu: tum govdelerin konum/donus bitleri (FNV-1a).
  uint64_t state_hash() const;

  // --- Durum kaydi (editor geri sarimi; ileride rollback) ----------------
  // Dunyanin TAM fizik durumu (Jolt SaveState: govde konum/donus/hiz, uyku,
  // temas onbellegi, kisitlar + karakterler ve girdileri) `buf`a yazilir.
  // Donus: yazilan bayt; sigmazsa 0 (bir sey yazilmis sayilmaz). Ayirma yok:
  // yazici cagiranin tamponuna yazar. Geri yukleme ancak AYNI govde/karakter
  // kumesine yapilir (arada govde eklenip silindiyse false, hicbir sey
  // degismez sayilmaz — Jolt yarim yuklemis olabilir: cagiran durumu gecersiz
  // sayar). Sonraki step()'ler kaydin alindigi andan sonrakilerle BIT ESIT
  // (temas onbellegi kayitta; kapi physics_save_restore_replays_bit_exact).
  // Temas/tetik halkalari kayda GIRMEZ: geri yuklemede bosaltilir.
  uint32_t save_state(uint8_t *buf, uint32_t cap) const;
  bool restore_state(const uint8_t *buf, uint32_t size);
  PhysicsStats stats() const;

  struct Impl; // .cpp'de; Jolt tipleri orada kalir
private:
  Impl *impl_ = nullptr;
};

} // namespace tulpar::engine::sim
