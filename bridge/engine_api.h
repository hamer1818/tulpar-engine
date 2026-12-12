// L6 BRIDGE — Tulpar betikleri icin motorun C ABI yuzu (PLAN L5: oyun mantigi
// Tulpar'da, ayni ikilide, script siniri yok). Duz skalerler (int / double /
// const char*), struct yok, callback yok: Tulpar'in bugunku FFI'si bunu tasir.
// Tulpar tarafi: motor TulparLang'e bir YEREL EKLENTI olarak baglanir (K303,
// 2026-10-02): derleyici tulpar/generated/tulpar-ext.json'daki imzalarla bu
// fonksiyonlari DOGRUDAN cagirir (arada VMValue katmani yok; tip uyumunu
// bridge/tulpar_abi.cpp derlemede kilitler). tulpar/engine.tpr ergonomik
// sarmalayicidir. Bkz. docs/KOPRU.md §2.1.
//
// Tek ornek (global motor baglami): teng_init -> [teng_frame_begin ... teng_frame_end]* -> teng_shutdown.
// Kapanis her seyi birakir ve kopru durumunu sifirlar: ayni surecte yeni bir
// teng_init sifirdan kurar (Tuzaklar 8ct). Kurulum oncesi ayarlar (eng_bloom,
// eng_set_headless, eng_gravity, kamera, tema) oturuma tasinmaz, her
// kurulumdan once yeniden verilir; onceki oturumun id'leri yeni oturumda olu.
// Her cagri loglanir (TULPAR_ENGINE_LOG=0 sessiz, 1 bilgi (vars.), 2 ayrinti, 3 iz: her cagri);
// hata her seviyede basilir ve son 64 satirlik halka `teng_shutdown`/cokmede dokulur.
// Basliksiz kip: TULPAR_ENGINE_HEADLESS=N (N kare, offscreen) + TULPAR_ENGINE_OUT=x.ppm.
//
// Kimlikler: varlik id'si nesil etiketli tamsayi ((nesil<<16)|yuva), 0 = gecersiz.
// Renkler: paketlenmis 0xRRGGBBAA (tame ile ayni), yazar rengi sRGB.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// --- yasam dongusu ---------------------------------------------------------
int teng_init(const char *title, int width, int height); // 1 basari
int teng_running(void);
void teng_close(void);
void teng_shutdown(void);
int teng_frame_begin(void); // girdi + zaman; 0 = pencere yok (arka plan), yine de frame_end cagrilir
void teng_frame_end(void);  // sim (sabit adim) + cizim + sunum
double teng_dt(void);
// Kare ici C++ ayirma (AllocGate, operator new sayaci; Geri bildirim #13).
// teng_alloc_gate_on: sayac bu ikiliye bagli mi (kurulumda yoklanir; degilse
// asagidakiler 0 ve kapanis raporu "OLCULMEDI"). teng_alloc_count: surec
// boyunca toplam operator new. teng_frame_allocs: son KAPANMIS karede motorun
// KENDI CPU ayirmasi (frame_begin + frame_end; betik kancalari, GPU/surucu
// bolumu ve oyun kodu haric; GPU/surucu kapanis raporunda ayri kova).
// teng_frame_allocs_total: kare 6'dan beri motor toplami ("kare ici 0" kapisi).
int teng_alloc_gate_on(void);
double teng_alloc_count(void);
int teng_frame_allocs(void);
double teng_frame_allocs_total(void);
double teng_time(void);
int teng_frame(void);
double teng_fps(void);
// Fizik duraklatma + zaman olcegi (Geri bildirim #10). Duraklatma sabit adim
// birikimini DONDURUR (sim::FixedStep): durakliyken sim adimi yok (govdeler,
// karakterler, sahne parcaciklari durur; temas/tetik olayi gelmez), devam edince
// kalinan yerden surer — duraklatilmis kosu duraklamasiz kosuyla BIT-TAM ayni
// sonuca varir. Oyun mantigi, cizim, arayuz, ses calismaya devam eder (dt/time
// gercek zaman). Olcek kare suresine uygulanir, adima DEGIL (0.5 = agir cekim,
// 0 = donmus; belirlenim bozulmaz). Motor kurulmadan da cagrilabilir.
void teng_physics_pause(int paused);
int teng_physics_paused(void);
// Elle sim adimi (N2b): steps >= 0 -> elle kip, sonraki karede TAM steps adim (kare suresi/olcek okunmaz,
// kare basina en cok 64); steps < 0 -> normal kip. Kilit adimli ag oyununda iki esin adim dizisi ayni olsun diye.
int teng_physics_steps(int steps);
int teng_physics_manual(void);
// Tek biriktirici (F6): oyun tik'i ve fizik ayni sayactan. hz>0 acar (fizik adimi 1/hz, birikim 0'dan,
// max_steps olcek 1'de kare basina tavan), hz<=0 kapatir. teng_sim_ticks: bu karenin tik sayisi (ilk
// cagrida hesaplanir; kare sonunda TAM o kadar fizik adimi). teng_sim_dropped: tavanda atilan tik toplami.
int teng_sim_fixed(int hz, int max_steps);
int teng_sim_ticks(void);
int teng_sim_dropped(void);
int teng_physics_reset(void); // sahne bosken: Jolt dunyasi + sabit adim birikimi sifirdan (bolum gecisi belirlenimi)
void teng_time_scale(double scale); // 0..4 (disi kirpilir + HATA)
double teng_time_scale_get(void);
int teng_sim_tick(void); // atilan sim adimi sayisi (durakliyken artmaz)
int teng_width(void);
int teng_height(void);
int teng_headless(void); // 1: pencere yok (TULPAR_ENGINE_HEADLESS)
void teng_set_headless(int frames, const char *out_ppm); // init'ten once; env'i ezer
void teng_log(const char *msg);      // betikten log: [tpr] onekiyle ayni akisa
void teng_log_level(int level);      // 0..3
int teng_screenshot(const char *path); // son kare PPM (yalniz headless/offscreen); 1 basari
const char *teng_gpu_name(void);
const char *teng_last_error(void);
int teng_error_count(void);   // loglanan HATA sayisi (dogrulama kapilari icin)
int teng_warning_count(void); // loglanan UYARI sayisi
int teng_log_truncated(void); // 1024 bayti asip kesilen (" ...[kesildi +N bayt]" ile biten) log satiri

// --- dunya / kamera --------------------------------------------------------
void teng_gravity(double gx, double gy, double gz); // init'ten once etkili
// Parlama (bloom): init'ten ONCE acilir; esik/yogunluk kare icinde de degisir.
void teng_bloom(int enable, double threshold, double intensity);
int teng_bloom_on(void);
// Sahne karartma (Geri bildirim #16): 0..1, 1 = normal. 3B sahne koyulur, arayuz
// KARARTILMAZ. Parlama aciksa compose gecisinin poz carpani (ek bedel yok);
// kapaliysa tek tam ekran harmanli dortgen (yedek, sayilir). Duraklat/ayar
// ekraninda oyunun tam ekran yari saydam dortgeni yerine.
void teng_scene_dim(double f);
// Oyunun kendi tam ekran YARI SAYDAM arayuz katmani olan kare sayisi (TBDR'de
// pahali; kapanis raporu ve ilk gorulusteki bilgi satiri da soyler).
int teng_ui_fullscreen_blends(void);
// Ic cozunurluk olcegi (renderer::set_render_scale; dinamik cozunurluk). Sahne
// 0.5..1.0 olcekte ic HDR hedefe cizilir, birlestirme tam ekrana buyutur;
// 2B arayuz tam cozunurlukte kalir. Ic hedef = parlama acik (teng_bloom,
// init oncesi); yoksa 1.0 doner ve UYARI sayar. Donus: uygulanan olcek.
double teng_render_scale(double scale);
// Yonlu isik golgesi ac/kapa (grafik ayari, 2026-10-13): kapaliyken golge gecisi
// KAYDEDILMEZ ve ornekleme kapanir. Golge kaynagi kurulumda yoksa acma istegi UYARI
// sayar ve 0 doner. Donus: golge su an acik mi. eng_init sonrasi, kare disinda.
int teng_shadows(int on);
void teng_sun(double dx, double dy, double dz, double diffuse);
void teng_ambient(int64_t color);
void teng_shadow_volume(double cx, double cy, double cz, double radius, double depth);
void teng_camera(double ex, double ey, double ez, double tx, double ty, double tz);
void teng_camera_orbit(double tx, double ty, double tz, double yaw, double pitch, double radius);
// Dikey gorus acisi (derece, 10..120; varsayilan 51.43 = pi/3.5). Ekran isini ve
// dunya->ekran AYNI degeri kullanir: oyun izdusumu kopyalamasin (Geri bildirim #12).
void teng_camera_fov(double deg);
double teng_camera_fov_get(void);
// Yatay kamera aynasi (ag 1v1 katilani kendi kalesini solda gorsun): 3B sahne
// ekranda soldan saga cevrilir, HUD/metin cevrilmez; teng_screen_ray / teng_pick /
// teng_world_to_screen ayni aynayi kullanir (dokunus ve izdusum tutarli).
// 1 = ayna acik; 0 = kapali ya da acilamadi (sarimi ters boru hatlari, hata loglanir).
int teng_camera_mirror(int on);
int teng_camera_mirror_get(void);
// H5: sahne ruzgari (x,z) dunya noktasinda: hesapla (1 = sahnede ruzgar var), sonra teng_wind_x / teng_wind_z (m/s,
// yatay). Parcaciklari surukleyen alanin AYNISI ve ayni an.
int teng_wind(double x, double z);
double teng_wind_x(void);
double teng_wind_z(void);
// G3: betikten parcacik. Gorunus sahnedeki parcacik bileseninden (editorde tasarlanir); `i` sahne dizini
// (teng_scene_find), varligin parcacik bileseni yoksa HATA + 0. burst: `count` (1..havuz) parcacigi bir anda
// dogurur — varligin yerinde ya da _at ile verilen dunya noktasinda; gercekten doganlarin sayisini dondurur
// (havuz dolunca az: sahne basina bir kez UYARI). rate: surekli yayma hizi (parcacik/sn) ezmesi; 0 sustur, <0
// sahnedeki degere don. alive: canli parcacik sayisi (sahne + betik, tek havuz).
int teng_particle_burst(int i, int count);
int teng_particle_burst_at(int i, int count, double x, double y, double z);
int teng_particle_rate(int i, double rate);
int teng_particle_alive(void);
// Ekran noktasindan (teng_width/teng_height pikseli = dokunma/fare koordinati,
// sol ust 0,0) dunyaya isin: hesapla (1 basari), sonra _ox.._dz oku (birim yon).
int teng_screen_ray(double sx, double sy);
double teng_screen_ray_ox(void);
double teng_screen_ray_oy(void);
double teng_screen_ray_oz(void);
double teng_screen_ray_dx(void);
double teng_screen_ray_dy(void);
double teng_screen_ray_dz(void);
// Secme: ekran isini + teng_raycast. Donus mesafe (-1 iska); carpilan varlik
// teng_ray_id / teng_ray_scene, nokta teng_ray_x.. (son isin testiyle ayni).
double teng_pick(double sx, double sy, double max_dist);
// Dunya -> ekran: 1 = kameranin onunde VE ekran icinde; koordinat teng_screen_x/y
// (arkadaysa -1). Can cubugu, isaret, dokunma hedefi icin.
int teng_world_to_screen(double x, double y, double z);
double teng_screen_x(void);
double teng_screen_y(void);
double teng_camera_x(void);
double teng_camera_y(void);
double teng_camera_z(void);

