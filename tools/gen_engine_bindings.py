#!/usr/bin/env python3
"""eng_* ailesinin TEK kaynagi: SPEC tablosu -> motorun Tulpar YEREL EKLENTISI.

TulparLang derleyicisi motoru ADIYLA tanimiyor (2026-09-20'den beri) ve
2026-10-02'den (TulparLang K303) beri tanimasi da gerekmiyor: derleyicinin
genel "yerel eklenti" noktasi bir bildirim (tulpar-ext.json) okuyup her
fonksiyonu bildirilen C tipleriyle DOGRUDAN cagiriyor. Motor o bildirimi
buradan uretiyor:

  tulpar/generated/tulpar-ext.json      eklenti bildirimi: 242 fonksiyon (ad, C
                                        sembolu, parametre/donus tipi, belge),
                                        modul (engine -> engine.tpr), platforma
                                        gore link kitapliklari (linux, macos,
                                        windows, android)
  bridge/tulpar_ext_abi.inc             ABI KILIDI: her satir bir imza; derleme
                                        bridge/tulpar_abi.cpp'de onu teng_*'in
                                        GERCEK bildirimine atar — tip kayarsa
                                        motor DERLENMEZ, sembol yoksa testler
                                        LINKLENMEZ (derleyici C tarafini
                                        goremez; bu kilit gorur)

Derleme (CMake) bunlari yapi/tulpar-ext/ altinda bir PAKETE koyar: bildirim +
engine.tpr + lib/libengine_*.a. Kurulu `tulpar`:
  tulpar --ext yapi/tulpar-ext oyun.tpr      (ya da TULPAR_EXT_PATH /
                                             tulpar/tulpar.toml [ext] paths)

`--denetle`: depodaki uretilmis dosyalar bu tablonun SIMDIKI ciktisiyla bayt
bayt ayni mi (CMake on kosulu: bayat = derleme hatasi). `--oz-sinama`:
denetimin kendisinin bir farki yakaladigini gosterir (pozitif kontrol).

Eskiden (motor_derleyici.sh donemi) bu betik dort dosya uretip bir TulparLang
kopyasina kuruyordu: VMValue bindingleri + derleyici tablolari. O yol
derleyicinin ic ABI'sine (VMValue, ObjString yerlesimi) baglanmisti ve iki
gunde iki kez kirildi; K303 ile kalkti. Bkz. docs/KOPRU.md.

Parametre tipleri (SPEC): num (int ya da float -> C double), int (C int),
color (0xRRGGBBAA -> C int64_t), str (const char *), flag (bool ya da int ->
C int). Donus: void, bool (C int), int (C int), float (C double), str.
"""
import json
import os
import sys

