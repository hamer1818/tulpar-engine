// Faz 2: Jolt sarmalayicisi — dusen kutular, belirlenimlilik (ayni surec iki
// kosum + ALTIN ozet: platformlar arasi bit esitligi iddiasi CI'da
// Linux x86_64 <-> macOS arm64 ile sinanir), adim icinde ayirma.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/jobs/job_system.hpp"
#include "core/memory/arena.hpp"
#include "platform/time.hpp"
#include "sim/physics.hpp"
#include "tests/test.hpp"

using namespace tulpar::engine;
using namespace tulpar::engine::sim;

namespace {
// 4x4x4 kutu yigini zemine dusuyor; 300 adim @ 60 Hz.
uint64_t run_scene(Physics &ph, uint32_t threads, uint64_t *step_allocs_after_warmup, Vec3 *first_box_pos,
                   JobSystem *fiber_jobs = nullptr, uint64_t *elapsed_ns = nullptr) {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(16u << 20, "phys");
  PhysicsConfig cfg;
  cfg.threads = threads;
  cfg.jobs = fiber_jobs;
  uint64_t t0 = platform::now_ns();
  if (!ph.init(sys, cfg)) return 0;
  ph.add_box({50, 1, 50}, {0, -1, 0}, Quat::identity(), false); // zemin
  BodyId first{};
  for (int x = 0; x < 4; x++)
    for (int y = 0; y < 4; y++)
      for (int z = 0; z < 4; z++) {
        // Baslangic donusu SABIT bitlerle: axis_angle sin/cos (libm) kullanir ve
        // glibc ile Apple libm son ulp'ta farkli olabilir — o zaman altin ozet
        // Jolt'u degil libm'i olcer (Tuzaklar 8d). Dort donus, elle normalize.
        static const Quat kRot[4] = {{0, 0, 0, 1}, {0, 0.0998334f, 0, 0.9950042f},
                                     {0, 0.1986693f, 0, 0.9800666f}, {0, 0.2955202f, 0, 0.9553365f}};
        BodyId b = ph.add_box({0.5f, 0.5f, 0.5f}, {x * 1.1f - 1.65f, 2.0f + y * 1.2f, z * 1.1f - 1.65f + x * 0.05f},
                              kRot[x], true);
        if (!first.valid()) first = b;
      }
  uint64_t worst = 0;
  for (int i = 0; i < 300; i++) {
    ph.step(1.0f / 60.0f, 1);
    if (i >= 60 && ph.stats().allocs_last_step > worst) worst = ph.stats().allocs_last_step;
  }
  if (step_allocs_after_warmup) *step_allocs_after_warmup = worst;
  if (first_box_pos) *first_box_pos = ph.position(first);
  uint64_t h = ph.state_hash();
  ph.shutdown();
  if (elapsed_ns) *elapsed_ns = platform::now_ns() - t0;
  return h;
}
} // namespace

ENGINE_TEST(physics_boxes_settle_on_floor) {
  Physics ph;
  uint64_t allocs = 0;
  Vec3 p;
  uint64_t h = run_scene(ph, 0, &allocs, &p);
  CHECK(h != 0);
  // Kutular zemine oturmus olmali: y ~ 0.5 (yarim kenar) ile ~4.5 (yiginin ustu) arasi
  CHECK(p.y > 0.3f && p.y < 6.0f);
  CHECK(p.x > -30 && p.x < 30 && p.z > -30 && p.z < 30);
  std::printf("    [bilgi] 65 govde, 300 adim; ilk kutu y=%.3f; adim ici Jolt ayirmasi (isinma sonrasi en cok)=%llu\n",
              p.y, (unsigned long long)allocs);
  // A2: Jolt adim icinde KUCUK ve SINIRLI ayirma yapiyor (olculdu 2026-09-14:
  // 300 adimda 76 x (256 B + 1024 B) cifti, ~her 3 adimda bir; kaynak henuz
  // bulunmadi — FAZ2.md acik is). Ucuncu parti: surucu gibi olculur,
  // SINIRLI ve kararli oldugu iddia edilir; sifir iddiasi bizim koda ait.
  CHECK(allocs <= 2);
}

// FAZ 2 KAPISI (fizik): ayni sahne, ayni surec, farkli thread sayisi -> ayni ozet.
ENGINE_TEST(faz2_gate_physics_is_deterministic_across_thread_counts) {
  Physics a, b, c;
  uint64_t h1 = run_scene(a, 1, nullptr, nullptr);
  uint64_t h2 = run_scene(b, 4, nullptr, nullptr);
  uint64_t h3 = run_scene(c, 0, nullptr, nullptr);
  CHECK(h1 != 0 && h1 == h2 && h2 == h3);
  std::printf("    [bilgi] fizik ozeti %016llx (1, 4 ve otomatik thread: ayni)\n", (unsigned long long)h1);
}

// PLATFORMLAR ARASI iddia (JPH_CROSS_PLATFORM_DETERMINISTIC): altin ozet
// x86_64'te (SSE4.2, FMA yok) hesaplandi; macOS arm64 (NEON) CI'da AYNI cikmali.
// Cikmazsa bu bir bulgu: iddia bayraklarimizla tutmuyor, PLAN.md REV 8 gecerli.
ENGINE_TEST(physics_cross_platform_golden_hash) {
  Physics ph;
  uint64_t h = run_scene(ph, 1, nullptr, nullptr);
  const uint64_t golden = PHYSICS_GOLDEN_HASH;
  if (golden == 0) {
    std::printf("    [bilgi] altin ozet henuz yok; bu makinede: %016llx\n", (unsigned long long)h);
    return;
  }
  if (h != golden)
    std::printf("    [bilgi] platformlar arasi FARK: bu makine %016llx, altin %016llx\n", (unsigned long long)h,
                (unsigned long long)golden);
  CHECK(h == golden);
}

// Jolt job'lari BIZIM fiber job sisteminde: ayni ozet, ayirma sinirli, sure bilgi.
ENGINE_TEST(physics_runs_on_fiber_job_system_same_hash) {
  static SystemArena jsys;
  CHECK(jsys.reserve(8u << 20, "phys-js"));
  JobSystem js;
  JobSystemConfig jc;
  // Jolt'un carpisma job'lari yigin-ac (ProcessBodyPair: buyuk yerel
  // yapilar). 64 KB fiber yigini bekci sayfasina carpip SIGSEGV verdi
  // (olculdu 2026-09-14, gdb: ProcessBodyPair). Gereken boyut asagida
  // olculdu; TULPAR_ENGINE_FIBER_STACK_KB ile denenebilir.
  const char *kb = std::getenv("TULPAR_ENGINE_FIBER_STACK_KB");
  if (kb) jc.fiber_stack_bytes = (uint32_t)std::atoi(kb) * 1024u; // varsayilan 256 KB (job_system.hpp)
  CHECK(js.init(jsys, jc));
  Physics a, b;
  uint64_t t_pool = 0, t_fiber = 0, allocs = 0;
  uint64_t h_pool = run_scene(a, 0, nullptr, nullptr, nullptr, &t_pool);
  uint64_t h_fiber = run_scene(b, 0, &allocs, nullptr, &js, &t_fiber);
  CHECK(h_fiber != 0 && h_fiber == h_pool);
  CHECK(allocs <= 2);
  std::printf("    [bilgi] Jolt havuzu %.1f ms, fiber job sistemi %.1f ms (300 adim); ozet ayni\n",
              t_pool / 1e6, t_fiber / 1e6);
  js.shutdown();
}