// --- derlenmis sahne (.sahneb) ----------------------------------------------
int teng_scene_load(const char *path); // 1 basari; govdeler fizige girer, dunya ayarlari uygulanir
int teng_scene_unload(void);           // govdeleri fizikten cikarir, cizimi durdurur; sonra yeniden yuklenebilir (bolum gecisi)
int teng_scene_loaded(void);
int teng_scene_count(void);
int teng_scene_find(const char *name); // -1 yok
double teng_scene_x(int i);
double teng_scene_y(int i);
double teng_scene_z(int i);
const char *teng_scene_name(int i);
// Varliga atanmis .tpr yolu. Motor betigi CALISTIRMAZ (callback FFI yok): bu
// bir "yokla ve dallan" erisimcisi — carpisma halkasi ve eng_nav_near_* ile
// ayni kalip. Betik bileseni yoksa "" (nullptr DEGIL: ailenin kurali) ve bu
// bir HATA degildir; sinir disi indeks hata sayacini artirir.
// Donen isaretci blob'un metin tablosunu gosterir; uretilmis baglama zaten
// VM'e KOPYALIYOR (tm_make_str), yani omru cagri ile sinirli.
const char *teng_scene_script(int i);
// --- nesne OZELLIKLERI (E4): editorde varliga verilen degerler ---------------
// Tasarimci ayni betigi on varliga verir, her birine kendi degerini yazar
// (can = 250, hiz = 5, devriye noktasi). Blob YALNIZ ustune yazilanlari tasir;
// varsayilan BETIGIN KODUNDA yasar ve cagriya `def` olarak gelir. Ustune
// yazilmamissa `def` DEGISMEDEN doner ve bu HATA DEGILDIR (olagan durum).
// HATA (sayac artar, `def` doner): sinir disi / sahnesiz indeks; ad 23
// karakterden uzun ya da [a-z0-9_] disi (editor boyle bir ad YAZAMAZ, yani o
// cagri hicbir zaman eslesmez — sessiz kalsaydi yazim hatasi "tasarimci deger
// girmedi" gibi gorunurdu); tur uyusmazligi (`tam` bir ozelligi nokta olarak
// okumak gibi).
// OKUMA ZAMANI: dogum aninda (<ad>_baslat), kare icinde DEGIL. Degerler blob
// yuklenince degismez; her cagri aralik icinde ada gore tarar (<= 16 kayit).
// Kare icinde ayirma yok (AllocGate ile olculdu, test_bridge 4.8). Maliyet:
// bkz. docs/KOPRU.md 7.11 (olculen ns/okuma).
double teng_scene_prop_num(int i, const char *name, double def);  // sayi
int teng_scene_prop_int(int i, const char *name, int def);        // tam
int teng_scene_prop_flag(int i, const char *name, int def);       // bayrak: ustune yazilmissa 0|1
// nokta: "hesapla sonra oku" (tek cagri uc deger donduremez). (lx, ly, lz)
// betigin varsayilan YEREL ofsetidir. Donus 1: deger sahneden (ustune
// yazilmis; blob'daki DUNYA degeri), 0: varsayilan — o da AYNI kuralla dunyaya
// cevrilir (varligin blob'daki YAZAR konumu + donusu; olcek yok,
// SceneBlobView::point_world = derleyicinin scene_prop_point_world'u). Yani
// varsayilan ile ustune yazilmis nokta ayni yerel ofsetten ayni dunya noktasini
// verir. Nokta YAZAR pozuna gore: dinamik bir varlik yurumus olsa da devriye
// noktasi tasarimcinin koydugu yerde kalir. Sinir disi indekste cevrilemez:
// px/py/pz = (lx, ly, lz) oldugu gibi.
int teng_scene_prop_point(int i, const char *name, double lx, double ly, double lz);
double teng_scene_prop_px(void); // son teng_scene_prop_point sonucu (dunya)
double teng_scene_prop_py(void);
double teng_scene_prop_pz(void);
int teng_scene_prop_has(int i, const char *name); // ustune yazilmis mi (herhangi tur)

// --- MOTOR -> TULPAR: betik yasam dongusu ----------------------------------
// Kopru bugune kadar TEK YONLUYDU (Tulpar cagirir, motor cevap verir) ve bunun
// sebebi FFI'nin callback tasimamasiydi. Bu yon TULPAR TARAFINDAN kuruluyor:
// dil tarafi zaten bir fonksiyonu ADIYLA cozup cagirabiliyor (`call()`),
// motorun ihtiyaci olan tek sey o yetenege duz C uzerinden erisim.
//
// Motor burada Tulpar TIPI GORMUYOR — iki islev isaretcisi, `const char*` ve
// `double`. Dil tarafi degisirse (VMValue yerlesimi, GC) motor derlemesi
// etkilenmez; sozlesme bu iki imzada duruyor.
typedef struct TengScriptVm {
  // Boyle bir Tulpar fonksiyonu VAR mi. Motor bunu YUKLEME aninda soruyor ve
  // cevabi varlik basina sakliyor: eksik bir kanca her karede degil BIR KEZ
  // bildirilmeli, yoksa gunluk 60 Hz ile dolar.
  int (*has)(const char *fn);
  // Cagir. argc <= 8 (Tulpar'in dinamik cagri tavani). Donus: cagrildi mi.
  int (*call)(const char *fn, const double *args, int argc);
  // --- HIZLI YOL (istege bagli; SONA eklendi) ------------------------------
  // `resolve` adi YUKLEMEDE bir kez cozer: donus opak bir giris noktasi
  // (nullptr = yok), `*arity` onun parametre sayisi (-1 = bilinmiyor; o zaman
  // argc'ye guvenilir). `invoke` onu kare icinde ADSIZ cagirir: ad kurma yok,
  // hash yok, ayirma yok. Eksik parametre VOID ile doldurulur, fazlasi duser.
  // Neden: `call` yolu Tulpar'da adi HER CAGRIDA yeni bir dizgiye kopyaliyor
  // (72 bayt). Olculdu (2026-09-25, RTX 5080 + Ryzen 7 9800X3D masaustu, 200
  // bos kanca, tools/kanca_olcumu.py): eski yol kanca basina ~52-68 ns; kare
  // bellegi (engine.tpr, #56) dizgiyi kare sonunda geri sariyor, kapaliyken
  // (TULPAR_KARE_BELLEK=0) ya da kare disi cagrida kare basina +14.4 KB
  // KALICI. Bu yol ~4.5-9 ns, iki durumda da kancaya dusen buyume 0.
  // Bu iki alan YALNIZ teng_set_script_vm_v2 ile kurulan VM'de okunur (asagi
  // bak); ikisi birden verilmeli, biri null ise eski yol (`{has, call}` ile
  // kurulan sahte VM'ler). Kancayi cozen VM kurulumdan sonra DEGISIRSE
  // saklanan isaretci o VM'e verilmez: cagri yeni VM'in `call`una ADIYLA
  // gider (eski yolun davranisi).
  void *(*resolve)(const char *fn, int *arity);
  int (*invoke)(void *fn, int arity, const double *args, int argc);
} TengScriptVm;
// Tulpar tarafi bunu eng_init sirasinda BIR KEZ kuruyor. nullptr: betik
// yasam dongusu KAPALI (motor yalnizca atamayi tasir — eski davranis).
// ISARETCI KOPYALANMAZ: gosterdigi yapi, kaldirilana (nullptr) ya da motor
// kapanana kadar YASAMALI — statik depolama. Tulpar yapistiricisi
// (bridge/tulpar_kopru.cpp) statik bir kTulparVm veriyor; yiginda duran bir
// yapi vermek, kapsamdan cikinca her kare cop isaretci cagirir.
void teng_set_script_vm(const TengScriptVm *vm);
// SURUM KAYMASINA KARSI iki kurulum. teng_set_script_vm yapinin YALNIZ ilk iki
// alanini (has, call) okur: resolve/invoke'u bilmeyen ESKI bir baglama (2
// alanli kEngScriptVm; motordan once kurulmus bir derleyicinin
// libtulpar_runtime'i) yeni motor arsiviyle linklenirse motor o yapinin
// SONUNDAKI bellegi isaretci diye okumasin. Dort alani okuyan kurulum bu;
// uretilmis baglama bunu cagirir. Eski motor arsivinde sembol YOK, yani yeni
// baglama + eski motor link'te ADIYLA duser (sessiz degil).
void teng_set_script_vm_v2(const TengScriptVm *vm);
// Betik kancalarinin kosup kosmadigi. Kapali oldugunda (VM kurulmamis ya da
// sahnede betik yok) 0. Kapilar bunu okuyor.
int teng_script_hooks_active(void);
// Kac betik kancasi cagrildi (baslat + guncelle toplami). Kapi sayaci.
int teng_script_call_count(void);
// Cozulemeyen kanca sayisi: betik atanmis ama fonksiyon ikilide YOK. Sessiz
// kalmasi en tehlikeli durum — nesne hicbir sey yapmaz ve sebebi gorunmez.
int teng_script_missing_count(void);
// "Atanmamis" ile "atanmis ama KAPALI" ayri olgular: ikisini bos metne
// dusurmek, tasarimcinin kapattigi bir betigi gorunmez yapardi.
int teng_scene_script_enabled(int i); // bileseni yoksa 0