# (ad, donus, [(param, tip), ...], aciklama)
SPEC = [
    # yasam dongusu
    ("eng_init", "bool", [("title", "str"), ("w", "int"), ("h", "int")], "Motoru kurar: pencere (ya da TULPAR_ENGINE_HEADLESS=N ile pencersiz N kare), Vulkan, fizik. Basarisizsa false (eng_last_error)."),
    ("eng_running", "bool", [], "Oyun dongusu surmeli mi (pencere kapanmadi, eng_close cagrilmadi, headless kare siniri dolmadi)."),
    ("eng_close", "void", [], "Dongunun bir sonraki kontrolde bitmesini ister."),
    ("eng_shutdown", "void", [], "Motoru kapatir; hata varsa log halkasini doker."),
    ("eng_frame_begin", "bool", [], "Kareyi baslatir: girdi, zaman. false = pencere yok (arka plan), yine de eng_frame_end cagir."),
    ("eng_frame_end", "void", [], "Kareyi bitirir: fizik (sabit adim), cizim, sunum."),
    ("eng_dt", "float", [], "Son kare suresi (s)."),
    ("eng_alloc_gate_on", "bool", [], "Kare ici C++ ayirma sayaci (AllocGate, operator new) bu oyuna bagli mi; kurulumda yoklanir. false ise asagidakiler 0 ve kapanis raporu OLCULMEDI der."),
    ("eng_alloc_count", "float", [], "Surec boyunca toplam operator new sayisi (kare farki = tum kare: oyun kodu + kare ici eng_* cagrilari)."),
    ("eng_frame_allocs", "int", [], "Son kapanmis karede motorun KENDI C++ ayirmasi (frame_begin + frame_end; betik kancalari ve oyun kodu haric). Kararli karede 0 beklenir."),
    ("eng_frame_allocs_total", "float", [], "Kare 6'dan beri motorun kare ici ayirma toplami (kapi: 0)."),
    ("eng_time", "float", [], "Kurulumdan beri gecen sure (s)."),
    ("eng_frame", "int", [], "Kare sayaci."),
    ("eng_fps", "float", [], "Kare hizi (p50, 120 karede bir guncellenir)."),
    ("eng_physics_pause", "void", [("paused", "flag")], "Fizigi duraklat/surdur: durakliyken sim adimi yok (govde, karakter, sahne parcacigi durur; carpisma/tetik olayi gelmez). Devam edince kalinan yerden surer, sonuc duraklamasiz kosuyla bit-tam ayni. Oyun mantigi, cizim, arayuz calisir."),
    ("eng_physics_paused", "bool", [], "Fizik durakli mi."),
    ("eng_physics_steps", "bool", [("steps", "int")], "Elle sim adimi: steps >= 0 elle kipi acar ve SONRAKI kare sonunda TAM steps sabit adim atilir (kare suresi ve zaman olcegi okunmaz; cagrilar toplanir, kare basina en cok 64, asan kirpilir + HATA). steps < 0 normal kipe doner (birikim 0'dan). Duraklatma elle kipte de gecerli. Kilit adimli ag oyunu: iki esin 'k oyun tik'i, k fizik adimi' dizisi kare suresinden bagimsiz ayni."),
    ("eng_physics_manual", "bool", [], "Elle sim adimi kipi acik mi."),
    ("eng_sim_fixed", "bool", [("hz", "int"), ("max_steps", "int")], "Tek biriktirici: oyun tik'i ve fizik AYNI sayactan (Tuzaklar 8dj). hz > 0 acar: fizik adimi 1/hz, birikim 0'dan (her cagri sifirlar — bolum basinda cagir), max_steps olcek 1'de kare basina tavan (olcekle ceil(olcek)'e cikar, en cok 64; asan tik ATILIR ve sayilir). hz <= 0 kapatir. Elle kip (eng_physics_steps) acikken o kazanir."),
    ("eng_sim_ticks", "int", [], "Tek biriktirici: bu karede kac oyun tik'i kosulacak. Ilk cagrida (o anki zaman olcegiyle) hesaplanir, karede sonraki cagrilar ayni degeri verir; kare sonunda TAM bu kadar fizik adimi atilir. Kapaliyken / kare disinda HATA + 0; elle kipte 0."),
    ("eng_sim_dropped", "int", [], "Tek biriktirici: tavanda atilan tik toplami (yavas kare)."),
    ("eng_physics_reset", "bool", [], "Fizik dunyasini sifirdan kurar (bolum gecisi): govde kimlikleri, temas onbellegi ve sabit adim birikimi hic oynanmamis gibi; ayni bolum onceki bolumlerden bagimsiz ayni sonucu verir. Kosul: sahne bosaltilmis, govdeli varlik yok (yoksa HATA, false). Kare disinda cagir."),
    ("eng_time_scale", "void", [("scale", "num")], "Sim zaman olcegi 0..8 (0.5 agir cekim, 0 donmus, 4 dort kat). Kare suresine uygulanir, adima degil: belirlenim bozulmaz; 4'un ustunde kare basina ceil(olcek)+1 sabit adima izin verilir. Hata ayiklama hizli sarmasi da bunu kurar: masaustunde TULPAR_ENGINE_HIZ=<1..8>, Android'de YALNIZ hata ayiklanabilir APK'da `adb shell setprop debug.tulpar.hiz <n>` (oturum ortasinda degistirilebilir; yayin APK'si okumaz)."),
    ("eng_time_scale_get", "float", [], "Simdiki zaman olcegi."),
    ("eng_sim_tick", "int", [], "Atilan sabit sim adimi sayisi (durakliyken artmaz)."),
    ("eng_width", "int", [], "Gorunen genislik (piksel)."),
    ("eng_height", "int", [], "Gorunen yukseklik (piksel)."),
    ("eng_headless", "bool", [], "Pencersiz kipte mi."),
    ("eng_set_headless", "void", [("frames", "int"), ("out_ppm", "str")], "eng_init'ten once: pencersiz N kare, son kare PPM dosyasina."),
    ("eng_log", "void", [("msg", "str")], "Motor log akisina [tpr] onekiyle satir yazar (logcat/stdout + halka)."),
    ("eng_log_level", "void", [("level", "int")], "Log seviyesi: 0 sessiz, 1 bilgi, 2 ayrinti, 3 iz (her cagri)."),
    ("eng_screenshot", "bool", [("path", "str")], "Son kareyi PPM olarak yazar (yalniz headless)."),
    ("eng_gpu_name", "str", [], "Vulkan cihazinin adi."),
    ("eng_last_error", "str", [], "Son kurulum hatasi metni."),
    ("eng_error_count", "int", [], "Motorun logladigi HATA sayisi (gecersiz id, kare disi cizim, kaynak yuklenemedi...). Oyun sonunda 0 bekle."),
    ("eng_warning_count", "int", [], "UYARI sayisi (pencere yok -> headless, font bulunamadi...)."),
    ("eng_log_truncated", "int", [], "1024 bayti asip kesilen log satiri sayisi (satir \" ...[kesildi +N bayt]\" ile biter). 0 degilse bir log satirinin sonu okunamadi."),
    # dunya / kamera
    ("eng_bloom", "void", [("enable", "flag"), ("threshold", "num"), ("intensity", "num")], "Parlama (bloom): eng_init'ten ONCE acilir (ic HDR hedefi kurulur). Esik DOGRUSAL parlaklik (1.0 = yalniz cok parlak yerler), yogunluk 0 = kapali. Kare icinde esik/yogunluk degistirilebilir."),
    ("eng_scene_dim", "void", [("f", "num")], "Sahne karartma 0..1 (1 normal): 3B sahne koyulur, arayuz karartilmaz. Parlama aciksa birlestirme gecisinin poz carpani (bedelsiz); kapaliysa tek tam ekran harmanli dortgen. Duraklat/ayar ekraninda tam ekran yari saydam dortgen yerine (Mali'de ~3.5 ms)."),
    ("eng_ui_fullscreen_blends", "int", [], "Oyunun tam ekran YARI SAYDAM arayuz katmani cizdigi kare sayisi (TBDR'de pahali; eng_scene_dim'e gec)."),
    ("eng_bloom_on", "bool", [], "Parlama acik mi (HDR bicimi yoksa motor kapatir; sebep logda)."),
    ("eng_render_scale", "float", [("scale", "num")], "Ic cozunurluk olcegi (dinamik cozunurluk, 0.5..1.0): sahne olcekli cizilir, birlestirme tam ekrana buyutur; arayuz tam cozunurlukte kalir. Ic hedef ister (eng_bloom ile parlama acik). Donus: uygulanan olcek (ic hedef yoksa 1.0 + UYARI). eng_init sonrasi, kare icinde ya da disinda."),
    ("eng_shadows", "bool", [("on", "flag")], "Yonlu isik golgesi ac/kapa (grafik ayari: Dusuk kapatir). Kapaliyken golge gecisi kaydedilmez (Mali'de golge haritasi bant genisligi kalkar). Kurulumda golge kaynagi yoksa acma istegi UYARI + false. Donus: golge su an acik mi. eng_init sonrasi."),
    ("eng_gravity", "void", [("gx", "num"), ("gy", "num"), ("gz", "num")], "Yercekimi (eng_init'ten once)."),
    ("eng_sun", "void", [("dx", "num"), ("dy", "num"), ("dz", "num"), ("diffuse", "num")], "Gunes yonu (normalize edilir) ve siddeti."),
    ("eng_ambient", "void", [("color", "color")], "Ortam isigi rengi (0xRRGGBBAA)."),
    ("eng_shadow_volume", "void", [("cx", "num"), ("cy", "num"), ("cz", "num"), ("radius", "num"), ("depth", "num")], "Golge haritasinin kapsadigi hacim (merkez, yaricap, derinlik)."),
    ("eng_camera", "void", [("ex", "num"), ("ey", "num"), ("ez", "num"), ("tx", "num"), ("ty", "num"), ("tz", "num")], "Kamera: goz ve hedef."),
    ("eng_camera_orbit", "void", [("tx", "num"), ("ty", "num"), ("tz", "num"), ("yaw", "num"), ("pitch", "num"), ("radius", "num")], "Yorunge kamerasi: hedef, yaw/pitch (radyan), uzaklik."),
    ("eng_camera_x", "float", [], "Kamera gozu x."),
    ("eng_camera_y", "float", [], "Kamera gozu y."),
    ("eng_camera_z", "float", [], "Kamera gozu z."),
    ("eng_camera_fov", "void", [("deg", "num")], "Dikey gorus acisi, derece (10..120; varsayilan 51.43 = pi/3.5). Ekran isini ve dunya->ekran ayni degeri kullanir."),
    ("eng_camera_fov_get", "float", [], "Dikey gorus acisi (derece)."),
    ("eng_camera_mirror", "bool", [("on", "flag")], "Yatay kamera aynasi: 3B sahne ekranda soldan saga cevrilir (HUD/metin cevrilmez); ekran isini, secme ve dunya->ekran ayni aynada. true = acik."),
    ("eng_camera_mirror_get", "bool", [], "Kamera aynasi acik mi."),
    ("eng_wind", "bool", [("x", "num"), ("z", "num")], "Sahnenin ruzgarini (x,z) dunya noktasinda hesaplar (parcaciklari surukleyen alanin aynisi, ayni an); sonra eng_wind_x / eng_wind_z (m/s, yatay). false = sahnede ruzgar yok (vektor 0)."),
    ("eng_wind_x", "float", [], "Son eng_wind sonucunun x bileseni (m/s)."),
    ("eng_wind_z", "float", [], "Son eng_wind sonucunun z bileseni (m/s)."),
    ("eng_particle_burst", "int", [("i", "int"), ("count", "int")], "Sahne varliginin parcacik yayicisindan count (1..havuz) parcacigi BIR ANDA dogurur (varligin su anki yerinde); gorunus editordeki bilesenden. Gercekten doganlarin sayisi (havuz dolunca az). Yayicisiz varlik: hata + 0."),
    ("eng_particle_burst_at", "int", [("i", "int"), ("count", "int"), ("x", "num"), ("y", "num"), ("z", "num")], "eng_particle_burst gibi, ama (x,y,z) dunya noktasinda (vurulan yer, patlama noktasi)."),
    ("eng_particle_rate", "bool", [("i", "int"), ("rate", "num")], "Yayicinin surekli yayma hizini (parcacik/sn) ezer: 0 sustur, <0 sahnedeki degere don. Sahne yeniden yuklenince kalkar."),
    ("eng_particle_alive", "int", [], "Canli parcacik sayisi (sahne + betik, tek havuz)."),
    ("eng_screen_ray", "bool", [("sx", "num"), ("sy", "num")], "Ekran noktasindan (eng_width/eng_height pikseli = dokunma/fare koordinati, sol ust 0,0) dunyaya isin hesaplar; sonra eng_screen_ray_ox.._dz oku (yon birim)."),
    ("eng_screen_ray_ox", "float", [], "Son ekran isininin baslangici x (kamera gozu)."),
    ("eng_screen_ray_oy", "float", [], "Son ekran isininin baslangici y."),
    ("eng_screen_ray_oz", "float", [], "Son ekran isininin baslangici z."),
    ("eng_screen_ray_dx", "float", [], "Son ekran isininin birim yonu x."),
    ("eng_screen_ray_dy", "float", [], "Son ekran isininin birim yonu y."),
    ("eng_screen_ray_dz", "float", [], "Son ekran isininin birim yonu z."),
    ("eng_pick", "float", [("sx", "num"), ("sy", "num"), ("max_dist", "num")], "Secme: ekran noktasindan isin testi. Donus mesafe (-1 iska); carpilan varlik eng_ray_id / eng_ray_scene, nokta eng_ray_x.. (eng_raycast ile ayni ayrinti)."),
    ("eng_world_to_screen", "bool", [("x", "num"), ("y", "num"), ("z", "num")], "Dunya -> ekran: true = kameranin onunde ve ekran icinde. Koordinat eng_screen_x / eng_screen_y (arkadaysa -1)."),
    ("eng_screen_x", "float", [], "Son eng_world_to_screen x (piksel, eng_width uzayi)."),
    ("eng_screen_y", "float", [], "Son eng_world_to_screen y (piksel, sol ust 0)."),
    # sahne blob
    ("eng_scene_load", "bool", [("path", "str")], "Derlenmis sahneyi (.sahneb, engine_sahnec) yukler: modeller, isiklar, govdeler, dunya ayarlari."),
    ("eng_scene_count", "int", [], "Sahne varligi sayisi."),
    ("eng_scene_find", "int", [("name", "str")], "Sahne varliginin dizini, yoksa -1."),
    ("eng_scene_x", "float", [("i", "int")], "Sahne varliginin x'i (dinamikse sim'den)."),
    ("eng_scene_y", "float", [("i", "int")], "Sahne varliginin y'si."),
    ("eng_scene_z", "float", [("i", "int")], "Sahne varliginin z'si."),
    ("eng_scene_name", "str", [("i", "int")], "Sahne varliginin adi."),
    ("eng_scene_script", "str", [("i", "int")],
     "Varliga editorde atanmis Tulpar betiginin (.tpr) yolu; betik bileseni yoksa bos metin. Motor bu betigi CALISTIRMAZ -- yol bir ETIKETTIR, oyun kendi dongusunde okuyup ada gore dallanir (kopru ABI'si duz skaler, callback yok)."),
    ("eng_scene_script_enabled", "bool", [("i", "int")],
     "Varligin betik bileseni ETKIN mi (editordeki 'Etkin' kutusu). Bileseni olmayan varlikta false. Ayri erisimci, cunku 'atanmamis' ile 'atanmis ama kapali' AYRI olgular."),
    # nesne ozellikleri (E4): editorde varliga verilen, betigin varsayilaninin USTUNE yazilmis degerler.
    # Ustune yazilmamis ozellik HATA DEGIL (def doner); sinir disi indeks, ad kurali ve tur uyusmazligi HATA.
    # Dogum aninda (<ad>_baslat) oku, kare icinde degil.
    ("eng_scene_prop_num", "float", [("i", "int"), ("name", "str"), ("def", "num")],
     "Sahne varliginin `sayi` ozelligi (editorde ustune yazilan deger); yazilmamissa def DEGISMEDEN doner (hata degil). Tur uyusmazligi, sinir disi indeks, 23 karakteri asan ya da a-z 0-9 _ disi ad HATA sayar ve def doner. Dogum aninda (baslat) oku."),
    ("eng_scene_prop_int", "int", [("i", "int"), ("name", "str"), ("def", "int")],
     "Sahne varliginin `tam` ozelligi (|v| <= 2^24); yazilmamissa def. Hata kurallari eng_scene_prop_num ile ayni."),
    ("eng_scene_prop_flag", "bool", [("i", "int"), ("name", "str"), ("def", "flag")],
     "Sahne varliginin `bayrak` ozelligi (evet/hayir); yazilmamissa def. Hata kurallari eng_scene_prop_num ile ayni."),
    ("eng_scene_prop_point", "bool", [("i", "int"), ("name", "str"), ("lx", "num"), ("ly", "num"), ("lz", "num")],
     "Sahne varliginin `nokta` ozelligini DUNYA konumu olarak hesaplar; sonuc eng_scene_prop_px/py/pz. (lx,ly,lz) varsayilan YEREL ofset. true = deger sahneden (ustune yazilmis), false = varsayilan; ikisi de ayni kuralla dunyaya cevrilir (varligin yazar konumu + donusu, olcek yok), yani ayni ofset ayni noktayi verir. Sinir disi indekste (lx,ly,lz) oldugu gibi."),
    ("eng_scene_prop_px", "float", [], "Son eng_scene_prop_point sonucunun x'i (dunya)."),
    ("eng_scene_prop_py", "float", [], "Son eng_scene_prop_point sonucunun y'si (dunya)."),
    ("eng_scene_prop_pz", "float", [], "Son eng_scene_prop_point sonucunun z'si (dunya)."),
    ("eng_scene_prop_has", "bool", [("i", "int"), ("name", "str")],
     "Sahne varliginda bu ozellik editorde ustune yazilmis mi (herhangi tur). Yoksa false (hata degil)."),
    ("eng_scene_unload", "bool", [], "Sahneyi bosaltir: govdeler fizikten cikar, cizim durur. Sonra eng_scene_load yeniden cagrilabilir (bolum gecisi)."),
    ("eng_scene_loaded", "bool", [], "Su an yuklu bir sahne var mi."),
    ("eng_scene_vx", "float", [("i", "int")], "Sahne varliginin hizi x (govdesizse 0)."),
    ("eng_scene_vy", "float", [("i", "int")], "Sahne varliginin hizi y."),
    ("eng_scene_vz", "float", [("i", "int")], "Sahne varliginin hizi z."),
    ("eng_scene_is_dynamic", "bool", [("i", "int")], "Sahne varliginin govdesi dinamik mi (kuvvet uygulanabilir mi)."),
    ("eng_scene_set_visible", "bool", [("i", "int"), ("visible", "flag")], "Sahne varligini gizle/goster: gizli varlik cizilmez, isigi eklenmez, govdesi fizik dunyasindan cikar (carpismaz, isin gormez). Sahne yeniden yuklenince hepsi gorunur."),
    ("eng_scene_visible", "bool", [("i", "int")], "Sahne varligi gorunur mu."),
    ("eng_scene_set_drawn", "bool", [("i", "int"), ("drawn", "flag")], "Yalniz cizimi ac/kapa: cizilmeyen varligin govdesi fizikte KALIR (carpisir, isin gorur), isigi eklenir. Oyun parcanin yerine kendi modelini cizerken. Sahne yeniden yuklenince hepsi cizilir."),
    ("eng_scene_drawn", "bool", [("i", "int")], "Sahne varligi ciziliyor mu (eng_scene_set_drawn)."),
    ("eng_scene_animator_trigger", "bool", [("i", "int"), ("name", "str")], "Sahne varliginin animatorune (.sahne `animator`, editorde Animasyon karti) TETIK gonderir; ilgili gecis bir sonraki adimda onu tuketir. Animator ya da o adla tetik yoksa HATA + false."),
    ("eng_scene_animator_param", "bool", [("i", "int"), ("name", "str"), ("v", "num")], "Sahne varliginin animator SAYI parametresini ayarlar. hiz/dikey hareketten her adim yeniden yazilir (bunlari surmek icin baska ad). Yoksa HATA + false."),
    ("eng_scene_animator_state", "str", [("i", "int")], "Sahne varliginin animatorunun gecerli durum adi (\"\" = animator yok)."),
    ("eng_scene_animator_event", "str", [("i", "int")], "Sahne varliginin animator OLAY kuyrugundan en eski olayin adini cikarir (\"\" = bos). `olay <durum> <faz> <ad>` (ayak sesi gibi); kuyruk 8, okunmazsa dolar ve dusen sayilir."),
    ("eng_scene_camera_use", "bool", [("i", "int")], "Sahne varligini (kamera bileseni olmali) kamera yap: goz varligin konumu, bakis -Z, aci/kirpma bilesenden. Sahne yuklenince ILK kamera zaten uygulanir. Kamera bileseni yoksa false."),
    ("eng_scene_sound_play", "int", [("i", "int")], "Sahne varliginin ses bilesenini bilesenin ayarlariyla cal (duzey, dongu, 3B ise varligin konumundan). Dongulu sesler sahne yuklenince kendiliginden baslar. Donus: ses id (0: calmadi; ses kapali ya da bilesen yok)."),
    ("eng_scene_sx", "float", [("i", "int")], "Sahne varliginin dunya olcegi x (ilkelde boyu)."),
    ("eng_scene_sy", "float", [("i", "int")], "Sahne varliginin dunya olcegi y."),
    ("eng_scene_sz", "float", [("i", "int")], "Sahne varliginin dunya olcegi z."),
    ("eng_scene_tint", "int", [("i", "int")], "Sahne varliginin cizim rengi 0xRRGGBB (0 = cizim bileseni yok). renk((c >> 16) & 255, (c >> 8) & 255, c & 255) ile kullanilir."),
    ("eng_scene_primitive", "int", [("i", "int")], "Sahne varliginin ilkel yuvasi (content/primitives.hpp: 10 kup, 11 kure, ...; -1 ilkel degil)."),
    ("eng_scene_set_velocity", "void", [("i", "int"), ("vx", "num"), ("vy", "num"), ("vz", "num")], "Sahne govdesinin hizi (dinamik degilse hata loglanir, cagri yok sayilir)."),
    ("eng_scene_impulse", "void", [("i", "int"), ("ix", "num"), ("iy", "num"), ("iz", "num")], "Sahne govdesinin hizina ekler (dinamik degilse hata loglanir)."),
    ("eng_scene_set_pos", "bool", [("i", "int"), ("x", "num"), ("y", "num"), ("z", "num")], "Sahne varligini tasi (govdesiz / sabit / tetik; cizim, isik, parcacik, 3B ses birlikte). Sabit govde isinlanir, ustundekileri itmez. Dinamik govdeli varlik ve karakterde hata + false. Cocuklar gelmez; sahne yeniden yuklenince yazarin yerine doner."),
    ("eng_scene_set_rot", "bool", [("i", "int"), ("rx", "num"), ("ry", "num"), ("rz", "num")], "Sahne varliginin donusu (derece, editorun kurali: once X, sonra Y, sonra Z). eng_scene_set_pos'la ayni kosullar."),
    ("eng_scene_rotate", "bool", [("i", "int"), ("dx", "num"), ("dy", "num"), ("dz", "num")], "Sahne varligini DUNYA eksenlerinde dondurur (derece ekler; her karede dy = hiz * dt ile surekli donus). eng_scene_set_pos'la ayni kosullar."),
    ("eng_scene_home_x", "float", [("i", "int")], "Sahne varliginin editorde yerlestirildigi x (tasinsa da degismez)."),
    ("eng_scene_home_y", "float", [("i", "int")], "Editorde yerlestirildigi y."),
    ("eng_scene_home_z", "float", [("i", "int")], "Editorde yerlestirildigi z."),
    ("eng_scene_is_character", "bool", [("i", "int")], "Sahne varligi karakter mi (Karakter Kontrolcusu bileseni + dogdu)."),
    ("eng_scene_character_move", "void", [("i", "int"), ("vx", "num"), ("vz", "num"), ("jump", "flag")], "Sahne karakterine yatay hiz istegi (KALICI; durmak icin 0,0) + zipla (kenar-tetikli)."),
    ("eng_scene_character_grounded", "bool", [("i", "int")], "Sahne karakteri zeminde mi."),
    ("eng_scene_character_set_jump", "void", [("i", "int"), ("speed", "num")], "Sahne karakterinin ziplama hizi (m/s)."),
    # varliklar
    ("eng_spawn_box", "int", [("x", "num"), ("y", "num"), ("z", "num"), ("hx", "num"), ("hy", "num"), ("hz", "num"), ("dynamic", "flag"), ("color", "color")], "Kutu (yarim kenarlar) + fizik govdesi. Donus: varlik id (0 hata)."),
    ("eng_spawn_sphere", "int", [("x", "num"), ("y", "num"), ("z", "num"), ("radius", "num"), ("dynamic", "flag"), ("color", "color")], "Kure + fizik govdesi. Donus: varlik id."),
    ("eng_spawn_ground", "int", [("half_size", "num"), ("color", "color")], "Dama dokulu zemin (ust yuz y=0) + sabit govde. Donus: varlik id."),
    ("eng_spawn_kinematic_box", "int", [("x", "num"), ("y", "num"), ("z", "num"), ("hx", "num"), ("hy", "num"), ("hz", "num"), ("color", "color")], "KINEMATIK kutu: hareket ettirilir (eng_kinematic_move / eng_set_velocity), dinamik govdeleri iter ve onlarla carpisir; kuvvet/yercekimi/carpma onu etkilemez. Donus: varlik id."),
    ("eng_spawn_kinematic_sphere", "int", [("x", "num"), ("y", "num"), ("z", "num"), ("radius", "num"), ("color", "color")], "KINEMATIK kure (bkz. eng_spawn_kinematic_box). Donus: varlik id."),
    ("eng_kinematic_move", "void", [("id", "int"), ("x", "num"), ("y", "num"), ("z", "num")], "Kinematik govdeyi hedefe surur: bu karenin sim adimlarinda varir, hiz turetilir (itme dogru). Hedef verilmeyen karede durur. Kinematik olmayan varlikta HATA."),
    ("eng_is_kinematic", "bool", [("id", "int")], "Varlik kinematik govde mi."),
    # Carpisma gruplari (Geri bildirim #25): takim mermisi kendi birliklerinin icinden gecer.
    ("eng_collision_group", "bool", [("id", "int"), ("group", "int")], "Govdeyi carpisma grubuna (0..15) alir; grup 0 varsayilan (grup atanmamis her sey: sahne, zemin). Iki grubun cifti eng_collision_pair ile kapaliysa govdeleri HIC temas kurmaz (tepki, temas/tetik olayi yok). Isinlanip yeniden kurulan govdede grup korunur. Karakter / govdesiz varlik / sinir disi grup: HATA, false."),
    ("eng_collision_group_of", "int", [("id", "int")], "Varligin carpisma grubu (0 varsayilan)."),
    ("eng_collision_pair", "bool", [("a", "int"), ("b", "int"), ("collide", "flag")], "Iki grubun govdeleri carpisir mi (simetrik; baslangicta hepsi carpisir). (0, 0) kapatilamaz. Bir sonraki fizik adiminda gecerli; eng_init sifirlar, sahne bosaltmak sifirlamaz. Isin testi ve secme gruplari gormez."),
    ("eng_lock_rotation", "bool", [("id", "int"), ("lock", "flag")], "Donme kilidi (Geri bildirim #26): dinamik govde oteleme serbest, DONMEZ (devrilmez); kilitlenince dik konuma doner, acisal hiz sifir. Ustune govdesiz parca (kafa, kalkan) tasiyan birlik icin. Isinlanip yeniden kurulan govdede korunur. Dinamik olmayan varlik: HATA, false."),
    ("eng_rotation_locked", "bool", [("id", "int")], "Govdenin donmesi kilitli mi."),
    ("eng_set_visible", "void", [("id", "int"), ("visible", "flag")], "Kopru varligini gizle/goster: gizli varlik cizilmez (isik varliginin isigi da eklenmez); fizik govdesi aynen kalir (carpisir, isin gorur). Ornek: fizik govdesi kutu, gorunen ustune konan iskeletli karakter."),
    ("eng_visible", "bool", [("id", "int")], "Kopru varligi gorunur mu."),
    ("eng_drawn_height", "float", [("id", "int")], "Cizilen dikey boy (m): model = olcek x model sinir kutusu yuksekligi, kutu 2*hy*olcek, kure/karakter cap*olcek; gizli varlik ve isik 0. Gorunurluk kapisi icin (olcek gerceklesti mi). Olu id: HATA, 0."),
    ("eng_collision_pair_on", "bool", [("a", "int"), ("b", "int")], "Iki grubun govdeleri su an carpisiyor mu (tablo okumasi)."),
    ("eng_spawn_trigger_box", "int", [("x", "num"), ("y", "num"), ("z", "num"), ("hx", "num"), ("hy", "num"), ("hz", "num")], "Tetik (bolge) kutusu: GORUNMEZ, carpisma tepkisi yok; icine giren/cikan govdeler eng_trigger_* kuyrugunda. eng_set_pos tasir. Donus: varlik id."),
    ("eng_spawn_trigger_sphere", "int", [("x", "num"), ("y", "num"), ("z", "num"), ("radius", "num")], "Tetik (bolge) kuresi. Donus: varlik id."),
    ("eng_spawn_character", "int", [("x", "num"), ("y", "num"), ("z", "num"), ("radius", "num"), ("height", "num"), ("color", "color")], "Karakter denetleyicisi (sanal kapsul): rampada kaymaz, basamak cikar, zemine yapisir. Konum AYAK tabani; boy > 2*yaricap. Donus: varlik id."),
    ("eng_character_move", "void", [("id", "int"), ("vx", "num"), ("vz", "num"), ("jump", "flag")], "Karaktere yatay hiz istegi (KALICI; durmak icin 0,0) + zipla (kenar-tetikli). Dikey hiz motorun."),
    ("eng_character_grounded", "bool", [("id", "int")], "Karakter zeminde mi (yurunebilir yuzeyde)."),
    ("eng_character_ground_state", "int", [("id", "int")], "Zemin durumu: 0 zeminde, 1 dik yamac (kayar), 2 desteksiz, 3 havada."),
    ("eng_character_set_jump", "void", [("id", "int"), ("speed", "num")], "Ziplama hizi (m/s, varsayilan 4.0)."),
    ("eng_load_model", "int", [("path", "str")], "glTF modeli yukler. Donus: model tutamaci, -1 hata."),
    ("eng_model_morph_count", "int", [("asset", "int")], "Modelin morph hedefi sayisi (glTF targets; 0 = yok)."),
    ("eng_morph_weight", "void", [("id", "int"), ("target", "int"), ("w", "num")], "Model varliginin morph hedef agirligi (genelde 0..1). Ilk cagri varliga kopya mesh yuvasi alir; havuz 16."),
    ("eng_morph_get", "float", [("id", "int"), ("target", "int")], "Morph hedef agirligini okur."),
    ("eng_morph_rejected", "int", [], "Havuz/mesh tavani yuzunden reddedilen morph sayisi."),
    ("eng_model_lod", "int", [("asset", "int"), ("lod1", "num"), ("lod2", "num")], "Modelin LOD gecis mesafeleri (m; 0 = varsayilan). lod2 < lod1 / negatif: hata, 0. 1 = ok (A7)."),
    ("eng_device_tier", "int", [], "Cihaz sinifi: 0 dusuk, 1 orta, 2 yuksek (GPU adindan)."),
    ("eng_skin_budget", "int", [], "Cihaz sinifinin kare basina iskeletli kose butcesi (dusuk 50K olculdu; orta/yuksek tahmin)."),
    ("eng_skin_verts", "int", [], "Son karede cizilen iskeletli kose sayisi."),
    ("eng_mesh_begin", "int", [], "Kodla mesh kuruculugunu sifirlar (P1). 1 = ok."),
    ("eng_mesh_vertex", "int", [("x", "num"), ("y", "num"), ("z", "num"), ("u", "num"), ("v", "num")], "Kurucuya kose ekler (4096 tavan). Donus: kose indeksi, -1 tavan."),
    ("eng_mesh_tri", "int", [("a", "int"), ("b", "int"), ("c", "int")], "Kurucuya ucgen ekler (8192 tavan, CCW). 1 = ok, 0 = reddedildi (sayilir)."),
    ("eng_mesh_color", "void", [("color", "color")], "Kodla mesh'in tek malzeme rengi."),
    ("eng_mesh_vertex_count", "int", [], "Kurucudaki kose sayisi."),
    ("eng_mesh_tri_count", "int", [], "Kurucudaki ucgen sayisi."),
    ("eng_mesh_rejected", "int", [], "mesh_begin'den beri tavan/gecersiz yuzunden reddedilen ekleme sayisi."),
    ("eng_mesh_poly_point", "int", [("x", "num"), ("z", "num")], "Cokgen noktasi (XZ) ekler (en cok 32). Donus: nokta sayisi."),
    ("eng_mesh_poly_extrude", "int", [("h", "num")], "Cokgen noktalarini h kadar kati yapar (h<=0: yalniz ust yuz). Donus: eklenen ucgen, 0 = gecersiz cokgen/tavan."),
    ("eng_mesh_end", "int", [], "Kurulan mesh'i modele cevirir. Donus: model tutamaci (eng_spawn_model ile cizilir), -1 hata."),
    ("eng_spawn_model", "int", [("asset", "int"), ("x", "num"), ("y", "num"), ("z", "num"), ("scale", "num"), ("tint", "color")], "Model varligi (govdesiz). Donus: varlik id."),
    ("eng_spawn_light", "int", [("x", "num"), ("y", "num"), ("z", "num"), ("color", "color"), ("intensity", "num"), ("radius", "num")], "Nokta isik. Donus: varlik id."),
    ("eng_despawn", "void", [("id", "int")], "Varligi (ve govdesini) siler."),
    ("eng_alive", "bool", [("id", "int")], "Id hala canli mi (nesil dahil)."),
    ("eng_count", "int", [], "Canli varlik sayisi."),
    ("eng_x", "float", [("id", "int")], "Varlik x (dinamikse sim'den)."),
    ("eng_y", "float", [("id", "int")], "Varlik y."),
    ("eng_z", "float", [("id", "int")], "Varlik z."),
    ("eng_set_pos", "void", [("id", "int"), ("x", "num"), ("y", "num"), ("z", "num")], "Isinlar. Sabit/kinematik govde YERINDE tasinir (yeniden kurulmaz, ayirma yok); dinamik govde yeniden kurulur (hiz sifir)."),
    ("eng_set_color", "void", [("id", "int"), ("color", "color")], "Varlik rengi."),
    ("eng_set_scale", "void", [("id", "int"), ("scale", "num")], "Gorsel olcek (fizik govdesi degismez)."),
    ("eng_set_yaw", "void", [("id", "int"), ("yaw_deg", "num")], "Y ekseni donusu (derece); dinamik govdede sim ezer."),
    ("eng_set_mirror", "void", [("id", "int"), ("on", "flag")], "Gorsel yatay ayna: model kendi X ekseninde cevrik cizilir (yan bakista yuz kameraya donuk kalir, yon degisir); fizik ve yaw degismez."),
    ("eng_vx", "float", [("id", "int")], "Hiz x."),
    ("eng_vy", "float", [("id", "int")], "Hiz y."),
    ("eng_vz", "float", [("id", "int")], "Hiz z."),
    ("eng_set_velocity", "void", [("id", "int"), ("vx", "num"), ("vy", "num"), ("vz", "num")], "Dinamik govdenin hizi."),
    ("eng_impulse", "void", [("id", "int"), ("ix", "num"), ("iy", "num"), ("iz", "num")], "Hiza ekler (ziplama, itme)."),
    ("eng_is_dynamic", "bool", [("id", "int")], "Dinamik govde mi."),
    ("eng_awake", "bool", [("id", "int")], "Govde uyanik mi (hareket ediyor)."),
    # kodla uretilen varliga betik baglama (sahnedeki `betik "x.tpr"` atamasinin kod ikizi)
    ("eng_script_attach", "bool", [("id", "int"), ("name", "str")],
     "Kopru varligina davranis betigi BAGLAR: \"davranis/dusman.tpr\" ya da \"dusman\" -> <taban>_baslat(id) hemen, <taban>_guncelle(id, dt) her kare (yuva sirasi, fizikten sonra), _carpisma(id, diger, olay, x, y, z, hiz, diger_sahne), _tetik_girdi/_cikti(id, diger, diger_sahne), _bolge_girdi/_cikti(id, bolge, bolge_sahne), _bitir(id). `id` ve `diger` KOPRU id'si (0 = kopru varligi degil), son arguman SAHNE dizini (-1). Ikinci baglama oncekinin yerini alir (once onun _bitir'i). Hic kancasi bulunamayan ad, olu id ya da dolu havuz: HATA + false, onceki baglanti degismez."),
    ("eng_script_detach", "bool", [("id", "int")], "Bagli betigi cozer: once baglanti kalkar, sonra <taban>_bitir(id) (varlik hala canli). false = bagli betik yoktu (hata degil). eng_despawn ve kapanis da _bitir'i kendisi cagirir."),
    ("eng_script_name", "str", [("id", "int")], "Varliga bagli betigin taban adi (\"dusman\"); betik yoksa ya da id 0 ise bos metin (hata degil; kanca icinde betik_adi(diger) guvenli). Olu id HATA."),
    ("eng_script_count", "int", [], "Betik bagli kopru varligi sayisi (havuz tavani 512)."),
    # model animasyonu
    ("eng_model_clip_count", "int", [("asset", "int")], "Modelin animasyon klip sayisi (glTF animations)."),
    ("eng_model_clip_duration", "float", [("asset", "int"), ("clip", "int")], "Klibin suresi (s)."),
    ("eng_model_clip_name", "str", [("asset", "int"), ("clip", "int")], "Klibin adi."),
    ("eng_set_anim", "void", [("id", "int"), ("clip", "int"), ("speed", "num"), ("loop", "flag")], "Model varligina klip atar; her kare poz degerlendirilir. clip < 0: animasyonu kapat (statik)."),
    ("eng_anim_crossfade", "void", [("id", "int"), ("clip", "int"), ("speed", "num"), ("loop", "flag"), ("fade_s", "num")], "Yumusak gecis: calan klip fade_s saniyede yenisine karisir (smoothstep). Calan klip yoksa / fade_s <= 0: eng_set_anim gibi aninda. Iki klip ayni iskelete ait olmali (degilse aninda)."),
    ("eng_anim_fading", "bool", [("id", "int")], "Gecis (eng_anim_crossfade) suruyor mu."),
    ("eng_animator_set", "bool", [("id", "int"), ("path", "str")], "Varliga animator baglar (.animator: durum makinesi + 1B karisim + gecis kosulu; klip adlari modelden cozulur). false: hata (satir/klip adi Konsol'da). eng_set_anim / eng_anim_crossfade'i ezer."),
    ("eng_animator_clear", "void", [("id", "int")], "Animatoru kaldirir (varlik statige / eng_set_anim'e doner)."),
    ("eng_animator_param", "void", [("id", "int"), ("name", "str"), ("v", "num")], "Animator sayi parametresini ayarlar (orn. hiz); gecis kosullari ve 1B karisim bunu okur."),
    ("eng_animator_trigger", "void", [("id", "int"), ("name", "str")], "Animator tetigini kurar; bir sonraki adimda ilgili gecis onu TUKETIR."),
    ("eng_animator_state", "str", [("id", "int")], "Animatorun gecerli durum adi (\"\" yok)."),
    ("eng_animator_fading", "bool", [("id", "int")], "Animator durum gecisi suruyor mu."),
    ("eng_animator_event", "str", [("id", "int")], "Animator olay kuyrugundan EN ESKI olayin adini cikarir (\"\" = bos). Olay .animator'da `olay <durum> <faz 0..1> <ad>`; durum fazi esigi gecince kuyruga girer, kuyruk 8 (dolunca duser ve sayilir). Kok hareketi: durum satirinda `kok` -> klibin kok yatay otelenmesi varligi yuruttur."),
    ("eng_anim_time", "float", [("id", "int")], "Varligin klip icindeki ani (s)."),
    ("eng_anim_done", "bool", [("id", "int")], "Dongusuz klip bitti mi."),
    # girdi
    ("eng_key_down", "bool", [("name", "str")], "Tus basili mi: \"W\",\"A\",\"SPACE\",\"UP\",\"ESC\",\"ENTER\",\"SHIFT\",\"0\"..\"9\"."),
    ("eng_key_pressed", "bool", [("name", "str")], "Tus bu karede basildi mi."),
    ("eng_key_test_press", "void", [("name", "str")], "Pencersiz dogrulama: sonraki kareye bu tusun basisini enjekte eder (eng_key_pressed ve sahne animatoru tuslari gorur)."),
    ("eng_back_pressed", "bool", [], "Geri bu karede basildi mi: Android'de sistem geri tusu, masaustunde Esc. ILK cagri geri tusunu OYUNA baglar: Android'de etkinlik artik kapanmaz, oyun karar verir (duraklat/menu; cikmak icin eng_close). Hic sormayan oyunda sistem eski davranisla kapatir. Android'de eng_key_pressed(\"ESC\") ayni basisi gorur."),
    ("eng_back_test_press", "void", [], "Pencersiz dogrulama: sonraki kareye bir geri basisi enjekte eder (o kare eng_back_pressed true)."),
    ("eng_app_paused", "bool", [], "Uygulama arka planda mi (Android: ana ekran / baska uygulama; masaustunde false). Motor arka plana geciste sesi KENDISI durdurur, donuste surdurur; oyun bunu duraklatma karari icin okur."),
    ("eng_low_memory_count", "int", [], "Sistemin dusuk bellek uyarisi sayisi (Android onLowMemory; masaustunde 0). Artarsa oyun onbellek/efekt birakabilir."),
    ("eng_safe_inset_left", "int", [], "Guvenli alan: ekran centigi pencereye dusuyorsa SOL kenardan bosluk (eng_width biriminde piksel; yoksa 0). HUD/dugmeler bu bosluklarin icine yerlessin."),
    ("eng_safe_inset_top", "int", [], "Guvenli alan: UST kenardan bosluk (piksel; yoksa 0)."),
    ("eng_safe_inset_right", "int", [], "Guvenli alan: SAG kenardan bosluk (piksel; yoksa 0)."),
    ("eng_safe_inset_bottom", "int", [], "Guvenli alan: ALT kenardan bosluk (piksel; yoksa 0). Android'de pencere centige ancak tulpar.toml [android] cutout = \"short_edges\" ile uzanir."),
    ("eng_debug_safe_insets", "void", [("left", "int"), ("top", "int"), ("right", "int"), ("bottom", "int")], "TEST/olcum: guvenli alani taklit eder (penceresiz kipte centikli telefon yerlesimi; host degerinin yerine gecer). Bir sonraki kare basindan gecerli; dordu de -1 = taklit kapali."),
    ("eng_touch_count", "int", [], "Ekrandaki parmak sayisi (masaustunde 0; TULPAR_ENGINE_DOKUNMATIK=1 ile fare = parmak 0)."),
    ("eng_touch_x", "float", [("i", "int")], "i. parmagin x'i (piksel)."),
    ("eng_touch_y", "float", [("i", "int")], "i. parmagin y'si (piksel)."),
    ("eng_touch_id", "int", [("i", "int")], "i. basili parmagin KIMLIGI (eng_touch_x/y ile ayni sira). Bir parmak kalkinca obur parmaklarin DIZINI kayar, KIMLIGI kalir: joystick + dugme ayni anda, ayni cihazda iki oyuncu. Yoksa -1."),
    ("eng_stick_x", "float", [], "Sanal joystick x (-1..1; sol yarim ekran surukleme)."),
    ("eng_stick_y", "float", [], "Sanal joystick y (-1..1; ileri = +)."),
    ("eng_stick_action", "bool", [], "Sag yarim ekrana kisa dokunus (bu karede)."),
    # Geri bildirim #31 (2026-11-04): gorunen cubuk, haric alanlar, basili-tut kipi.
    ("eng_stick_pressed", "bool", [], "Sag yarida parmagin BASILDIGI kare (iki kipte de; kisa dokunusun birakisini beklemez)."),
    ("eng_stick_hold", "void", [("on", "flag")], "Eylem kipi: acik = sag yarida parmak BASILI oldugu her kare eng_stick_action true (surekli vurus); kapali (varsayilan) = kisa dokunusun BIRAKILDIGI kare."),
    ("eng_stick_exclude", "bool", [("i", "int"), ("x", "num"), ("y", "num"), ("w", "num"), ("h", "num")], "Haric alan i (0..7), dokunus pikselinde: burada BASLAYAN parmak ne cubugu ne eylemi surer (oyunun dugmesi saldiri sayilmaz). w <= 0 alani siler. Sinir disi i: HATA + false."),
    ("eng_stick_visible", "void", [("on", "flag")], "Sol yarida suruklenirken cubugun tabani ve topuzu ekranda cizilir (oyunun arayuzunun ALTINDA)."),
    ("eng_look_dx", "float", [], "Bakis, piksel/kare: sag fare tusuyla surukleme + (dokunmatik) sag yarim surukleme."),
    ("eng_mouse_x", "float", [], "Fare x (masaustu)."),
    ("eng_mouse_y", "float", [], "Fare y (masaustu)."),
    ("eng_mouse_down", "bool", [("button", "int")], "Fare tusu basili mi (0 sol, 1 sag, 2 orta)."),
    # HUD
    ("eng_text", "void", [("s", "str"), ("x", "num"), ("y", "num"), ("scale", "num"), ("color", "color")], "Ekrana metin (kare icinde cagir; font yoksa sessizce atlanir, logda uyari)."),
    ("eng_rect", "void", [("x", "num"), ("y", "num"), ("w", "num"), ("h", "num"), ("color", "color")], "Ekrana duz dikdortgen (kare icinde cagir)."),
    ("eng_image_load", "int", [("path", "str")], "Arayuz RESMI yukler (PNG/JPG -> sRGB doku, mip yok; sabit 32 yuva, ayni yol ayni tutamac). Donus: resim tutamaci, -1 hata ya da tavan dolu (kapanista sayilir)."),
    ("eng_image", "void", [("img", "int"), ("x", "num"), ("y", "num"), ("w", "num"), ("h", "num"), ("color", "color")], "Resmi ekrana cizer (HUD sirasinda, kare icinde). Renk tint carpani: BEYAZ = resmin kendisi; alfa 255 + opak resim harmanlamasiz yoldan (TBDR'de tam ekran panel ucuz)."),
    ("eng_image_uv", "void", [("img", "int"), ("x", "num"), ("y", "num"), ("w", "num"), ("h", "num"), ("u0", "num"), ("v0", "num"), ("u1", "num"), ("v1", "num"), ("color", "color")], "Resmin [u0,v0]-[u1,v1] bolgesini cizer (atlas hucresi: ikon, portre; 0..1, sol ust 0,0)."),
    ("eng_image_w", "int", [("img", "int")], "Resmin genisligi (piksel)."),
    ("eng_image_h", "int", [("img", "int")], "Resmin yuksekligi (piksel)."),
    ("eng_image_nine", "void", [("img", "int"), ("x", "num"), ("y", "num"), ("w", "num"), ("h", "num"), ("u0", "num"), ("v0", "num"), ("u1", "num"), ("v1", "num"), ("src_px", "num"), ("edge", "num"), ("color", "color")], "9 DILIM: resmin [u0,v0]-[u1,v1] bolgesini kenarlari gerilmeden kutuya cizer (panel/dugme cercevesi). Kenar kaynakta src_px piksel, ekranda edge birim; kose kutuya sigmazsa kutunun yarisina iner, 0.5'ten ince orta serit cizilmez. 9 ayri eng_image_uv cagrisiyla piksel piksel ayni, tek FFI cagrisi."),
    ("eng_image_grid", "int", [("img", "int"), ("cell_w", "int"), ("cell_h", "int"), ("pad", "int")], "ATLAS: resmi cell_w x cell_h piksellik hucrelere boler (numara soldan saga, yukaridan asagi; her kenardan pad piksel ice). Donus hucre sayisi, gecersiz izgarada 0 + HATA."),
    ("eng_image_dither", "bool", [("img", "int"), ("on", "flag")], "Resmin HARMANLI cizimlerinde alfa titretmesi (+-0.5/255, ekran pikseline bagli gurultu): dusuk alfali genis yumusak gecislerde (isilti, golge) 8 bitlik hedefin halka/bant cizmesini kirar. Varsayilan kapali (pikseller bayt bayt ayni); opak cizimde etkisiz. Yukleme aninda bir kez."),
    ("eng_image_cell", "void", [("img", "int"), ("index", "int"), ("x", "num"), ("y", "num"), ("w", "num"), ("h", "num"), ("color", "color")], "ATLAS hucresini (eng_image_grid) kutuya cizer. Izgara yoksa ya da numara disariysa HATA, cizim yok."),
    ("eng_image_rot", "void", [("img", "int"), ("x", "num"), ("y", "num"), ("w", "num"), ("h", "num"), ("angle_deg", "num"), ("pivot_u", "num"), ("pivot_v", "num"), ("flip", "int"), ("color", "color")], "Resmi DONDUREREK / AYNALAYARAK cizer: aci derece (ekranda saat yonu), pivot kutuya goreli (0.5,0.5 merkez, 0,0 sol ust), ayna 0 yok / 1 yatay / 2 dikey / 3 ikisi. Aci 0 + ayna 0 = eng_image ile ayni. Kirpma kutusunu kismen asan donmus resim kesilemez: kesilmeden cizilir, eng_ui_clip_stat(2) sayar. Gecersiz aci/ayna HATA, cizim yok."),
    ("eng_image_cell_rot", "void", [("img", "int"), ("index", "int"), ("x", "num"), ("y", "num"), ("w", "num"), ("h", "num"), ("angle_deg", "num"), ("pivot_u", "num"), ("pivot_v", "num"), ("flip", "int"), ("color", "color")], "ATLAS hucresini donme / pivot / ayna ile cizer (eng_image_rot kurallari; sola yuruyen karakter = ayna 1)."),
    ("eng_ui_clip", "void", [("x", "num"), ("y", "num"), ("w", "num"), ("h", "num")], "KIRPMA ac: sonraki HUD cizimleri (dikdortgen, yazi, resim, 9 dilim, widget) bu kutuya kesilir (CPU, eksen hizali, UV orantili). Ic ice en cok 8 (kesisim). Dokunma alanlari kirpilmaz. Kare icinde; eng_ui_clip_end ile kapat."),
    ("eng_ui_clip_end", "void", [], "KIRPMA kapat (son acilan). Acik kirpma yokken HATA."),
    ("eng_ui_clip_stat", "int", [("which", "int")], "Son karenin kirpma sayaci: 0 tamamen kirpilip uretilmeyen dortgen, 1 kesilerek kuculen dortgen, 2 kutuyu kismen asip kesilemeden cizilen donmus resim."),
    ("eng_frame_cap", "bool", [("fps", "int")], "KARE HIZI SINIRI: 0 kapali (varsayilan), 1..240. Pencerede kare basinda kalan sure kadar uyunur (yonetim ekraninda pil). Penceresizde uyunmaz, sayilir."),
    ("eng_frame_cap_stat", "int", [("which", "int")], "Kare hizi siniri sayaci: 0 uyku sayisi, 1 toplam uyku (ms)."),
    ("eng_http_request", "int", [("method", "str"), ("url", "str"), ("body", "str"), ("headers", "str")], "HTTP istegi KUYRUGA yazar (engellemez; motorun is parcacigi yapar). Yontem GET/POST/PUT/DELETE; basliklar 'Ad: deger' satirlari (\\n ayrili) ya da bos. http:// ve https:// (mbedTLS; sertifika + ad dogrulamasi zorunlu, kok paket sistemden ya da TULPAR_CA_BUNDLE). Donus: tutamac, 0 hata (8 yuva dolu, govde > 64 KB ...)."),
    ("eng_http_state", "int", [("h", "int")], "Istek durumu: 0 gecersiz tutamac, 1 suruyor, 2 bitti (yanit alindi; 4xx/5xx de 'bitti'), 3 hata (eng_http_error)."),
    ("eng_http_status", "int", [("h", "int")], "HTTP durum kodu (200, 404 ...); bitmemisse 0."),
    ("eng_http_body", "str", [("h", "int")], "Yanit govdesi (en cok 1 MB; daha buyugu HATA olur, kesilmez). eng_http_release'e kadar gecerli."),
    ("eng_http_error", "str", [("h", "int")], "Hata metni (durum 3)."),
    ("eng_http_ms", "int", [("h", "int")], "Istek suresi (ms): baglanti + gonderme + yanit."),
    ("eng_http_release", "bool", [("h", "int")], "Yuvayi birakir (surerken HATA + false). Her istek birakilmali: 8 yuva."),
    ("eng_http_timeout", "void", [("ms", "int")], "Baglanti/okuma zaman asimi (1000..120000 ms, varsayilan 15000)."),
    ("eng_text_input", "bool", [("on", "flag")], "METIN GIRISI ac/kapat: Android'de ekran klavyesi acilir/kapanir; acikken yazilanlar biriktirilir (masaustu: klavye)."),
    ("eng_text_input_take", "str", [], "Son cagridan beri yazilanlar (UTF-8). Silme '\\b', enter '\\n' karakteriyle gelir. Her kare cagrilir."),
    ("eng_text_input_inject", "void", [("s", "str")], "Penceresiz dogrulama: metin yazilmis gibi enjekte eder (giris acik olmali). '<SIL>' silme, '<ENTER>' enter."),
    ("eng_text_input_active", "bool", [], "Metin girisi acik mi."),
    ("eng_text_apply", "str", [("old", "str")], "Yazilanlari METNE uygular ve tamponu bosaltir: silme son UTF-8 karakteri siler, enter metne girmez (eng_text_input_enter sayar). Metin kutusu her kare cagirir."),
    ("eng_text_input_enter", "int", [], "Son eng_text_apply'da basilan enter sayisi."),
    ("eng_text_pop", "str", [("s", "str")], "UTF-8 metnin SON KARAKTERINI siler (silme tusu; cok baytli harf tek seferde gider)."),
    ("eng_text_width", "float", [("s", "str"), ("scale", "num")], "Metnin piksel genisligi (eng_text ile ayni kural: shaping'li tablo metni kapsiyorsa onun genisligi)."),
    ("eng_text_table_add", "bool", [("s", "str")], "CEVIRI METNI ekler (UTF-8; Arapca, Farsca, Ibranice... dahil). eng_text_table_load'dan ONCE, kare disinda. Tablo dolunca (512 metin / 64 KB) HATA + false."),
    ("eng_text_table_load", "bool", [], "Eklenen metinlerin gliflerinden SHAPING'LI fontu kurar (OpenType bitisik bicimler, sagdan sola sira; HUD fontuyla ayni dosya ve boy). Bir kez, kare disinda. Sonra eng_text: metnin butun glifleri bu atlastaysa shaping'le, degilse eski fontla cizilir."),
    ("eng_text_shaped_stat", "int", [("which", "int")], "Shaping sayaci: 0 shaping'le cizilen metin, 1 tablo yuklu iken eski fonta dusen metin, 2 atlastaki glif sayisi, 3 SDF'le cizilen buyuk metin (olcek >= 1.5; 0 = SDF kapali ya da buyuk metin yok)."),
    # ses
    ("eng_audio_open", "bool", [("rate", "int"), ("channels", "int")], "Ses cihazini acar (0,0 = varsayilan 48 kHz stereo). Acilamazsa false: oyun sessiz devam eder, hata loglanir."),
    ("eng_audio_close", "void", [], "Ses cihazini kapatir (calan sesler durur)."),
    ("eng_audio_ok", "bool", [], "Ses cihazi acik mi."),
    ("eng_audio_backend", "str", [], "Ses arka ucu ve cihaz adi (\"pulseaudio 'Speakers' 48000 Hz ...\"); kapaliysa bos."),
    ("eng_audio_load", "int", [("path", "str")], "Ses dosyasi yukler (WAV/FLAC/MP3) -> klip tutamaci, -1 hata. Ayni yol tek kez yuklenir."),
    ("eng_audio_tone", "int", [("hz", "num"), ("seconds", "num")], "Sentetik sinus klibi uretir -> klip tutamaci. Ayni (frekans, sure) ayni tutamaci verir."),
    ("eng_audio_play", "int", [("clip", "int"), ("gain", "num"), ("loop", "flag")], "Klibi calar. Donus: ses id'si (0 hata). Ses seviyesi ana seviyeyle carpilir."),
    ("eng_audio_beep", "int", [("hz", "num"), ("seconds", "num"), ("gain", "num")], "Ton uret + cal (tek cagri). Donus: ses id'si."),
    ("eng_audio_stop", "void", [("voice", "int")], "Calan sesi durdurur."),
    ("eng_audio_stop_all", "void", [], "Butun sesleri durdurur."),
    ("eng_audio_master", "void", [("gain", "num")], "Ana ses seviyesi (0..4); calan sesler de guncellenir."),
    ("eng_music_slots", "bool", [("count", "int"), ("seconds", "int")], "Muzik yuvasi SAYISI (0..2) ve SURESI (1..600 s); eng_audio_open'dan ONCE. Varsayilan 2 x 64 s. 0: yuva yok, ses acilisinda tampon ayrilmaz. Ses acikken ya da aralik disinda HATA + false."),
    ("eng_music_slot_load", "int", [("slot", "int"), ("path", "str")], "Muzik YUVASINA (varsayilan 0..1; ses acilirken 2 x 64 s sabit tampon, sayi/sure eng_music_slots ile) parca cozer: yuvanin eski parcasini calan sesler durdurulur, karistiricinin bir callback'i beklenir, sonra yazilir — arena buyumez. Donus: sure ms; -1 hata, -2 parca 64 s'den uzun (reddedilir, kapanista sayilir)."),
    ("eng_music_slot_clip", "int", [("slot", "int")], "Muzik yuvasinin SABIT klip tutamaci (eng_audio_play / eng_audio_gain ile kullanilir); yuva bossa calma istegi HATA verir. -1 hata."),
    ("eng_audio_gain", "void", [("voice", "int"), ("gain", "num")], "Calan TEK sesin seviyesi (0..4, ana seviyeyle carpilir); karistirici blok boyunca rampalar (tik yok). Muzik capraz gecisi, diyalogda muzigi kisma. Bitmis sesin id'si yok sayilir."),
    ("eng_audio_pitch", "void", [("voice", "int"), ("pitch", "num")], "Calan TEK sesin perdesi (calma hizi orani): 2 bir oktav ince ve iki kat kisa, 0.5 kalin ve iki kat uzun. 0.1..4 disi kenetlenir (HATA). Motor sesi gaza gore, carpma sesinde her seferinde biraz farkli perde. Bitmis sesin id'si yok sayilir."),
    # 3B ses (2026-11-04): karistiricinin uzamsal yolu koprude. Dinleyici varsayilan olarak KAMERA
    # (her kare eng_camera'nin goz/hedefi); eng_audio_listener cagrilinca elle kalir.
    ("eng_audio_play_3d", "int", [("clip", "int"), ("x", "num"), ("y", "num"), ("z", "num"), ("gain", "num"), ("loop", "flag")], "Klibi DUNYA konumunda calar (mesafe sonumu + panlama + kafa golgesi; eng_audio_3d hrtf=1 ise HRTF). Donus: ses id'si (0 hata). Ses seviyesi ana seviyeyle carpilir."),
    ("eng_audio_position", "void", [("voice", "int"), ("x", "num"), ("y", "num"), ("z", "num")], "3B sesin konumunu tasir (hareket eden kaynak). Bitmis sesin id'si yok sayilir."),
    ("eng_audio_listener", "void", [("x", "num"), ("y", "num"), ("z", "num"), ("fx", "num"), ("fy", "num"), ("fz", "num")], "Dinleyici: konum + bakis yonu (yukari +Y). Cagrilinca kamera takibi KAPANIR; bakis (0,0,0) verilirse yeniden kamerayi izler."),
    ("eng_audio_3d", "bool", [("min_distance", "num"), ("max_distance", "num"), ("hrtf", "flag")], "SONRAKI 3B seslerin ayari: sonumun basladigi ve sessizlesilen mesafe (0 < min < max), hrtf = olculmus HRTF (on/arka + yukseklik; ses basina ~40 ns/kare). Gecersizse HATA + false."),
    ("eng_audio_playing", "int", [], "Su an calan ses sayisi (cihaz thread'inin olctugu deger)."),
    ("eng_audio_peak", "float", [], "Son ses blogundaki en buyuk ornek (0 = sessiz); ses gercekten uretiliyor mu olcusu."),
    ("eng_audio_limiter", "bool", [("ceiling", "num")], "Ana yol sinirlayici (yumusak tanh; tavan 0..1, 0 kapatir): toplam ses +-1'i asinca sert kirpma yerine yumusak bastirma. Ses cihazi acikken."),
    ("eng_audio_clipped", "int", [], "Ses cihazi acildigindan beri karistiricinin +-1'de SERT kestigi ornek sayisi (0 olmali; degilse sinirlayici ya da seviye)."),
    ("eng_audio_peak_max", "float", [], "Acilistan beri kirpmadan ONCEKI en buyuk ornek (birikimli tepe)."),
    # sorgular: isin testi + yakinlik (savas/yapay zeka; callback FFI olmadigi icin OLAY degil SORGU)
    ("eng_raycast", "float", [("ox", "num"), ("oy", "num"), ("oz", "num"), ("dx", "num"), ("dy", "num"), ("dz", "num"), ("max_dist", "num"), ("skip_id", "int")], "Isin testi: (ox,oy,oz)'dan (dx,dy,dz) yonune en cok max_dist. Donus: carpma mesafesi, -1 iska. skip_id kendi govdesini atlar (0 = atlama yok). Govde eklendikten sonra en az bir kare gerekir (genis faz)."),
    ("eng_ray_x", "float", [], "Son isin testinin carpma noktasi x."),
    ("eng_ray_y", "float", [], "Son isin testinin carpma noktasi y."),
    ("eng_ray_z", "float", [], "Son isin testinin carpma noktasi z."),
    ("eng_ray_nx", "float", [], "Son carpmanin yuzey normali x (duvar boyunca kayma)."),
    ("eng_ray_ny", "float", [], "Son carpmanin yuzey normali y."),
    ("eng_ray_nz", "float", [], "Son carpmanin yuzey normali z."),
    ("eng_ray_id", "int", [], "Son isinin carptigi KOPRU varliginin id'si (0 = kopru varligi degil)."),
    ("eng_ray_scene", "int", [], "Son isinin carptigi SAHNE varliginin dizini (-1 = sahne govdesi degil)."),
    ("eng_sphere_cast", "float", [("ox", "num"), ("oy", "num"), ("oz", "num"), ("dx", "num"), ("dy", "num"), ("dz", "num"), ("radius", "num"), ("max_dist", "num"), ("skip_id", "int")], "SUPURME: radius yaricapli kure (ox,oy,oz)'dan (dx,dy,dz) yonune en cok max_dist kayar. Donus: merkezin ilk dokunusa kadar aldigi yol, -1 iska, baslangicta degiyorsa 0. Ayrinti eng_ray_* okuyucularinda (nokta dokunulan yuzeyde, normal bize bakar). Isin dar aralikta gecer, kalin kure takilir (kilic, kalin mermi, kamera)."),
    ("eng_box_cast", "float", [("ox", "num"), ("oy", "num"), ("oz", "num"), ("dx", "num"), ("dy", "num"), ("dz", "num"), ("hx", "num"), ("hy", "num"), ("hz", "num"), ("yaw_deg", "num"), ("max_dist", "num"), ("skip_id", "int")], "SUPURME: yari kenarlari (hx,hy,hz), Y ekseninde yaw_deg donuk kutu (ox,oy,oz)'dan (dx,dy,dz) yonune kayar. Donus ve ayrinti eng_sphere_cast gibi."),
    ("eng_overlap", "int", [("x", "num"), ("y", "num"), ("z", "num"), ("radius", "num"), ("skip_id", "int")], "Kure sorgusu: merkeze radius icindeki kopru varliklari, YAKINDAN UZAGA sirali. Donus: sonuc sayisi (eng_overlap_id/eng_overlap_dist ile okunur). Zemin ve isik disarida."),
    ("eng_overlap_id", "int", [("i", "int")], "Son kure sorgusunun i. sonucunun varlik id'si."),
    ("eng_overlap_dist", "float", [("i", "int")], "Son kure sorgusunun i. sonucunun merkeze uzakligi."),
    ("eng_nearest", "int", [("x", "num"), ("y", "num"), ("z", "num"), ("radius", "num"), ("skip_id", "int")], "Merkeze radius icindeki EN YAKIN kopru varligi (0 = yok). eng_overlap ile ayni olcut."),
    # --- Carpisma olaylari: callback FFI yok, o yuzden KUYRUK -------------
    ("eng_collision_count", "int", [], "Bu karede olusan carpisma olayi sayisi. Halka her kare basinda temizlenir; bir karede birden cok fizik adimi atilsa da olaylar birikir."),
    ("eng_collision_dropped", "int", [], "Halkaya sigmayip DUSEN olay sayisi. 0 degilse kapasite yetmiyor: olaylar sessizce kirpilmiyor, bu sayac goruyor."),
    ("eng_collision_a", "int", [("i", "int")], "i. carpismanin A tarafi: kopru varlik id'si (0 = kopru varligi degil, ornegin zemin ya da sahne govdesi)."),
    ("eng_collision_b", "int", [("i", "int")], "i. carpismanin B tarafi."),
    ("eng_collision_scene_a", "int", [("i", "int")], "i. carpismanin A tarafinin SAHNE varlik dizini (-1 = sahne govdesi degil)."),
    ("eng_collision_scene_b", "int", [("i", "int")], "i. carpismanin B tarafinin sahne varlik dizini."),
    ("eng_collision_x", "float", [("i", "int")], "i. carpismanin temas noktasi (dunya x)."),
    ("eng_collision_y", "float", [("i", "int")], "i. carpismanin temas noktasi (dunya y)."),
    ("eng_collision_z", "float", [("i", "int")], "i. carpismanin temas noktasi (dunya z)."),
    ("eng_collision_nx", "float", [("i", "int")], "i. carpismanin yuzey normali (A'dan B'ye) x."),
    ("eng_collision_ny", "float", [("i", "int")], "i. carpismanin yuzey normali y."),
    ("eng_collision_nz", "float", [("i", "int")], "i. carpismanin yuzey normali z."),
    ("eng_collision_speed", "float", [("i", "int")], "i. carpismanin SIDDETI: temas noktasinda normal boyu goreli hiz (m/s). Sert/yumusak carpma ayrimi bununla yapilir."),
    # tetik olaylari (kuyruk; belirlenimli sira)
    ("eng_trigger_count", "int", [], "Bu karenin tetik giris/cikis olayi sayisi (kopru + sahne tetikleri). Sira belirlenimli."),
    ("eng_trigger_dropped", "int", [], "Halkaya sigmayip DUSEN tetik olayi. 0 degilse olay kaybolmus."),
    ("eng_trigger_zone", "int", [("i", "int")], "i. olayin BOLGESI: kopru varlik id'si (0 = sahne tetigi)."),
    ("eng_trigger_zone_scene", "int", [("i", "int")], "i. olayin bolgesinin SAHNE dizini (-1 = kopru tetigi)."),
    ("eng_trigger_other", "int", [("i", "int")], "i. olayda giren/cikan: kopru varlik id'si (0 = kopru varligi degil)."),
    ("eng_trigger_other_scene", "int", [("i", "int")], "i. olayda giren/cikanin sahne dizini (-1 = sahne varligi degil)."),
    ("eng_trigger_entered", "bool", [("i", "int")], "i. olay giris mi (false = cikis)."),
    # navmesh: bake engine_sahnec'te (sahnedeki sabit kutu govdeler), runtime yalniz sorgular
    ("eng_nav_ok", "bool", [], "Yuklu sahnede bake edilmis navmesh var mi (yoksa oyun duz yola duser)."),
    ("eng_nav_polys", "int", [], "Navmesh poligon sayisi."),
    ("eng_nav_path", "int", [("fx", "num"), ("fy", "num"), ("fz", "num"), ("tx", "num"), ("ty", "num"), ("tz", "num")], "Navmesh uzerinde duz yol: nokta sayisi (0 = yol yok). Noktalar eng_nav_x/y/z ile okunur."),
    ("eng_nav_partial", "bool", [], "Son yol kismi mi (hedefe ulasilamadi, en yakin noktaya kadar)."),
    ("eng_nav_x", "float", [("i", "int")], "Son yolun i. noktasinin x'i."),
    ("eng_nav_y", "float", [("i", "int")], "Son yolun i. noktasinin y'si."),
    ("eng_nav_z", "float", [("i", "int")], "Son yolun i. noktasinin z'si."),
    ("eng_nav_nearest", "bool", [("x", "num"), ("y", "num"), ("z", "num")], "Navmesh'e en yakin noktayi bulur (konum mesh'in disindaysa yol aramadan once buna yapistir). Sonuc eng_nav_near_x/y/z."),
    ("eng_nav_near_x", "float", [], "Son eng_nav_nearest sonucunun x'i."),
    ("eng_nav_near_y", "float", [], "Son eng_nav_nearest sonucunun y'si."),
    ("eng_nav_near_z", "float", [], "Son eng_nav_nearest sonucunun z'si."),
    ("eng_nav_raycast", "bool", [("fx", "num"), ("fy", "num"), ("fz", "num"), ("tx", "num"), ("ty", "num"), ("tz", "num")], "Navmesh uzerinde dogru gorus: true = ENGEL VAR (yol ara), false = dumduz gidilebilir. Yol aramadan cok daha ucuz."),
    ("eng_nav_ray_t", "float", [], "Son eng_nav_raycast'in carpma parametresi (0..1; engel yoksa 1)."),
    # anlik-kip (immediate mode) arayuz: menu / ayar / duraklat. Motorda yeni cizim
    # yolu yok: eng_rect + eng_text uzerine kurulu. Deger BETIKTE yasar (Tulpar'da
    # cikti parametresi yok): onay kutusu/kaydirici YENI degeri dondurur.
    ("eng_ui_begin", "void", [], "Arayuz karesini baslatir: isaretciyi (enjeksiyon > dokunmatik > fare) ornekler, basma/birakma kenarlarini hesaplar. Kare icinde, widget'lardan ONCE."),
    ("eng_ui_end", "void", [], "Arayuz karesini bitirir: isaretci kalktiysa surukleme birakilir."),
    ("eng_ui_theme", "void", [("panel", "color"), ("text", "color"), ("accent", "color")], "Arayuz renkleri: panel zemini, yazi, vurgu. Dugme/iz tonlari panelden turetilir."),
    ("eng_ui_enable", "void", [("on", "flag")], "Bundan sonraki widget'lar etkin mi. Kapaliyken widget SOLUK cizilir ve degeri DEGISMEZ (tiklama yutulur)."),
    ("eng_ui_panel", "void", [("x", "num"), ("y", "num"), ("w", "num"), ("h", "num"), ("color", "color")], "Menu/HUD zemini (renk 0 = tema paneli). eng_ui_begin gerektirmez."),
    ("eng_ui_label", "void", [("s", "str"), ("x", "num"), ("y", "num"), ("scale", "num"), ("color", "color")], "Arayuz metni (renk 0 = tema yazi rengi). eng_ui_begin gerektirmez."),
    ("eng_ui_button", "bool", [("label", "str"), ("x", "num"), ("y", "num"), ("w", "num"), ("h", "num")], "Dugme: bu karede tiklandiysa true (basma VE birakma dugmenin icinde). Kimlik etiketten turer."),
    ("eng_ui_hit", "int", [("label", "str"), ("x", "num"), ("y", "num"), ("w", "num"), ("h", "num")], "Cizimsiz dokunma alani (arayuz kiti): dugme mantigi, cizim YOK. Bit maskesi: 1 tiklandi, 2 basili tutuluyor, 4 isaretci ustunde; devre disiyken 0. Tiklama sayacina girer."),
    ("eng_ui_click_once", "void", [("on", "flag")], "GIRDI KILIDI: acikken bir karede ILK tiklama tuketir — ayni karede ekran degisip yeni ekranin dugmeleri cizilse de ayni dokunus ikinci dugmeyi tiklamaz (engellenen sayilir). Kalici: kapatilana kadar."),
    ("eng_ui_ignored", "int", [("what", "int")], "Girdi kilidi sayaclari: 0 gorulmeyen basis (isaretci, oyun eng_ui_begin'i cagirmadigi karelerde basildi — kilit acilinca yeni basis sayilmadi, birakis tiklamadi), 1 click_once engeli."),
    ("eng_ui_checkbox", "bool", [("label", "str"), ("x", "num"), ("y", "num"), ("w", "num"), ("h", "num"), ("value", "flag")], "Onay kutusu. Donus YENI degerdir (degisen yoksa gelen deger) — betik geri yazar."),
    ("eng_ui_slider", "float", [("label", "str"), ("x", "num"), ("y", "num"), ("w", "num"), ("h", "num"), ("value", "num"), ("min_v", "num"), ("max_v", "num")], "Kaydirici. Donus YENI degerdir (surukleme sirasinda her kare gunceller); aralik gecersizse hata + gelen deger."),
    ("eng_ui_text_shrunk", "int", [], "Kac dugme/etiket cizimi kutuya sigsin diye KUCULTULDU (cizim basina birikir)."),
    ("eng_ui_text_clipped", "int", [], "Kac cizim en az olcekte de sigmayip \"...\" ile KIRPILDI (ilk kirpma UYARI loglar)."),
    ("eng_ui_active", "bool", [], "Bir widget basili/surukleniyor mu (menu acikken oyun girdisini bastirmak icin)."),
    ("eng_ui_clicks", "int", [], "Toplam etkinlestirme sayisi: dugme tiklamasi + onay kutusu degisimi (kapi olcumu)."),
    ("eng_ui_test_click", "void", [("x", "num"), ("y", "num")], "Pencersiz dogrulama: (x,y) noktasina tek karelik bas+birak enjekte eder; sonraki eng_ui_begin tuketir. Widget disina tiklama tetiklemez."),
    # kalici kayit: ayarlar + en yuksek skor (motor kurulmadan da calisir)
    ("eng_save_open", "bool", [("path", "str")], "Kayit deposunu bu dosyaya baglar ve okur. true = dosya okundu, false = dosya yok (yeni kayit; hata degil). Varsayilan yol: TULPAR_ENGINE_SAVE ya da calisma dizininde tulpar_kayit.txt."),
    ("eng_save_path", "str", [], "Kayit dosyasinin yolu."),
    ("eng_save_set", "void", [("key", "str"), ("value", "num")], "Sayisal deger yazar (bellekte; diske eng_save_write ya da kapanis yazar)."),
    ("eng_save_get", "float", [("key", "str"), ("def", "num")], "Sayisal deger okur. Anahtar yoksa varsayilan doner (hata degil); deger sayisal degilse HATA loglanir ve varsayilan doner."),
    ("eng_save_set_str", "void", [("key", "str"), ("value", "str")], "Metin deger yazar (satir sonu ve '=' yasak)."),
    ("eng_save_get_str", "str", [("key", "str"), ("def", "str")], "Metin deger okur; anahtar yoksa varsayilan."),
    ("eng_save_has", "bool", [("key", "str")], "Anahtar var mi."),
    ("eng_save_write", "bool", [], "Kaydi diske yazar (gecici dosya + rename). Kapanista kirli kayit kendiliginden yazilir."),
    ("eng_save_clear", "void", [], "Butun anahtarlari dusurur (diske yazmak icin eng_save_write)."),
    ("eng_save_count", "int", [], "Kayittaki anahtar sayisi."),
    # teshis raporu (yayin adimi 6, 2026-10-13): ag yok; cokme/HATA'da uygulama dizinine metin,
    # sonraki acilista oyuncu isterse paylasir (Android ACTION_SEND). docs/KOPRU.md §10.
    ("eng_report_setup", "bool", [("version", "str")], "Teshis raporunu kurar: surum metni (oyunun surumu) cokme ve HATA raporlarina girer; onceki oturumlardan kalan raporlar taranir. Android'de dizin uygulamanin kendi dizini (cokme raporlariyla ayni), masaustunde TULPAR_ENGINE_RAPOR ya da calisma dizini. Penceresiz kosumda YALNIZ TULPAR_ENGINE_RAPOR ile acik (false, hata degil). Kurulunca oturumun ilk HATA'sinda ve HATA'li kapanista tulpar_rapor.txt yazilir; cokme raporuna surum/cihaz/son log satirlari eklenir."),
    ("eng_report_pending", "str", [], "Onceki oturumlardan kalan en yeni rapor dosyasinin yolu (cokme ya da HATA); yoksa bos. Oyun acilista 'Bir sorun oldu, raporu paylas' der."),
    ("eng_report_write", "bool", [("why", "str")], "Raporu simdi yazar (tulpar_rapor.txt; gecici dosya + rename). Kurulmadiysa HATA."),
    ("eng_report_share", "bool", [("path", "str")], "Raporu PAYLASIR: Android'de sistem paylasim secicisi (ACTION_SEND, duz metin, en cok 16 KB; hedefi oyuncu secer, motor hicbir yere gondermez). Paylasim yolu olmayan platformda false + bilgi satiri (dosya yerinde kalir). Yol yalniz rapor dizinindeki rapor dosyasi olabilir, degilse HATA."),
    ("eng_report_dismiss", "bool", [("path", "str")], "Raporu siler (paylasildiktan ya da oyuncu 'Kapat' dedikten sonra); bekleyen bir oncekine gecer. Yol yalniz rapor dizinindeki rapor dosyasi olabilir."),
    # para (yayin adimi 5, 2026-10-13): odullu reklam + uygulama ici satin alma. Saglayici
    # soyut: "test" (masaustu + YALNIZ hata ayiklanabilir APK; basari/iptal/hata/gecikme
    # benzetir), "yok"; gercek AdMob / Play Billing sonra ayni ABI'nin arkasina (docs/KOPRU.md
    # §9). Sonuc "hesapla sonra oku": durum sorgusu + tek seferlik sonuc + olay kuyrugu.
    ("eng_ads_init", "bool", [("provider", "str"), ("child_directed", "flag"), ("max_rating", "str")], "Odullu reklam saglayicisini kurar: \"test\" | \"yok\" (gercek saglayici bu derlemede yok -> false, hata degil). child_directed=1: cocuga yonelik isaret (Aileler politikasi: kisisellestirilmis reklam yok). max_rating: G | PG | T | MA (en yuksek icerik derecesi). Test saglayici yayin APK'sinda KAPALI (false + bilgi satiri). Donus: reklam kullanilabilir mi."),
    ("eng_ads_available", "bool", [], "Bir reklam saglayicisi kurulu mu (oyun 'Izle' dugmesini yalniz true iken gosterir)."),
    ("eng_ads_provider", "str", [], "Kurulu reklam saglayicisinin adi (\"test\"), yoksa bos."),
    ("eng_ads_child_directed", "bool", [], "Cocuga yonelik isaret kurulu mu (kisisellestirilmemis reklam istenir)."),
    ("eng_ads_load", "bool", [("unit", "str")], "Odullu reklam yuklemeyi baslatir (birim kimligi: AdMob ad unit id). true = istek basladi; zaten yukleniyor/hazir/gosteriliyorsa false (hata degil). Saglayici yoksa HATA."),
    ("eng_ads_state", "int", [], "Odullu reklam durumu: 0 bos, 1 yukleniyor, 2 hazir, 3 gosteriliyor, 4 yuklenemedi (yeniden eng_ads_load)."),
    ("eng_ads_show", "bool", [], "Hazir reklami gosterir (YALNIZ oyuncu istediginde: Play politikasi odullu reklami gonullu ister). Hazir degilse HATA + false. Gosterim suresince oyun kendini duraklatir; sonuc eng_ads_result ile gelir."),
    ("eng_ads_result", "int", [], "Son gosterimin sonucu, BIR KEZ (tuketilir): 0 yok/surmekte, 1 odul kazanildi (oyun odulu SIMDI verir), 2 odulsuz kapatildi, 3 gosterilemedi. Reklam tek kullanimlik: sonra durum 0, yeniden eng_ads_load."),
    ("eng_ads_count", "int", [("what", "int")], "Reklam sayaclari: 0 yukleme istegi, 1 yuklenemedi, 2 gosterim, 3 odul, 4 odulsuz kapanis, 5 gosterilemedi."),
    ("eng_iap_init", "bool", [("provider", "str")], "Uygulama ici satin alma saglayicisini kurar: \"test\" | \"yok\" (gercek Play Billing bu derlemede yok -> false). Test saglayici yayin APK'sinda KAPALI. Donus: satin alma kullanilabilir mi."),
    ("eng_iap_available", "bool", [], "Satin alma saglayicisi kurulu mu."),
    ("eng_iap_product", "bool", [("id", "str"), ("consumable", "flag")], "Urunu kaydeder (Play Console urun kimligi; en cok 8). consumable=0 kalici (Reklamlari kaldir), 1 tuketilir (kristal paketi). Fiyat sorgusu baslar (eng_iap_price)."),
    ("eng_iap_price", "str", [("id", "str")], "Urunun yerel para birimiyle fiyat metni; sorgu bitmediyse bos. Kayitsiz urun HATA."),
    ("eng_iap_buy", "bool", [("id", "str")], "Satin alma akisini baslatir. Sonuc olay kuyrugundan (eng_iap_poll). Baska bir satin alma suruyorsa false (hata degil); kalici urun zaten alinmissa olay 7."),
    ("eng_iap_restore", "bool", [], "Satin alimlari geri yukler (yeniden kurulum / yeni cihaz): sahip olunan her kalici urun icin olay 5, bitirilmemis her alim icin olay 1, sonda olay 6."),
    ("eng_iap_poll", "int", [], "Olay kuyrugundan sirayi alir: 0 yok, 1 satin alindi (odulu ver, sonra eng_iap_finish), 2 iptal, 3 hata, 4 bekliyor (odeme sonra; odul VERME), 5 geri yuklendi (kalici urun sahibi), 6 geri yukleme bitti, 7 zaten sahip. Urun eng_iap_event_product."),
    ("eng_iap_event_product", "str", [], "Son eng_iap_poll olayinin urun kimligi (olay 6'da bos)."),
    ("eng_iap_finish", "bool", [("id", "str")], "Odul verildikten sonra alimi kapatir: kalici urunde onay (Play: 3 gun icinde onaylanmayan alim iade edilir), tuketilirde tuketim (yeniden alinabilir). Bitirilecek alim yoksa HATA."),
    ("eng_iap_owned", "bool", [("id", "str")], "Saglayiciya gore urun sahipli mi (kalici urun; tuketilirde bitirilene kadar)."),
    ("eng_store_test", "bool", [("rule", "str")], "Test saglayicisinin kurallari (TULPAR_ENGINE_PARA_TEST ile ayni bicim): \"yukle=tamam|hata;reklam=odul|iptal|hata;satin=basari|iptal|hata|bekle;gecikme=<s>;izle=<s>;sahip=<id,id>\" (liste virgulle, sirayla doner). \"kapat\": gosterilen test reklamini oduldan once kapatir (oyuncunun 'Kapat'i). Bilinmeyen anahtar HATA."),
    ("eng_store_test_advance", "void", [("seconds", "num")], "Test saglayicinin saatini ilerletir (kare dongusu olmayan testler; normalde her eng_frame_begin gercek kare suresiyle ilerletir)."),
    # sahne sicak yeniden yukleme: editorde "Derle" -> oyun kendini yeniler
    ("eng_scene_watch", "void", [("on", "flag")], "Yuklu .sahneb dosyasini izle: degisirse sahne bosaltilip yeniden yuklenir. Degisim gorulunce bir kontrol daha beklenir (yarim yazilmis blob yuklenmesin)."),
    ("eng_scene_reloaded", "bool", [], "Son okumadan beri sahne sicak yuklendi mi. BIR KEZ true doner (tuketilir): olay olarak kullanilir."),
    ("eng_scene_reload_count", "int", [], "Toplam sicak yukleme sayisi."),
    ("eng_scene_path", "str", [], "Yuklu (ya da izlenen) sahne dosyasinin yolu."),
    ("eng_file_copy", "bool", [("src", "str"), ("dst", "str")], "Ikili dosya kopyalar. .sahneb gibi NUL iceren bloblar Tulpar string'ine sigmaz; arac/test betikleri icin."),
    ("eng_file_mtime", "float", [("path", "str")], "Dosyanin degisim zamani (saniye, epoch); dosya yoksa 0."),
    # olcum
    ("eng_draw_count", "int", [], "Son karede cizim sayisi."),
    ("eng_body_count", "int", [], "Fizikteki govde sayisi."),
    ("eng_light_count", "int", [], "Son karede nokta isik sayisi."),
    ("eng_frame_ms", "float", [], "Son 120 karenin p50 suresi (ms)."),
    ("eng_rss_kb", "int", [], "Surecin yerlesik bellegi (RSS), KB: Linux/Android /proc/self/statm, macOS task_info, Windows GetProcessMemoryInfo. Olculemezse 0. Motor kurulmadan da calisir, kare icinde cagrilabilir (ayirma yok)."),
    ("eng_local_day", "int", [], "Cihazin YEREL takvim gunu: 1970-01-01'den beri gun (saat dilimi + yaz saati; localtime). Gunluk icerik icin (gunluk gorev rotasyonu). Duvar saati oyuncunun elinde: belirlenimli sim bunu okumamali. Motor kurulmadan da calisir."),
    ("eng_virtual_mb", "int", [], "Surecin sanal boyutu (MB). Motor kurulmadan da calisir; olculemezse 0. Oturum ac/kapa kacak kapisinin aleti (Tuzaklar 8ct)."),
    ("eng_thread_count", "int", [], "Surecin thread sayisi. Motor kurulmadan da calisir; olculemezse 0."),
    ("eng_vk_live", "int", [], "Canli havuzsuz Vulkan nesnesi (kurma - birakma; komut tamponu/descriptor set haric). Kurulu motorda anlik; kapanistan sonra son kapanista cihaz yikilmadan hemen onceki deger (oturumdan oturuma degismemeli). Olculmediyse -1."),
    # yerel ag: engellemesiz UDP/IPv4 (N2a 2026-10-23, KOPRU.md §11) — motor kurulmadan da calisir
    ("eng_net_open", "int", [("port", "int"), ("broadcast", "flag")], "Engellemesiz UDP soketi acar, 0.0.0.0:port'a bagli (port 0 = sistem secer, eng_net_port okur); broadcast=1 yayin gonderebilir. En cok 4 soket. Donus: tutamac, 0 hata (port kullanimda, tavan dolu — sayilir)."),
    ("eng_net_close", "bool", [("h", "int")], "Soketi kapatir; tutamac olur (sonraki cagri HATA). eng_shutdown hepsini kapatir."),
    ("eng_net_port", "int", [("h", "int")], "Soketin bagli yerel portu."),
    ("eng_net_send", "bool", [("h", "int"), ("ip", "str"), ("port", "int"), ("payload", "str")], "ip:port'a tek datagram gonderir (engellemez). Yuk METIN, en cok 1200 bayt (uzunsa gonderilmez, sayilir). false = gonderilemedi (cekirdek tamponu dolu ya da hata; paket DUSTU, sayilir)."),
    ("eng_net_broadcast", "bool", [("h", "int"), ("port", "int"), ("payload", "str")], "Yerel alt agin yayin adresine (eng_net_broadcast_ip) gonderir; soket broadcast=1 ile acilmis olmali. Android'de yayin almak icin eng_net_wifi_lock(1)."),
    ("eng_net_recv", "bool", [("h", "int")], "Bekleyen bir datagrami okur (engellemez): true ise alanlar eng_net_last_payload/ip/port'ta. Kesik (>1200 bayt) ya da NUL iceren paket atlanir ve sayilir. Kare basina 'while eng_net_recv(h)' ile bosalt."),
    ("eng_net_last_payload", "str", [("h", "int")], "Son eng_net_recv'in yuku (metin)."),
    ("eng_net_last_ip", "str", [("h", "int")], "Son paketin gondereninin IPv4 adresi (\"192.168.1.5\")."),
    ("eng_net_last_port", "int", [("h", "int")], "Son paketin gondereninin portu."),
    ("eng_net_local_ip", "str", [], "Bu cihazin yerel ag IPv4 adresi (Wi-Fi tercih); arayuz yoksa bos. Ayirir (getifaddrs): kare icinde degil, lobide cagir."),
    ("eng_net_broadcast_ip", "str", [], "Yerel alt agin yayin adresi (ip | ~maske); arayuz yoksa 255.255.255.255."),
    ("eng_net_stat", "int", [("which", "int")], "Ag sayaci: 0 acik soket, 1 gonderilen, 2 alinan, 3 gonderim dustu, 4 uzun yuk reddi, 5 kesik alim dustu, 6 NUL'lu alim dustu, 7 soket tavani reddi, 8 olu tutamac cagrisi, 9 acilamayan soket, 10 alim hatasi."),
    ("eng_net_wifi_lock", "bool", [("on", "flag")], "Android: WifiManager.MulticastLock al (1) / birak (0) — cogu telefon Wi-Fi yayin paketlerini kilit yokken suzer; manifestte CHANGE_WIFI_MULTICAST_STATE gerekir. Masaustunde true (gerekmez)."),
    ("eng_notify", "bool", [("title", "str"), ("text", "str"), ("id", "int")], "YEREL BILDIRIM: Android'de bildirim cubuguna yazar (dokununca uygulama acilir; ayni id oncekinin yerine gecer, id >= 0). Android 13+ POST_NOTIFICATIONS izni gerekir (tulpar.toml [android] bildirim = true + eng_notify_permission(1)); izin yoksa false. Surec yasarken calisir (arka planda kare dongusu surer); uzak (push) bildirim DEGIL. Masaustunde bilgi satiri + sayac, true."),
    ("eng_notify_permission", "bool", [("request", "flag")], "Bildirim izni var mi (Android 13+ calisma zamani izni + ayarlardan kapali degil). request=1: yoksa sistem iznini SORAR (sonuc asenkron; sonra yeniden bak). Masaustunde true."),
    ("eng_notify_stat", "int", [("which", "int")], "Bildirim sayaci: 0 gonderilen, 1 basarisiz (izin yok / bos baslik / gecersiz gecikme), 2 izin sorgusu, 3 izin istegi, 4 kurulan zamanli bildirim, 5 iptal edilen zamanli bildirim."),
    ("eng_notify_last", "str", [], "Son gonderilen bildirimin 'baslik|metin' ozeti ('' = yok; penceresiz dogrulama)."),
    ("eng_notify_at", "bool", [("title", "str"), ("text", "str"), ("id", "int"), ("delay_s", "int")], "ZAMANLI YEREL BILDIRIM (KOPRU §15.1): delay_s saniye sonra (1..2592000) bildirim cubuguna yazar; SUREC OLSE DE gelir (Android AlarmManager + motorun Java alicisi; telefon yeniden baslarsa yeniden kurulur). Ayni id oncekinin yerine gecer; eng_notify ile ayni id'yi kullanmak cift bildirimi onler. Kesin degil (Doze'da birkac dakika kayabilir). Izin yoksa / APK'da motorun Java paketi yoksa false. Masaustunde tabloda tutulur (bildirim cubugu yok), true."),
    ("eng_notify_cancel", "int", [("id", "int")], "Zamanli bildirimi iptal eder; id < 0 hepsini. Doner: iptal edilen kayit sayisi."),
    ("eng_notify_due", "int", [("id", "int")], "Zamanli bildirimin kalan suresi (sn; suresi gelmis ama gosterilmemis 0); kayit yoksa (hic kurulmadi, gosterildi ya da iptal) -1."),
    ("eng_open_url", "bool", [("url", "str")], "BAGLANTI AC: Android'de sistem tarayicisi (Intent ACTION_VIEW). Yalniz http:// ve https:// (baska sema HATA). Masaustunde tarayici acilmaz: bilgi satiri + false (oyun adresi ekranda gostersin)."),
    ("eng_open_url_stat", "int", [("which", "int")], "Baglanti sayaci: 0 acilan, 1 reddedilen ya da acilamayan."),
    ("eng_google_signin", "int", [("client_id", "str")], "GOOGLE ILE GIRIS (KOPRU §16): Android'de alttan acilan hesap secici (Credential Manager; Chrome yok). client_id = sunucunun Google 'Web uygulamasi' istemci kimligi (id_token'in aud'u). Doner: 1 basladi, 0 zaten suruyor / gecersiz kimlik, -1 bu platformda ya da APK'da yok (tools/android_google.py; oyun tarayici yoluna dussun). Sonuc eng_google_state ile yoklanir."),
    ("eng_google_state", "int", [], "Google girisi durumu: 0 bos, 1 suruyor, 2 tamam (eng_google_token hazir), 3 oyuncu vazgecti, 4 hata (eng_google_error), 5 cihazda Google hesabi yok, 6 kullanilamaz."),
    ("eng_google_token", "str", [], "Durum 2 iken id_token (JWT; SUNUCUDA dogrulanmali), degilse ''."),
    ("eng_google_error", "str", [], "Son Google girisi hata metni ('' = yok)."),
    ("eng_google_reset", "void", [], "Google girisi durumunu 0'a dondurur (suruyorken etkisiz)."),
    ("eng_google_stat", "int", [], "Baslatilan Google girisi sayisi (dogrulama)."),
    ("eng_pgs_signin", "int", [("interactive", "int")], "GOOGLE PLAY OYUNLAR (KOPRU §17): giris. interactive 0 sessiz sorgu (v2'de oturum cogu zaman kendiliginden acik), 1 Play'in giris penceresi. Doner: 1 basladi, 0 zaten suruyor, -1 bu platformda ya da APK'da yok (android_google.py --profil oyunlar). Sonuc eng_pgs_state ile."),
    ("eng_pgs_state", "int", [], "Play Oyunlar giris durumu: 0 sorulmadi, 1 suruyor, 2 girisli (eng_pgs_player), 3 girissiz, 4 hata (eng_pgs_error), 6 kullanilamaz."),
    ("eng_pgs_player", "str", [], "Girisliyken oyuncunun Play Oyunlar gorunen adi, degilse ''."),
    ("eng_pgs_load", "int", [("name", "str")], "Kayitli oyunu oku (ad 1-100, [A-Za-z0-9-._~]). Doner: 1 basladi, 0 mesgul / girissiz / gecersiz ad, -1 kullanilamaz. Sonuc eng_pgs_op + eng_pgs_data."),
    ("eng_pgs_save", "int", [("name", "str"), ("data", "str"), ("desc", "str"), ("progress", "int")], "Kayitli oyunu yaz (ustune; en cok 64 KB metin). desc Play'de gorunen aciklama, progress catisma politikasinin olcusu (iki cihaz cevrimdisi yazdiysa BUYUK olan kalir). Donusler eng_pgs_load ile ayni."),
    ("eng_pgs_op", "int", [], "Kayit islemi durumu: 0 bos, 1 suruyor, 2 tamam, 4 hata (eng_pgs_error), 5 kayit yok (bos)."),
    ("eng_pgs_data", "str", [], "Islem 2 (tamam) iken okunan kayit, degilse ''."),
    ("eng_pgs_error", "str", [], "Son Play Oyunlar hata metni ('' = yok)."),
    ("eng_pgs_op_reset", "void", [], "Kayit islemi durumunu 0'a dondurur (suruyorken etkisiz)."),
    ("eng_pgs_stat", "int", [("which", "int")], "Play Oyunlar sayaci: 0 giris, 1 okuma, 2 yazma, 3 hata."),
    ("eng_review_request", "int", [], "PLAY UYGULAMA ICI DEGERLENDIRME (KOPRU §17.1): Play'in yildiz/yorum penceresini ister (oyuncu oyundan cikmaz). Kota Play'de: ayni oyuncuya kisa surede bir kez gosterilir, gerisi sessizce yutulur; oyun anlamli bir anda BIR KEZ istesin. Doner: 1 basladi, 0 zaten suruyor, -1 bu platformda ya da APK'da yok (android_google.py --profil oyunlar). Sonuc eng_review_state ile."),
    ("eng_review_state", "int", [], "Degerlendirme durumu: 0 bos, 1 suruyor, 2 akis bitti (pencere gosterildi YA DA kota yuzunden gosterilmedi; Play ayirt ettirmez), 4 hata (eng_review_error), 6 kullanilamaz."),
    ("eng_review_error", "str", [], "Son degerlendirme hata metni ('' = yok)."),
    ("eng_review_stat", "int", [], "Baslatilan degerlendirme istegi sayisi (dogrulama)."),
    # --- kilit adim (lockstep) cekirdegi (F6, 2026-11-04; KOPRU §11.1) ---
    ("eng_ls_begin", "bool", [("seat", "int"), ("delay", "int"), ("group", "int"), ("session", "int"), ("hash_every", "int"), ("flags", "int")], "Kilit adim oturumu (iki koltuk). seat 0/1 yerel koltuk; yerel komut tick+delay'e yazilir; kare basina TAM group tik ya da hic; her hash_every tik'te durum ozeti saklanir/karsilastirilir. flags: 1 cevrimici (paket, onay, yedek, RTT), 2 kanonik sira ters (POZITIF KONTROL). Tik 0'dan; 0..delay-1 bos. Motor kurulmadan da calisir."),
    ("eng_ls_end", "void", [], "Kilit adim oturumunu kapatir."),
    ("eng_ls_cmd", "int", [("kind", "int"), ("a", "int"), ("b", "int")], "Yerel komut: simdiki tik + delay'e (kendi kuyruguna + cevrimiciyse gonderim gunlugune). Doner: komutun tik'i; dolu ise -1 + HATA (komut hic girmez)."),
    ("eng_ls_push", "bool", [("seat", "int"), ("tick", "int"), ("kind", "int"), ("a", "int"), ("b", "int")], "Bir koltugun kuyruguna dogrudan komut (cevrimdisi: betikli rakip, tekrar gunlugu). Kuyruk tik'te monoton olmali."),
    ("eng_ls_frame", "int", [], "Bu kare kac tik kosulacak: cevrimdisi hep group; cevrimicide grubun karsi taraf komutlari kesinse group, degilse 0 (ayrismadan sonra hep 0). >0 ise yerel komutlar tick+n-1+delay'e kadar kapanir (paketin 'son'u). Ayni sayida fizik adimi icin eng_physics_steps(n)."),
    ("eng_ls_due", "int", [], "Simdiki tik'in komutlarini KANONIK sirada (koltuk 0 sonra 1) alir; doner: sayi. Alanlar eng_ls_due_seat/kind/a/b(i). Tik basinda bir kez."),
    ("eng_ls_due_seat", "int", [("i", "int")], "eng_ls_due'nun i. komutunun koltugu."),
    ("eng_ls_due_kind", "int", [("i", "int")], "eng_ls_due'nun i. komutunun turu."),
    ("eng_ls_due_a", "int", [("i", "int")], "eng_ls_due'nun i. komutunun a alani."),
    ("eng_ls_due_b", "int", [("i", "int")], "eng_ls_due'nun i. komutunun b alani."),
    ("eng_ls_tick_end", "void", [("hash", "int")], "Tik bitti: hash (oyunun durum ozeti, >= 0) hash_every'nin katindaki tik'te saklanir ve karsi tarafinkiyle karsilastirilir; tik ilerler. Ilk fark eng_ls_desync_tick + HATA."),
    ("eng_ls_tick", "int", [], "Kilit adimin simdiki tik'i (kapaliysa -1). Oyunun tik sayaci bununla ayni olmali."),
    ("eng_ls_packet", "str", [], "Gonderilecek G paketi (on eksiz metin, NUL'suz, <= 1120 bayt): 'G <oturum> <onay> <ilk> <son> <oztik0> <oz0> <oztik1> <oz1> [<tik>:<tur>:<a>:<b> ...]'. Onaylanmamis butun yerel tikleri tasir (yedek). Oyun kendi on ekiyle eng_net_send'e koyar; her kare bir kez. Kapali/cevrimdisi bos."),
    ("eng_ls_receive", "int", [("packet", "str")], "Gelen G paketi (on eksiz): 1 yeni komutlar alindi, 0 yedek (zaten bilinen), -1 bosluk (arada kayip; sonraki yedek kapatir), -2 baska oturum, -3 bozuk, -4 kilit adim kapali. Onay, RTT ve ozet karsilastirmasi burada."),
    ("eng_ls_desync_tick", "int", [], "Ilk ozet farkinin tik'i; -1 = ayrisma yok."),
    ("eng_ls_hash", "int", [("side", "int"), ("i", "int")], "Ozet gecmisi: side 0 yerel, 1 uzak; i = tik / hash_every. Yoksa -1 (ayrisma raporu icin)."),
    ("eng_ls_log", "int", [("i", "int"), ("field", "int")], "Gonderim gunlugunun i. komutu: field 0 tik, 1 tur, 2 a, 3 b (yoksa -1). Sayi eng_ls_stat(19)."),
    ("eng_ls_stat", "int", [("which", "int")], "Sayaclar: 0 paket, 1 alinan, 2 yedek, 3 bosluk, 4 bozuk, 5 baska oturum, 6 uzak komut, 7 yerel komut, 8 dusen, 9 ozet karsilastirma, 10 bekleme karesi, 11 RTT ornek, 12 RTT azami ms, 13 RTT p50, 14 RTT p95 (ornek yoksa -1), 15 yerel son kesin tik, 16 uzak son kesin tik, 17 karsinin onayi, 18 ozet sayisi, 19 gonderim gunlugu."),
]

