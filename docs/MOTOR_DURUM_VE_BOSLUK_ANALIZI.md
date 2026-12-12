# Tulpar Engine — mevcut durum ve mobil oyun motoru boşluk analizi

**İnceleme tarihi:** 2026-12-03  
**Kapsam:** Bu depodaki C++17 motoru, TulparLang köprüsü, editör, Android host ve üretim araçları.  
**Yöntem:** Kaynak ağacı, CMake hedefleri, özellik haritası ve proje belgeleri çapraz okundu. Bu rapor yeni bir performans ölçümü değildir; cihaz ölçümleri ayrıca işaretlenmiştir.

## Kısa sonuç

Tulpar Engine artık yalnızca bir renderer ya da prototip değil. ECS/fizik, sahne derleme ve çalışma zamanı, Tulpar betikleri, ses, Android host, masaüstü editör, varlık araçları, paketleme ve geniş bir test/CI altyapısı olan **oyun üretme temeli** bulunuyor.

Ancak “tam motor” ile “her tür oyunu ve her platformu üretime çıkaran, tüm araçları bitmiş motor” kastediliyorsa henüz o noktada değil. Projenin kendi hedefi açısından en büyük açık yeni bir grafik tekniği değil: **düşük/orta/yüksek sınıf gerçek Android cihazlarında uzun süreli performans ve kararlılık kanıtı**, içerik üretim hattının tamamlanması ve editördeki üretim iş akışlarının kapatılmasıdır.

Bu nedenle en dürüst sınıflandırma:

> **Özellik bakımından zengin ve oyun dikey dilimi çalıştırabilen özel amaçlı motor; Android için üretim adayı, fakat hedef cihazlarda sürdürülebilir performans ve yayın hazırlığı henüz bütünüyle kanıtlanmış değil.**

## “Tam motor” bu proje için ne demek?

`CIHAZ-MATRISI.md`'ndeki hedef; Android önce, düşük poligonlu, üçüncü şahıs kameralı, oda/arena tabanlı, tek oyunculu 3B aksiyon oyunudur. Hedef oturum 5–15 dakika; orta sınıfta 60 FPS, düşük sınıfta 30 FPS'tir. Bu analiz başarı ölçütü olarak bu tanımı kullanır; motorun her sektörel özelliği desteklemesini şart koşmaz.

Özellikle iOS/Metal, açık dünya akışı, tam çevrimiçi çok oyunculu, ray tracing ve AAA düzeyinde görsel editör bu hedef için mevcut birinci sürüm gereksinimi değildir.

### Durum işaretleri

- **Var:** Kod ve ilgili kullanım yolu depoda mevcut. Bu, her cihazda ürün kalitesinde olduğu anlamına gelmez.
- **Kısmi / doğrulanmalı:** Kod veya prototip var; entegrasyon, varsayılan ayar, üretim akışı ya da hedef cihaz ölçümü tamamlanmamış.
- **Yok / kapsam dışı:** Bu hedefte uygulanmamış veya bilinçli olarak ertelenmiş.

## Şu anda neler yapabiliyor?