// --- KODLA uretilen varliga betik baglama ------------------------------------
// Sahnedeki `betik "davranis/x.tpr"` atamasinin KOD ikizi. Kopru varligina
// (kutu, kure, karakter, tetik, model ...) bir davranis baglanir; motor
// kancalari sahne kancalariyla AYNI yerde ve AYNI asama sirasiyla cagirir
// (teng_frame_end, sim adimlarindan SONRA: tetik -> carpisma -> guncelle; her
// asamada once sahne kancalari, sonra bunlar). Fark: `id` KOPRU id'si.
//
//   <ad>_baslat(id)                                            baglaninca, HEMEN
//   <ad>_guncelle(id, dt)                                      her kare, YUVA sirasi
//   <ad>_carpisma(id, diger, olay, x, y, z, hiz, diger_sahne)  her temas olayi (yuva sirasi)
//   <ad>_tetik_girdi/_tetik_cikti(id, diger, diger_sahne)      varlik bir TETIKse: biri girdi/cikti
//   <ad>_bolge_girdi/_bolge_cikti(id, bolge, bolge_sahne)      varlik bir tetige girdi/cikti
//   <ad>_bitir(id)                                             coz / sil / yeniden bagla / kapanis
//
// Kimlik kurali: ikinci arguman (`diger`, `bolge`) `id` ile AYNI uzayda — kopru
// id'si, 0 = kopru varligi degil; SON arguman ayni tarafin SAHNE dizini, -1 =
// sahne varligi degil. Sondaki arguman istege bagli: Tulpar'in dinamik cagrisi
// fazla argumani dusurur, betik `(id, diger)` yazabilir.
// Her `_baslat`a TAM BIR `_bitir`: coz, sil, ikinci baglama (ONCEKININ bitir'i,
// sonra yenisinin baslat'i) ve kapanis hepsi bitir cagirir; bitir sirasinda
// varlik HALA canli (sorgulanabilir), baglanti ise coktan kaldirilmistir.
// Ad: "davranis/dusman.tpr" ya da "dusman" -> taban "dusman" (sahneyle ayni kural).
// Olu id her ucunde HATA + 0/"". id 0: baglamada HATA (cogu zaman basarisiz bir
// uretimin donusu), coz/ad'da sessiz 0/"" (ailenin "0 = yok" kurali; kanca
// icinde `betik_adi(diger)` diger = 0 iken cagrilabilsin).
int teng_script_attach(int id, const char *name); // 1 baglandi; 0 reddedildi (sebep HATA olarak logda; onceki baglanti degismez)
int teng_script_detach(int id);                   // 1 cozuldu (_bitir cagrildi); 0 bagli betik yoktu (hata degil)
const char *teng_script_name(int id);             // bagli betigin taban adi; yoksa "" (hata degil)
int teng_script_count(void);                      // betik bagli kopru varligi sayisi

// --- teshis: govde -> varlik eslemesi (SPEC'te YOK; C++ kapilari icin) -------
// Carpisma/tetik/isin sonuclarindaki Jolt govdesinden kopru varligina ve sahne
// dizinine gecis govde INDEKSIYLE O(1) (kopru init'te fizigin govde tavani
// kadar tablo ayirir). TULPAR_ENGINE_GOVDE_DENETIM=1 (teng_init'te okunur):
// her esleme sorgusu eski dogrusal taramayla da yapilir, fark HATA loglar.
// Denetim yalniz GOZLER: donen deger yine eslemeninkidir.
int teng_body_map_audit_checks(void);     // denetlenen sorgu sayisi (denetim kapaliyken 0)
int teng_body_map_audit_mismatches(void); // esleme != tarama sayisi
// YALNIZ TEST (pozitif kontrol): varligin govdesinin esleme girdisini boz /
// ikinci cagri geri al (XOR). 1 = girdi vardi ve degisti.
int teng_debug_body_map_corrupt(int id);
// Sahne govdeleri okunur DEGIL, itilebilir de: dinamik olmayan varlikta hata
// loglanir ve cagri yok sayilir (sessiz yutma yok).
double teng_scene_vx(int i);
double teng_scene_vy(int i);
double teng_scene_vz(int i);
int teng_scene_is_dynamic(int i);
// Sahne varligini GIZLE/GOSTER: gizli varlik cizilmez, isigi eklenmez, govdesi
// fizik dunyasindan cikar (carpismaz, isin gormez). Sahne yeniden yuklenince
// hepsi gorunur. Olcek (dunya), ilkel rengi (0xRRGGBB, 0 = cizim yok) ve
// ilkel yuvasi (content/primitives.hpp; -1 = ilkel degil) okunur: oyun yikilan
// parcanin yerine ayni boy ve renkte fizik parcalari kurabilsin.
int teng_scene_set_visible(int i, int visible);
int teng_scene_visible(int i);
int teng_scene_set_drawn(int i, int drawn);
int teng_scene_drawn(int i);
// A8: sahne varliginin animatoru (.sahne `animator` satiri) — betikten tetik / sayi parametresi / gecerli durum. Animator yoksa ya da
// o adla o turde parametre yoksa HATA + 0. hiz/dikey hareketten her adim yeniden yazilir (betikten verilen deger bir adim yasar).
int teng_scene_animator_trigger(int i, const char *name);
int teng_scene_animator_param(int i, const char *name, double v);
const char *teng_scene_animator_state(int i);
const char *teng_scene_animator_event(int i);   // A4/3b: sahne animatoru olay kuyrugundan en eski olay ("" = bos)
// Sahnenin KAMERA / SES bilesenleri (blob v10, EDITOR-UYGULAMA-PLANI U9). Sahne yuklenince ilk
// kamera uygulanir, dongulu sesler baslar (cihaz aciksa); bunlar baska kameraya gecer / tek
// seferlik sesi calar. Bilesen yoksa hata loglanir ve 0 doner.
int teng_scene_camera_use(int i);
int teng_scene_sound_play(int i);
double teng_scene_sx(int i);
double teng_scene_sy(int i);
double teng_scene_sz(int i);
int teng_scene_tint(int i);
int teng_scene_primitive(int i);
void teng_scene_set_velocity(int i, double vx, double vy, double vz);
void teng_scene_impulse(int i, double ix, double iy, double iz); // hiz += i
// Sahne varligini TASI / DONDUR (U10 B4b: "Dondur", "Yukari-asagi salla" hazir davranislari). Govdesiz, sabit
// govdeli ve tetik varliklar icin; cizim, isik, parcacik, 3B ses birlikte gider. Sabit govde yerinde isinlanir
// (ustundekileri itmez). DINAMIK govdeli varlik ve karakter HATA + 0: onlari fizik tasir (hiz / karakter_yuru).
// Donus derece, editorun kurali (Rz*Ry*Rx). teng_scene_rotate DUNYA eksenlerinde ekler (x, y, z sirasiyla).
// Cocuklar birlikte gelmez. Sahne yeniden yuklenince hepsi yazarin yerine doner.
int teng_scene_set_pos(int i, double x, double y, double z);
int teng_scene_set_rot(int i, double rx_deg, double ry_deg, double rz_deg);
int teng_scene_rotate(int i, double dx_deg, double dy_deg, double dz_deg);
// Yazarin (editorde yerlestirilen) konumu: tasinsa da degismez. Salla gibi "yerinin cevresinde" davranislar icin.
double teng_scene_home_x(int i);
double teng_scene_home_y(int i);
double teng_scene_home_z(int i);
// Sahne karakterleri: editordeki "Karakter Kontrolcusu" bileseni sahne
// yuklenince karakter olarak dogar (ayni varlikta govde bileseni varsa o
// dogurulmaz). Kapsul yazar konumuna ORTALI: teng_scene_x/y/z MERKEZI verir
// (koprunun kendi karakteri ise ayak tabanini). teng_scene_vx/vy/vz karakter
// hizini okur; teng_scene_set_velocity / teng_scene_impulse karakterde HATA.
int teng_scene_is_character(int i);
void teng_scene_character_move(int i, double vx, double vz, int jump); // yatay istek KALICI, jump kenar-tetikli
int teng_scene_character_grounded(int i);
void teng_scene_character_set_jump(int i, double speed);