# SPEC tipi -> bildirim (tulpar-ext.json) tipi. Bildirim tipleri C'yi soyler:
# i32 = int, i64 = int64_t, f64 = double, bool = int (0/1), str = const char *.
EXT_PARAM = {"num": "f64", "int": "i32", "color": "i64", "str": "str", "flag": "bool"}
EXT_RET = {"void": "void", "bool": "bool", "int": "i32", "float": "f64", "str": "str"}
# Bildirim tipi -> C tipi (ABI kilidi bununla yazilir; teng_*'in gercek
# bildirimine atanir).
C_TYPE = {"i32": "int", "i64": "int64_t", "f64": "double", "bool": "int", "str": "const char *", "void": "void"}

# Tulpar'dan cagrilan sembol. Tek istisna eng_init: once betik VM'ini kuran
# yapistirici (bridge/tulpar_kopru.cpp) — kurulum eng_init'in ICINDE ki oyun
# onu unutamasin (unutulan kurulum = sessizce calismayan betikler).
SYMBOL_OVERRIDE = {"eng_init": "teng_tulpar_init"}

# Motor arsivleri: GNU ld tek gecis -> grup (arsivler birbirine capraz bagli).
# engine_tulpar (yapistirici) teng_*'i ve TulparLang runtime'inin tulpar_ext_*
# ABI'sini cagirir; derleyici -ltulpar_runtime'i eklentiden SONRA koyar.
DESKTOP_LIBS = ["engine_tulpar", "engine_bridge", "engine_content", "engine_renderer", "engine_sim",
                "engine_rhi", "engine_audio", "engine_core", "engine_platform", "engine_mbedtls", "engine_jolt",
                "engine_recast", "engine_meshopt", "engine_astcenc"]