| Alan | Mevcut yetenek | Durum ve sınır |
|---|---|---|
| **Platform ve çalışma zamanı** | C++17, Android NativeActivity, masaüstü geliştirme host'u, Vulkan'ı çalışma zamanında yükleme, Android APK içinde demo/test çalıştırma, dokunmatik girdi ve sanal joystick | **Var.** Android ana yolu NativeActivity'dir. `android/host/` altındaki Kotlin Activity/JNI taslağı belgede derlenmemiş olarak kayıtlı; bu taslağı mevcut çalışan host ile karıştırmamak gerekir. |
| **Bellek ve iş sistemi** | Arena/Pool tabanlı sabit kapasiteler, kare içi tahsis kapısı, fiber job sistemi (x86_64 ve AArch64 assembly), profiler/Tracy seçeneği ve crash raporlama | **Var.** Tasarım, mobilde öngörülebilir bellek ve iş yürütmeye odaklı. Kapasite taşması büyüyerek devam etmek yerine hata/sayaç üretir. |
| **Grafik API'si ve renderer** | Vulkan RHI, render graph, PSO cache, forward/PBR aydınlatma, sRGB/doğrusal renk, kademeli gölgeler, kümelenmiş ışıklar, GPU skinning, bloom/post, dolaylı çizim ve culling altyapısı | **Var, bazı yollar koşullu.** Vulkan dışında üretim RHI'si yok. VRS, VSM, sanal doku örnekleme/geri bildirimi ve bazı GPU-driven yollar seçenekli/prototip niteliğinde; her cihazda kazanç sağladıkları kanıtlanmış değil. |
| **Simülasyon ve oynanış altyapısı** | Archetype ECS, sistem zamanlayıcısı, Jolt fizik, Recast/Detour navmesh, sabit adım, replay, karakter hareketi, animasyon/iskelet/IK/morph, durum makineleri ve davranış ağaçları | **Var.** Bunlar oyun mantığını kendiliğinden üretmez; oyun kuralları Tulpar betiklerinde veya C++ sistemlerinde yazılmalıdır. Ağ/rollback bileşenlerinin bulunması, üretime hazır çevrimiçi oyun hizmeti olduğu anlamına gelmez. |
| **TulparLang bağlantısı** | Yerel eklenti paketi ve düz skaler C ABI üzerinden Tulpar betiklerinden motoru çağırma; oyun yaşam döngüsü kancaları, varlık/sahne/fizik/girdi/UI/ses API'leri; örnek oyunlar | **Var.** Köprü, Tulpar'ın taşıdığı ABI şekline göre tasarlanmış; genel amaçlı C++ nesnelerini betiklere açmıyor. API yüzeyi geniş olsa da oyun API'si ve çalışma zamanı tek başına oyun tasarımı değildir. |
| **Sahne ve varlıklar** | `.sahne` metin sahnesi, `.sahneb` derlenmiş blob, sahne derleyicisi, prefab, glTF/GLB ve FBX içe aktarma, mesh optimizasyonu/LOD, KTX2/ASTC, font ve paket araçları | **Büyük ölçüde var.** Kaynaklar oyun çalışırken genel amaçlı, sınırsız akış sistemiyle yüklenmiyor. Faz 6 kaydı, disk akışı sağlayıcısı, lightmap üretim zinciri ve bazı paket/mağaza bağlantılarını açık iş olarak sayıyor. |
| **Editör** | Sahne hiyerarşisi ve inspector, viewport/gizmo, çoklu düzenleme, undo/redo, kaynak tarayıcı/önizleme, prefab, animatör araçları, oyun çalıştırma ve konsol | **Var, fakat tam içerik üretim paketi değil.** Kod ve sahne düzenleme yapılabilir; materyal/VFX grafiği, zaman çizelgesi ve bazı uzman araçlar sektör düzeyinde tamamlanmış değil. Özellik haritasındaki her panelin aynı olgunlukta olduğu varsayılmamalı. |
| **Ses ve arayüz** | miniaudio tabanlı karıştırıcı, klipler, 3B ses, HRTF, DSP/oklüzyon; HUD/UI çizimi, SDF yazı, metin şekillendirme ve Tulpar köprüsü | **Var.** Araç zinciri ve motor içi UI, tam bir görsel UI tasarımcısı/arayüz editörüyle aynı şey değildir. |
| **Araçlar, testler ve dağıtım** | CMake derleme; shader/sahne/bağlama denetimleri; `engine_tests`; Android çalıştırma betikleri; paketleme ve editör güncelleyicisi; Linux/macOS/Windows CI | **Var, ama kanıt türleri farklı.** Üretilmiş özellik haritasında 925 `ENGINE_TEST` kaydı ve 458 köprü fonksiyonu bulunuyor. Test kaydı sayısı, gerçek telefonda performans veya yayın sertifikası değildir. |