// Isin testi (Faz 4 / ses okluzyonu): ANALITIK — bilinen konumdaki kure ve
// kutuya atilan isinin mesafesi hesaplanabilir. KONTROL: iskalayan isin false
// doner ve hicbir govdeyi isaretlemez. Altin ozet SAHNESINE dokunmaz: ayri
// dunya, salt okunur sorgu.
ENGINE_TEST(physics_raycast_hits_known_geometry) {
  static SystemArena rsys;
  CHECK(rsys.reserve(16u << 20, "phys-ray"));
  Physics ph;
  PhysicsConfig cfg;
  cfg.threads = 1;
  CHECK(ph.init(rsys, cfg));
  if (!ph.ok()) return;
  // Kure: merkez (0,0,-10), r=1 -> on yuzey z=-9 (mesafe 9).
  // Kutu: merkez (5,0,0), yari kenar 1 -> on yuzey x=4 (mesafe 4).
  BodyId sphere = ph.add_sphere(1.0f, {0, 0, -10}, false);
  BodyId box = ph.add_box({1, 1, 1}, {5, 0, 0}, Quat::identity(), false);
  CHECK(sphere.valid() && box.valid());
  ph.step(1.0f / 60.0f); // genis faz agaci guncellensin

  RayHit hit;
  CHECK(ph.raycast({0, 0, 0}, {0, 0, -1}, 50.0f, &hit));
  std::printf("    [bilgi] isin -Z: mesafe %.4f (beklenen 9), normal (%.2f %.2f %.2f), nokta z=%.3f\n", hit.distance,
              hit.normal.x, hit.normal.y, hit.normal.z, hit.point.z);
  CHECK(std::fabs(hit.distance - 9.0f) < 0.01f);
  CHECK(hit.body.v == sphere.v);
  CHECK(hit.normal.z > 0.99f); // kureye onden carpti

  RayHit hb;
  CHECK(ph.raycast({0, 0, 0}, {1, 0, 0}, 50.0f, &hb));
  std::printf("    [bilgi] isin +X: mesafe %.4f (beklenen 4), normal x=%.2f\n", hb.distance, hb.normal.x);
  CHECK(std::fabs(hb.distance - 4.0f) < 0.01f);
  CHECK(hb.body.v == box.v && hb.normal.x < -0.99f);

  // Normalize edilmemis yon ayni sonucu vermeli (dir icerde normalize edilir).
  RayHit hn;
  CHECK(ph.raycast({0, 0, 0}, {0, 0, -37.5f}, 50.0f, &hn));
  CHECK(std::fabs(hn.distance - 9.0f) < 0.01f);

  // KONTROL 1: yukari atilan isin hicbir seye carpmaz.
  RayHit miss;
  const bool up = ph.raycast({0, 0, 0}, {0, 1, 0}, 50.0f, &miss);
  std::printf("    [bilgi] KONTROL isin +Y: %s (mesafe %.2f, govde gecerli %s)\n", up ? "CARPTI" : "iskaladi",
              miss.distance, miss.body.valid() ? "evet" : "hayir");
  CHECK(!up && !miss.body.valid() && miss.distance == 0.0f);
  // KONTROL 2: menzil kisa -> kure menzil disinda.
  CHECK(!ph.raycast({0, 0, 0}, {0, 0, -1}, 5.0f, &miss));
  // KONTROL 3: sifir yon / sifir menzil.
  CHECK(!ph.raycast({0, 0, 0}, {0, 0, 0}, 50.0f, &miss));
  CHECK(!ph.raycast({0, 0, 0}, {0, 0, -1}, 0.0f, &miss));
  ph.shutdown();
}

// F2 (2026-12-04): SUPURME. Isin ile ayni zemin: kure 0.5 asagi -> 4.5 (isin 5.0, KONTROL: fark yaricap). Iki sutun
// arasindaki 1.0 m'lik aralik: isin ve 0.3'luk kure GECER, 0.7'lik kure sutun kosesine takilir (hesap: kose cizgisine
// uzaklik 0.7 -> z = 4.5 - sqrt(0.49 - 0.25) = 4.0101). Kutu 0.48 x 0.3: duz GECER, 45 derece donunce kosegeni
// (0.78/sqrt2 = 0.55 > 0.5) TAKILIR — donme gercekten uygulaniyor. ignore / sensor / baslangicta degme / gecersiz girdi;
// 200 supurmede Jolt'a ayirma 0.
ENGINE_TEST(physics_sphere_and_box_cast_sweep_known_geometry) {
  static SystemArena rsys;
  CHECK(rsys.reserve(16u << 20, "phys-supur"));
  Physics ph;
  PhysicsConfig cfg;
  cfg.threads = 1;
  CHECK(ph.init(rsys, cfg));
  if (!ph.ok()) return;
  const BodyId zemin = ph.add_box({10, 0.5f, 10}, {0, -0.5f, 0}, Quat::identity(), false);
  const BodyId sol = ph.add_box({0.5f, 2, 0.5f}, {-1, 2, 5}, Quat::identity(), false);
  const BodyId sag = ph.add_box({0.5f, 2, 0.5f}, {1, 2, 5}, Quat::identity(), false);
  const BodyId tas = ph.add_box({0.5f, 0.5f, 0.5f}, {3, 0.5f, 0}, Quat::identity(), false);
  const BodyId sensor = ph.add_sensor_box({1, 1, 1}, {-3, 1, 0}, Quat::identity());
  CHECK(zemin.valid() && sol.valid() && sag.valid() && tas.valid() && sensor.valid());
  ph.step(1.0f / 60.0f);
  RayHit h, r;
  // Zemine kure: 4.5; isin 5.0.
  CHECK(ph.sphere_cast({0, 5, 0}, {0, -1, 0}, 0.5f, 20.0f, &h));
  CHECK(ph.raycast({0, 5, 0}, {0, -1, 0}, 20.0f, &r));
  std::printf("    [bilgi] kure asagi: %.4f (beklenen 4.5; isin %.4f), nokta y %.4f, normal y %.3f\n", h.distance, r.distance, h.point.y, h.normal.y);
  CHECK(std::fabs(h.distance - 4.5f) < 0.01f && std::fabs(r.distance - 5.0f) < 0.01f);
  CHECK(h.body.v == zemin.v && std::fabs(h.point.y) < 0.01f && h.normal.y > 0.99f);
  // Aralik: isin ve ince kure gecer, kalin kure kose cizgisine takilir.
  const bool isin_gecti = !ph.raycast({0, 2, 0}, {0, 0, 1}, 10.0f, &r);
  const bool ince_gecti = !ph.sphere_cast({0, 2, 0}, {0, 0, 1}, 0.3f, 10.0f, &h);
  RayHit k;
  const bool kalin = ph.sphere_cast({0, 2, 0}, {0, 0, 1}, 0.7f, 10.0f, &k);
  std::printf("    [bilgi] aralik 1.0 m: isin gecti %d, r0.3 gecti %d, r0.7 takildi %d mesafe %.4f (beklenen 4.0101) govde %s\n", isin_gecti, ince_gecti,
              kalin, k.distance, k.body.v == sol.v ? "sol" : k.body.v == sag.v ? "sag" : "?");
  CHECK(isin_gecti && ince_gecti && kalin);
  CHECK(std::fabs(k.distance - 4.0101f) < 0.01f && (k.body.v == sol.v || k.body.v == sag.v) && k.normal.z < -0.5f);
  // Kutu: duz gecer, 45 derece takilir.
  const Quat q45 = Quat::axis_angle({0, 1, 0}, 0.78539816f);
  const bool kutu_duz = !ph.box_cast({0, 2, 0}, {0, 0, 1}, {0.48f, 0.3f, 0.3f}, Quat::identity(), 10.0f, &h);
  RayHit kb;
  const bool kutu_don = ph.box_cast({0, 2, 0}, {0, 0, 1}, {0.48f, 0.3f, 0.3f}, q45, 10.0f, &kb);
  std::printf("    [bilgi] kutu 0.48x0.3: duz gecti %d, 45 derece takildi %d (mesafe %.3f)\n", kutu_duz, kutu_don, kb.distance);
  CHECK(kutu_duz && kutu_don && kb.distance > 3.5f && kb.distance < 4.5f);
  // ignore: tas atlaninca zemine kadar iner (KONTROL: atlanmazsa tasin ustu).
  RayHit t1, t2;
  CHECK(ph.sphere_cast({3, 5, 0}, {0, -1, 0}, 0.25f, 20.0f, &t1) && ph.sphere_cast({3, 5, 0}, {0, -1, 0}, 0.25f, 20.0f, &t2, tas));
  CHECK(t1.body.v == tas.v && std::fabs(t1.distance - 3.75f) < 0.01f);
  CHECK(t2.body.v == zemin.v && std::fabs(t2.distance - 4.75f) < 0.01f);
  // Sensor yok sayilir: zemin.
  CHECK(ph.sphere_cast({-3, 5, 0}, {0, -1, 0}, 0.25f, 20.0f, &h) && h.body.v == zemin.v && std::fabs(h.distance - 4.75f) < 0.01f);
  // Baslangicta zemine gomulu: 0 mesafe, normal yukari.
  CHECK(ph.sphere_cast({0, 0.2f, 0}, {1, 0, 0}, 0.5f, 5.0f, &h));
  std::printf("    [bilgi] gomulu baslangic: mesafe %.4f normal (%.2f %.2f %.2f)\n", h.distance, h.normal.x, h.normal.y, h.normal.z);
  CHECK(h.distance == 0.0f && h.body.v == zemin.v && h.normal.y > 0.9f);
  // Gecersiz girdi: false ve bos sonuc.
  CHECK(!ph.sphere_cast({0, 5, 0}, {0, -1, 0}, 0.0f, 20.0f, &h) && !h.body.valid());
  CHECK(!ph.sphere_cast({0, 5, 0}, {0, -1, 0}, std::nanf(""), 20.0f, &h));
  CHECK(!ph.sphere_cast({0, 5, 0}, {0, 0, 0}, 0.5f, 20.0f, &h));
  CHECK(!ph.sphere_cast({0, 5, 0}, {0, -1, 0}, 0.5f, 0.0f, &h));
  CHECK(!ph.box_cast({0, 5, 0}, {0, -1, 0}, {0.5f, 0.0f, 0.5f}, Quat::identity(), 20.0f, &h));
  CHECK(!ph.box_cast({0, 5, 0}, {0, -1, 0}, {0.5f, 0.5f, 0.5f}, Quat{0, 0, 0, 0}, 20.0f, &h));
  // Menzil kisa: iska.
  CHECK(!ph.sphere_cast({0, 5, 0}, {0, -1, 0}, 0.5f, 4.0f, &h));
  // Ayirma: 200 supurme, Jolt ayirici sayaci degismez.
  const uint64_t a0 = ph.stats().allocs_total;
  for (int i = 0; i < 100; i++) {
    ph.sphere_cast({0, 5, 0}, {0, -1, 0}, 0.5f, 20.0f, &h);
    ph.box_cast({0, 2, 0}, {0, 0, 1}, {0.48f, 0.3f, 0.3f}, q45, 10.0f, &h);
  }
  const uint64_t a1 = ph.stats().allocs_total;
  std::printf("    [bilgi] 200 supurmede Jolt ayirmasi: %llu\n", (unsigned long long)(a1 - a0));
  CHECK(a1 == a0);
}