# Windows (MSYS2 UCRT64; 2026-11-22'ye kadar MINGW64): ayni arsivler, ayni grup (TulparLang'in Windows
# linki de GNU ld; surucu UCRT64 clang++, -static; tulpar link oncesi surucunun CRT'sini denetler). Sistem kitapliklari
# CMake'in hedeflerine yazdiklarinin AYNISI: psapi (engine_platform PUBLIC,
# os_resident_bytes) + Threads::Threads. Gerisi (kernel32, user32, advapi32,
# shell32, msvcrt) suruculerin varsayilan listesinde. Vulkan ve GLFW link
# DEGIL, calisma zamaninda LoadLibrary (rhi/vk_api.cpp, platform/window.cpp);
# miniaudio da WASAPI/ole32'yi kendisi yukluyor. Olculdu (2026-10-02, CI
# MINGW64 GCC): motor ikililerinin ithalat tablosunda KERNEL32 + msvcrt +
# MinGW calisma zamani DLL'lerinden baska sistem DLL'i yok (engine_demo.exe).
# Ikisi de olculunce GEREKMEDI (CI 2026-10-02, kosum 37026937971: -lpsapi,
# -lpthread ve engine_rhi birlikte cikarildi, tanimsizlarin hepsi rhi::*):
# K32GetProcessMemoryInfo kernel32'de, winpthread -static zincirinde. CMake ile
# ayni kalsin ve PSAPI_VERSION=1 basliklarinda da linklensin diye duruyorlar.
# -lws2_32: platform/net.cpp (Winsock UDP, eng_net_*; N2a 2026-10-23) — psapi'nin
# aksine kernel32'de karsiligi yok, sendto/recvfrom yalniz ws2_32.dll'de.
# -lbcrypt: mbedTLS entropisi (BCryptGenRandom; HTTPS, WoE M1b 2026-11-08).
WINDOWS_FLAGS = ["-lpsapi", "-lpthread", "-lws2_32", "-lbcrypt"]
# Android: yapistirici + NativeActivity kabugu + kopru tek arsivde
# (tulpar_engine_android, CMakeLists.txt); tools/build_bridge_android.sh
# paketin android/<abi>/ dizinine koyar.
ANDROID_LIBS = ["tulpar_engine_android", "engine_content", "engine_renderer", "engine_sim", "engine_rhi",
                "engine_audio", "engine_core", "engine_platform", "engine_mbedtls", "engine_jolt", "engine_recast",
                "engine_meshopt", "engine_astcenc"]