## Neleri yapamıyor veya henüz güvenle vaat edemiyor?

### 1. Hedef Android cihazlarında sürdürülebilir performans — en büyük açık

- Cihaz matrisi düşük, orta ve yüksek Android sınıfları tanımlıyor; üç sınıfı temsil eden fiziksel cihazlar henüz temin edilmiş/doğrulanmış değil.
- Huawei P20 Pro/Mali-G72 yararlı bir eski Mali vekili ve erken ölçüm cihazıdır; belgede açıkça hedef düşük/orta/yüksek sınıfları temsil etmediği yazıyor.
- 10–15 dakika, 3–5 koşu, medyan ve p99 ile termal ölçüm; 60 FPS orta sınıf / 30 FPS düşük sınıf kapıları henüz üç hedef cihazda kapatılmış değil.
- Bazı GPU özelliklerinin cihaz yokluğu veya sürücü farkı nedeniyle kapalı kalması beklenebilir. Bu yolların masaüstünde çalışması, mobil GPU'da daha hızlı ya da daha verimli olduğunu kanıtlamaz.
- Gerçek Adreno ve hedef düşük segment cihazı olmadan tile davranışı, sürücü uyumu, bellek basıncı ve sürdürülebilir kare süresi hakkında kesin ürün vaadi verilemez.

**Sonuç:** Bugünkü performans ölçümleri faydalıdır, ancak hedef kapsaması ve uzun süreli termal doğrulama yerine geçmez.

### 2. Android host ve yayın zincirinin tek, kanıtlanmış ürün yolu hâline gelmesi

- Mevcut uygulama NativeActivity yolunu kullanır. Kotlin/SurfaceView host taslağı ve Play servislerinin Kotlin tarafı aynı ölçüde entegre/derlenmiş kabul edilemez; `android/host/README.md` bu host'u derlenmemiş taslak olarak kaydeder.
- Android'e özgü yaşam döngüsü, yüzey kaybı/yeniden oluşturma, düşük bellek ve yeniden başlatma için test betikleri mevcut; bunların hedef cihaz ve gerçek APK dağıtım profili üzerinde sürekli çalıştırılması gerekir.
- Android paketleme/kurulum araçları bulunur; mağaza imzalama, sürüm yapılandırması, mağaza varlık teslimi, gizlilik/izin metinleri, satın alma ve sürüm sonrası izleme gibi işletme adımları her oyun için tamamlanmış bir ürün süreci değildir.
- iOS/Metal backend'i başlamamıştır. Bugünkü hedef Android olduğundan bu birinci sürüm engeli değil; iOS hedeflenirse ayrı bir RHI ve platform projesidir.

### 3. Editör ve içerik üretimindeki “son kilometre”

- Sahne oluşturma, kaydetme/derleme ve oyunu çalıştırma temeli var; motorun daha fazla özelliği bulunması editörde her özelliğin uçtan uca düzenlenebildiği anlamına gelmez.
- Görsel materyal grafiği, VFX grafiği, kapsamlı animasyon zaman çizelgesi, gelişmiş arazi boyama ve tam proje ayarları gibi araçlar tam bir 3B editör eşdeğerinde değildir.
- Her bileşen için **inspector → `.sahne` → `.sahneb` → runtime** zincirinin test edilmesi gerekir. Eski editör durum belgelerinde serileştirme ve panel boşlukları kaydedilmiştir; bu maddeler güncel kod/testle tek tek doğrulanmadan ne “kesin açık” ne de “kapatıldı” sayılmalıdır.
- Hedef oyunun gerçek karakterleri, animasyonları, sesleri ve görsel içerikleri sanat/içerik üretimine bağlıdır. Örnek sahne çalıştırmak, gerçek oyun içeriğinin üretim hattını doğrulamaz.