// TEMAS OLAYLARI — fizik adiminda olusan carpmalar kuyruga dusuyor mu.
//
// NEDEN: koprunun oyun tarafindaki en buyuk boslugu "neye carptim" idi. Bugunku
// FFI callback tasimadigi icin cozum kuyruk; bu kapi kuyrugun GERCEKTEN dolup
// dogru sayilari tasidigini olcuyor. Kontrolsuz bir "olay geldi" iddiasi,
// Jolt'un her adimda urettigi gurultuyu de yesil sayardi.
ENGINE_TEST(physics_contact_events_fire_with_speed) {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(32u << 20, "contact");

  // --- URUN: yukaridan birakilan kure zemine carpiyor --------------------
  Physics ph;
  PhysicsConfig cfg;
  cfg.threads = 1; // belirlenimli sayi icin tek parcacik
  CHECK(ph.init(sys, cfg));
  ph.add_box({20, 1, 20}, {0, -1, 0}, Quat::identity(), false); // zemin
  BodyId top = ph.add_sphere(0.5f, {0, 4.0f, 0}, true);
  CHECK(top.valid());

  uint32_t ilk_kare = 0;
  float carpma_hizi = 0;
  Vec3 carpma_noktasi{};
  Vec3 carpma_normali{};
  for (int i = 0; i < 240 && ilk_kare == 0; i++) {
    ph.clear_contacts();
    ph.step(1.0f / 60.0f);
    if (ph.contact_count() > 0) {
      ilk_kare = (uint32_t)i + 1;
      const ContactEvent e = ph.contact(0);
      carpma_hizi = e.speed;
      carpma_noktasi = e.point;
      carpma_normali = e.normal;
    }
  }
  CHECK(ilk_kare > 0);

  // Serbest dusus: 4 m yukseklikten 0.5 yaricapli kure ~2.5 m duser.
  // v = sqrt(2*g*h) ~= sqrt(2*9.81*2.5) ~= 7.0 m/s. Genis ama KOR OLMAYAN
  // aralik: sifir ya da sacma bir sayi gecemez.
  bool hiz_makul = carpma_hizi > 3.0f && carpma_hizi < 12.0f;
  CHECK(hiz_makul);
  // Temas zeminin ustunde (y ~= 0) ve normal dusey olmali.
  bool nokta_makul = carpma_noktasi.y > -0.6f && carpma_noktasi.y < 0.6f;
  CHECK(nokta_makul);
  const float ny = carpma_normali.y < 0 ? -carpma_normali.y : carpma_normali.y;
  CHECK(ny > 0.9f);
  std::printf("    [bilgi] ilk temas kare %u: hiz %.2f m/s (serbest dusus ~7.0), nokta y %.3f, normal y %.3f\n",
              ilk_kare, (double)carpma_hizi, (double)carpma_noktasi.y, (double)ny);

  // --- KONTROL 1: hicbir seye degmeyen govde OLAY URETMEMELI -------------
  // Bu olmadan kapi "adim kostu" ile "carpma oldu"yu ayirt edemezdi.
  Physics bos;
  PhysicsConfig bcfg;
  bcfg.threads = 1;
  CHECK(bos.init(sys, bcfg));
  bos.add_sphere(0.5f, {0, 50.0f, 0}, true); // zemin YOK, serbest dusuyor
  uint32_t bos_olay = 0;
  for (int i = 0; i < 120; i++) {
    bos.clear_contacts();
    bos.step(1.0f / 60.0f);
    bos_olay += bos.contact_count();
  }
  CHECK(bos_olay == 0);
  std::printf("    [bilgi] KONTROL zeminsiz serbest dusus: %u olay (0 olmali)\n", bos_olay);

  // --- KONTROL 2: halka dolunca DUSEN olay SAYILIYOR mu ------------------
  // Sessiz kirpilma, oyunun "carpma gelmedi" sanmasi demek olurdu.
  Physics dar;
  PhysicsConfig dcfg;
  dcfg.threads = 1;
  dcfg.max_contact_events = 1; // bilerek yetersiz
  CHECK(dar.init(sys, dcfg));
  dar.add_box({20, 1, 20}, {0, -1, 0}, Quat::identity(), false);
  for (int i = 0; i < 12; i++) dar.add_sphere(0.4f, {i * 1.0f - 5.5f, 1.0f, 0}, true);
  uint32_t tasma = 0, gorulen = 0;
  for (int i = 0; i < 180 && tasma == 0; i++) {
    dar.clear_contacts();
    dar.step(1.0f / 60.0f);
    gorulen = dar.contact_count();
    tasma = dar.contact_overflow();
  }
  CHECK(tasma > 0);
  CHECK(gorulen <= 1);
  std::printf("    [bilgi] KONTROL halka 1 yuva: gorulen %u, DUSEN %u (tasma gorunur)\n", gorulen, tasma);

  // --- BELIRLENIMLILIK: ayni kurulum ayni sayiyi vermeli -----------------
  Physics tekrar;
  PhysicsConfig rcfg;
  rcfg.threads = 1;
  CHECK(tekrar.init(sys, rcfg));
  tekrar.add_box({20, 1, 20}, {0, -1, 0}, Quat::identity(), false);
  tekrar.add_sphere(0.5f, {0, 4.0f, 0}, true);
  uint32_t r_kare = 0;
  float r_hiz = 0;
  for (int i = 0; i < 240 && r_kare == 0; i++) {
    tekrar.clear_contacts();
    tekrar.step(1.0f / 60.0f);
    if (tekrar.contact_count() > 0) { r_kare = (uint32_t)i + 1; r_hiz = tekrar.contact(0).speed; }
  }
  bool ayni = r_kare == ilk_kare && r_hiz == carpma_hizi;
  CHECK(ayni);
  std::printf("    [bilgi] belirlenimlilik: kare %u==%u, hiz bitleri %s\n", r_kare, ilk_kare,
              r_hiz == carpma_hizi ? "AYNI" : "FARKLI");
  ph.shutdown();
  bos.shutdown();
  dar.shutdown();
  tekrar.shutdown();
}