# Ortak oyun kutuphanesi (docs/FABRIKA.md asama 1): `import "<ad>";` ile gelen
# saf Tulpar modulleri. Paket ici yol tulpar/kit/ altindaki dosyanin adi; CMake
# tulpar/kit/'i pakete AYNEN kopyalar (yeni modul = dosya + buraya bir satir).
KIT_MODULES = [
    ("kit_dil", "kit/dil.tpr"),
    ("kit_kayit", "kit/kayit.tpr"),
    ("kit_ses", "kit/ses.tpr"),
    ("kit_acilis", "kit/acilis.tpr"),
    ("kit_arayuz", "kit/arayuz.tpr"),
]


def manifest_text():
    fns = []
    for name, ret, params, doc in SPEC:
        assert len(params) <= 16, name
        f = {"name": name}
        sym = SYMBOL_OVERRIDE.get(name, "t" + name)
        if sym != name:
            f["symbol"] = sym
        if params:
            f["params"] = [f"{p}: {EXT_PARAM[t]}" for p, t in params]
        if ret != "void":
            f["returns"] = EXT_RET[ret]
        f["doc"] = doc
        fns.append(f)
    # Elle okunur: ust duzey girintili, fonksiyon basina TEK satir (fark
    # okunsun diye).
    lines = ["{",
             '  "tulpar_ext": 1,',
             '  "name": "engine",',
             '  "description": "Tulpar Engine — mobil oncelikli C++ oyun motoru (teng_* duz skaler C ABI). '
             'URETILMIS: tools/gen_engine_bindings.py (SPEC); elle duzenleme.",',
             '  "modules": ' + json.dumps(dict([("engine", "engine.tpr")] + KIT_MODULES),
                                          ensure_ascii=False) + ",",
             '  "link": {',
             '    "linux": ' + json.dumps({"lib_dirs": ["lib"], "libs": DESKTOP_LIBS, "group": True,
                                            "flags": ["-lpthread"]}, ensure_ascii=False) + ",",
             '    "macos": ' + json.dumps({"lib_dirs": ["lib"], "libs": DESKTOP_LIBS, "flags": ["-lpthread"]},
                                           ensure_ascii=False) + ",",
             '    "windows": ' + json.dumps({"lib_dirs": ["lib"], "libs": DESKTOP_LIBS, "group": True,
                                              "flags": WINDOWS_FLAGS}, ensure_ascii=False) + ",",
             '    "android": ' + json.dumps({"lib_dirs": ["android/{abi}"], "libs": ANDROID_LIBS, "group": True},
                                             ensure_ascii=False),
             "  },",
             '  "functions": [']
    for i, f in enumerate(fns):
        lines.append("    " + json.dumps(f, ensure_ascii=False) + ("," if i + 1 < len(fns) else ""))
    lines.append("  ]")
    lines.append("}")
    return "\n".join(lines) + "\n"