// --- varliklar (kopru sahibi) ------------------------------------------------
int teng_spawn_box(double x, double y, double z, double hx, double hy, double hz, int dynamic, int64_t color);
int teng_spawn_sphere(double x, double y, double z, double radius, int dynamic, int64_t color);
int teng_spawn_ground(double half_size, int64_t color); // dama dokulu duzlem + ince sabit kutu govde
// KINEMATIK govde (Geri bildirim #11): hareket ettirilir, dinamik govdeleri iter
// ve onlarla carpisir; kuvvet, yercekimi, carpma onu ETKILEMEZ. Hareket:
// teng_kinematic_move (hedef; bu karenin sim adimlarina dagitilir, hiz turetilir
// -> itme dogru; hedef gelmeyen karede durur) ya da teng_set_velocity (sabit hiz,
// hareketli platform). teng_set_pos ISINLAR (yerinde, hiz sifir). teng_impulse HATA.
int teng_spawn_kinematic_box(double x, double y, double z, double hx, double hy, double hz, int64_t color);
int teng_spawn_kinematic_sphere(double x, double y, double z, double radius, int64_t color);
void teng_kinematic_move(int id, double x, double y, double z);
int teng_is_kinematic(int id);
// CARPISMA GRUPLARI (Geri bildirim #25): govde bir gruba (0..15) girer; iki
// grubun cifti kapaliysa govdeleri HIC temas kurmaz (tepki yok, temas/tetik
// olayi yok; icinden gecer). Grup 0 varsayilan (grup atanmamis her sey: sahne,
// zemin), tablo baslangicta hepsi ACIK. (0, 0) kapatilamaz. Ornek: takim
// mermisi kendi birliklerinden gecer, dusmana ve zemine carpar. Isin testi ve
// secme gruplari gormez. teng_init tabloyu sifirlar; sahne bosaltmak sifirlamaz.
int teng_collision_group(int id, int group);        // 1 = yazildi
int teng_collision_group_of(int id);
int teng_collision_pair(int a, int b, int collide); // 1 = yazildi
int teng_collision_pair_on(int a, int b);
// DONME KILIDI (Geri bildirim #26): dinamik govde oteleme serbest, donmez
// (devrilmez; kilitlenince dik konuma doner). Ustune govdesiz parca (kafa,
// kalkan) tasiyan birlik icin: devrilen govdenin parcalari icine gecerdi.
// Isinlanip yeniden kurulan govdede korunur. Dinamik olmayan varlik: HATA, 0.
int teng_lock_rotation(int id, int lock);
// Kopru varligini GIZLE/GOSTER: gizli varlik cizilmez (isik varliginin isigi da
// eklenmez); fizik govdesi aynen kalir (carpisir, isin gorur, olaylar gelir).
// Ornek: fizik govdesi kutu/kure, gorunen yuz ise ustune konan iskeletli karakter.
void teng_set_visible(int id, int visible);
int teng_visible(int id);
// Cizilen dikey boy (m): model = olcek x model sinir kutusu yuksekligi, kutu 2*hy*olcek,
// kure/karakter cap x olcek; gizli varlik ve isik 0. Oyunun gorunurluk kapisi icin: gorsel
// olcek GERCEKTEN cizim boyuna donustu mu (boss 0.1 x boy'da kaliyordu, Tuzaklar 8df).
double teng_drawn_height(int id);
int teng_rotation_locked(int id);
// Tetik (bolge) hacimleri: GORUNMEZ, carpisma tepkisi yok, yakinlik
// sorgularinda (teng_overlap/nearest) hedef degil. Icine giren/cikan govdeler
// teng_trigger_* kuyrugunda. teng_set_pos/teng_set_yaw tetigi TASIR (yeniden
// kurmaz; kurmak icerde duran govde icin sahte "girdi" uretirdi).
int teng_spawn_trigger_box(double x, double y, double z, double hx, double hy, double hz);
int teng_spawn_trigger_sphere(double x, double y, double z, double radius);
// Karakter denetleyicisi: sanal kapsul (rampada kaymaz, 0.4 m basamak cikar,
// zemine yapisir, dinamik govdeleri en cok 100 N ile iter). Konum AYAK
// TABANI; teng_x/y/z, teng_vx/vy/vz, teng_set_pos (isinla, hiz sifir),
// teng_despawn, yakinlik ve isin sorgulari karakterde de calisir; isin
// karaktere CARPAR (ic govde), tetikler onu gorur. teng_set_velocity /
// teng_impulse karakterde HATA: hizi teng_character_move verir.
int teng_spawn_character(double x, double y, double z, double radius, double height, int64_t color); // boy > 2*yaricap
void teng_character_move(int id, double vx, double vz, int jump); // yatay istek KALICI (durmak icin 0,0); jump kenar-tetikli
int teng_character_grounded(int id);
int teng_character_ground_state(int id); // 0 zeminde, 1 dik yamac (kayar), 2 desteksiz, 3 havada
void teng_character_set_jump(int id, double speed); // ziplama hizi m/s (varsayilan 4.0)
int teng_load_model(const char *path);                  // glTF; -1 hata
// --- morph target (A5) --------------------------------------------------------------------------------------------------
// glTF morph hedefleri (POSITION farki), iskeletsiz mesh'te. Hedef t = glTF weights[t] (en cok 8). Normaller taban kalir; morph'lu mesh LOD'suz cizilir.
// Agirlik tavani yok ([0,1] disi "abartma" gecerli). Havuz 16 varlik; dolunca varlik taban sekille kalir ve teng_morph_rejected sayar.
int teng_model_morph_count(int asset);                        // modelin en cok hedefli mesh'inin hedef sayisi (0 = morph yok)
void teng_morph_weight(int id, int target, double w);         // hata: model varligi degil / hedef yok / NaN / havuz dolu
double teng_morph_get(int id, int target);
int teng_morph_rejected(void);                                // havuz/mesh tavani yuzunden reddedilen morph sayisi
// A7 (2026-11-22): calisma aninda LOD mesafesi (model basina; .ayar lod1/lod2'yi ezer). 0 = varsayilan esik. lod2 < lod1 (ikisi de
// > 0), negatif ya da NaN: hata + 0 doner, model degismez. Etki bir sonraki cizimde.
int teng_model_lod(int asset, double lod1, double lod2);
// Cihaz sinifi (0 dusuk / 1 orta / 2 yuksek; GPU adindan, content/device_tier) ve o sinifin iskeletli kose butcesi (kare basina);
// teng_skin_verts: son karede cizilen iskeletli kose (LOD secilmisse secilen seviye). Oyun butceye gore LOD'u kisaltabilir.
int teng_device_tier(void);
int teng_skin_budget(void);
int teng_skin_verts(void);
// --- kodla mesh (P1) ------------------------------------------------------------------------------------------------
// Prosedurel geometri: basla -> kose/ucgen (ya da cokgen_nokta + cokgen_yukselt) -> bitir => model tutamaci (spawn_model ile cizilir).
// Tavan: 4096 kose, 8192 ucgen, 32 cokgen noktasi; asan ekleme REDDEDILIR (log) ve teng_mesh_rejected() sayar. Sarim CCW (disa bakan) olmali.
int teng_mesh_begin(void);                                             // kuruciyi sifirlar; 1 ok
int teng_mesh_vertex(double x, double y, double z, double u, double v); // kose indeksi, -1 tavan
int teng_mesh_tri(int a, int b, int c);                              // 1 ok, 0 reddedildi (aralik disi / tavan)
void teng_mesh_color(int64_t color);                                    // tek malzeme rengi (varsayilan acik gri)
int teng_mesh_vertex_count(void);
int teng_mesh_tri_count(void);
int teng_mesh_rejected(void);                                        // basla'dan beri reddedilen ekleme sayisi
int teng_mesh_poly_point(double x, double z);                        // XZ noktasi ekler; donus: nokta sayisi
int teng_mesh_poly_extrude(double h);                                // noktalari h kadar kati yapar (h<=0: yalniz ust yuz); donus: eklenen ucgen, 0 gecersiz
int teng_mesh_end(void);                                             // model tutamaci, -1 hata
int teng_spawn_model(int asset, double x, double y, double z, double scale, int64_t tint);
int teng_spawn_light(double x, double y, double z, int64_t color, double intensity, double radius);
void teng_despawn(int id);
int teng_alive(int id);
int teng_count(void);
double teng_x(int id);
double teng_y(int id);
double teng_z(int id);
// Isinla. Sabit / kinematik govde YERINDE tasinir (yeniden kurulmaz, ayirma yok);
// dinamik govde yeniden kurulur (hiz sifir).
void teng_set_pos(int id, double x, double y, double z);
void teng_set_color(int id, int64_t color);
void teng_set_scale(int id, double s);
void teng_set_yaw(int id, double yaw_deg); // gorsel donus (dinamik govdede sim ezer)
void teng_set_mirror(int id, int on);      // gorsel yatay ayna: model yerel X'te cevrik cizilir (fizik/yaw ayni)
double teng_vx(int id);
double teng_vy(int id);
double teng_vz(int id);
void teng_set_velocity(int id, double vx, double vy, double vz);
void teng_impulse(int id, double ix, double iy, double iz); // hiz += i
int teng_is_dynamic(int id);
int teng_awake(int id); // govde aktif mi (uyuyorsa 0)