// --- PR #322: kinematik karakter denetleyicisi (Jolt CharacterVirtual) ----
ENGINE_TEST(physics_character_controller) {
  static SystemArena sys;
  sys.reserve(4u << 20, "phys-char");
  PhysicsConfig cfg;
  cfg.threads = 1;
  cfg.max_characters = 1;
  Physics ph;
  CHECK(ph.init(sys, cfg));

  // Zemin: 50x1x50 box at y=-1 (top surface is at y=0)
  ph.add_box({50, 1, 50}, {0, -1, 0}, Quat::identity(), false);

  // Karakter havada (y = 5) dogar
  CharacterConfig ccfg;
  ccfg.position = {0, 5, 0};
  CharacterId cid = ph.add_character(ccfg);
  CHECK(cid.valid());
  CHECK(!ph.character_grounded(cid));

  // Yere inene kadar adimla (tavanli). ONCEDEN tam 60 adim (1,00 s) bekleniyordu
  // ve kapi KIL PAYI dusuyordu: y=5'ten serbest dusus analitik olarak
  // sqrt(2*5/9,81) = 1,0096 s surer, yani 1,00 s'de karakter hala ~9,5 cm
  // yukarida. Sabit sayi yerine OLCUM: kacinci karede indigi basiliyor.
  int inis_kare = 0;
  for (int i = 0; i < 180 && inis_kare == 0; i++) {
    ph.step(1.0f / 60.0f, 1);
    if (ph.character_grounded(cid)) inis_kare = i + 1;
  }
  std::printf("    [bilgi] karakter %d. karede zemine indi (analitik serbest dusus ~%.1f kare)\n",
              inis_kare, 60.0f * 1.0096f);
  CHECK(inis_kare > 0);
  CHECK(ph.character_grounded(cid));
  Vec3 pos = ph.character_position(cid);
  CHECK(pos.y > -0.1f && pos.y < 0.1f); // zeminin ustu 0

  // saga yuru
  ph.set_character_input(cid, {2, 0, 0}, false);
  for (int i = 0; i < 30; i++) {
    ph.step(1.0f / 60.0f, 1);
  }

  pos = ph.character_position(cid);
  CHECK(pos.x > 0.5f); // saga hareket etmis olmali
  CHECK(pos.y > -0.1f && pos.y < 0.1f);

  // Ziplama tetikleyelim
  ph.set_character_input(cid, {0, 0, 0}, true);
  ph.step(1.0f / 60.0f, 1);
  
  // Havada olmali
  CHECK(!ph.character_grounded(cid));
  pos = ph.character_position(cid);
  CHECK(pos.y > 0.05f);

  ph.shutdown();
}

// TETIK (sensor) hacmi. Olculen: (1) icinden gecen govde DURMUYOR ve tam bir
// giris + bir cikis uretiyor, (2) sensor temasi TEMAS halkasina girmiyor,
// (3) icinde UYUYAN govde icin sahte "cikti" YOK — sensorun kinematik ve hep
// uyanik kurulmasinin sebebi bu (statik sensor uyuyan govdeyi kaybeder),
// (4) statik govde bolgeye "girmiyor", (5) isin testi sensoru gormuyor,
// (6) halka dolunca olay sayilarak dusuyor, (7) icindeyken silinen govde
// bir "cikti" birakiyor.
ENGINE_TEST(physics_sensor_reports_enter_exit_without_response) {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(32u << 20, "sensor");
  Physics ph;
  PhysicsConfig cfg;
  cfg.threads = 1;
  CHECK(ph.init(sys, cfg));
  const BodyId zemin = ph.add_box({20, 1, 20}, {0, -1, 0}, Quat::identity(), false); // ust yuzu y=0
  const BodyId gecit = ph.add_sensor_box({1, 1, 1}, {0, 3, 0}, Quat::identity());      // y 2..4
  const BodyId yatak = ph.add_sensor_box({1, 1, 1}, {0, 0.5f, 0}, Quat::identity());   // zemine BINDIRILMIS
  const BodyId top = ph.add_sphere(0.5f, {0, 6.0f, 0}, true);
  CHECK(gecit.valid() && yatak.valid() && top.valid());
  CHECK(ph.is_sensor(gecit) && ph.is_sensor(yatak) && !ph.is_sensor(top) && !ph.is_sensor(zemin));

  int gir_gecit = 0, cik_gecit = 0, gir_yatak = 0, cik_yatak = 0, zemin_olayi = 0, sensor_temasi = 0;
  uint32_t gir_adim = 0, cik_adim = 0;
  for (int i = 0; i < 600; i++) {
    ph.clear_contacts();
    ph.step(1.0f / 60.0f);
    for (uint32_t k = 0; k < ph.sensor_event_count(); k++) {
      const SensorEvent e = ph.sensor_event(k);
      if (e.other.v == zemin.v) zemin_olayi++;
      if (e.sensor.v == gecit.v) { if (e.enter) { gir_gecit++; gir_adim = e.step; } else { cik_gecit++; cik_adim = e.step; } }
      if (e.sensor.v == yatak.v) { if (e.enter) gir_yatak++; else cik_yatak++; }
    }
    for (uint32_t k = 0; k < ph.contact_count(); k++) {
      const ContactEvent c = ph.contact(k);
      if (ph.is_sensor(c.a) || ph.is_sensor(c.b)) sensor_temasi++;
    }
  }
  const float son_y = ph.position(top).y;
  const bool uyudu = !ph.is_active(top);
  std::printf("    [bilgi] gecit: giris %d (adim %u), cikis %d (adim %u); yatak: giris %d, cikis %d; top y %.3f, uyudu %d; "
              "zemin olayi %d, halkada sensor temasi %d\n",
              gir_gecit, gir_adim, cik_gecit, cik_adim, gir_yatak, cik_yatak, (double)son_y, (int)uyudu, zemin_olayi, sensor_temasi);
  CHECK(gir_gecit == 1 && cik_gecit == 1 && gir_adim < cik_adim);
  CHECK(son_y > 0.4f && son_y < 0.6f); // sensor TUTMADI, top zemine indi
  CHECK(sensor_temasi == 0);
  CHECK(zemin_olayi == 0);
  // Uyku KONTROLU anlamli olsun diye once ON KOSUL: top gercekten uyudu.
  CHECK(uyudu);
  CHECK(gir_yatak == 1 && cik_yatak == 0);

  // Isin: yukaridan asagi. Gecit (y 2..4) YOK sayilmali; ilk carpma top ya da zemin.
  RayHit h;
  CHECK(ph.raycast({0, 10, 0}, {0, -1, 0}, 20, &h));
  std::printf("    [bilgi] isin: mesafe %.2f (gecit 6'da, top ~9'da), govde sensor mu %d\n", (double)h.distance, (int)ph.is_sensor(h.body));
  CHECK(!ph.is_sensor(h.body) && h.distance > 8.0f);

  // Icindeyken silinen govde: Jolt bir sonraki adimda OnContactRemoved veriyor.
  ph.remove(top);
  int silinme_cikisi = 0;
  for (int i = 0; i < 3; i++) {
    ph.clear_contacts();
    ph.step(1.0f / 60.0f);
    for (uint32_t k = 0; k < ph.sensor_event_count(); k++)
      if (!ph.sensor_event(k).enter && ph.sensor_event(k).other.v == top.v) silinme_cikisi++;
  }
  std::printf("    [bilgi] icindeyken silinen govde: %d cikis olayi\n", silinme_cikisi);
  CHECK(silinme_cikisi == 1);
  ph.shutdown();

  // Halka tasmasi: 1 yuvalik halka, ayni adimda giren uc top.
  Physics dar;
  PhysicsConfig dc;
  dc.threads = 1;
  dc.max_sensor_events = 1;
  CHECK(dar.init(sys, dc));
  dar.add_sensor_box({5, 1, 5}, {0, 3, 0}, Quat::identity());
  for (int i = 0; i < 3; i++) dar.add_sphere(0.5f, {-3.0f + 3.0f * i, 4.6f, 0}, true);
  uint32_t en_cok = 0, dusen = 0;
  for (int i = 0; i < 30; i++) {
    dar.clear_contacts();
    dar.step(1.0f / 60.0f);
    if (dar.sensor_event_count() > en_cok) en_cok = dar.sensor_event_count();
    dusen += dar.sensor_overflow();
  }
  std::printf("    [bilgi] 1 yuvalik halka: en cok %u olay, dusen %u (sessiz degil)\n", en_cok, dusen);
  CHECK(en_cok == 1 && dusen >= 2);
  dar.shutdown();
}