def abi_text():
    out = ["// URETILMIS DOSYA — tools/gen_engine_bindings.py (SPEC). Elle duzenleme.",
           "//",
           "// ABI KILIDI: tulpar-ext.json'daki her fonksiyonun C imzasi. Satir bicimi:",
           "//   TENG_ABI(donus, tulpar_adi, c_sembolu, (parametre tipleri))",
           "// bridge/tulpar_abi.cpp her satiri teng_*'in GERCEK bildirimine (engine_api.h)",
           "// tipli bir isaretci olarak atar: bildirim ile C kaydiginda motor DERLENMEZ.",
           "// eng_init'in Tulpar sembolu yapistiricidir (teng_tulpar_init, ayni imza);",
           "// kilit alttaki teng_init'i baglar, yapistirici kendi basliginda kilitli.",
           f"#define TENG_ABI_COUNT {len(SPEC)}"]
    for name, ret, params, _doc in SPEC:
        ps = ", ".join(C_TYPE[EXT_PARAM[t]] for _p, t in params) or "void"
        out.append(f"TENG_ABI({C_TYPE[EXT_RET[ret]]}, {name}, t{name}, ({ps}))")
    return "\n".join(out) + "\n"


def outputs(root):
    gen = os.path.join(root, "tulpar", "generated")
    return [(os.path.join(gen, "tulpar-ext.json"), manifest_text()),
            (os.path.join(root, "bridge", "tulpar_ext_abi.inc"), abi_text())]