// --- model animasyonu ---------------------------------------------------------
// Klip = glTF animasyonu (modele ait). Varliga klip atanirsa her kare poz
// degerlendirilir ve iskeletli cizim yapilir; atanmazsa model statik cizilir.
int teng_model_clip_count(int asset);
double teng_model_clip_duration(int asset, int clip);
const char *teng_model_clip_name(int asset, int clip);
void teng_set_anim(int id, int clip, double speed, int loop); // clip < 0: animasyonu kapat (statik)
// Yumusak gecis (A2): calan klip fade_s saniyede yenisine karisir (smoothstep). Calan klip yoksa / fade_s <= 0: set_anim gibi aninda.
void teng_anim_crossfade(int id, int clip, double speed, int loop, double fade_s);
int teng_anim_fading(int id);                                  // gecis suruyor mu
// Animator (A3, docs/MODEL-ANIMASYON-PLANI.md): .animator dosyasi (durum makinesi + 1B karisim + gecis kosulu); klip adlari modelden cozulur.
int teng_animator_set(int id, const char *path);               // 1 = baglandi; 0 = hata (neden BERR'de: satir/klip adi). set_anim/crossfade'i ezer
void teng_animator_clear(int id);
void teng_animator_param(int id, const char *name, double v);  // sayi parametresi
void teng_animator_trigger(int id, const char *name);          // tetik (bir sonraki adimda gecisle tuketilir)
const char *teng_animator_state(int id);                       // gecerli durum adi ("" yok)
int teng_animator_fading(int id);                              // durum gecisi suruyor mu
// A4: animator olayi (".animator" `olay <durum> <faz> <ad>`): kuyruktaki EN ESKI olayin adini doner ve kuyruktan cikarir; "" = bos (callback yok, kuyruk).
const char *teng_animator_event(int id);
double teng_anim_time(int id);                                 // klip icindeki an (s)
int teng_anim_done(int id);                                    // dongusuz klip bitti mi

// --- girdi -----------------------------------------------------------------
int teng_key_down(const char *name);    // "W","A","S","D","SPACE","UP","LEFT","ESC","ENTER","SHIFT", "0".."9"
int teng_key_pressed(const char *name); // bu karede basildi
void teng_key_test_press(const char *name); // penceresiz dogrulama: sonraki kare bu tus basili + yeni basildi (A8c)
// Geri (Geri bildirim #8): Android'de sistem geri tusu, masaustunde Esc; bu
// karede basildi mi. ILK cagri geri tusunu OYUNA baglar — Android'de etkinlik
// artik kapanmaz, oyun karar verir (cikis: teng_close). Hic sormayan oyunda
// sistem eski davranisla kapatir. Android'de "ESC" tus sorgusu da ayni basisi
// gorur ve ayni baglamayi yapar.
int teng_back_pressed(void);
// Pencersiz dogrulama: sonraki kareye bir geri basisi enjekte eder.
void teng_back_test_press(void);
// Uygulama arka planda mi (Android: APP_CMD_PAUSE .. RESUME; masaustunde 0).
// Arka plana geciste motor sesi KENDISI durdurur, donuste surdurur (Geri
// bildirim #9); oyun bunu duraklatma karari icin okur.
int teng_app_paused(void);
// Sistemin dusuk bellek uyarisi sayisi (Android APP_CMD_LOW_MEMORY; masaustunde 0).
int teng_low_memory_count(void);
// Guvenli alan (Geri bildirim #17): ekran centigi pencerenin icine dusuyorsa
// kenar basina bosluk, teng_width/height ile AYNI piksel biriminde. Arayuz
// (HUD, dugmeler) bu bosluklarin icine yerlesmeli. Centik yoksa, masaustunde
// ve penceresizde 0. Android'de pencere centige ancak tema izin verirse uzanir
// (TulparLang tulpar.toml [android] cutout = "short_edges").
int teng_safe_inset_left(void);
int teng_safe_inset_top(void);
int teng_safe_inset_right(void);
int teng_safe_inset_bottom(void);
// TEST: guvenli alani taklit eder (penceresiz kapilar; SPEC'te yok). Hepsi < 0: taklit kapali.
void teng_debug_safe_insets(int left, int top, int right, int bottom);
// TEST: host'un arka plan durumunu taklit eder (penceresiz kapilar; SPEC'te yok).
void teng_debug_app_pause(int paused);
// TEST: ses cihazinin callback sayaci (mixer; ses kapaliysa -1). Duraklamada artmamali.
long long teng_debug_audio_callbacks(void);
// Son ses blogunun kanal tepesi (0 = sol, 1 = sag; ses kapaliysa -1): 3B ses yon kapisi.
double teng_debug_audio_peak_channel(int ch);
// TEST: yuklu klibin kanal sayisi (mono kaynak mono kalir, M2); klip yoksa -1. SPEC'te yok.
int teng_debug_clip_channels(int clip);
// TEST: sistem arenasinin dolulugu (bayt). Klip/model/muzik yuvasi bedelini olcmek icin; SPEC'te yok.
long long teng_debug_sys_arena_used(void);
// TEST: renderer'in o anki sis durumu (G5). what 0: model (0 kapali, 1 dogrusal, 2 ustel, 3 ustel kare, 4 yukseklik),
// 1: yogunluk, 2..4: renk r/g/b. Kopru kurulu degilse -1. SPEC'te yok.
double teng_debug_fog(int what);
// Test kancasi (SPEC'te degil): sesin kopruye son istenen perdesi (S1); olu / bilinmeyen id 0.
double teng_debug_audio_pitch(int voice);
int teng_touch_count(void);
int teng_touch_id(int i); // i. basili parmagin KIMLIGI (dizin kayar, kimlik kalir; M6); yoksa -1
// TEST: dokunus enjekte eder (penceresiz kapilar; SPEC'te yok). down 0 = parmak kalkar.
void teng_debug_touch(int id, double x, double y, int down);
double teng_touch_x(int i);
double teng_touch_y(int i);
double teng_stick_x(void); // sanal joystick -1..1 (sol yarim ekran surukleme)
double teng_stick_y(void);
int teng_stick_action(void); // sag yarim kisa dokunus (bu karede)
int teng_stick_pressed(void);        // sag yarida yeni basis (bu kare)
void teng_stick_hold(int on);         // eylem: basili tut kipi
int teng_stick_exclude(int i, double x, double y, double w, double h); // haric alan (0..7; w<=0 siler)
void teng_stick_visible(int on);      // cubugu ciz
double teng_look_dx(void);   // bakis, piksel/kare: sag fare tusuyla surukleme + (dokunmatik) sag yarim surukleme
double teng_mouse_x(void);
double teng_mouse_y(void);
int teng_mouse_down(int button);

// --- 2B arayuz (kare icinde cagrilir, frame_end'de cizilir) ------------------
void teng_text(const char *s, double x, double y, double scale, int64_t color);
void teng_rect(double x, double y, double w, double h, int64_t color);
// Arayuz RESMI (M1): PNG/JPG -> sRGB doku, mip yok, sabit 32 yuva (ayni yol ayni
// tutamac). Cizim HUD sirasinda (kare icinde); renk tint carpani (beyaz = resmin kendisi).
int teng_image_load(const char *path); // -1 hata / tavan dolu (sayilir)
void teng_image(int h, double x, double y, double w, double hh, int64_t color);
void teng_image_uv(int h, double x, double y, double w, double hh, double u0, double v0, double u1, double v1, int64_t color);
int teng_image_w(int h);
int teng_image_h(int h);
void teng_image_nine(int h, double x, double y, double w, double hh, double u0, double v0, double u1, double v1, double src_px, double edge, int64_t color);
int teng_image_grid(int h, int cell_w, int cell_h, int pad); // hucre sayisi, 0 hata
void teng_image_cell(int h, int index, double x, double y, double w, double hh, int64_t color);
// F3: donme (derece, ekranda saat yonu) + pivot (kutuya goreli 0..1; 0.5,0.5 merkez) + ayna (1 yatay, 2 dikey, 3 ikisi).
// Aci 0 + ayna 0 = teng_image / teng_image_cell ile bayt bayt ayni. Gecersiz aci/pivot/ayna HATA, cizim yok.
void teng_image_rot(int h, double x, double y, double w, double hh, double angle_deg, double pivot_u, double pivot_v, int flip, int64_t color);
void teng_image_cell_rot(int h, int index, double x, double y, double w, double hh, double angle_deg, double pivot_u, double pivot_v, int flip,
                         int64_t color);
int teng_image_dither(int h, int on); // harmanli cizimde alfa titretmesi (E1c); varsayilan kapali
// Kirpma (WoE M2): sonraki HUD cizimleri kutuya kesilir (CPU, eksen hizali, UV orantili). Ic ice 8.
void teng_ui_clip(double x, double y, double w, double h);
void teng_ui_clip_end(void);
int teng_ui_clip_stat(int which); // son kare: 0 tamamen kirpilan dortgen, 1 kesilen dortgen, 2 kutuyu kismen asan donmus resim (kesilmeden cizildi)
// Kare hizi siniri (WoE M5): 0 kapali; penceresizde uyunmaz, sayilir
int teng_frame_cap(int fps);
int teng_frame_cap_stat(int which); // 0 uyku sayisi, 1 toplam uyku ms
// HTTP(S) istemcisi (WoE M1a/M1b): engellemesiz; is parcacigi yapar. Tutamac 0 = hata. https: mbedTLS, dogrulamali.
int teng_http_request(const char *method, const char *url, const char *body, const char *headers);
int teng_http_state(int h);           // 0 gecersiz, 1 suruyor, 2 bitti, 3 hata
int teng_http_status(int h);          // HTTP durum kodu (bittiyse)
const char *teng_http_body(int h);    // yanit govdesi (bittiyse, release'e kadar gecerli)
const char *teng_http_error(int h);   // hata metni (state 3)
int teng_http_ms(int h);              // istek suresi (ms)
int teng_http_release(int h);         // yuvayi birak (surerken HATA)
void teng_http_timeout(int ms);       // baglanti/okuma zaman asimi (1000..120000, varsayilan 15000)
// Metin girisi (WoE M3): ekran klavyesi (Android) + yazilanlar UTF-8; "\b" silme, "\n" enter
int teng_text_input(int on);
const char *teng_text_input_take(void);
void teng_text_input_inject(const char *s); // penceresiz dogrulama
int teng_text_input_active(void);
const char *teng_text_pop(const char *s); // UTF-8 son karakteri sil (silme tusu)
const char *teng_text_apply(const char *old); // yazilanlari metne uygula (silme dahil), tamponu bosalt
int teng_text_input_enter(void);              // son apply'da enter sayisi
double teng_text_width(const char *s, double scale);
// Ceviri metni tablosu + shaping'li font (OpenType bitisik bicim, bidi). add'ler ONCE, load bir kez, kare disinda.
int teng_text_table_add(const char *s);       // 1 eklendi, 0 hata (dolu / zaten yuklu)
int teng_text_table_load(void);               // 1 kuruldu; sonra eng_text kapsanan metni shaping'le cizer
int teng_text_shaped_stat(int which);         // 0 shaping'le cizilen, 1 eski fonta dusen, 2 atlas glif sayisi, 3 SDF'le cizilen buyuk metin (G8)