// Sensoru tasimak temaslari KORUMALI. Olculen: iceride kalacak kadar kaydirma
// 0 olay, govdeyi disarida birakacak kaydirma tam 1 cikis, geri getirme 1
// giris; KONTROL: ayni yerde silip yeniden kurmak (kopru teng_set_pos'un eski
// yolu) icerde DURAN govde icin sahte bir GIRDI uretiyor.
ENGINE_TEST(physics_sensor_move_keeps_contacts) {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(32u << 20, "sensor_move");
  Physics ph;
  PhysicsConfig cfg;
  cfg.threads = 1;
  CHECK(ph.init(sys, cfg));
  ph.add_box({20, 1, 20}, {0, -1, 0}, Quat::identity(), false);
  const BodyId bolge = ph.add_sensor_box({2, 2, 2}, {0, 1, 0}, Quat::identity());
  const BodyId top = ph.add_sphere(0.5f, {0, 0.5f, 0}, true);
  CHECK(!ph.move_sensor(top, {0, 0, 0}, Quat::identity())); // KONTROL: sensor olmayan tasinmaz
  auto adim = [&](int n, int *gir, int *cik) {
    for (int i = 0; i < n; i++) {
      ph.clear_contacts();
      ph.step(1.0f / 60.0f);
      for (uint32_t k = 0; k < ph.sensor_event_count(); k++) {
        const SensorEvent e = ph.sensor_event(k);
        if (e.sensor.v != bolge.v || e.other.v != top.v) continue;
        (e.enter ? *gir : *cik)++;
      }
    }
  };
  int g0 = 0, c0 = 0, g1 = 0, c1 = 0, g2 = 0, c2 = 0, g3 = 0, c3 = 0;
  adim(30, &g0, &c0);                                        // ilk giris
  CHECK(ph.move_sensor(bolge, {0.5f, 1, 0}, Quat::identity())); // top hala icerde
  adim(30, &g1, &c1);
  CHECK(ph.move_sensor(bolge, {10, 1, 0}, Quat::identity()));   // top disarida kaldi
  adim(30, &g2, &c2);
  CHECK(ph.move_sensor(bolge, {0, 1, 0}, Quat::identity()));    // geri
  adim(30, &g3, &c3);
  std::printf("    [bilgi] sensor tasima: ilk %d/%d, icerde kaydir %d/%d, disari %d/%d, geri %d/%d (giris/cikis)\n", g0, c0, g1, c1, g2, c2, g3, c3);
  CHECK(g0 == 1 && c0 == 0);
  CHECK(g1 == 0 && c1 == 0); // silip kurma olsaydi 1/1
  CHECK(g2 == 0 && c2 == 1);
  CHECK(g3 == 1 && c3 == 0);
  // KONTROL: silip kur. Top yerinden oynamadi ama yeni sensor onu "yeni gelmis" gorur.
  ph.remove(bolge);
  const BodyId yeni = ph.add_sensor_box({2, 2, 2}, {0, 1, 0}, Quat::identity());
  int sahte = 0;
  for (int i = 0; i < 5; i++) {
    ph.clear_contacts();
    ph.step(1.0f / 60.0f);
    for (uint32_t k = 0; k < ph.sensor_event_count(); k++)
      if (ph.sensor_event(k).sensor.v == yeni.v && ph.sensor_event(k).enter) sahte++;
  }
  std::printf("    [bilgi] KONTROL silip kur: yerinden oynamayan top icin %d sahte giris\n", sahte);
  CHECK(sahte == 1);
  ph.shutdown();
}

// Karakter (sanal, govdesiz) TETIKLERI tetikliyor mu. Olculen: ic govde
// uzerinden tam bir giris + bir cikis, icerde UZUN sure dururken sahte cikis
// YOK, isin karaktere carpiyor (ic govde), ic govde dinamik kutuyla RIJIT temas
// kurmuyor (temas halkasinda ic govde gecmiyor) ve isinlama ic govdeyi tasiyor.
ENGINE_TEST(physics_character_triggers_sensors_through_inner_body) {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(32u << 20, "char_sensor");
  Physics ph;
  PhysicsConfig cfg;
  cfg.threads = 1;
  cfg.max_characters = 2;
  CHECK(ph.init(sys, cfg));
  ph.add_box({50, 1, 50}, {0, -1, 0}, Quat::identity(), false); // ust yuz y=0
  const BodyId gecit = ph.add_sensor_box({0.5f, 1.5f, 3}, {3, 1.5f, 0}, Quat::identity()); // x 2.5..3.5
  const BodyId yatak = ph.add_sensor_box({2, 2, 2}, {10, 2, 0}, Quat::identity());         // x 8..12
  // Yol ustunde kucuk bir dinamik kutu (0.2 m): karakter onunla ETKILESIR
  // (basamak cikma ile ustunden gecer — step_up 0.4 m) ve bu sirada ic govde
  // temas halkasinda GORUNMEMELI. Ilk yazimda 0.6 m (~216 kg) kutu vardi:
  // karakter ona dayanip durdu (itme gucu 100 N < surtunme ~424 N) — fizik
  // dogruydu, beklenti yanlisti.
  const BodyId kutu = ph.add_box({0.1f, 0.1f, 0.1f}, {6, 0.1f, 0}, Quat::identity(), true);
  CharacterConfig cc;
  cc.position = {0, 0, 0};
  const CharacterId ch = ph.add_character(cc);
  CHECK(ch.valid());
  const BodyId ic = ph.character_body(ch);
  CHECK(ic.valid() && !ph.is_sensor(ic));

  int gir_g = 0, cik_g = 0, gir_y = 0, cik_y = 0, ic_temas = 0;
  auto adim = [&](int n) {
    for (int i = 0; i < n; i++) {
      ph.clear_contacts();
      ph.step(1.0f / 60.0f);
      for (uint32_t k = 0; k < ph.sensor_event_count(); k++) {
        const SensorEvent e = ph.sensor_event(k);
        if (e.other.v != ic.v) continue;
        if (e.sensor.v == gecit.v) (e.enter ? gir_g : cik_g)++;
        if (e.sensor.v == yatak.v) (e.enter ? gir_y : cik_y)++;
      }
      for (uint32_t k = 0; k < ph.contact_count(); k++)
        if (ph.contact(k).a.v == ic.v || ph.contact(k).b.v == ic.v) ic_temas++;
    }
  };
  // 2 m/s ile +x: gecitten gecer, kutuya carpar (iter), yataga girer.
  ph.set_character_input(ch, {2, 0, 0}, false);
  adim(300); // 5 s -> ~10 m
  const Vec3 p = ph.character_position(ch);
  // Yatakta DUR ve uzun bekle: ic govde uyusa bile sahte cikis olmamali.
  ph.set_character_input(ch, {0, 0, 0}, false);
  const float x_dur = ph.character_position(ch).x;
  adim(400);
  std::printf("    [bilgi] karakter tetik: gecit giris %d cikis %d, yatak giris %d cikis %d (x %.2f, durdu %.2f); ic govde rijit temas %d; "
              "kutu x %.2f\n",
              gir_g, cik_g, gir_y, cik_y, (double)p.x, (double)x_dur, ic_temas, (double)ph.position(kutu).x);
  CHECK(gir_g == 1 && cik_g == 1);
  CHECK(x_dur > 8.5f && x_dur < 11.5f);
  CHECK(gir_y == 1 && cik_y == 0);
  CHECK(ic_temas == 0);

  // Isin: karakterin tepesinden asagi -> ic govdeye carpar.
  RayHit h;
  const Vec3 cp = ph.character_position(ch);
  CHECK(ph.raycast({cp.x, cp.y + 5, cp.z}, {0, -1, 0}, 10, &h));
  std::printf("    [bilgi] isin karaktere: govde %s, mesafe %.2f (tepe ~%.2f)\n", h.body.v == ic.v ? "IC GOVDE" : "baska", (double)h.distance,
              (double)(5.0f - cc.height));
  CHECK(h.body.v == ic.v);

  // Isinla yataktan disari: tek cikis (ic govde de tasindi).
  ph.set_character_position(ch, {20, 0, 0});
  adim(5);
  std::printf("    [bilgi] isinlama: yatak cikis %d (1 olmali), karakter x %.2f, hiz %.2f\n", cik_y, (double)ph.character_position(ch).x,
              (double)length(ph.character_velocity(ch)));
  CHECK(cik_y == 1);
  ph.shutdown();
}