### 4. İçerik paketleme, yükleme ve cihaz belleği

- Sahne blob'u, KTX2/ASTC, varlık önbelleği ve `.tpak`/delta altyapısı mevcut.
- Ürün kapsamındaki gerçek oyun varlıklarıyla paket boyutu, açılış süresi, tepe bellek ve sahne değişimi ölçülmeli; yalnız test varlıklarıyla sonuçlandırılamaz.
- Faz 6 kaydında diskten akış sağlayıcısı, lightmap bake hattı ve bazı sanal doku iyileştirmeleri açık kalemdir. Sanal doku prototipinin özellikle Mali-G72'de ölçülen örnekleme maliyeti vardır; açılması otomatik performans kazancı değildir.
- KTX2 uygulamasının destek sınırları vardır (ör. genel amaçlı her supercompression/asset düzeni); hedef içerik araçları bu sınırlara uygun seçilmelidir.

### 5. Görsel kalite / render özelliklerinin ürün düzeyinde kapanması

- PBR, CSM, bloom, skinning, kümelenmiş ışıklandırma ve GPU culling gibi temel yapı taşları vardır.
- TAA/dinamik çözünürlük gibi temporal altyapı bulunması, üretim kalitesinde tüm cihazlarda çalışan yükseltici/anti-aliasing çözümü olduğu anlamına gelmez.
- Skybox/IBL, bazı ileri post-process özellikleri, gelişmiş materyal/VFX iş akışları ve içerik bake araçları ya eksik ya da hedef oyun için gerekli olmayacak şekilde ertelenmiştir.
- Sürekli cluster LOD gibi bazı kodların test edilmesi, ana render yoluna bağlandığını veya oyunda etkin olduğunu tek başına kanıtlamaz. Her özellik için “kaynak var / test var / runtime çağırıyor / cihazda ölçüldü” adımları ayrı izlenmelidir.

### 6. Genel amaçlılık ve dış platformlar

- Renderer yalnız Vulkan'dır; Metal, Direct3D ve WebGPU üretim backend'leri yoktur.
- Linux/macOS/Windows CI geliştirme ve mimari kapı sağlar; hedef Android cihaz testinin yerine geçmez.
- Genel çevrimiçi servis, sunucu işletimi, bulut kayıt, analitik ve canlı operasyon eksiksiz motor özelliği olarak verilmiş değildir. Bu hedef oyunun kapsamı ve seçilecek servislerle ayrıca kararlaştırılmalıdır.

## Hedef oyuna göre önceliklendirilmiş kapanış listesi

### P0 — Üretim iddiasından önce

1. **Üç fiziksel Android cihazı belirle/temin et:** düşük sınıf, referans orta sınıf (Adreno dâhil) ve yüksek sınıf; model, SoC, Android sürümü ve GPU sürücüsünü sabitle.
2. **Gerçek oyun dikey dilimini cihazlarda çalıştır:** soğuk açılış, sahne yükleme, 10–15 dakikalık oturum, p50/p99 kare süresi, termal durum, bellek tepesi ve uygulama kapanması/geri dönüş ölçümlerini kaydet.
3. **30/60 FPS kalite profillerini kanıtla:** çözünürlük, gölge, parçacık, ışık ve LOD ayarları cihaz sınıfına göre seçilsin; hedef eşikler aşıldığında kapı kırmızı olsun.
4. **Android yaşam döngüsü ve paket yolunu kapat:** yüzey kaybı/geri dönüş, arka plana alma, düşük bellek ve uygulamanın yeniden açılmasını en az desteklenen cihazlarda uçtan uca sınamadan mağaza adayı ilan etme.
5. **Sahne/veri bütünlüğü kapısı:** her sahne bileşeni için metin yaz/oku, blob'a aktar ve runtime'da tüket ölçümlerini otomatikleştir; kayıt sırasında sessiz veri kaybı kalmamalı.