// --- anlik-kip (immediate mode) arayuz: menu / ayar / duraklat ---------------
// Motorda YENI cizim yolu YOK: her sey teng_rect + teng_text uzerine kurulur.
// Durum koprude sabit kapasiteli dizide (kimlik = etiket ozeti), kare icinde
// AYIRMA YOK. Deger sahipligi BETIKTEDIR (Tulpar'da isaretci/cikti parametresi
// yok): onay kutusu ve kaydirici YENI degeri DONDURUR, betik geri yazar.
// Sira: teng_ui_begin -> widget'lar -> teng_ui_end, hepsi kare icinde.
// Isaretci: enjeksiyon > dokunmatik (parmak 0) > fare (sol tus).
void teng_ui_begin(void);
void teng_ui_end(void);
void teng_ui_theme(int64_t panel, int64_t text, int64_t accent);
void teng_ui_enable(int on); // sonraki widget'lar etkin mi (kapaliyken deger DEGISMEZ)
void teng_ui_panel(double x, double y, double w, double h, int64_t color);
void teng_ui_label(const char *s, double x, double y, double scale, int64_t color);
int teng_ui_button(const char *label, double x, double y, double w, double h);     // 1: bu karede tiklandi
int teng_ui_checkbox(const char *label, double x, double y, double w, double h, int value); // YENI deger
double teng_ui_slider(const char *label, double x, double y, double w, double h, double value, double min_v, double max_v); // YENI deger
int teng_ui_active(void);
// Cizimsiz dokunma alani (arayuz kiti): dugmenin mantigi (kimlik, basma/birakma, enjeksiyon,
// devre disi, tiklama sayaci) ama HICBIR SEY cizmez — gorunusu betik resim/dikdortgenle kurar.
// Donus bit maskesi: 1 bu karede tiklandi, 2 basili tutuluyor (basma bu alanda basladi ve
// isaretci hala asagida), 4 isaretci alanin ustunde. Devre disiyken 0.
int teng_ui_hit(const char *label, double x, double y, double w, double h);
void teng_ui_click_once(int on);   // acikken karede ilk tiklama tuketir (ayni karede ikinci dugme tiklanmaz)
int teng_ui_ignored(int what);     // 0 gorulmeyen basis (kilitliyken basildi), 1 click_once engeli
// Etiket sigdirma sayaclari (Geri bildirim #15), CIZIM basina birikir: yazi kutuya
// yukseklikten gelen olcekle sigmadi -> kucultuldu; en az olcekte (yuksekligin
// %55'i) de sigmadi -> "..." ile kirpildi (ilk kirpma UYARI).
int teng_ui_text_shrunk(void);
int teng_ui_text_clipped(void);  // bir widget basili/surukleniyor (oyun girdisini bastir)
int teng_ui_clicks(void);  // toplam etkinlestirme (dugme tiklamasi + onay kutusu degisimi)
// Pencersiz kipte fare/dokunmatik yoktur: betik tek karelik bas+birak enjekte
// eder (sonraki teng_ui_begin tuketir). Dugme disina tiklama tetiklemez.
void teng_ui_test_click(double x, double y);

// --- kalici kayit (anahtar-deger): ayarlar + en yuksek skor -------------------
// Motor KURULMADAN da calisir: parlama gibi ayarlar teng_init'ten ONCE okunur.
// Yol: TULPAR_ENGINE_SAVE, yoksa calisma dizininde "tulpar_kayit.txt"
// (Android'de calisma dizini APK cikarma kokudur: uygulamanin yazilabilir
// dahili dizini). Bicim: satir basina "anahtar=deger", '#' yorum. Bozuk satir
// SESSIZCE YUTULMAZ: hata loglanir, sayac artar, kalan satirlar okunur.
int teng_save_open(const char *path); // depoyu bu yola baglar + okur; 1 dosya okundu, 0 dosya yok (yeni kayit)
const char *teng_save_path(void);
void teng_save_set(const char *key, double value);
double teng_save_get(const char *key, double def); // anahtar yoksa def (hata degil); sayisal degilse HATA + def
void teng_save_set_str(const char *key, const char *value);
const char *teng_save_get_str(const char *key, const char *def);
int teng_save_has(const char *key);
int teng_save_write(void); // diske yazar (gecici dosya + rename); teng_shutdown kirli kaydi kendi yazar
void teng_save_clear(void);
int teng_save_count(void);

// --- teshis raporu (yayin adimi 6, 2026-10-13) -----------------------------------
// AG YOK: cokmede ve oturumun HATA'sinda uygulama dizinine kucuk metin (surum,
// cihaz, son log satirlari). Sonraki acilista oyun bekleyeni sorar, oyuncu
// isterse paylasir (Android ACTION_SEND), sonra siler. Penceresiz kosumda
// yalniz TULPAR_ENGINE_RAPOR=<dizin> ile acik (kapilar dosya dokmesin).
int teng_report_setup(const char *version);  // 1 acik, 0 kapali (penceresiz)
const char *teng_report_pending(void);       // onceki oturumlardan en yeni rapor yolu, yoksa ""
int teng_report_write(const char *why);      // simdi yaz (tulpar_rapor.txt)
int teng_report_share(const char *path);     // 1 paylasim penceresi acildi; 0 platformda yok / hata
int teng_report_dismiss(const char *path);   // raporu sil

// --- para: odullu reklam + uygulama ici satin alma (yayin adimi 5, 2026-10-13) -----
// Saglayici soyut ve DUZ SKALER: "test" (masaustu + yalniz hata ayiklanabilir APK;
// basari/iptal/hata/gecikme benzetir, TULPAR_ENGINE_PARA_TEST / teng_store_test),
// "yok". Gercek AdMob + Play Billing sonra AYNI imzalarin arkasina JNI ile girer
// (docs/KOPRU.md §9). Callback yok: durum sorgusu + tek seferlik sonuc + olay
// kuyrugu (sabit dizi, ayirma yok). Motor kurulmadan da calisir; saat her
// teng_frame_begin'de GERCEK kare suresiyle ilerler (zaman olcegi uygulanmaz).
int teng_ads_init(const char *provider, int child_directed, const char *max_rating);
int teng_ads_available(void);
const char *teng_ads_provider(void);
int teng_ads_child_directed(void);
int teng_ads_load(const char *unit);
int teng_ads_state(void);  // 0 bos, 1 yukleniyor, 2 hazir, 3 gosteriliyor, 4 yuklenemedi
int teng_ads_show(void);
int teng_ads_result(void); // BIR KEZ: 0 yok, 1 odul, 2 odulsuz kapandi, 3 gosterilemedi
int teng_ads_count(int what);
int teng_iap_init(const char *provider);
int teng_iap_available(void);
int teng_iap_product(const char *id, int consumable);
const char *teng_iap_price(const char *id);
int teng_iap_buy(const char *id);
int teng_iap_restore(void);
int teng_iap_poll(void); // 0 yok, 1 alindi, 2 iptal, 3 hata, 4 bekliyor, 5 geri yuklendi, 6 geri yukleme bitti, 7 zaten sahip
const char *teng_iap_event_product(void);
int teng_iap_finish(const char *id);
int teng_iap_owned(const char *id);
int teng_store_test(const char *rule);
void teng_store_test_advance(double seconds);

// --- sahne sicak yeniden yukleme ----------------------------------------------
// Editorde "Derle" -> .sahneb degisir -> oyun kendini yeniler ("The Truth"
// dongusunun oyun ayagi). Dosyanin degisim zamani/boyutu izlenir; degisim
// GORULDUKTEN sonra bir kontrol daha beklenir (yarim yazilmis blob yuklenmesin).
void teng_scene_watch(int on);
int teng_scene_reloaded(void);     // son okumadan beri yeniden yuklendi mi (BIR KEZ true, tuketilir)
int teng_scene_reload_count(void); // toplam sicak yukleme sayisi
const char *teng_scene_path(void); // yuklu (ya da izlenen) sahne dosyasi
// Ikili dosya kopyalama / degisim zamani: .sahneb gibi NUL iceren bloblar
// Tulpar string'ine sigmaz; arac ve test betikleri icin.
int teng_file_copy(const char *src, const char *dst);
double teng_file_mtime(const char *path); // saniye (epoch), 0 = dosya yok