// --- Geri bildirim #11: sabit govdeyi YERINDE isinla + kinematik govde ---------
// Kopru eskiden sabit govdenin her isinlanmasinda govdeyi silip yeniden
// kuruyordu (Jolt'ta sabit govdeye konum yazilabildigi halde): yeni sekil +
// govde ayirmasi, yeni kimlik. 60 birlik sabit govdeyle surulseydi saniyede
// ~3600 kurma. Olcu: N isinlama, iki yol, Jolt ayirmasi (kendi allocator
// kancasi) + duvar saati. KONTROL: yeniden kurma yolu ayirma YAPIYOR (olcu
// aleti ayirmayi goruyor); yerinde yol 0.
ENGINE_TEST(physics_static_teleport_in_place_no_rebuild) {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(32u << 20, "isinla");
  Physics ph;
  PhysicsConfig cfg;
  cfg.threads = 1;
  CHECK(ph.init(sys, cfg));
  constexpr int kN = 2000;
  BodyId duvar = ph.add_box({1, 1, 1}, {0, 1, 0}, Quat::identity(), false);
  ph.step(1.0f / 60.0f);
  // 1) eski yol: sil + kur
  uint64_t a0 = ph.stats().allocs_total;
  uint64_t t0 = platform::now_ns();
  for (int i = 0; i < kN; i++) {
    ph.remove(duvar);
    duvar = ph.add_box({1, 1, 1}, {(float)(i % 7), 1, 0}, Quat::identity(), false);
  }
  const uint64_t ns_rebuild = platform::now_ns() - t0, al_rebuild = ph.stats().allocs_total - a0;
  // 2) yeni yol: yerinde
  const BodyId kimlik = duvar;
  a0 = ph.stats().allocs_total;
  t0 = platform::now_ns();
  bool ok = true;
  for (int i = 0; i < kN; i++) ok = ph.set_transform(duvar, {(float)(i % 7), 1, 0}, Quat::identity()) && ok;
  const uint64_t ns_inplace = platform::now_ns() - t0, al_inplace = ph.stats().allocs_total - a0;
  CHECK(ok && duvar.v == kimlik.v);
  std::printf("    [bilgi] isinlama x%d: yeniden kurma %.1f ns / %.2f Jolt ayirmasi; yerinde %.1f ns / %.2f ayirma\n", kN,
              (double)ns_rebuild / kN, (double)al_rebuild / kN, (double)ns_inplace / kN, (double)al_inplace / kN);
  CHECK(al_rebuild >= (uint64_t)kN); // KONTROL: olcu aleti kurmanin ayirmasini goruyor
  CHECK(al_inplace == 0);
  // Yerinde tasinan govde gercekten orada: isin yeni yere carpar, eskiye degil.
  CHECK(ph.set_transform(duvar, {10, 1, 0}, Quat::identity()));
  ph.step(1.0f / 60.0f);
  RayHit h;
  CHECK(ph.raycast({10, 5, 0}, {0, -1, 0}, 10.0f, &h) && h.body.v == duvar.v);
  CHECK(!ph.raycast({0, 5, 0}, {0, -1, 0}, 10.0f, &h));
  // Dinamik ve sensor yerinde tasinmaz (sozlesme: false).
  const BodyId top = ph.add_sphere(0.5f, {0, 5, 0}, true);
  const BodyId bolge = ph.add_sensor_box({1, 1, 1}, {0, 1, 0}, Quat::identity());
  CHECK(!ph.set_transform(top, {0, 6, 0}, Quat::identity()));
  CHECK(!ph.set_transform(bolge, {0, 6, 0}, Quat::identity()));
  ph.shutdown();
}

// Kinematik: yercekimi/kuvvet onu etkilemez, dinamik govdeyi ITER (hiz
// MoveKinematic'ten turetilir). Olcu: zeminde duran kureye 1 m/s ile yaklasan
// kinematik kutu; kure itilir (x artar), kutu yolundan sapmaz (y sabit, 4 s x
// 1 m/s = 4 m). KONTROL: hedefsiz 60 adimda kutu yerinde (yercekimi yok).
ENGINE_TEST(physics_kinematic_body_pushes_and_ignores_gravity) {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(32u << 20, "kinematik");
  Physics ph;
  PhysicsConfig cfg;
  cfg.threads = 1;
  CHECK(ph.init(sys, cfg));
  ph.add_box({20, 0.5f, 20}, {0, -0.5f, 0}, Quat::identity(), false);
  const BodyId kin = ph.add_kinematic_box({0.5f, 0.5f, 0.5f}, {-3, 0.6f, 0}, Quat::identity());
  const BodyId top = ph.add_sphere(0.4f, {0, 0.4f, 0}, true);
  CHECK(ph.is_kinematic(kin) && !ph.is_kinematic(top));
  for (int i = 0; i < 30; i++) ph.step(1.0f / 60.0f); // top otursun
  const Vec3 top0 = ph.position(top);
  for (int i = 0; i < 60; i++) ph.step(1.0f / 60.0f);
  const Vec3 k1 = ph.position(kin);
  CHECK(k1.x == -3.0f && k1.y == 0.6f);
  for (int i = 0; i < 240; i++) {
    const Vec3 p = ph.position(kin);
    CHECK(ph.move_kinematic(kin, {p.x + 1.0f / 60.0f, 0.6f, 0}, Quat::identity(), 1.0f / 60.0f));
    ph.step(1.0f / 60.0f);
  }
  const Vec3 k2 = ph.position(kin), top1 = ph.position(top);
  std::printf("    [bilgi] kinematik: kutu x %.3f -> %.3f (y %.4f), kure x %.3f -> %.3f\n", k1.x, k2.x, k2.y, top0.x, top1.x);
  CHECK(std::fabs(k2.x - 1.0f) < 0.01f && std::fabs(k2.y - 0.6f) < 1e-4f);
  CHECK(top1.x > top0.x + 0.5f); // itildi
  CHECK(!ph.move_kinematic(top, {0, 0, 0}, Quat::identity(), 1.0f / 60.0f)); // dinamik kinematik gibi surulmez
  ph.shutdown();
}

