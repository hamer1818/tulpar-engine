# Yapılacaklar — tek liste

> **Bu dosya motorun TEK yapılacaklar listesidir** (2026-12-03'te birleştirildi). Açık iş buraya
> yazılır; DURUM.md, EDITOR-DURUM.md, FABRIKA.md, MODEL-ANIMASYON-PLANI.md gibi belgeler **ayrıntıyı
> ve ölçümü** tutar, liste tutmaz. Hangi eski listenin nereye gittiği en altta (§ Kaynaklar).
>
> Her madde 2026-12-03'te kaynak koda karşı yeniden bakıldı. "Doğrulanmadı" yazan madde eski bir
> listeden geldi ama bugün kodda sınanmadı — başlamadan önce sına.

## Nasıl kullanılır

- Madde biçimi: `- [ ] **KİMLİK** Başlık — durum/kanıt. *Kaynak:* … · **öncelik**`
- Biten madde `[x]` olur, yanına tarih + commit/PR yazılır; ay sonunda § Bitenler'e taşınır, silinmez.
- Kimlik kalıcıdır (yeniden numaralandırma yok; atıflar kırılmasın — TUZAKLAR'daki gibi).
- Öncelik (ölçüt FABRIKA.md Aşama 0: "bir mobil oyunun buna **bugün** ihtiyacı var mı?"):

| öncelik | anlamı |
|---|---|
| **ŞİMDİ** | sessiz veri kaybı ya da bir platformda bozuk davranış — kullanıcı fark etmeden zarar görür |
| **SIRADA** | hedef oyun türü (CIHAZ-MATRISI: 3B aksiyon, arena, stilize) için gerekli ya da ucuz ve görünür |
| **İHTİYAÇ** | ilk isteyen oyun gelince açılır (FABRIKA'daki ERTELE) |
| **KULLANICI** | cihaz, hesap ya da karar kullanıcıda; ajan tek başına kapatamaz |

---

## H — Hatalar ve sessiz veri kaybı

- [ ] **H1** Windows'ta ses çıkmıyordu — **kodda düzeltildi 2026-12-03, Windows'ta doğrulanmayı bekliyor.**
  CI kaydı kanıtladı (run 46648556297, 2026-12-01): Windows işinde `ma_context_init: No backend`, gerçek aygıt kapısı
  her koşumda "ses cihazi yok" diye ATLANDI (Tuzaklar 8ey). Düzeltme: `audio/miniaudio_impl.c` Windows dalı (WASAPI →
  DirectSound → WinMM), arka uç listesi tek kaynak, kapı `audio_platform_backends_are_compiled_in` (pozitif kontrol
  Linux'ta ölçüldü: hata geri getirilince KIRMIZI). Kapatma ölçütü: Windows CI'da kapı yeşil + `arka uc 0: WASAPI
  derlenmis` satırı; gerçek hoparlörden ses bir Windows makinesinde (kullanıcıda).
  *Kaynak:* İnceleme 2026-12-03 (Antigravity #20; kapsamı bu oturumda düzeltildi) · **ŞİMDİ**
- [ ] **H2** Hayalet bileşenler: Joint, Skybox, RefProbe, Reverb, NavAgent, Health, Ability, Inventory
  `.sahne`'ye yazılıyor ama `scene_blob.cpp`, `scene_runtime.cpp` ve köprüde **0 atıf** — derlenmiş oyunda
  yoklar; Wind blob'a giriyor ama okuyanı yok (H5). (a) ve (b) **yapıldı 2026-12-03** (Tuzaklar 8ez): tek kaynak
  maske `content::kSceneNotInGameMask` (9 bit); editör kartın başında "Oyunda henüz çalışmaz" uyarısı, bileşen
  ağacında soluk + ipucu (test `editor_component_card_warns_when_not_in_game`); `tools/scene_check.py` kapısı:
  blob'a girmeyen her bit maskede, maskedeki her bit ya blob dışı ya `OKUYANSIZ` listesinde (pozitif kontrol:
  Health maskeden çıkınca KIRMIZI). Kalan: (c) tek tek blob'a taşı (NavAgent → yol bulma, Reverb →
  `audio/dsp.hpp`, Joint → F1); taşınan bit maskeden çıkar, kapı bunu zorlar.
  *Kaynak:* EDITOR-DURUM A.4, D.3, D.4, D.6 · Copilot P0.5 · İnceleme · **SIRADA** (c)
- [x] **H3** Arazi yontma kaydedilmiyordu: `terrain_sculpt` yalnız editör belleğindeydi, sahne kapanınca ve oyunda
  yoktu. **Düzeltildi 2026-12-04** (Tuzaklar 8fa): `<sahne>.yontma` yan dosyası (`content/terrain_sculpt.hpp`),
  sahnede `arazi_yontma N`, blob v15 farkları gömer, `SceneRuntime` onlarla çizer; `engine_sahnec` hızlı kipte de
  okur, sorunlu yontmada çıkış 1. Editör katmanı varlık indeksinden koparıldı (silme/ekleme yontmayı başka araziye
  taşıyor, yeni sahne eski yontmayı devralıyordu). Kapılar: `tests/test_terrain_sculpt.cpp` (metin, dosya, blob,
  GPU piksel — pozitif kontrol: runtime bağlantısı yokken fark 0) + `tools/arayuz_kapi.sh` "arazi yontması"
  (damga → Ctrl+S → sahnec → aç+kaydet bayt-eşit; kontrol: yontmasız sahnede dosya yok). Kalan: E12.
  *Kaynak:* İnceleme · **bitti** (commit: toplu commit'te)
- [x] **H4** Malzeme doku seçimleri yalnız editör önizlemesiydi, kaydedilmiyordu. **Düzeltildi 2026-12-04**
  (Tuzaklar 8fb): sahnede `doku "yol"` tablosu + varlıkta `malzeme_doku` satırı, blob v16, `SceneRuntime` dokuyu
  dosyadan yükleyip ilkel/çokgen/araziye bağlar (içerik özetli önbellek, bölüm geçişinde yeni doku kurmaz), editör
  seçicisi projedeki PNG/JPG'leri ve deneme dokularını (seçilince `dokular/*.png` yazılır) listeler, tek geri al
  grubu, çoklu seçime yayılır; `engine_sahnec` okunamayan dokuda durur. Kapılar: `tests/test_material_textures.cpp`
  (GPU piksel dahil; pozitif kontrol: bağlama yokken fark 0), `tests/test_editor_textures.cpp`,
  `tools/arayuz_kapi.sh` "malzeme dokusu". Kalan: E13 (bitti), E14.
  *Kaynak:* İnceleme (Antigravity Ö2) · **bitti** (commit: toplu commit'te)
- [x] **H5** Rüzgâr blob'a yazılıyordu ama okuyan yoktu. **Düzeltildi 2026-12-04** (Tuzaklar 8ez eki, KOPRU §24):
  tüketici parçacıklar (`SceneRuntime` + editör önizlemesi aynı `WindSet`, yatay hız rüzgâra yaklaşır) ve betik
  sorgusu `eng_wind` / `ruzgar(x, z)`; `kSceneWind` "oyunda yok" maskesinden çıktı, kart rüzgârın ne yaptığını ve
  etkisiz (sıfır yön / şiddet 0) olduğunu söylüyor, "Yön Y" etiketi "Yön Z" oldu (dünya XZ). Kapılar:
  `tests/test_wind.cpp` (pozitif kontrol: runtime bağlantısı yokken kayma 0,06 → KIRMIZI), köprü testi,
  `tools/arayuz_kapi.sh` "rüzgar". Kalan: G15.
  *Kaynak:* EDITOR-DURUM C.7c, D.5 · **bitti** (commit: toplu commit'te)
- [ ] **H6** Oyun arada bir boş ekranla açılıyordu: pencere kurulum sırasında yeniden yaratılınca olay atılıyor,
  swapchain ölü yüzeye kuruluyordu; `SURFACE_LOST` da sessizce yutuluyordu. **Kodda düzeltildi 2026-12-23**
  (Tuzaklar 8fj; kapı `bridge_window_replaced_during_init_is_not_blank`). Kapatma ölçütü: gerçek bir Android cihazda
  art arda soğuk açılış (ekran döndürme / kilit açma sırasında da) boş ekransız; tekrar olursa `engine_log.txt`
  alınır. *Kaynak:* oyun geliştiricisi 2026-12-23 · **ŞİMDİ**

## G — Görüntü

- [ ] **G1** 3B saydamlık yok: harmanlama yalnız arayüz boru hattında (`renderer/renderer.cpp:597-621`);
  sahne boru hatları `cba{}` ile kapalı (`:1590`, `:4054`), hiçbir shader'da `discard` yok, glTF `alphaMode`
  / `alphaCutoff` / `doubleSided` okunmuyor. Adımlar: (a) glTF alfa alanları → malzeme → blob (scene_check
  kapsamı), (b) alpha-test varyantı (Faz 8.5 ailesine), (c) sıralı saydam geçiş render graph'ta,
  (d) Mali-G72'de harmanlama maliyeti ölçümü (TBDR). WBOIT matematiği yazılmış ama yalnız testte
  kullanılıyor (`renderer/wboit_pass.hpp`).
  *Kaynak:* İnceleme (Antigravity'nin tek başına bulduğu) · PLAN AVBOIT ERTELE · **SIRADA**
- [ ] **G2** Derlenmiş oyunda partiküller küp; şerit (ribbon) çizicisi yok (köprü bunu logluyor:
  `bridge/engine_api.cpp:3428`). Kameraya bakan dokulu dörtgen (billboard), G1(a-c)'ye bağlı.
  *Kaynak:* EDITOR-DURUM C.1 · İnceleme · PARTIKUL_VE_VFX_MIMARISI · **SIRADA**
- [ ] **G15** Rüzgârın görsel tüketicisi yalnız parçacıklar: bitki/yaprak/bayrak vertex animasyonu yok (500 madde
  #472'nin `foliage.vert` notu kablolanmadı, shader depoda yok). Vertex başına rüzgâr ağırlığı (renk kanalı ya da
  glTF özel nitelik) + malzeme bayrağı + `SceneRuntime`'ın `WindSet`'ini UBO'ya yazmak; Mali-G72'de vertex maliyeti
  ölçülür.
  *Kaynak:* H5 (2026-12-04) · **İHTİYAÇ**
- [x] **G3** Betikten partikül yok: `teng_particle_*` yok, yayıcılar yalnız sahneden kuruluyor
  (`content/scene_runtime.cpp:275-285`). **Yapıldı 2026-12-04** (KOPRU §25): `parcacik_patlat` / `_konum` /
  `parcacik_yogunluk` / `parcacik_sayisi`. Görünüş sahnedeki yayıcıdan gelir. Yoğunluk 0 = yalnız betikten. Editörde
  "Çarpınca parçacık patlat" hazırı kartı kendisi ekler. Yolda bulunan: `engine_api.h`'de H5 rüzgâr bloğu
  `teng_screen_ray` yorumunu ikiye bölmüştü (düzeltildi).
  *Kaynak:* İnceleme · **SIRADA**
- [ ] **G4** Skybox renderer'da yok; editör HDRI yolunu kaydediyor ama çizen yok (H2'ye bağlı). Dünyanın gün saati
  ve atmosfer bulanıklığı (`time_of_day`, `sky_turbidity`) da yalnız alan: çizen yok, blob'a girmiyor (`DUNYA_MUAF`). IBL ayrı ve
  daha düşük öncelikli: sanat yönü "PBR yok, basit BRDF + bake GI" (CIHAZ-MATRISI).
  *Kaynak:* EDITOR-DURUM D.6 · TULPAR_TAM_DOKUMAN_KONTROL #5, #6 · İnceleme · **SIRADA** (skybox),
  **İHTİYAÇ** (IBL)
- [x] **G5** Mesafe sisi yok. TULPAR_TAM_DOKUMAN_KONTROL #6 "sis yapıldı" diyor, ama bugün
  `rhi/shaders` ve `renderer/` içinde sis yok — eski kayıt bayat ya da yol kaldırılmış.
  *Kaynak:* TULPAR_TAM_DOKUMAN_KONTROL · İnceleme · **SIRADA** (ucuz, stilize görünüme uygun)
  **Bitti (2026-12-04, Tuzaklar 8fd):** sis editörde vardı, `.sahne`'ye yazılıyordu ama blob'a girmiyordu; editör onu
  ortam ışığını karıştırarak taklit ediyordu, oyunda hiç yoktu. Şimdi `mesh.frag` / `mesh_vtfb.frag` `apply_fog`
  (ışımadan sonra, sRGB'den önce): doğrusal, üstel, üstel kare, IQ yükseklik sisi + ucuz Mie. Editörün 16 türü dört
  modelle çizilir (`content::scene_world_fog`; editör ve oyun aynı fonksiyon). Blob v17 sis alanlarını taşır; köprü
  sahne yüklenince açar, boşaltınca kapatır; sis açıkken arka plan sis rengi. `scene_check` dünya alanlarını da
  denetliyor (pozitif kontrol: eski blob derleyicisinde 9 sis alanı KIRMIZI). Kapılar: `renderer_fog_fades_far_keeps_near`
  (yakın bit-tam aynı, uzak %67 sis rengine; mutasyonla 4 kontrol KIRMIZI), `bridge_scene_fog_reaches_game`,
  `scene_blob_carries_world_fog`. Mali-G72 maliyeti **ölçülmedi** (parça başına ~20 ALU işlemi, dalı kare başına tekdüze).
  Ek (E13 sırasında): editörün varlık döngüsünde ikinci bir sis taklidi kalmıştı (varlık rengi mesafeyle sis rengine
  karıştırılıyordu; gerçek sisle birlikte iki kez uygulanıyordu). Kaldırıldı.
- [ ] **G6** Spot ve alan ışığı, ışık başına gölge bayrağı ve godray çalışma zamanında yok; editörde alanları
  var, blob kapısında gerekçeli muafiyetler (`tools/scene_check.py` `BLOB_MUAF`; dünya godray alanları
  `DUNYA_MUAF`, G5 ile).
  *Kaynak:* scene_check · İnceleme · **İHTİYAÇ** (spot: fener/projektör isteyen ilk oyunla)
- [ ] **G7** GI kare başına tek ambient örneği, sahne merkezinden (`content/scene_runtime.cpp:452-461`);
  piksel başına örnekleme "Tier 2 takip planında".
  *Kaynak:* kod yorumu · İnceleme · **İHTİYAÇ**
- [x] **G8** SDF yazı oyunlarda kapalı: renderer hazır (`ui_set_sdf`), yalnız testler açıyor; köprü
  çağırmıyor. **Yapıldı 2026-12-04** (KOPRU §26): `eng_text` ölçek ≥ 1,5'te SDF atlasıyla. Kenar/dolu oranı 0,535'e
  karşı bitmap 10,0. Atlas disk önbellekli: ilk açılış ~55 ms, sonra ~2 ms. Telefonda ilk açılış süresi ölçülmedi.
  *Kaynak:* İnceleme · **SIRADA** (küçük iş)
- [ ] **G9** `rhi/shaders/wip/` (SSAO, SSR, DoF, motion blur, color grading, deferred G-buffer) derlenmiyor:
  ya bağlanır ya silinir + kapı (her shader'ın `_spv.h`'si ve renderer referansı var mı).
  *Kaynak:* EDITOR-DURUM B.5, B.6 · **İHTİYAÇ**
- [ ] **G10** MSAA, contact shadow, SSAO, otomatik pozlama, ACES/renk derecelendirme yok (Reinhard var).
  Hepsi ölçüm sonrası.
  *Kaynak:* TULPAR_TAM_DOKUMAN_KONTROL #8, #11, #12, #16 · İnceleme · **İHTİYAÇ**
- [ ] **G11** Virtual texture: Mali'de örneklemenin daha da ucuzlatılması (bugün +6,5…+7,7 ms, P20 Pro),
  kenar dikişi (karo kenarı ya da mip'ler arası süzme), disk akışı sağlayıcısı.
  *Kaynak:* DURUM §6 Faz 6 "Açık" · FABRIKA (VT ERTELE) · **İHTİYAÇ**
- [ ] **G12** VSM: örneklemenin ucuzlatılması, iskeletli dökümler atlasta, renderer'a bayrakla bağlama.
  Varsayılan CSM kalır.
  *Kaynak:* DURUM §6 Faz 9 "Açık" · FABRIKA (VSM ERTELE) · **İHTİYAÇ**
- [ ] **G13** Metin shaping kalanı: editör (ImGui) bağlantısı, RTL'de "…" kısaltması, satır kırma,
  ikiden fazla gömme düzeyi.
  *Kaynak:* DURUM §6 Faz 4 "Açık" · **İHTİYAÇ**
- [ ] **G14** Faz 8 kalanı: Tulpar derleyicisinin kendi tip sistemi (`uint` vb.), 8.5 reflection, yeni varyantlar.
  İlk adım hazır bekliyor: TulparLang K047 (u8..u64/f32 + `1u`/`2f` sonekleri) yerel `dil/sabit-genislik-tipler`
  dalında 3 commit, main'in 16 commit gerisinde, push/PR yok. Birleşince `tpr_shader.py known_gaps()`'teki T3
  silinir (kapı IYILESME der, Tuzaklar 8fc).
  *Kaynak:* DURUM §6 Faz 8 · FAZ8 · FABRIKA (ERTELE) · **İHTİYAÇ**

## S — Ses

- [x] **S1** Perde (pitch) yok: mikser kaynak hızında çalıyor (`audio/mixer.hpp:108` "pitch 1"); editörde
  "oyunda henüz yok" etiketiyle duruyor, blob alanı muaf.
  *Kaynak:* scene_check `BLOB_MUAF` · İnceleme · **bitti** (commit: toplu commit'te)
  **Bitti (2026-12-04, KOPRU §28, Tuzaklar 8ff):** karıştırıcıda ses başına perde: konum 32.32 sabit noktada, komşu iki
  kare arasında doğrusal ara değer. Perde 1'de kesir hiç oluşmaz, çıkış eskisiyle **bit-tam aynı**. Sınır 0,1..4
  (dışı kenetlenir, NaN / ≤ 0 → 1 ve sayılır). Blob v19 (`SceneBlobAudio::pitch`, eski ayrılmış alan). `.sahne`
  ayrıştırıcısı aralık dışını satır numarasıyla reddeder. Köprü sahne sesini o perdede başlatır. Betik:
  `eng_audio_pitch` / `ses_perde` / `voice_pitch`. Editör etiketi "Perde (hız)"; İngilizce çeviri "Curtain" (tiyatro
  perdesi) diyordu, "Pitch" oldu. `scene_check`: `BLOB_MUAF`'ta kalan ama blob'a giren alan artık KIRMIZI (bayat
  muafiyet; dünya kapısında vardı, varlık kapısında yoktu). Kapılar: `audio_pitch_one_is_bit_identical`,
  `audio_pitch_changes_rate_and_interpolates` (rampa klibinde hata 6e-8; ara değer ya da adım bozulunca 3 / 8 kontrol
  KIRMIZI), `scene_blob_v10_camera_and_audio` (NaN / 0 / 5 red, 0,1 ve 4 açılır), `bridge_scene_camera_and_audio_components`
  (sahne perdesi gönderilmezse KIRMIZI). Ara değerin cihazdaki maliyeti **ölçülmedi** (ses-kare başına 2 okuma + 1 çarpma).
- [ ] **S2** Müzik akışı (stream) ve OGG/Vorbis yok; klipler belleğe tam açılıyor (`audio/mixer.hpp:8` "Akış
  sonraki dilim"). APK boyutu ve bellek için.
  *Kaynak:* İnceleme · **SIRADA**
- [ ] **S3** AudioFocus yok (arama ya da başka uygulama ses alınca kısma).
  *Kaynak:* İnceleme · **SIRADA**
- [ ] **S4** Ses grupları (SFX / Müzik / Diyalog), reverb (H2c ile), mikserdeki oklüzyonun köprüye bağlanması
  (`set_occlusion` var, köprüde çağıran yok).
  *Kaynak:* EDITOR-DURUM D.4 · İnceleme · **İHTİYAÇ**

## F — Fizik, köprü ve betik

- [ ] **F1** Eklem (menteşe, yay, ragdoll) köprüde yok; `kSceneJoint` hayalet (H2).
  *Kaynak:* İnceleme · **İHTİYAÇ**
- [ ] **F2** Üçgen mesh / heightfield çarpıştırıcı ve shape cast / sweep sorgusu köprüde yok (kutu, küre,
  dışbükey; raycast + overlap var). **Süpürme kısmı bitti** (2026-12-04): `eng_sphere_cast` / `eng_box_cast`
  (Tulpar `kure_supur` / `kutu_supur`; KOPRU §29). Kapılar `physics_sphere_and_box_cast_sweep_known_geometry` ve
  `bridge_sphere_box_cast_sweep`: hesaplanan mesafeler tutar, Jolt'a 0 ayırma; ters normal / yok sayılan dönüş /
  unutulan `atla` bozmaları kırmızı. **Kalan:** üçgen mesh ve heightfield çarpıştırıcı, kapsül süpürmesi.
  *Kaynak:* İnceleme · **İHTİYAÇ**
- [x] **F3** 2B resim döndürme / pivot / ayna yok (`teng_image_*` ailesinde yok). **Bitti** (2026-12-04):
  `eng_image_rot` / `eng_image_cell_rot` (Tulpar: `resim_dondur`, `resim_ayna`, `resim_ciz_don`, `resim_hucre_don` + EN
  ikizleri; KOPRU §12.1). Renderer dörtgeni pivot etrafında döndürür; açı 0 bayt bayt eski yol. Kırpma kutusunu kısmen
  aşan döndürülmüş resim kesilemez, kesilmeden çizilir ve sayılır (`kirpma_sayaci(2)`). Kapı
  `bridge_ui_image_rotate_pivot_flip` (piksel; bozmalar kırmızı) + `engine_bridge.test.tpr` "resim dondur"; TUZAKLAR 8fh.
  *Kaynak:* İnceleme
- [ ] **F4** Betik hata ayıklayıcısı (breakpoint / adım / izleme) yok; ilk adım olarak canlı değişken izleyici.
  *Kaynak:* İnceleme · **İHTİYAÇ**
- [ ] **F5** Sabit köprü tavanları (`kMaxUiIds` 64, `kMaxSaveKeys` 64, `kMaxImages` 96 —
  `bridge/engine_api.cpp:102-103, 367`) init yapılandırmasına bağlansın; tavan aşımı zaten sayılıyor.
  *Kaynak:* İnceleme (Antigravity Ö2) · **İHTİYAÇ**

## A — Android ve platform

- [ ] **A1** Swappy oyun hedefinde (`tulpar_engine_android`) yok, yalnız test/demo hedefinde ve orada da
  varsayılan kapalı. ADPF (`platform/perf_hint`), Thermal ve Gesture modüllerini **yalnız kendi testleri**
  kullanıyor — hiçbir hedef çağırmıyor. Önce bağla (varsayılan kapalı), sonra cihazda A/B ölç (Ö3).
  *Kaynak:* İnceleme (kapsamı bu oturumda düzeltildi) · BOSLUK-TARAMASI · **SIRADA**
- [ ] **A2** Haptik/titreşim API'si yok (motorda `vibrat` 0 sonuç). Şablon APK'sı `VIBRATE` izni bekliyor
  (`tulpar/sablonlar/ortak/apk_derle.sh:89`) — izni kullanan tarafı doğrula. Mobil aksiyon oyunu için ucuz
  ve etkili.
  *Kaynak:* İnceleme · **SIRADA**
- [ ] **A3** `APP_CMD_LOW_MEMORY` yalnız sayılıyor (`bridge/android_host.cpp:230`), `onTrimMemory` eşlemesi yok.
  Not: kapasiteler init'te (aksiyom A2); doğru yanıt RSS bütçesini ölçüp tutmak (Küp-Küre P20 Pro'da
  211-212 MB düz), arka planda GPU dokusu bırakmak ancak yeniden yükleme yoluyla.
  *Kaynak:* BOSLUK-TARAMASI · İnceleme · **İHTİYAÇ**
- [ ] **A4** Gamepad (hedef tanımında "opsiyonel"), ivmeölçer/jiroskop, FCM jetonunun köprüye bağlanması
  (bugün yalnız dosyaya yazılıyor: `Fcm.java`).
  *Kaynak:* İnceleme · CIHAZ-MATRISI · **İHTİYAÇ**
- [ ] **A5** GameActivity göçü (IME, insets), GameTextInput, Memory Advice, Performance Tuner.
  *Kaynak:* BOSLUK-TARAMASI · FABRIKA (ERTELE) · **İHTİYAÇ**
- [ ] **A6** `android/host/` Kotlin taslağı 2026-09-14'ten beri derlenmemiş; gerçek host NativeActivity
  (`bridge/android_host.cpp`). Ya silinsin ya Y2 (AdMob, Gradle host) ile güncellensin — bayat taslak
  yanıltıyor.
  *Kaynak:* Copilot · android/host/README.md · **İHTİYAÇ**
- [x] **A7** Kurulu motor (sürüm paketi / editör) **APK üretemiyordu**: `tulpar-ext.json` Android için
  `android/{abi}` arşivlerini istiyor ama `release.yml` bunları yayınlamıyordu (yalnız kaynak ağacında
  `tools/build_bridge_android.sh`, ~100 MB/ABI). 2026-12-12'de Windows PC'de (editör v0.36.34, TulparLang v3.48.11)
  Warlords of Era emülatör APK'sı bu yüzden derlenemedi. **Bitti** (2026-12-12): `release.yml` `android_kit` işi
  (sabit NDK 27.0.12077973, iki ABI) `tulpar-engine-android-kit.tar.gz` yayınlar (SHA256SUMS'ta, `toplama`
  masaüstü testlerini de bekler); `engine_editor --guncelleme android` kiti `tulpar-ext/android/`'a kurar, sonraki
  her güncelleme kurulu kiti de yeniler; sürüm uyuşmazsa / dosya eksikse ret, eski kit yerinde. Kapılar:
  `engine_tests updater_android_kit_*` (denetimler kapatılınca 3 test kırmızı, ölçüldü) + sürümde
  `tools/android_kiti_link_kapisi.sh` (yayınlanacak kitle örnek oyun iki ABI'de linklenir; kit çıkarılınca düşer).
  Yerelde: kit kurulmuş `tulpar-ext` ile `tulpar build --target=android` `engine_ilk_oyun`'u linkledi.
  `release.yml` provası GitHub'da **koşmadı** (push yok); işin adımları yerelde taklit edildi. KOPRU §2.1.
  *Kaynak:* Kullanıcı (iki PC'li geliştirme)
- [ ] **A8** Windows host'ta Android paketleme: kurulu editör kiti artık kuruyor (A7) ama TulparLang'in Android
  hattı NDK araç yolunu `prebuilt/linux-x86_64` diye sabit yazıyor (`src/aot/aot_pipeline.cpp`, v3.48) ve
  `package_apk.sh` bash istiyor; TulparLang'in kendi kit kapısı da Windows'u "Android hedefini derlemiyor" diye
  atlıyor. Editörün `--arac apk` düğmesi Windows'ta "henüz yok" diyor. Seçenekler: TulparLang'de
  `prebuilt/windows-x86_64` + MSYS2 bash'le paketleme, ya da WSL'den Linux `tulpar` + Linux NDK (kit `tulpar-ext`'i
  `/mnt/c/...` yolundan okunur). Ölçülmeli.
  *Kaynak:* A7 bulgusu (2026-12-12) · **SIRADA**

## E — Editör ve kullanım kolaylığı

İlke (kullanıcı, 2026-11-16): her özellik editörden fareyle, belge okumadan, elle metin yazmadan yapılabilmeli.

- [ ] **E1** "İlk kez kullanan" gezintisi kullanıcıyla + gerçek puan (son 8,5 sürücü gezintisiydi);
  pencereli fare/klavye hissi kabul testi.
  *Kaynak:* UX notu (2026-11-11/12) · EDITOR-UYGULAMA-PLANI §9 · **KULLANICI**
- [x] **E2** Geri al geçmişi paneli. **Bitti** (#144, c5b320a, 2026-11-13): Özellikler yanındaki "Geçmiş" sekmesi eylemleri
  listeler, satıra tıklamak sahneyi o ana döndürür. Kapı: `arayuz_kapi.sh` "gecmis" (3 eylem; Başlangıç / 1. / 3. adım →
  9 / 10 / 12 varlık), 2026-12-04 yerel CI'da yeşil.
  *Kaynak:* UX aday listesi
- [ ] **E3** Klavye ile gezinme.
  *Kaynak:* UX aday listesi · **SIRADA**
- [x] **E4** Şablonlarda sahne sıcak yüklemesi (`teng_scene_watch` var, şablonlar açmıyor; yeniden okununca
  gizlenen nesneler geri görünür → `sahne_yenilendi()` ele alınmalı). **Bitti** (#144, c5b320a): arena ve bilardo şablonları
  `sahne_yenilendi()`'yi ele alıyor. Kapı: `arayuz_kapi.sh` "canli sahne" (sahne değişince oyuna uygulanır, oyun yeniden
  BAŞLAMAZ; tercih kapalıyken uygulanmaz — kontrol) + "canli sahne (bilardo)", 2026-12-04 yerel CI'da yeşil.
  *Kaynak:* UX aday listesi (2026-11-12)
- [x] **E5** Kod paneli LSP: tanıma git, yeniden adlandır. **Bitti** (#144, c5b320a): F12 tanıma gider, Alt+Sol döner,
  F2 yeniden adlandırır. Kapı: `arayuz_kapi.sh` "kod tanim" (F12 + Alt+Sol, anahtar sözcük `func` reddedilir — kontrol, F2 ile
  3 kullanım yeniden adlandırılır), 2026-12-04 yerel CI'da yeşil.
  *Kaynak:* UX aday listesi
- [x] **E6** İşletim sisteminden sürükle-bırak: model için var (M2); diğer varlık türleri doğrulanmadı. **Bitti** (2026-12-04):
  model ve `.tpr` #144'ten beri vardı; görüntü (`.png/.jpg/.jpeg`) ve ses (`.wav/.mp3/.flac`) eklendi. Görüntü `dokular/`'a
  kopyalanır, seçili nesne doku alabiliyorsa Albedo'su olur (tek geri al adımı), alamıyorsa yalnız kopyalanır ve durum çubuğu
  ne yapılacağını söyler. Ses `sesler/`'e kopyalanır; seçili ses kaynağının klibi olur, yoksa dosyanın adıyla yeni ses kaynağı
  eklenir. Aynı içerikli dosya yeniden kullanılır, aynı adlı **farklı** dosya ezilmez (`_2`); uzun ses adı klip tavanına (32)
  UTF-8 harf sınırında kısaltılır (`editor_dosya_ice_aktar`). Kapılar: `editor_dosya_ice_aktar_with_control` (bozma: farklı
  içeriği ezmek 3 kontrol, UTF-8 geri adımsız kesmek 2 kontrol kırmızı) + `arayuz_kapi.sh` "birak (E6)" (kaydedilen
  `.sahne` denetlenir: zemin'in `malzeme_doku`'su, tek PNG kopyası, Ctrl+Z ile geri alınan klip).
  *Kaynak:* UX aday listesi
- [ ] **E7** Animatör grafiğinde sürükleyerek düzenleme ve canlı vurgu; çokgene gövde bileşeni; navmesh
  çokgeni görmüyor; editör fizik önizlemesinde geri sarma kök ofsetini geri almıyor.
  *Kaynak:* MODEL-ANIMASYON-PLANI §2b · model notu (2026-11-17) · **İHTİYAÇ**
- [ ] **E8** İçe aktarma kalanı: FBX'te morph ve çoklu UV, OBJ doku haritası, PLY; A6 yeniden hedeflemede
  T↔A poz farkı; morph izi geçiş/animatör karışımına girmiyor (KOPRU §21).
  *Kaynak:* MODEL-ANIMASYON-PLANI · KOPRU · **İHTİYAÇ**
- [ ] **E9** Prefab: kaydetme/örnekleme var (`content/prefab.hpp`); örneklerin kaynağa bağlı kalıp
  güncellenmesi doğrulanmadı.
  *Kaynak:* EDITOR-DURUM E.8 · İnceleme · **İHTİYAÇ** (doğrulanmadı)
- [ ] **E10** Büyük araçlar: Materyal Graph (bugün dürüst "Önizleme" rozetli tek düğüm), VFX grafiği,
  zaman çizelgesi (Sequencer), arazi boyama/araçları, çoklu viewport, proje ayarları paneli (render ayarları
  diske), konsolda komut girişi.
  *Kaynak:* EDITOR-DURUM §4 Faz E, §9 · Copilot P2 · **İHTİYAÇ**
- [ ] **E11** macOS `.app` paketi.
  *Kaynak:* EDITOR-UYGULAMA-PLANI · **İHTİYAÇ**
- [x] **E12** Arazi fırçası geri alınamıyor: fırça darbeleri ve damgalar geçmişe girmiyor (yalnız ilk darbenin
  açtığı yontma yuvası geri alınır). Darbe başına fark kaydı (önce/sonra bölge) gerekiyor. Ayrıca bir oturumda
  64 yontma yuvası / 16 MB sınırı var (dolunca durum satırı söylüyor; kaydet + yeniden aç boşaltır).
  *Kaynak:* H3 (2026-12-04) · **bitti** (commit: toplu commit'te)
  **Bitti (2026-12-04, Tuzaklar 8fg):** her fırça darbesi (fare basılı kaldığı sürece) ve her damga yontmanın yeni bir
  **sürümünü** açar (`app/editor_sculpt.hpp`: kaynağın kopyası, varlığa geçmiş üzerinden bağlanır). Ctrl+Z bir darbeyi /
  damgayı geri alır, yinele ve kaydet mevcut geçmişle çalışır; "Değişiklikleri Sıfırla" yuvayı bırakır (bellek istemez,
  geri alınır). Bellek: sahnede ve geçmişte anılmayan ölü sürümün tamponu yeniden kullanılır; yine yer yoksa en eski
  geri al adımları kırpılır ve konsola **uyarı** düşer (`SceneHistory::drop_oldest`). Havuz 64 → 256 yuva
  (`kSceneMaxTerrainSculpts`). Yolda bulunan, önceden var olan hata: fırçanın ışın yürüyüşü kamera arazinin dışındayken
  isabeti **kameranın konumuna** koyuyordu. Küçük arazide fırça hiç yontmuyordu; düzeltildi: ışın kutuya kırpılır, yarım
  hücre adım + ikiye bölme. Kapılar: `editor_sculpt_versions_undo_and_reuse` (eski yuvalar değişmez, ölü yuva yeniden
  kullanılır, yer yokken −1 ve kırpma yer açar; "yerinde yaz" mutasyonu 13, geçmişi saymayan canlılık 5 kontrol
  KIRMIZI), `editor_history_drop_oldest_keeps_order`, `tools/arayuz_kapi.sh` "arazi geri al": Tepe + Krater + 2 darbe +
  sıfırla, 4 Ctrl+Z → `.yontma` yalnız-Tepe dosyasıyla **bayt-eşit**. Kontroller: tepe + 1 darbe farklı (fırça
  yontuyor); 3 Ctrl+Z farklı (kapı ölçüyor). 8x8 sürüm arenada 288 B (kanarya açık, ölçüldü). Hesap: 64x64 arazide sürüm
  ~16 KB, 256 yuva 4 MB; 256x256'da 256 KB, 16 MB arena 64 sürümde dolar, sonra ölü yuva / kırpma devreye girer.
- [x] **E13** Arazi / voksel / su / modelsiz çokgen editörde varlığın rengi ve PBR değerleriyle (`e.tint`, metaliklik,
  pürüzlülük) çiziliyor, oyunda ise tür başına sabit malzemeyle (arazi gri 0,7 + metal 0,1 / pürüz 0,9;
  `content/scene_runtime.cpp` `terrain_mat_`): bu bileşenlerde malzeme kartı oyunda etkisiz (H4 dokuları araziye
  uyguladı, renk/PBR kalan). Blob'daki arazi/voksel/su kaydına renk + PBR taşınmalı ya da kart bunu söylemeli.
  *Kaynak:* H4 (2026-12-04) · **bitti** (commit: toplu commit'te)
  **Bitti (2026-12-04, Tuzaklar 8fe):** blob v18 `SceneBlobSurface` tablosu (48 B: renk + metal/pürüz/yansıtma +
  ışıma) modelsiz yüzey başına; `SceneRuntime` her yüzeye kendi malzemesini kurar (tür malzemesi yalnız yedek),
  doku arazi + modelsiz çokgende (editörün `doku_uygulanir` kuralı aynı). İnceleme dört gizli bozulma daha buldu:
  (1) `.sahne` yazıcısı rengi **yalnız `model` satırında** yazıyordu: editörün yeşile boyadığı arazi kaydet-aç'ta
  beyaza dönüyordu (yeni `renk r g b` satırı, yalnız modelsiz yüzeyde ve beyaz değilse; eski sahnelerin baytları
  aynı); (2) oyun ışıma rengini sRGB'de şiddetle çarpıyordu, editör doğrusalda (renk ve şiddet artık ayrı alanda);
  (3) gizlenen / çizilmeyen arazi, voksel ve su oyunda yine çiziliyordu (`hidden_`/`undrawn_` yalnız modelde
  bakılıyordu); (4) editör varlık döngüsünde sisi **ikinci kez** taklit ediyordu (G5'in kaçırdığı kopya). Kapılar:
  `tests/test_surface_material.cpp` (blob bit-tam + düşmanca kayıt reddi, GPU piksel: yeşil / kırmızı arazi 4800
  piksel, gizliyken 0; `.sahne` kaydet-aç rengi; mutasyonla 3 + 3 kontrol KIRMIZI). Uçtan uca: `.sahne` →
  `engine_sahnec` → `engine_demo --headless` yeşil arazi (83,160,76), kırmızı (207,58,59); editör aynı sahneyi yeşil
  çiziyor (RTX 5080, 2026-12-04).
- [ ] **E14** Editörün doku önbelleği oturum başına 128 (renderer'da doku silme yok): diskte değişen dosya yeni
  doku kurar, uzun oturumda tavan dolabilir (dolunca söyleniyor mu ölçülmedi).
  *Kaynak:* H4 / E13 (2026-12-04) · **SIRADA**

- [ ] **E15** Yapay zekâ denetimi: MCP sunucusu, sahne komutları, `@kimlik` protokolü, belgeler. **Kodda bitti
  2026-12-24**, Linux'ta ölçüldü (`tools/ajan_kapi.py`, Tuzaklar 8fk). Kalan: Windows ve macOS'ta canlı kip ile süreç
  denetimi **ölçülmedi** (CI yalnız paket kapısının proje yolunu koşar); ebeveyn değişince dünya konumunu koruma seçeneği yok. *Kaynak:* kullanıcı isteği ·
  **SIRADA**
- [x] **E16** Yapay zekâ araçları sürüm paketinde ve AppImage'da; yeni oyun projesi `AGENTS.md`, `.mcp.json` ve
  `tools/yapay_zeka.py` ile gelir, `.motor` üretimde bağlanır. **2026-12-24** (`tools/package.sh`, `tools/ajan_kapi.py --proje`).
  *Kaynak:* kullanıcı isteği
- [x] **E17** Windows'ta Türkçe karakterli yol: motorun bütün ikilileri UTF-8 konuşur, TulparLang v3.49.2 orada derler; F5 dahil paket
  kapısında, `Çağrı Işık` altında ölçülür. **2026-12-24** (TUZAKLAR 8fn). *Kaynak:* kullanıcı isteği
- [x] **E18** Linux paketi ve AppImage Ubuntu 24.04'te (glibc 2.39) açılır; taban paket kapısında ölçülür. **2026-12-25** (TUZAKLAR 8fo).
  *Kaynak:* kullanıcı isteği

## İ — İçerik hattı

- [ ] **İ1** `.tpak` oyun çalışma zamanında açılmıyor (köprü ve `SceneRuntime`'da 0 atıf; yalnız CLI/test).
  Bağlanırsa APK içi varlık açma ve OTA içerik yaması.
  *Kaynak:* İnceleme · DURUM §6 Faz 6 · **İHTİYAÇ**
- [ ] **İ2** Lightmap bake hattı yok (GI sondası var).
  *Kaynak:* FAZ3 · DURUM §6 Faz 6 · **İHTİYAÇ**
- [ ] **İ3** Gerçek oyun varlıklarıyla paket boyutu, açılış süresi, tepe bellek, sahne değişimi ölçümü.
  *Kaynak:* Copilot P1.1 · **SIRADA** (ilk fabrika oyunuyla)

## Y — Fabrika ve yayın

Kullanıcı kararı 2026-11-11: fabrika aşamaları 3-5 ertelendi, önce editör UX'i.

- [ ] **Y1** Aşama 3 kalanı: gerçek Play yüklemesi — yalnız kullanıcı isteyince (MyTinyURL düzeni).
  *Kaynak:* FABRIKA · **KULLANICI**
- [ ] **Y2** Aşama 4: gerçek AdMob + Play Billing — Gradle host'a bağımlılıklar + JNI, `RequestConfiguration`
  politika kancaları; bugün `"admob"`/`"play"` `false` döner (`bridge/engine_api.cpp:5960`). Hesap ve
  kimlikler kullanıcıda; kullanıcı "reklamlı sürüm" deyince açılır.
  *Kaynak:* FABRIKA · KOPRU §9 · İnceleme · **KULLANICI**
- [ ] **Y3** Aşama 5: Taş Avı gerçek telefonda + Play dahili kanal + motor 1.0 etiketi (`Surum: major`).
  *Kaynak:* FABRIKA · **KULLANICI**
- [ ] **Y4** Yayın akışına çökme sembol eşlemesi (`tools/symbolize.py` var) ve sürüm sonrası izleme.
  *Kaynak:* Copilot P1.4 · **İHTİYAÇ**
- [ ] **Y5** Mağaza/servis kalemleri: Play Asset Delivery, Firebase crash/analytics, uygulama içi güncelleme,
  bulut kayıt, UMP/rıza — hepsi hesap ister.
  *Kaynak:* FAZ3 · DURUM §6.1 · **KULLANICI**
- [ ] **Y6** iOS / Metal — rafta (macOS cihaz yok).
  *Kaynak:* FABRIKA · DURUM §6 Faz 10 · **KULLANICI**

## Ö — Ölçüm ve cihaz

Kullanıcı kararı: üç fiziksel cihaz şimdilik pas. Bugünkü tek cihaz P20 Pro (Mali-G72); hedef sınıfları
temsil etmiyor.

- [ ] **Ö1** Üç cihaz sınıfı (düşük + orta/Adreno + yüksek) ve bunlara bağlı kapılar: Faz 1 G-buffer DRAM'e
  inmedi, Faz 3 bant genişliği < 8 GB/s, Faz 5 10 dk sürekli + p99 < 18 ms, vis buffer A/B, FDM, stochastic
  tile, Adreno tile memory heap; termal ölçüm.
  *Kaynak:* DURUM §6 · FAZ3 · CIHAZ-MATRISI · Copilot P0.1-P0.2 · **KULLANICI**
- [ ] **Ö2** 30/60 fps kalite profillerinin cihaz sınıfına göre seçilmesi ve eşik aşılınca kırmızı kapı.
  *Kaynak:* Copilot P0.3 · **KULLANICI** (Ö1'e bağlı)
- [ ] **Ö3** Varsayılan kapalı yolların cihazda A/B ölçümü: GPU culling / küme LOD, VRS, VSM, VT, Swappy
  (A1). Yalnız kazandırırsa profile girer.
  *Kaynak:* Copilot P1.3 · **KULLANICI**
- [ ] **Ö4** Süreç canlıyken etkinliğin yeniden yaratılması fiziksel cihazda (Mali) ölçülmedi (emülatörde ölçüldü).
  *Kaynak:* DURUM §6.2 · **KULLANICI**
- [ ] **Ö5** CI özetinde masaüstü / emülatör / fiziksel cihaz kapıları ayrı gösterilsin.
  *Kaynak:* Copilot P1.5 · **İHTİYAÇ**

## Küçük işler

- [x] **K1** `docs/OZELLIK-HARITASI.md` yeniden üretilmiş ama commit edilmemiş (HEAD 455 fonksiyon diyor,
  çalışma ağacı 458). **Kapandı 2026-12-04**: harita sonraki commit'lerle girdi, HEAD ile çalışma ağacı aynı
  (yerel CI "Özellik haritası taze" kapısı da ölçüyor).
  *Kaynak:* İnceleme · **ŞİMDİ** (tek commit)
- [x] **K2** Yerel CI "Faz 8 shader + yerleşim" KIRMIZI (2026-12-04): kurulu TulparLang v3.48.1'in lexer'ı sayı
  soneklerini (`1u`, `2f`) reddediyor; `tests/assets/shader/cull.comp.tprs` (56) ve `mesh.frag.tprs` (156) bunları
  kullanıyor, `tools/tpr_shader.py` gramer kapısı "bilinen boşluk YOK — GERİLEME" diyor. Karar: ya TulparLang
  soneki kabul eder (shader dili için gerekli: `uint` sabitleri) ya `.tprs` kaynakları soneksiz yazılır + `known_gaps()`.
  Kapı gevşetilmez. (Aynı turda `tools/clang_syntax_check.sh`'ye eksik `third_party/ufbx` ve `third_party/kb`
  include yolları eklendi — fbx.cpp / text_shape.cpp "başlık yok" diye kırmızıydı.) **Kapandı 2026-12-04**
  (Tuzaklar 8fc): gerileme değildi. K047 (sonekler + u8..u64) yalnız TulparLang'in yerel `dil/sabit-genislik-tipler`
  dalında, hiç birleşmemiş. 2026-11-23'teki "kapandı" ölçümü o daldan derlenmiş kardeş ikiliyle yapılmıştı. T3
  `known_gaps()`'e geri döndü, sıkı şartla: soneksiz kopya sıfır hata ayrışmalı. Pozitif kontroller: bozuk satır →
  KIRMIZI, K047 taklidi → 4 IYILESME. Faz 8 adımı kurulu v3.48.1 ile yeşil. K047'nin birleşmesi G14'te.
  *Kaynak:* yerel CI · **SIRADA**

---

## Bu listeye girmeyenler (başka yerde tutulur)

| ne | nerede | neden burada değil |
|---|---|---|
| Küp-Küre işleri: mağaza görselleri, 1v1 tabanları, Play hesabı/anahtar/gizlilik (B1-B5), online 1v1 (N3), co-op, istatistik, telefonda fps/çentik testleri | `.claude/hikaye/YAPILACAKLAR.md` (gitignore'lu, motor deposunda) | oyunun işi; oyun 2026-10-26'dan beri ayrı özel depoda — liste oraya taşınmalı |
| TulparLang dil eksikleri | TulparLang deposu `plans/09_eksik_envanteri.md` | ayrı depo |
| Uzay simülasyonu | hafıza notu | yapılmayacak (şimdilik); fabrika şablonu adayı |

## Kaynaklar — eski listelerin durumu

| belge | son değişiklik | durum |
|---|---|---|
| FABRIKA.md | 2026-11-13 | Aşama 0 ERTELE kararları **İHTİYAÇ** olarak, aşama 3-5 kalanı Y1-Y3 olarak alındı. Belge karar kaydı olarak kalır |
| DURUM.md §6, §6.1 | 2026-12-01 | her fazın "Açık:" satırı G11-G14, Ö1, Ö4, Y5'e alındı; ölçümler belgede kalır |
| EDITOR-DURUM.md §4 | 2026-11-06 | Faz A-C'nin çoğu bitmiş (bileşenler `.sahne`'de, PBR paneli, çoklu seçim, düzen yükleme, Camera/Audio/Script blob'da); açıklar H2, H5, G2, G4, G9, E9, E10'a alındı. Faz F (depo yapısı) eski TulparLang deposuna ait, geçersiz |
| MODEL-ANIMASYON-PLANI.md §2b | 2026-11-23 | "Yok" sütunları E7, E8'e alındı |
| EDITOR-UYGULAMA-PLANI.md | 2026-11-13 | U0-U11 bitti; kalan E1, E11 |
| UX ve model hafıza notları | 2026-11-17 | aday listeleri E1-E7'ye alındı |
| MOTOR_DURUM_VE_BOSLUK_ANALIZI.md (Copilot, 2026-12-03) | izlenmiyor | P0-P2 maddeleri ilgili yerlere "Copilot" kaynağıyla alındı |
| Tulpar_Inceleme_Karsilastirmasi.docx (GLM birleşimi: GLM + Antigravity + Copilot) | depoda değil | 40 iddia bu oturumda koda karşı sınandı; doğrular "İnceleme" kaynağıyla alındı. Düzeltilenler: maket paneller (Sequencer, Arazi Fırçası, Girdi, Profiler) zaten **silinmiş**; Swappy oyun hedefinde değil, ADPF/Thermal/Gesture hiçbir hedefte değil (yalnız testlerde); WASAPI eksiği "bayrak" değil, Windows'ta sessizlik (H1) |
| BOSLUK-TARAMASI.md | 2026-10-08 | açıkları A1, A3, A5'e alındı; geri kalanı tarihsel |
| TULPAR_TAM_DOKUMAN_KONTROL.md | 2026-09-19 | çoğu yapılmış (PBR, normal haritası, bloom, ORM); kalan G4, G5, G10'a alındı. "Sis yapıldı" kaydı bayattı; G5 2026-12-04'te bitti |
| FAZ3.md "Açık kalanlar" | 2026-11-30 | bayat satırlar var (PBR, PSO, Faz 8 "başlanmadı" — üçü de yapıldı); kalan Ö1, Y5, Y6 |
| PLAN.md, MIMARI.md | 2026-09-28 | mimari karar kaydı (AL/ADAPTE/ERTELE/ATLA), liste değil; ERTELE kalemleri yalnız bir oyun isteyince açılır |
| MADDE-LISTESI-DURUM.md | 2026-09-19 | 500 maddelik dilek listesi, o günden beri üretilmemiş; 154 "TODO"nun önemli kısmı yapılmış (CSM, render graph, GPU culling, VRS, küme LOD …); IBL gibi bazıları hâlâ yok. Hedef oyunun gerektirdiği alındı, gerisi arşiv |
| USTA-PLAN-BOSLUK, DEVAM_PLANI, DEVRIMSEL-YOL-HARITASI, VIZYON, EDITOR-PLAN, ENTEGRASYON-PLANI | 2026-09-19…22 | tarihsel; açık maddeleri yukarıdakilerle örtüşüyor |
| `.claude/hikaye/SIRA_2026-11-02.md` | 2026-11-02 | 10/10 bitti |

## Bitenler

(Biten maddeler buraya taşınır: kimlik, tarih, commit/PR.)