def check(outs):
    """Bayat dosyalarin listesi (bos = taze)."""
    stale = []
    for path, text in outs:
        try:
            with open(path, encoding="utf-8", newline="") as f:
                cur = f.read()
        except OSError:
            cur = None
        if cur != text:
            stale.append(path)
    return stale


def main():
    argv = sys.argv[1:]
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    mode = "yaz"
    rest = []
    for a in argv:
        if a in ("-h", "--help"):
            print(__doc__)
            return 0
        if a == "--denetle":
            mode = "denetle"
        elif a == "--oz-sinama":
            mode = "oz"
        elif a.startswith("-"):
            print(f"hata: bilinmeyen secenek {a} (--help)", file=sys.stderr)
            return 2
        else:
            rest.append(a)
    if rest:
        root = os.path.abspath(rest[0])

    names = [s[0] for s in SPEC]
    assert len(names) == len(set(names)), "yinelenen ad"
    outs = outputs(root)

    if mode == "oz":
        # Pozitif kontrol: dosyalarin dogru hali TAZE, tek bayti degismis hali
        # BAYAT gorunmeli. Ikisinden biri tutmazsa --denetle bir sey olcmuyor.
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            fake = [(os.path.join(tmp, os.path.basename(p)), t) for p, t in outs]
            for p, t in fake:
                with open(p, "w", encoding="utf-8", newline="") as f:
                    f.write(t)
            if check(fake):
                print("baglama oz-sinama DUSTU: dogru dosyalar bayat goruldu", file=sys.stderr)
                return 1
            with open(fake[0][0], "w", encoding="utf-8", newline="") as f:
                f.write(fake[0][1].replace("eng_init", "eng_inix", 1))
            if not check(fake):
                print("baglama oz-sinama DUSTU: degistirilmis bildirim TAZE goruldu", file=sys.stderr)
                return 1
        print(f"baglama oz-sinama: denetim degisikligi yakaliyor ({len(SPEC)} fonksiyon)")
        return 0

    if mode == "denetle":
        stale = check(outs)
        if stale:
            for p in stale:
                print(f"BAYAT: {os.path.relpath(p, root)} — SPEC'in ciktisiyla ayni degil", file=sys.stderr)
            print("Duzeltme: python3 tools/gen_engine_bindings.py (uretilmis dosyalar depoya girer)", file=sys.stderr)
            return 1
        print(f"baglama denetimi: {len(outs)} uretilmis dosya SPEC ile ayni ({len(SPEC)} fonksiyon)")
        return 0

    for path, text in outs:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="") as f:
            f.write(text)
        print("yazildi:", os.path.relpath(path, root), f"({len(SPEC)} fonksiyon)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