// Carpisma gruplari (Geri bildirim #25): kure, yolundaki kutunun ICINDEN
// gecer (gruplar kapali cift), zemine yine carpar. POZITIF KONTROL: ayni
// kurulum tablo ACIKKEN kutuya carpip geri kalir — yani "gecti" olcumu
// kurulumun kendisinden gelmiyor. Iki kosum ayni durum ozeti (belirlenimlilik;
// suzgec saf tablo okumasi).
static uint64_t grup_kosu(bool kapali, float *kure_x, float *kure_y, uint32_t *kutu_temas) {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(64u << 20, "gruplar");
  sys.reset();
  Physics ph;
  PhysicsConfig cfg;
  cfg.threads = 1;
  if (!ph.init(sys, cfg)) return 0;
  const BodyId zemin = ph.add_box({20, 0.5f, 20}, {0, -0.5f, 0}, Quat::identity(), false);
  const BodyId duvar = ph.add_box({0.5f, 1.0f, 1.0f}, {0, 1.0f, 0}, Quat::identity(), true);
  const BodyId kure = ph.add_sphere(0.2f, {-3, 0.8f, 0}, true);
  CHECK(ph.set_collision_group(duvar, 1));
  CHECK(ph.set_collision_group(kure, 1));
  CHECK(ph.collision_group(duvar) == 1 && ph.collision_group(zemin) == 0);
  if (kapali) CHECK(ph.set_groups_collide(1, 1, false));
  CHECK(ph.groups_collide(1, 1) == !kapali && ph.groups_collide(1, 0) && ph.groups_collide(0, 1));
  ph.set_linear_velocity(kure, {8, 0, 0});
  *kutu_temas = 0;
  for (int i = 0; i < 120; i++) {
    ph.step(1.0f / 60.0f);
    for (uint32_t k = 0; k < ph.contact_count(); k++) {
      const ContactEvent c = ph.contact(k);
      if ((c.a.v == kure.v && c.b.v == duvar.v) || (c.a.v == duvar.v && c.b.v == kure.v)) (*kutu_temas)++;
    }
    ph.clear_contacts();
  }
  *kure_x = ph.position(kure).x;
  *kure_y = ph.position(kure).y;
  const uint64_t h = ph.state_hash();
  ph.shutdown();
  return h;
}
ENGINE_TEST(physics_collision_groups_skip_pairs_deterministic) {
  float x_kapali = 0, y_kapali = 0, x2 = 0, y2 = 0, x_acik = 0, y_acik = 0;
  uint32_t t_kapali = 0, t2 = 0, t_acik = 0;
  const uint64_t h1 = grup_kosu(true, &x_kapali, &y_kapali, &t_kapali);
  const uint64_t h2 = grup_kosu(true, &x2, &y2, &t2);
  grup_kosu(false, &x_acik, &y_acik, &t_acik);
  std::printf("    [bilgi] gruplar: kapali cift kure x=%.2f y=%.2f kutu temasi %u; acik (pozitif kontrol) x=%.2f temas %u\n",
              x_kapali, y_kapali, t_kapali, x_acik, t_acik);
  CHECK(h1 != 0 && h1 == h2 && x_kapali == x2);  // belirlenimli
  CHECK(t_kapali == 0 && x_kapali > 1.0f);        // kutunun icinden gecti
  CHECK(y_kapali > 0.1f && y_kapali < 0.4f);      // zemine yine carpti (grup 1 - grup 0 acik)
  CHECK(t_acik > 0 && x_acik < 0.0f);             // pozitif kontrol: tablo acikken kutuya carpti
}
ENGINE_TEST(physics_collision_groups_reject_bad_input) {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(32u << 20, "gruplar2");
  Physics ph;
  PhysicsConfig cfg;
  cfg.threads = 1;
  CHECK(ph.init(sys, cfg));
  const BodyId b = ph.add_sphere(0.2f, {0, 1, 0}, true);
  CHECK(!ph.set_collision_group(b, Physics::kCollisionGroups));
  CHECK(!ph.set_collision_group(BodyId{}, 1));
  CHECK(!ph.set_groups_collide(0, Physics::kCollisionGroups, false));
  CHECK(!ph.set_groups_collide(0, 0, false)); // grupsuz cift kapatilamaz
  CHECK(ph.groups_collide(0, 0));
  CHECK(ph.set_collision_group(b, 3) && ph.collision_group(b) == 3);
  CHECK(ph.set_collision_group(b, 0) && ph.collision_group(b) == 0);
  ph.remove(b);
  CHECK(!ph.set_collision_group(b, 1)); // silinmis govde
  ph.shutdown();
}

// Donme kilidi (Geri bildirim #26): uzun dik kutunun UST kenarina hizli,
// agir bir kure carpar (oyunda: savrulan enkaz, carpisan birlik). Kilitli
// kutu itilir ama DONMEZ (w == 1); POZITIF KONTROL: ayni atis kilitsiz kutuyu
// eger/devirir — kilitlinin "dik kaldi" olcumu carpmanin
// zayifligindan gelmiyor. Egik kurulan kutu kilitlenince dik konuma doner.
static float donme_kosu(bool kilit, float *kutu_dx) {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(64u << 20, "donme");
  sys.reset();
  Physics ph;
  PhysicsConfig cfg;
  cfg.threads = 1;
  if (!ph.init(sys, cfg)) return -1;
  ph.add_box({20, 0.5f, 20}, {0, -0.5f, 0}, Quat::identity(), false);
  const BodyId kutu = ph.add_box({0.3f, 0.6f, 0.3f}, {0, 0.6f, 0}, Quat::identity(), true);
  if (kilit) CHECK(ph.lock_rotation(kutu, true) && ph.rotation_locked(kutu));
  for (int i = 0; i < 20; i++) ph.step(1.0f / 60.0f);
  const float x0 = ph.position(kutu).x;
  const BodyId top = ph.add_sphere(0.35f, {-2, 1.05f, 0}, true); // kutunun ust kenari hizasi
  ph.set_linear_velocity(top, {16, 0, 0});
  float en_dusuk_w = 1.0f;
  for (int i = 0; i < 120; i++) {
    ph.step(1.0f / 60.0f);
    const float w = std::fabs(ph.rotation(kutu).w);
    if (w < en_dusuk_w) en_dusuk_w = w;
  }
  *kutu_dx = ph.position(kutu).x - x0;
  ph.shutdown();
  return en_dusuk_w;
}
ENGINE_TEST(physics_lock_rotation_keeps_body_upright) {
  float dx_kilitli = 0, dx_serbest = 0;
  const float w_kilitli = donme_kosu(true, &dx_kilitli);
  const float w_serbest = donme_kosu(false, &dx_serbest);
  // en kucuk |w| = en buyuk egim: aci = 2 acos(w)
  std::printf("    [bilgi] donme kilidi: kilitli en kucuk |w| %.6f (itildi %.2f m); kilitsiz (pozitif kontrol) %.4f (~%.0f derece, %.2f m)\n",
              w_kilitli, dx_kilitli, w_serbest, 2.0 * std::acos((double)w_serbest) * 57.2958, dx_serbest);
  CHECK(w_kilitli > 0.99999f && dx_kilitli > 0.05f); // itildi ama donmedi
  CHECK(w_serbest < 0.99f);                          // pozitif kontrol: kilitsiz devrildi/egildi
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(32u << 20, "donme2");
  Physics ph;
  PhysicsConfig cfg;
  cfg.threads = 1;
  CHECK(ph.init(sys, cfg));
  const BodyId egik = ph.add_box({0.3f, 0.3f, 0.3f}, {0, 2, 0}, Quat::axis_angle({0, 0, 1}, 0.5f), true);
  const BodyId sabit = ph.add_box({0.3f, 0.3f, 0.3f}, {3, 2, 0}, Quat::identity(), false);
  CHECK(ph.lock_rotation(egik, true) && std::fabs(ph.rotation(egik).w) > 0.99999f);
  CHECK(!ph.lock_rotation(sabit, true) && !ph.rotation_locked(sabit)); // dinamik degil
  CHECK(ph.lock_rotation(egik, false) && !ph.rotation_locked(egik));
  ph.shutdown();
}