// --- ses -------------------------------------------------------------------
// Cihaz betigin istegiyle acilir (acilmazsa oyun CALISMAYA DEVAM eder: hata
// loglanir, butun ses cagrilari sessizce yok sayilir). TULPAR_ENGINE_AUDIO_NULL=1
// null arka ucu zorlar (test/pozitif kontrol: callback kosar, hoparlore gitmez).
int teng_audio_open(int sample_rate, int channels); // 1 basari
void teng_audio_close(void);
int teng_audio_ok(void);
const char *teng_audio_backend(void); // "pulseaudio 'Speakers' 48000 Hz" gibi; kapaliysa ""
int teng_audio_load(const char *path); // WAV/FLAC/MP3 -> klip tutamaci, -1 hata
int teng_audio_tone(double hz, double seconds); // sentetik sinus klibi (ayni parametre = ayni tutamac)
int teng_audio_play(int clip, double gain, int loop); // ses id'si (0 hata)
int teng_audio_beep(double hz, double seconds, double gain); // ton + cal, tek cagri
void teng_audio_stop(int voice);
void teng_audio_stop_all(void);
void teng_audio_master(double gain); // ana ses seviyesi 0..1 (calan sesler de guncellenir)
void teng_audio_gain(int voice, double gain); // calan TEK sesin seviyesi 0..4 (rampali; ana seviyeyle carpilir)
void teng_audio_pitch(int voice, double pitch); // calan TEK sesin perdesi (calma hizi orani) 0,1..4; disi kenetlenir (S1)
int teng_audio_play_3d(int clip, double x, double y, double z, double gain, int loop); // dunya konumunda (ses id'si; 0 hata)
void teng_audio_position(int voice, double x, double y, double z); // 3B sesi tasi
void teng_audio_listener(double x, double y, double z, double fx, double fy, double fz); // elle dinleyici (bakis 0: kamerayi izle)
int teng_audio_3d(double min_distance, double max_distance, int hrtf); // sonraki 3B seslerin sonum araligi + HRTF
// Muzik yuvalari (M3b): 2 sabit tampon x 64 s (ses acilirken ayrilir). Yukleme yuvanin
// eski parcasini calan sesleri durdurur, bir karistirici callback'i bekler, parcayi
// cozer. Donus: sure (ms); -1 hata, -2 parca 64 s'den uzun (reddedildi, sayilir).
int teng_music_slot_load(int slot, const char *path);
// Muzik yuvasi SAYISI (0..2) ve SURESI (1..600 s) — teng_audio_open'dan ONCE (kapasite
// init'te alinir, A2). Varsayilan 2 x 64 s. 0: yuva yok, ses acilisinda tampon ayrilmaz.
// Ses acikken ya da aralik disinda HATA + 0. Donus 1.
int teng_music_slots(int count, int seconds);
int teng_music_slot_clip(int slot); // yuvanin SABIT klip tutamaci (teng_audio_play ile calinir); -1 hata
int teng_audio_playing(void);        // cihaz thread'inin olctugu aktif ses sayisi
double teng_audio_peak(void);        // son render'daki en buyuk |ornek| (0 = sessiz)
// Ana yol sinirlayici (yumusak tanh, tavan 0..1; 0 kapatir) ve sert kirpma
// sayaci: karistirici +-1'de keser; sayac acilistan beri kesilen ornek sayisi.
int teng_audio_limiter(double ceiling);
int teng_audio_clipped(void);
double teng_audio_peak_max(void);    // acilistan beri kirpma ONCESI en buyuk |ornek|

// --- sorgular: isin testi ve yakinlik ---------------------------------------
// Isin testi Jolt'un dar faz sorgusudur: govdeler eklendikten SONRA en az bir
// teng_frame_end gerekir (genis faz agaci orada guncellenir), yoksa yeni govde
// bulunmayabilir. Sorgu salt okunur: sim durumunu DEGISTIRMEZ.
// skip_id: isin kendi govdesinden baslarken (zemin kontrolu) onu atlar; Jolt
// sorgusunda filtre olmadigi icin kopru carpma noktasinin bir tik otesinden
// yeniden atar (en cok 4 deneme). 0 = atlama yok.
// Donus: carpma mesafesi (m), -1 = iska. Ayrinti son sorguda saklanir.
double teng_raycast(double ox, double oy, double oz, double dx, double dy, double dz, double max_dist, int skip_id);
double teng_ray_x(void); // son carpma noktasi
double teng_ray_y(void);
double teng_ray_z(void);
double teng_ray_nx(void); // son carpma yuzey normali (duvar boyunca kayma)
double teng_ray_ny(void);
double teng_ray_nz(void);
int teng_ray_id(void);    // carpilan KOPRU varligi (0 = kopru varligi degil)
int teng_ray_scene(void); // carpilan SAHNE varligi dizini (-1 = sahne govdesi degil)
// F2 SUPURME: kure / kutu (merkez o) d yonunde max_dist boyunca kaydirilir; ilk dokunusa kadar merkezin aldigi yol doner
// (-1 iska, baslangicta degiyorsa 0). Isin dar araliktan gecer, kalin sey takilir: kilic savurma, kalin mermi, kamera.
// Ayrinti teng_ray_* okuyucularindan (son sorgu isin ya da supurme): nokta = dokunulan yuzeyde, normal = o yuzeyin
// bize bakan normali. Kutu Y ekseninde yaw_deg doner. Sensorler ve skip_id govdesi yok sayilir. Gecersiz girdi HATA.
double teng_sphere_cast(double ox, double oy, double oz, double dx, double dy, double dz, double radius, double max_dist, int skip_id);
double teng_box_cast(double ox, double oy, double oz, double dx, double dy, double dz, double hx, double hy, double hz, double yaw_deg,
                     double max_dist, int skip_id);
// Kure sorgusu: merkeze `radius` icinde kalan kopru varliklari, YAKINDAN UZAGA
// sirali. Zemin (dev govde, her sorguyu doldururdu) ve isik (govdesi yok)
// disaridadir; sahne varliklari da disaridadir (onlar teng_scene_* ile okunur).
// Olcut: merkez uzakligi <= radius + varligin sinir yaricapi.
int teng_overlap(double x, double y, double z, double radius, int skip_id); // sonuc sayisi
int teng_overlap_id(int i);
double teng_overlap_dist(int i);
int teng_nearest(double x, double y, double z, double radius, int skip_id); // en yakin id (0 yok)

// --- Carpisma olaylari -------------------------------------------------------
// Bugunku FFI callback TASIMIYOR (duz skaler ABI), o yuzden carpisma bir geri
// cagrim degil KUYRUK: fizik adiminda olusan temaslar halkaya yazilir, oyun
// kare icinde okur. Halka her kare basinda (teng_frame_begin) temizlenir, yani
// olaylar "bu karede olanlar"dir; bir karede birden cok fizik adimi atilsa da
// hepsi birikir.
//
// Sessiz kirpilma YOK: halka dolarsa teng_collision_dropped() artar. Oyun bunu
// okuyup kapasiteyi buyutmeli ya da olayi daha erken tuketmeli — "carpma
// gelmedi" sanmak en kotu sonuctur.
// SIRA belirlenimli DEGIL: olaylar Jolt'un is parcaciklarindan yaziliyor, ayni
// sahne her kosumda ayni olaylari farkli sirada verir (Tuzaklar 8cc). Kodla
// baglanan betiklerin carpisma kancalari bu yuzden SIRALANIP cagriliyor.
int teng_collision_count(void);      // bu karedeki olay sayisi
int teng_collision_dropped(void);    // halkaya sigmayip DUSEN olay sayisi
int teng_collision_a(int i);         // taraf A: kopru varlik id'si (0 = kopru varligi degil)
int teng_collision_b(int i);         // taraf B
int teng_collision_scene_a(int i);   // taraf A sahne varlik dizini (-1 = degil)
int teng_collision_scene_b(int i);
double teng_collision_x(int i);      // temas noktasi (dunya)
double teng_collision_y(int i);
double teng_collision_z(int i);
double teng_collision_nx(int i);     // A'dan B'ye yuzey normali
double teng_collision_ny(int i);
double teng_collision_nz(int i);
double teng_collision_speed(int i);  // temas noktasinda normal boyu goreli hiz (m/s) = carpma siddeti

// --- tetik olaylari (kuyruk) -------------------------------------------------
// Bu karenin giris/cikislari, BELIRLENIMLI sirada (adim, sensor, diger). Hem
// koprunun urettigi (teng_spawn_trigger_*) hem sahnede tanimlanan tetikler.
// Sahne tetiklerinin betik kancalari (<ad>_tetik_girdi ...) ayrica calisir;
// bu kuyruk betik atamayan oyun icin. Carpisma kuyruguyla ayni omur: bir
// sonraki teng_frame_end'e kadar gecerli; gecersiz indis hata loglar.
int teng_trigger_count(void);
int teng_trigger_dropped(void);        // halkaya sigmayip DUSEN (0 degilse olay kaybolmus)
int teng_trigger_zone(int i);          // bolge: kopru varlik id'si (0 = sahne tetigi)
int teng_trigger_zone_scene(int i);    // bolge: sahne dizini (-1 = kopru tetigi)
int teng_trigger_other(int i);         // giren/cikan: kopru varlik id'si (0 = degil)
int teng_trigger_other_scene(int i);   // giren/cikan: sahne dizini (-1 = degil)
int teng_trigger_entered(int i);       // 1 girdi, 0 cikti