### P1 — Oyunun üretilebilir ve sürdürülebilir olması için

1. Gerçek oyunun karakter, animasyon, materyal, ses ve bölüm varlıklarını içe aktarma/optimizasyon/paketleme hattından geçir; boyut ve bellek bütçesini ölç.
2. Oyun ekibinin her gün ihtiyaç duyacağı editör iş akışlarını tamamla: varlık atama, bileşen alanlarını düzenleme, test etme ve sahneyi güvenle kaydetme. Kullanılamayan araç kabuklarını tamamla veya açıkça “henüz desteklenmiyor” diye göster.
3. Motor seçeneklerini varsayılan kapalı tutarak cihaz bazlı A/B ölç: GPU culling, VRS, VSM, sanal doku geri bildirimi/örneklemesi ve Swappy. Sadece ölçüm kazandırıyorsa profile al.
4. Android yayın profili oluştur: imza/keystore yönetimi, sürüm numarası, sembol/crash eşleme, izinler, paket boyutu, mağaza ön kontrolü ve geri alınabilir yayın adımları.
5. Test/CI raporunda masaüstü testlerini, emülatör testlerini ve fiziksel cihaz performans kapılarını ayrı göster; atlanan cihaz kapısı yeşil başarı olarak sunulmasın.

### P2 — Yalnız ürün gerektirirse

- Malzeme ve VFX node grafikleri, gelişmiş animasyon zaman çizelgesi, daha kapsamlı arazi araçları ve çoklu viewport.
- IBL/skybox, lightmap bake ve daha gelişmiş post-process zinciri.
- iOS/Metal, çapraz platform RHI, çevrimiçi çok oyunculu ve sunucu altyapısı.
- Ray tracing, açık dünya streaming'i, AAA editör özellik-paritesi.

## Bu hedef için gereksiz yere büyütülmemesi gereken kapsam

İlk oyunun tanımına göre ray tracing, açık dünya için sürekli dünya akışı, rollback tabanlı çevrimiçi PvP, iOS ve AAA editör paritesi ilk yayın kapısı değildir. Bunları eklemek, Android hedef cihazlarında sürdürülebilir 30/60 FPS kanıtından daha öncelikli olmamalıdır.

## Belgeler ve sayıların okunması

- `docs/OZELLIK-HARITASI.md` kaynaklardan üretilen ayrıntılı katalogdur; bu incelemede güncel üreticiyle yenilenmiştir. 925 test kaydı ve 458 köprü API sayısı **kapsam göstergesidir**, çalıştırılmış test sonucu değildir.
- `docs/DURUM.md`, `docs/BOSLUK-TARAMASI.md`, `docs/EDITOR-DURUM.md` farklı tarihlerde yazılmış ve bazı bölümleri güncel koddan eskidir. Bir maddede durum kararı vermeden önce kaynak ve ilgili test kapısı kontrol edilmelidir.
- `docs/CIHAZ-MATRISI.md` hedef oyunu, cihaz sınıflarını ve mobil performans ölçüm disiplinini tanımlar; P0 maddelerinin ana kabul ölçütüdür.
- Bu inceleme sırasında tam test paketi veya Android cihaz koşusu yapılmadı. Dolayısıyla rapor yetenek envanteri ve yapılacaklar analizidir; “şu an tüm testler geçiyor” veya “hedef telefonda 60 FPS garanti” iddiası değildir.

## Kaynaklar

- [Özellik Haritası](./OZELLIK-HARITASI.md)
- [Durum Özeti](./DURUM.md)
- [Hedef Cihaz Matrisi](./CIHAZ-MATRISI.md)
- [Mimari ve Teknoloji Planı](./PLAN.md)
- [Editör Durum ve Boşlukları](./EDITOR-DURUM.md)
- [İçerik Boru Hattı — Faz 6](./FAZ6.md)
- [Tulpar Köprüsü](./KOPRU.md)