// --- Dunyayi sifirdan kurma (A6, 2026-10-18; Tuzaklar 8dg) --------------------
// Bolum gecisi sozlesmesi: ayni govdeler ayni sirayla eklenince sonuc GECMISTEN
// bagimsiz olmali. Jolt kimligi (indeks + sira no) bos yuva listesine ve yuva
// basina sira numarasina bagli; kopru carpisma/tetik olaylarini bu kimlige gore
// siraladigi icin oyunda bolum N'in sonucu onceki bolumlere bagli cikiyordu.
// Kapi: "gecmis + reset_world" dunyasi, taze dunyayla kimlik ve durum ozeti
// BIT-TAM ayni. POZITIF KONTROL: ayni gecmis, sifirlamasiz -> kimlikler farkli
// (kapinin olctugu sey gercekten gecmise bagli). Olculdu (RTX 5080 makinesi /
// Linux x86_64, 2026-10-18): sifirlamasiz kontrolde DURUM ozeti de farkli
// (de56e466... vs ec8fb10d...) — gecmis yalniz kimligi degil, Jolt'un cozum
// sirasini da degistiriyor; kapi yalniz kimlik farkini iddia eder.
namespace {
SystemArena &reset_arena() {
  static SystemArena a;
  if (a.capacity() == 0) a.reserve(64u << 20, "phys-reset");
  return a;
}
// Gecmis: 40 kutu kurulur, 10 adim, karisik sirayla silinir (dunyada govde kalmaz).
void reset_history(Physics &ph) {
  BodyId ids[40];
  for (int i = 0; i < 40; i++) ids[i] = ph.add_box({0.4f, 0.4f, 0.4f}, {(float)(i % 8), 3.0f + (float)(i / 8), 0}, Quat::identity(), true);
  for (int i = 0; i < 10; i++) ph.step(1.0f / 60.0f, 1);
  for (int i = 1; i < 40; i += 2) ph.remove(ids[i]);
  for (int i = 38; i >= 0; i -= 2) ph.remove(ids[i]);
}
// Bolum: zemin + 12 kutu; kimlik ozeti (FNV) + 120 adim sonra durum ozeti.
void reset_scene(Physics &ph, uint64_t *id_hash, uint64_t *state) {
  uint64_t h = 1469598103934665603ull;
  auto mix = [&h](uint32_t v) { h = (h ^ v) * 1099511628211ull; };
  mix(ph.add_box({20, 1, 20}, {0, -1, 0}, Quat::identity(), false).v);
  for (int i = 0; i < 12; i++) mix(ph.add_box({0.5f, 0.5f, 0.5f}, {(float)(i % 3) * 0.3f, 1.0f + (float)i * 1.05f, (float)(i % 2) * 0.2f}, Quat::identity(), true).v);
  for (int i = 0; i < 120; i++) ph.step(1.0f / 60.0f, 1);
  *id_hash = h;
  *state = ph.state_hash();
}
} // namespace

ENGINE_TEST(physics_reset_world_makes_history_irrelevant) {
  PhysicsConfig cfg;
  cfg.threads = 1;
  uint64_t id_taze = 0, st_taze = 0, id_sif = 0, st_sif = 0, id_ham = 0, st_ham = 0;
  {
    Physics ph;
    CHECK(ph.init(reset_arena(), cfg));
    reset_scene(ph, &id_taze, &st_taze);
    ph.shutdown();
  }
  bool red_govdeli = true, kabul = false;
  uint32_t sonra_govde = 99;
  {
    Physics ph;
    CHECK(ph.init(reset_arena(), cfg));
    const BodyId tek = ph.add_box({1, 1, 1}, {0, 5, 0}, Quat::identity(), true);
    red_govdeli = !ph.reset_world(); // govde varken REDDETMELI (hicbir sey degismez)
    CHECK(ph.stats().bodies == 1);
    ph.remove(tek);
    reset_history(ph);
    kabul = ph.reset_world();
    sonra_govde = ph.stats().bodies;
    reset_scene(ph, &id_sif, &st_sif);
    ph.shutdown();
  }
  {
    Physics ph; // POZITIF KONTROL: ayni gecmis, sifirlama YOK
    CHECK(ph.init(reset_arena(), cfg));
    reset_history(ph);
    reset_scene(ph, &id_ham, &st_ham);
    ph.shutdown();
  }
  std::printf("    [bilgi] kimlik/durum ozeti: taze %016llx/%016llx | gecmis+sifirla %016llx/%016llx | "
              "gecmis, sifirlamasiz (kontrol) %016llx/%016llx\n",
              (unsigned long long)id_taze, (unsigned long long)st_taze, (unsigned long long)id_sif, (unsigned long long)st_sif,
              (unsigned long long)id_ham, (unsigned long long)st_ham);
  CHECK(red_govdeli);
  CHECK(kabul && sonra_govde == 0);
  CHECK(id_sif == id_taze && st_sif == st_taze && st_taze != 0);
  CHECK(id_ham != id_taze); // kontrol: gecmis kimligi gercekten degistiriyor
}

// DURUM KAYDI (editor geri sarimi): 300 adimlik kutu yigini + karakter.
// Iddia: (1) 120. adimda alinan kayit 300'e gidip geri yuklenince ozet
// 120'dekiyle AYNI, (2) oradan 180 adim daha atilinca ozet ilk kosumun 300.
// adimdakiyle BIT ESIT (kayit temas onbellegini de tasir), (3) kucuk tampona yazma 0 doner, (4) govde eklenince
// kayit reddedilir, (5) POZITIF KONTROL: kaydin govde bolumundeki bir bayt
// bozulunca ya yukleme reddedilir ya da ozet farkli cikar — kayit gercekten
// durumu tasiyor (bos bir "basari" degil).
ENGINE_TEST(physics_save_restore_replays_bit_exact) {
  static SystemArena sys;
  if (sys.capacity() == 0) sys.reserve(16u << 20, "phys-kayit");
  static uint8_t kayit[256 * 1024];
  static uint8_t bozuk[256 * 1024];
  PhysicsConfig cfg;
  cfg.threads = 1;
  cfg.max_characters = 2;
  Physics ph;
  CHECK(ph.init(sys, cfg));
  ph.add_box({50, 1, 50}, {0, -1, 0}, Quat::identity(), false);
  BodyId ilk{};
  for (int x = 0; x < 4; x++)
    for (int y = 0; y < 4; y++)
      for (int z = 0; z < 4; z++)
        if (BodyId b = ph.add_box({0.5f, 0.5f, 0.5f}, {x * 1.1f - 1.65f, 2.0f + y * 1.2f, z * 1.1f - 1.65f + x * 0.05f}, Quat::identity(), true);
            !ilk.valid())
          ilk = b;
  CharacterConfig cc;
  cc.position = {6, 3, 0};
  const CharacterId ch = ph.add_character(cc);
  CHECK(ch.valid());
  ph.set_character_input(ch, {-1.5f, 0, 0}, false);
  uint64_t h120 = 0, h300 = 0;
  uint32_t n = 0;
  float ilk_y = 0;
  for (int i = 1; i <= 300; i++) {
    ph.step(1.0f / 60.0f, 1);
    if (i == 120) {
      h120 = ph.state_hash();
      n = ph.save_state(kayit, sizeof kayit);
      ilk_y = ph.position(ilk).y;
    }
  }
  h300 = ph.state_hash();
  CHECK(n > 0);
  CHECK(h120 != h300);
  uint8_t kucuk[64];
  CHECK(ph.save_state(kucuk, sizeof kucuk) == 0);
  std::memcpy(bozuk, kayit, n);
  CHECK(ph.restore_state(kayit, n));
  CHECK(ph.state_hash() == h120);
  for (int i = 121; i <= 300; i++) ph.step(1.0f / 60.0f, 1);
  const uint64_t h300b = ph.state_hash();
  CHECK(h300b == h300);
  std::printf("    [bilgi] kayit %u B (65 govde + 1 karakter, 120. adim); geri yukleyip 180 adim: ozet %016llx = %016llx\n", n,
              (unsigned long long)h300b, (unsigned long long)h300);
  // Pozitif kontrol: kayitta ilk kutunun 120. adimdaki y konumunun baytlarini
  // bul ve boz — geri yuklenen dunya o kutuyu BASKA yerde gostermeli. (Rastgele
  // bir bayt yetmez: hiz/uyku/temas baytlari konum ozetini degistirmeyebilir.)
  uint32_t yer = 0, bulunan = 0;
  for (uint32_t k = 0; k + 4 <= n; k++)
    if (std::memcmp(bozuk + k, &ilk_y, 4) == 0) { yer = k; bulunan++; }
  CHECK(bulunan >= 1);
  float boz_y = ilk_y + 3.0f;
  std::memcpy(bozuk + yer, &boz_y, 4);
  const bool yuklendi = ph.restore_state(bozuk, n);
  const bool farkli = yuklendi && ph.state_hash() != h120;
  std::printf("    [bilgi] bozuk kayit (ilk kutunun y'si, %u eslesme, ofset %u): %s, ozet %s\n", bulunan, yer,
              yuklendi ? "yuklendi" : "REDDEDILDI", farkli ? "farkli (kayit durumu tasiyor)" : "AYNI");
  CHECK(farkli);
  // Govde kumesi degisince reddedilir.
  CHECK(ph.restore_state(kayit, n));
  ph.add_box({0.5f, 0.5f, 0.5f}, {0, 10, 0}, Quat::identity(), true);
  CHECK(!ph.restore_state(kayit, n));
  ph.shutdown();
}