// --- navmesh (sahne blob'undaki bake; runtime yalniz SORGULAR) ---------------
// Veri engine_sahnec'in Recast bake'i: sahnedeki SABIT KUTU govdelerden. Sahnede
// yurunebilir zemin yoksa bake olmaz -> teng_nav_ok() 0 ve oyun duz yola duser.
int teng_nav_ok(void);
int teng_nav_polys(void);
int teng_nav_path(double fx, double fy, double fz, double tx, double ty, double tz); // nokta sayisi (0 yol yok)
int teng_nav_partial(void); // son yol kismi mi (hedefe ulasilamadi)
double teng_nav_x(int i);
double teng_nav_y(int i);
double teng_nav_z(int i);
// Navmesh'e en yakin nokta: oyuncunun/ajanin konumu mesh'in birkac santim
// disindaysa teng_nav_path 0 doner. Once buraya yapistirip yolu oradan iste.
// 1 = bulundu (teng_nav_near_x/y/z okunur), 0 = arama kutusunda mesh yok.
int teng_nav_nearest(double x, double y, double z);
double teng_nav_near_x(void);
double teng_nav_near_y(void);
double teng_nav_near_z(void);
// Navmesh uzerinde dogru gorus. 1 = ENGEL VAR (yol arama gerekir), 0 = temiz
// (dumduz gidilebilir). Carpma parametresi teng_nav_ray_t() ile okunur (0..1;
// engel yoksa 1). Yol aramadan cok daha ucuz — "string pulling" icin.
int teng_nav_raycast(double fx, double fy, double fz, double tx, double ty, double tz);
double teng_nav_ray_t(void);

// --- olcum -----------------------------------------------------------------
int teng_draw_count(void);
int teng_body_count(void);
int teng_light_count(void);
double teng_frame_ms(void); // son kare p50 (profiler)
// Surecin yerlesik bellegi (RSS), KB (platform::os_resident_bytes). Motor
// kurulmadan da calisir; olculemezse 0. Tulpar'da bellek_kb(): kare arenasi
// kapisi (engine_aksiyon.tpr) bununla olcer.
int teng_rss_kb(void);
// Cihazin yerel takvim gunu (1970-01-01 = 0; saat dilimi + yaz saati). Motor kurulmadan da calisir.
// Duvar saatine bagli: oyun yalniz GOZLEM icin kullanir (gunluk gorev), belirlenimli sim okumaz.
int teng_local_day(void);
// Surecin sanal boyutu (MB, platform::os_virtual_bytes) ve thread sayisi
// (platform::os_thread_count). Kurulmadan da calisir; olculemezse 0. Ayni
// surecte oturum ac/kapa dongusunun kacak kapisi bunlarla olcer (Tuzaklar 8ct).
int teng_virtual_mb(void);
int teng_thread_count(void);
// Canli havuzsuz Vulkan nesnesi (vkCreate*/vkAllocate* - vkDestroy*/vkFree*;
// komut tamponu ve descriptor set havuzla ortuk birakildigi icin sayilmaz).
// Kurulu motorda anlik; kapanistan sonra son kapanista CIHAZ YIKILMADAN HEMEN
// ONCEKI deger (renderer/hedefler yikilmis, yalniz cihazin kendi nesneleri) —
// oturumdan oturuma degismemeli. Hic olculmediyse -1.
int teng_vk_live(void);

// --- yerel ag: engellemesiz UDP/IPv4 (N2a, 2026-10-23; KOPRU.md §11) ----------
// Motor kurulmadan da calisir; teng_shutdown butun soketleri kapatir. Tutamac 0 =
// gecersiz. Yuk METIN (en cok 1200 bayt, NUL'suz): NUL iceren gelen datagram
// dusurulur ve sayilir. Cok degerli alim: teng_net_recv(h) == 1 ise teng_net_last_*.
int teng_net_open(int port, int broadcast); // port 0 = sistem secer; broadcast=1 SO_BROADCAST
int teng_net_close(int h);
int teng_net_port(int h); // bagli yerel port
int teng_net_send(int h, const char *ip, int port, const char *payload);
int teng_net_broadcast(int h, int port, const char *payload); // yerel alt agin yayin adresine
int teng_net_recv(int h);                                     // 1 = paket okundu, 0 = bekleyen yok
const char *teng_net_last_payload(int h);
const char *teng_net_last_ip(int h);
int teng_net_last_port(int h);
const char *teng_net_local_ip(void);     // "" = yerel ag arayuzu yok (ayirir: lobi aninda)
const char *teng_net_broadcast_ip(void); // yonlendirilmis yayin, yoksa 255.255.255.255
int teng_net_stat(int which);            // 0 acik .. 10 recv hatasi (KOPRU §11 tablosu)
int teng_net_wifi_lock(int on);          // Android MulticastLock; masaustunde 1 (gerekmez)

// --- yerel bildirim (WoE M6, 2026-11-09; KOPRU §15) --------------------------------------------------
int teng_notify(const char *title, const char *text, int id); // 1 gonderildi; 0 izin yok / hata. Ayni id = yerine gecer
int teng_notify_permission(int request);  // 1 izin var; request=1 yoksa sorar (Android 13+). Masaustunde 1
int teng_notify_stat(int which);          // 0 gonderilen, 1 basarisiz, 2 izin sorgusu, 3 izin istegi, 4 kurulan zamanli, 5 iptal edilen
const char *teng_notify_last(void);       // son gonderilen "baslik|metin" ("" = yok)
// Zamanli bildirim (KOPRU §15.1): surec olse de gelir (Android AlarmManager + motorun Java alicisi).
int teng_notify_at(const char *title, const char *text, int id, int delay_s); // 1 kuruldu; 0 izin yok / hata / APK'da yok
int teng_notify_cancel(int id);           // id < 0: hepsi. Iptal edilen kayit sayisi
int teng_notify_due(int id);              // kalan saniye (gecmis 0); kayit yoksa -1
int teng_open_url(const char *url);       // 1 acildi (Android tarayici); 0 masaustu / gecersiz sema / hata
int teng_open_url_stat(int which);        // 0 acilan, 1 reddedilen ya da acilamayan
// Google ile giris (KOPRU §16): Android hesap secicisi (Credential Manager) -> id_token (aud = client_id).
int teng_google_signin(const char *client_id); // 1 basladi, 0 mesgul / gecersiz, -1 bu platformda / APK'da yok
int teng_google_state(void);              // 0 bos, 1 suruyor, 2 tamam, 3 vazgecildi, 4 hata, 5 hesap yok, 6 kullanilamaz
const char *teng_google_token(void);      // durum 2 iken id_token (JWT); degilse ""
const char *teng_google_error(void);      // son hata metni
void teng_google_reset(void);             // durum 0'a (suruyorken etkisiz)
int teng_google_stat(void);               // baslatilan giris sayisi
// Google Play Oyunlar (KOPRU §17): giris + kayitli oyun (oyuncunun Drive'i; Play yonetir).
int teng_pgs_signin(int interactive);     // 1 basladi, 0 suruyor, -1 bu platformda / APK'da yok; interactive 0 sessiz sorgu
int teng_pgs_state(void);                 // 0 sorulmadi, 1 suruyor, 2 girisli, 3 girissiz, 4 hata, 6 kullanilamaz
const char *teng_pgs_player(void);        // girisliyken gorunen ad
int teng_pgs_load(const char *name);      // 1 basladi, 0 mesgul / girissiz / gecersiz ad, -1 yok
int teng_pgs_save(const char *name, const char *data, const char *desc, int progress); // ayni donusler
int teng_pgs_op(void);                    // 0 bos, 1 suruyor, 2 tamam, 4 hata, 5 kayit yok
const char *teng_pgs_data(void);          // op 2 iken okunan kayit
const char *teng_pgs_error(void);         // son hata metni
void teng_pgs_op_reset(void);             // op 0'a (suruyorken etkisiz)
int teng_pgs_stat(int which);             // 0 giris, 1 okuma, 2 yazma, 3 hata sayisi
// Play uygulama ici degerlendirme (KOPRU §17.1): Play'in yildiz/yorum penceresi (kota Play'de).
int teng_review_request(void);            // 1 basladi, 0 suruyor, -1 bu platformda / APK'da yok
int teng_review_state(void);              // 0 bos, 1 suruyor, 2 akis bitti (gosterildi ya da kota), 4 hata, 6 kullanilamaz
const char *teng_review_error(void);      // son hata metni
int teng_review_stat(void);               // baslatilan istek sayisi

// --- kilit adim (lockstep) cekirdegi (F6, 2026-11-04; KOPRU §11.1, sim/lockstep.hpp) ----------
// Motor kurulmadan da calisir; teng_shutdown kapatir. flags: 1 cevrimici (paket + onay + ozet
// karsilastirma), 2 kanonik sira TERS (pozitif kontrol). Kare: n = teng_ls_frame(); her tik:
// teng_ls_due() + teng_ls_due_*(i) uygula, sonra teng_ls_tick_end(ozet).
int teng_ls_begin(int seat, int delay, int group, int session, int hash_every, int flags);
void teng_ls_end(void);
int teng_ls_cmd(int kind, int a, int b);                     // yerel komut -> tik (tick+delay), dolu -1
int teng_ls_push(int seat, int tick, int kind, int a, int b); // cevrimdisi besleme (betik/tekrar)
int teng_ls_frame(void);                                     // bu kare kac tik (grup ya da 0)
int teng_ls_due(void);                                       // simdiki tik'in komut sayisi (kanonik sira)
int teng_ls_due_seat(int i);
int teng_ls_due_kind(int i);
int teng_ls_due_a(int i);
int teng_ls_due_b(int i);
void teng_ls_tick_end(int hash);
int teng_ls_tick(void);
const char *teng_ls_packet(void);       // on eksiz "G ..." (bos = kapali/cevrimdisi)
int teng_ls_receive(const char *pkt);   // 1 yeni, 0 yedek, -1 bosluk, -2 oturum, -3 bozuk, -4 kapali
int teng_ls_desync_tick(void);          // -1 = ayrisma yok
int teng_ls_hash(int side, int i);      // side 0 yerel, 1 uzak; i = tik / hash_every
int teng_ls_log(int i, int field);      // gonderim gunlugu: 0 tik 1 tur 2 a 3 b
int teng_ls_stat(int which);            // 0..19 (KOPRU §11.1)

#ifdef __cplusplus
}
#endif
