# Tulpar Engine Köprüsü — motor C++, oyun Tulpar (2026-09-15)

> **Depo notu.** Bu belge motor deposuna taşındı; ağaç yolları artık `engine/` öneksiz
> (`core/…`, `rhi/…`, `tools/…`). Metinde geçen `src/`, `lib/*.tpr`, `runtime/`, `examples/`,
> `android/host/`, `build.sh`, `./tulpar` ve `docs/mindmap/` **derleyici deposundadır**
> ([hamer1818/TulparLang](https://github.com/hamer1818/TulparLang)) — olduğu gibi bırakıldı.

> Karar (kullanıcı, 2026-09-15): **motor C++ kalır, oyun betikleri Tulpar'da yazılır.** Bu belge o
> köprünün sözleşmesi, katmanları ve hata ayıklama yüzeyidir. Fizibilite tartışması: PLAN.md §11.

## 1. Neden köprü, neden bugün

PLAN §11 zaten "L5 gameplay Tulpar'dadır, aynı ikiliye linklenir, script sınırı yoktur" diyordu; eksik olan
onu taşıyan arayüzdü. Tulpar bugün işaretçi, atomik ve callback FFI vermiyor (kutusuz **tekil** struct,
`enum`, çoklu dönüş ve **kutusuz struct dizisi** (`Dusman[]`) 2026-09-21'den beri var — TulparLang
`plans/08_oyun_dili_p0.md`; struct GEÇİŞLİ ABI hâlâ yok, yani köprü imzaları düz skaler kalıyor) —
bu yüzden
köprü **düz skalerlerle** konuşur: `int`, `double`, `const char*`. Struct yok, callback yok, sahiplik yok.
Motor tarafı bütün durumu kendi tutar; Tulpar tarafı **tamsayı tutamaçlarla** (varlık id'si) konuşur.

Ölçülen sonuç: Unity P/Invoke 20–100 ns, GDScript Variant 100–500 ns, burada **doğrudan çağrı** — Tulpar'ın
AOT kodu `teng_*` sembolünü bildirilen C tipleriyle **doğrudan** çağırır (yerel eklenti, §2.1; 2026-10-02'ye
kadar arada üretilmiş bir `aot_eng_*_ptr` VMValue sarmalayıcısı vardı). Hepsi aynı ikilide.

## 2. Katmanlar (aşağıdan yukarı)

| katman | dosya | ne yapar |
|---|---|---|
| motor | bu depo (L0–L6) | Vulkan, Jolt, renderer, içerik — değişmedi |
| C ABI | `bridge/engine_api.h` | `teng_*`: düz skaler fonksiyonlar, tek global bağlam |
| çekirdek | `bridge/engine_api.cpp` | durum, varlık tablosu, kare döngüsü, **log** |
| host | `bridge/desktop_host.cpp`, `android_host.cpp` | pencere/yüzey/girdi; `BridgeHost` sözleşmesi |
| bildirim | `tulpar/generated/tulpar-ext.json` (**üretilmiş**) | 242 fonksiyonun adı, C sembolü, tipleri, belgesi; modül; link kitaplıkları — TulparLang'in yerel eklenti noktası bunu okur (§2.1) |
| yapıştırıcı | `bridge/tulpar_kopru.cpp` | yalnız `eng_init` → `teng_tulpar_init`: betik VM'ini TulparLang runtime'ının düz C yüzüyle kurar, sonra `teng_init` |
| ABI kilidi | `bridge/tulpar_abi.cpp` + `bridge/tulpar_ext_abi.inc` (**üretilmiş**) | bildirimdeki her imza `teng_*`'e tipli işaretçiyle atanır: kayma = derleme hatası |
| sarmalayıcı | `tulpar/engine.tpr` (eklenti paketinin modülü, 1040 satır) | `motor_ac`, `kutu`, `tus`, `yazi`, `dugme`, `kayit_*`, `betik_ata` … TR adlar, çoğunun EN ikizi (`engine_open`, `box`, `key`, `button`, `script_attach`); `Vec3`, oyun yardımcıları (`yol_yonu`, `goruyor_mu`) ve arayüz yerleşimi (`ui_pencere`, `ui_dugme`, `ui_test_tikla_ad`) |
| oyun | `examples/engine_ilk_oyun.tpr` (94), `engine_arena.tpr` (209), `engine_aksiyon.tpr` (758 + bölüm işaretleri 97), `engine_dalga.tpr` (76 + davranışlar 57) | saf Tulpar |

**Tek kaynak:** `tools/gen_engine_bindings.py` içindeki `SPEC` tablosu. Bir komut iki dosya üretir:
eklenti bildirimi (`tulpar/generated/tulpar-ext.json`) ve ABI kilidi (`bridge/tulpar_ext_abi.inc`).
Typeinfer imzaları, LSP girdileri, link bayrakları bildirimden gelir — derleyici tarafında elle tutulan
nokta yok. Yeni fonksiyon = `SPEC`'e bir satır + `engine_api.h/.cpp`'de uygulama +
`python3 tools/gen_engine_bindings.py`. Unutulursa CMake'in `engine_bindings_check` kapısı derlemeyi durdurur.

## 2.1 Yerel eklenti olarak bağlanma (TulparLang K303, 2026-10-02)

TulparLang 2026-09-20'de motoru derleyiciden çıkardı (kullanıcı kararı: "dilde yalnız dilin kendi
özellikleri"). O günden 2026-10-02'ye kadar motor oyunları, köprüyü derleyicinin 13 dosyasına **ters
yama** ile geri takan ayrı bir derleyiciyle (`tools/motor_derleyici.sh`) çalıştı; ters yama iki günde iki
kez kırıldı (`aot_pipeline.cpp` 2026-10-01, `CMakeLists.txt` 2026-10-02). Kalıcı çözüm derleyicide **genel**
bir eklenti noktası oldu — derleyicide motora özgü tek ad yok; motor herhangi bir dış kitaplık gibi bir
paket sunuyor:

```
yapi/tulpar-ext/                    (CMake hedefi engine_tulpar_ext, her derlemede)
  tulpar-ext.json                   bildirim (SPEC'ten üretilir)
  engine.tpr                        `import "engine"`in modülü
  lib/libengine_tulpar.a ...        masaüstü arşivleri (link.linux / link.macos / link.windows)
  assets/fonts/DejaVuSans.ttf       HUD fontu (+ lisansı); köprü TULPAR_EXT_PATH girdilerinde arar
  android/<abi>/libtulpar_engine_android.a ...   tools/build_bridge_android.sh (link.android)
```

Dağıtım paketi (`tools/package.sh`) aynı dizini `<paket>/tulpar-ext/` olarak taşır — editör F5'te
onu `<editör dizini>/tulpar-ext`'te arar. Ne konacağı bildirimden türetilir (`modules` +
`link.<platform>.libs`; `android/` masaüstü paketine girmez — aşağıdaki **Android kiti**). Paket kapısı, `tulpar` bulunduğunda,
paketlenmiş eklentiyle `engine_ilk_oyun`'u depo dışındaki geçici bir dizinde penceresiz 60 kare
koşturur ve HUD fontunun **paketten** yüklendiğini ölçer (Tuzaklar 8cp); bir arşivi silinmiş
kopyayla aynı oyunun link hatasında arşivi adıyla düşmesi pozitif kontroldür. CI'da **ve sürümde**
(`ci.yml` + `release.yml`, **üç platform**) `TULPAR_PAKET_KOSU=zorunlu`: `tulpar` yoksa atlamaz,
kırmızı olur. Windows'ta da (2026-10-05; CI #82, sürüm #86) SwiftShader ICD'si kurulu: paketten
60 kare, hata 0, font paketten — Linux/macOS ile aynı kurallar. `TULPAR_PAKET_KOSU=gpusuz` kipi
ICD'siz makineler için duruyor (CI'da artık kullanılmıyor): `tulpar` yine zorunlu; oyun motoru
kuramazsa ölçülen paketten derleme + link + başlatma ve paketten GPU'suz köprü suite'idir
(`engine_gpusuz.test.tpr`), kare döngüsü ile paket fontu `ATLANDI` basılır; motor kurulursa tam
kurallar geçerli. Yayınlanmış `tulpar` her iki iş akışında `tools/tulpar_indir.sh` ile iner
(`SHA256SUMS.txt` doğrulaması + denetimin kendi pozitif kontrolü: tek baytı bozulmuş kopya reddedilmeli).
Bu adım gelene kadar (2026-10-05) `release.yml`'de `tulpar` yoktu ve koşu kapısı her sürümde
`ATLANDI` kalıyordu.

```json
{"tulpar_ext": 1, "name": "engine", "modules": {"engine": "engine.tpr"},
 "link": {"linux": {"lib_dirs": ["lib"], "libs": ["engine_tulpar", "engine_bridge", "..."], "group": true, "flags": ["-lpthread"]}, "...": {}},
 "functions": [
   {"name": "eng_init", "symbol": "teng_tulpar_init", "params": ["title: str", "w: i32", "h: i32"], "returns": "bool", "doc": "..."},
   {"name": "eng_camera", "symbol": "teng_camera", "params": ["ex: f64", "ey: f64", "..."], "doc": "..."}]}
```

Kullanım: `tulpar --ext yapi/tulpar-ext oyun.tpr`, ya da `TULPAR_EXT_PATH`, ya da `tulpar.toml`
`[ext] paths` (`tulpar/tulpar.toml` bunu yapar: `cd tulpar && tulpar examples/x.tpr`). Editör paketi
`<editör dizini>/tulpar-ext`'ten alır ve `PATH`'teki `tulpar`ı önce `--ext <paket> version` ile sınar.

**Tip eşlemesi (SPEC → bildirim → C):** `num` → `f64` → `double`; `int` → `i32` → `int`; `color` → `i64`
→ `int64_t`; `str` → `str` → `const char *`; `flag` → `bool` → `int`. Dönüşte `bool` = C `int`, `int` =
`int`, `float` = `double`, `str` = `const char *` (derleyici **hemen** kopyalar — `teng_last_error` gibi
statik tamponlar bir sonraki çağrıda değişir). Typeinfer artık `num` parametresine dizgi geçmeyi yakalıyor
(eski tablo `TYPE_UNKNOWN`'du); bu depodaki oyunlar bundan yeni uyarı almadı.

**Derleyici C tarafını göremez.** Statik arşivde tip yok: bildirim `i32` derken C `double` alıyorsa hata
yok, çöp var. Bu yüzden `bridge/tulpar_abi.cpp` her imzayı `teng_*`'in gerçek bildirimine tipli bir
işlev işaretçisi olarak atar (kayma = **derleme hatası**; CMake yapılandırması kasıtlı bir kaymayla
`TULPAR_ABI_KILIDI_BOZ` derlemeyi dener ve düşmesini bekler — pozitif kontrol) ve tablo `engine_tests`'e
bağlanır (`bridge_tulpar_abi_lock_links_every_manifest_symbol`: bildirimdeki her sembol arşivde tanımlı,
yoksa link hatası).

**Motor → Tulpar** (betik kancaları, §7.9) da Tulpar tipi görmeden: yapıştırıcı `TengScriptVm`'i
TulparLang runtime'ının düz C yüzüyle kurar — `tulpar_ext_func_lookup(ad, &arite)` (= `resolve`) ve
`tulpar_ext_call_f64(fn, arite, args, argc)` (= `invoke`) tabloya **arada katman olmadan** konur (imzalar
birebir). Eski üretilmiş bağlama `VMValue`/`ObjString` yerleşimine derleme anında bağlıydı: TulparLang
2026-10-02'de `ObjString` karakterlerini nesnenin içine aldığında eski arşiv onları işaretçi sanardı.
Android köprü arşivi bu yüzden artık TulparLang kaynak ağacı (`TULPAR_ROOT`) istemiyor.

**Ölçüldü (2026-10-02, Ryzen 7 9800X3D + RTX 5080, Linux, LLVM 22; aynı oturumda sırayla).**
Tulpar → motor, `tulpar/examples/engine_cagri_olcumu.tpr`, 20M çağrı, motor kurulmadan (gövdeler bir-iki
yükleme), eski = ters yamalı derleyicinin `aot_eng_*_ptr` sarmalayıcısı:

| çağrı | eski | eklenti |
|---|---|---|
| `eng_frame()` → int | 2.32 ns | 0.77–0.97 ns |
| `eng_camera_x()` → float (sonuç karşılaştırmada) | 1.53 ns | 0.77 ns |
| `eng_camera(6 float)` tipli | 3.5–3.8 ns | 1.35 ns |
| `kamera(...)` (engine.tpr'nin tipsiz sarmalayıcısı, kutulu argüman) | 3.5–3.7 ns | 1.34 ns |
| `eng_key_down("W")` (dizgi argüman) | 2.9–3.1 ns | 1.92 ns |
| `f = f + eng_camera_x()` (float birikimci) | 2.30 ns | **4.02 ns** |

Son satır köprü değil, gerçek bir C çağrısının bedeli: `f` çağrıyı aşan bir xmm değeri, SysV'de xmm
yazmaçları çağrıda korunmaz; LLVM her turda yığına yazıp geri okuyor ve `addsd`'ye zincirliyor (IR'da
çağrı ve fadd dışında bir şey yok). Eski yolda dönüş `{i64,i64}` tamsayı yazmaçlarındaydı.
Motor → Tulpar kanca dağıtımı (`tools/kanca_olcumu.py`, 200 boş kanca, 2000 kare): eklenti 5.5–6.0 ns,
eski 5.6–6.2 ns; kalıcı büyüme ikisinde de kontrolle aynı. İlk yazımda (yapıştırıcıda sarmalayıcı +
runtime'da dışarı alınmış 33 kollu dağıtım) 6.4–7.7 ns ölçüldü, bu yüzden düzeltildi (TulparLang
`tulpar_ext_call_f64` 0..4 arite satır içi).

**`tools/motor_derleyici.sh` kaldırıldı** (ve `tools/motor_kopru/*.patch`, dört VMValue/tablo dosyası,
`--tulpar` kipi, `TULPAR_ROOT`). "Eski derleyicilerle uyum için bir süre kalsın" seçeneği tartıldı:
betik her koşuda TulparLang'in **HEAD**'ini derliyordu, yani eski bir derleyiciye hizmet etmiyordu; K303
ters yamanın hedeflediği dosyaların hepsine (`aot_pipeline.cpp`, `llvm_backend.cpp`, `typeinfer.cpp`,
`lsp/builtins.cpp`, `CMakeLists.txt`) dokunduğu için ilk kullanımda zaten tutmayacaktı — kalsaydı bilinen
kırık bir araç kalırdı. Dört dil sondası `tools/tulpar_dogrula.sh`'e taşındı.

**Doğrulama:** `tools/tulpar_dogrula.sh [--tam]` — kurulu (ya da `--tulpar`) derleyici + paket:
3 karelik duman, pozitif kontroller (eklentisiz `import "engine"` düşer ve `--ext` ipucunu verir;
bildirimde bozuk sembol link hatasında **adıyla**; bozuk imza tipi typecheck'te; bu platformun
`link.<platform>` satırından `engine_core` çıkınca link motor sembolünün **adıyla** düşer), GPU'suz köprü
suite'i (`tulpar/tests/engine_gpusuz.test.tpr`, aşağıda), 4 dil sondası; son satır özet
(`tulpar dogrulama: N gecti, M dustu, K atlandi`); `--tam` ile dalga/aksiyon kapı satırları **bayt bayt**, köprü testi, 6 örnek. CI'ın Linux ayağı bunu
**yayınlanmış** `tulpar` (`releases/latest`) ile koşturur. Lavapipe notu (ölçüldü 2026-10-02, CI
ubuntu-24.04, mesa 25.2.8 llvmpipe, LLVM 20, 4 çekirdek): aksiyonun RSS'i sürücünün tek
bir basamağını da görür — `/proc/<pid>/smaps` `[heap]` +27–31 MB, sonra düz. 2026-10-05'te 16 paralel
koşumla (her 200 karede RSS) ölçüldü: basamak her koşumda bir kez, **zamanı rastgele** (k1200…k6000);
uç farkına bakan kapı basamak pencereye düşünce kırmızıydı (28 CI koşumunda 3 kez). Kapı artık 200
karelik aralık artışlarının **alt çeyreğiyle** ölçer: 14 normal koşumda 0, enjekte 2 KB/kare sızıntıda
(`TULPAR_AKSIYON_SIZINTI_B=2048`, `tulpar_dogrula.sh`'in her koşumdaki pozitif kontrolü) llvmpipe 1140,
RTX 5080 1240 → kırmızı (sınır 600). Eski ikinci (4600 karelik) llvmpipe koşumu kalktı. Ayrıntı:
Tuzaklar 8cs. Aynı ikili yerelde mesa 26.2.4 lavapipe'ta k400'den sonra tamamen düz. Android: `link.android` + `-Wl,--no-undefined` ile iki ABI'lik
`libtulpargame.so` linklenmesi ölçüldü (2026-10-02, NDK 27; cihazda koşturulmadı).

**Windows (`link.windows`, 2026-10-02).** Bölüm masaüstüyle aynı 13 arşiv + grup (TulparLang'in Windows
linki de GNU ld: sürücü MSYS2 UCRT64 `clang++`, `-static`, motor arşivleri UCRT64 GCC ile derlenmiş (2026-11-22'ye kadar ikisi de MINGW64) —
ikisi de libstdc++ + ld.bfd, uyumlu) + `-lpsapi -lpthread` (CMake'in `engine_platform`'a yazdıklarının
aynısı). Başka sistem kitaplığı yok, çünkü motor Windows'ta ne link ediyorsa çalışma zamanında
`LoadLibrary` ile açıyor (Vulkan, GLFW; miniaudio WASAPI/ole32'yi kendisi yüklüyor): CI artefaktındaki
`engine_demo.exe`'nin ithalat tablosunda KERNEL32 + msvcrt + MinGW çalışma zamanı DLL'lerinden başka bir
şey yok. `-lpsapi -lpthread` ölçülünce **gerekmediği** görüldü (CI 2026-10-02, pozitif kontrol koşumu
37026937971: ikisi ve `engine_rhi` birlikte çıkarıldı, tanımsız sembollerin hepsi `tulpar::engine::rhi::*` —
`GetProcessMemoryInfo` yeni MinGW başlıklarında kernel32'deki `K32GetProcessMemoryInfo`'ya, winpthread
sürücünün `-static` libstdc++ zincirine çözülüyor); CMake ile aynı kalsın ve `PSAPI_VERSION=1` başlıklarında
da linklensin diye bildirimde duruyorlar. Aynı koşum pozitif kontroldür: `link.windows`'tan bir arşiv
eksikken Windows adımı tanımsız motor sembollerinin **adlarıyla** kırmızıya döndü.

CI'ın Windows ayağı **yayınlanmış** `tulpar-windows-x64.zip` + `libtulpar_runtime-windows-x64.a`'yı
(`tools/tulpar_indir.sh`, `SHA256SUMS.txt` ile doğrulanır) bu işin paketiyle koşturur:
`tulpar_dogrula.sh --tam`, **bayraksız** (Linux/macOS ile aynı). 2026-10-05'ten beri runner'da
yazılım ICD'si var: Chrome'un **SwiftShader**'ı, kayıt defterinden tanıtılır
(`tools/windows_vulkan_icd.sh`; yönetici süreç `VK_DRIVER_FILES`'ı yok sayar). MSYS2 mesa
lavapipe denendi ve elendi (bellek bırakırken yığını bozuyor, Tuzaklar 8cr).

Ölçüldü (CI windows-latest, SwiftShader / Chrome 154, TulparLang v3.39.0, 2026-10-05):

| | Windows CI'da |
|---|---|
| `engine_tests` | `615 passed, 0 failed, 9 atlandi (615/615 kosuldu)`, **100–108 s**; atlananlar: ses cihazı yok, SCHED_FIFO, `/tmp yazilamadi` (3), yazılım rasterlayıcı 1,5 ms bütçesi, PSO önbelleği yalnız başlık (SwiftShader), PBR örnekleme maliyeti (CPU, 5 s gönderim), ICD gizleme (yönetici süreç) |
| `engine_dalga` 2400 kare `[kapi]` | Linux lavapipe ile **bayt bayt aynı** |
| `engine_aksiyon` 3200 kare `[kapi]` + `TAMAM` | **bayt bayt aynı**. İlk koşumda `dongu_hatasi=2` idi: örnek kayıt dosyasını `/tmp`'ye yazamıyordu (yerel Windows ikilisi), `TEMP`/`TMP`'ye geçti |
| `engine_bridge.test.tpr` | **27/27** (ilk koşumda 26/27, aynı `/tmp` sebebi) |
| 6 örnek × 60 kare, duman, pozitif kontroller, 4 dil sondası, GPU'suz suite | **koştu** — `tulpar dogrulama: 21 gecti, 0 dustu, 0 atlandi` |
| adım süresi | ~26 dk (CPU rasterlayıcı; aksiyon + dalga binlerce kare) |
| paket koşu kapısı (`TULPAR_PAKET_KOSU=zorunlu`) | font paketten yüklendiği hâlde `D:/a/...` ile `/d/a/...` yazım farkından "gelmedi" diyordu; karşılaştırma `cygpath -u` ile |

Önce (2026-10-02, ICD yokken) ölçülen ile atlanan ayrı sayılıyordu:
`tulpar dogrulama: 19 gecti, 0 dustu, 9 atlandi`, kare döngüsü hiç koşmuyordu. GPU'suz suite GPU'lu
makinede `TULPAR_ENGINE_NO_VULKAN=1` ile koşar ve kurulum başarılı olursa kırmızıdır (pozitif
kontrol: o değişken olmadan yerelde RTX 5080'de `Fail: 1`). ICD'siz makineler için `--gpusuz-izinli`
bayrağı ve paket kapısının `gpusuz` kipi duruyor; CI'da ikisi de artık kullanılmıyor (`release.yml`'in
Windows işi 2026-10-05'ten, #86, beri `ci.yml` ile aynı `tools/windows_kapilar.sh` betiğiyle tam kipte).


### Android kiti: kurulu motorla APK (A7, 2026-12-12)

`link.android` arşivleri (`android/<abi>/libtulpar_engine_android.a` + 12 `libengine_*.a`, ~100 MB/ABI) masaüstü
paketine girmiyor; 2026-12-12'ye kadar yalnız kaynak ağacında `tools/build_bridge_android.sh` üretiyordu ve **kurulu
editör APK üretemiyordu** (Windows PC, editör v0.36.34 + TulparLang v3.48.11: Warlords of Era emülatör APK'sı
derlenemedi). TulparLang'in `tulpar-android-kit.tar.gz` + `tulpar update --android` (#495) düzeninin motor ikizi:

| adım | nerede | ne |
|---|---|---|
| derle | `release.yml` `android_kit` işi | iki ABI, **sabit NDK 27.0.12077973** (`sdkmanager`, `source.properties` beyanı doğrulanır), `TULPAR_SURUM` arşive gömülür |
| paketle | `tools/android_kiti_paketle.sh` | `tulpar-engine-android-kit.tar.gz` = `android/SURUM` (`Tulpar Engine <etiket>`) + `android/<abi>/lib<ad>.a`; arşiv listesi `tulpar-ext.json` `link.android.libs`'ten; eksik/boş/ar olmayan arşiv = hata (pozitif kontrol: tek arşivi eksik girdi kit **üretmez**) |
| ölç | `tools/android_kiti_link_kapisi.sh` | **yayınlanacak kit baytları** kurulu bir `tulpar-ext` gibi açılır, yayınlanmış `tulpar` + TulparLang kitiyle `engine_ilk_oyun` iki ABI'de linklenir (`libtulpargame.so`); pozitif kontrol: kit çıkarılınca aynı derleme `-ltulpar_engine_android` aranarak **düşer** |
| yayınla | `toplama` → `yayin` | kit SHA256SUMS'a girer; `toplama` `needs: [linux, macos, windows, android_kit]` — masaüstü testleri kırmızıysa kit de yayınlanmaz |
| kur | `engine_editor --guncelleme android` | çalışan sürümün kiti `<kurulum>/tulpar-ext/android/`'a; özet doğrulanır, açılır, `SURUM` = çalışan sürüm ve 26 arşivin tamamı (ar başlığıyla) denetlenir — **eksik dosya ya da başka sürüm = ret, eski kit yerinde** |
| yenile | editör içi güncelleme (`--guncelleme kur` + pencere) | kit kuruluysa yeni sürümün kiti de iner ve doğrulanır; **kit inmeden hiçbir dosya değişmez**, kit taşıması `DOSYALAR.txt`'den önce, düşerse paket de geri alınır (motor yeni, kit eski kalmaz) |

NDK iki tane, bilerek: kit **eski** sabit NDK'yla derlenir (eski NDK'nın arşivi yeni NDK'nın libc++'ıyla linklenir:
27.0 kit + NDK 30 link ölçüldü), link kapısı TulparLang runtime'ının derlendiği koşucu NDK'sıyla koşar. TulparLang
v3.48 runtime'ı NDK 30'un libc++'ını istiyor (`std::__ndk1::__hash_memory`): NDK 27 / 28 ile link **düşer**
(2026-12-12, yerel, TulparLang v3.48.1) — kullanıcının NDK'sı en az TulparLang'inki kadar yeni olmalı, motor kiti
bir alt sınır getirmez. Ölçüldü (2026-12-12, Ryzen 9800X3D yerel): iki ABI derlemesi 79 s (16 çekirdek, soğuk),
kit 46 016 913 B (26 arşiv), kurulum (`--guncelleme android`, file://) 2,6 s, link kapısı 4,9 s. Kapılar
`engine_tests updater_android_kit_*` (docs/GUNCELLEME.md "Android kiti"). AppImage kipinde kit kurulmaz (paket
salt okunur; Linux'ta kaynaktan `tools/build_bridge_android.sh`). Windows'ta paketleme yolu (`package_apk.sh`:
bash + NDK) ayrı bir iş (YAPILACAKLAR A8).

## 3. Sözleşme

- **Yaşam döngüsü:** `eng_init` → `[eng_frame_begin … eng_frame_end]*` → `eng_shutdown`.
  `eng_frame_begin` false dönerse pencere yok (arka plan); **yine de** `eng_frame_end` çağrılır (sim sürer).
  **Aynı süreçte yeniden açma** (2026-10-05, Tuzaklar 8ct): `eng_shutdown` arenayı, iş sistemini, Vulkan
  nesnelerini bırakır ve köprü durumunu sıfırlar; ardından gelen `eng_init` sıfırdan kurar (yükleyici açık
  kalır). Kurulum öncesi ayarlar (`eng_bloom`, `eng_set_headless`, `eng_gravity`, kamera, tema) yeni oturuma
  **taşınmaz** — her kurulumdan önce yeniden verilir; önceki oturumun id'leri yeni oturumda **ölüdür**.
  Editörün F5'i bu yolu kullanmaz: oyun her seferinde ayrı süreçte başlar (§5.1). Log satırlarının kare
  öneki (`k<kare>`) kapanışta sıfırlanır; **hata/uyarı sayaçları (`eng_error_count` / `eng_warning_count`)
  süreç boyunca birikir** — kapanıştan sonra da okunur (2026-10-06).
  Android'de süreç canlıyken etkinlik yeniden yaratılınca (`android_main` → `main()` yeniden) aynı yol
  koşar; emülatörde ölçüldü (Tuzaklar 8ct).
- **Varlık id'si** nesil etiketlidir: `(nesil<<16)|yuva`, 0 geçersiz. Silinmiş id ile çağrı **hata loglar**
  ve sessizce 0 döner — arcade'in öğrettiği kural (ham indeks asla dışarı sızmaz).
- **Renk** paketlenmiş int: `(r<<24)|(g<<16)|(b<<8)|a`. Tulpar'da bit kaydırma **yok**, `renk(r,g,b)`
  çarpmayla paketler (tame `rgb()` ile aynı).
- **Fizik duraklatma:** `fizik_duraklat(true)` / `physics_pause` sim adımını durdurur (gövde, karakter,
  sahne parçacığı donar; çarpışma/tetik olayı gelmez); oyun mantığı, çizim, arayüz, ses sürer. Devam
  edince birikim kaldığı yerden sürer: duraklatılmış koşu duraklamasız koşuyla **bit-tam** aynı yere varır
  (kapı `bridge_physics_pause_freezes_and_resumes_deterministically`). `zaman_olcegi(0.5)` ağır çekim —
  ölçek kare süresine uygulanır, adıma değil, yani belirlenim bozulmaz. `sim_adimi()` atılan adım sayısı.
- **Elle sim adımı** (2026-10-23, N2b, Tuzaklar 8dj): `fizik_adim(n)` / `physics_steps` (`eng_physics_steps`) elle
  kipi açar: sonraki `frame_end` kare süresine ve ölçeğe bakmadan **tam n** sabit adım atar (çağrılar toplanır,
  kare başına tavan 64, aşan kırpılır + HATA). `fizik_adim(-1)` normal kipe döner (birikim 0'dan). Duraklatma
  elle kipte de kuyruğu dondurur. Kilit adımlı ağ oyunu için: iki eşin "k oyun tik'i, sonra k fizik adımı"
  dizisi kare süresinden bağımsız aynı olur (kapı `bridge_physics_manual_steps_exact_count_independent_of_dt`;
  pozitif kontrol: elle kip kapalıyken aynı desen 21 adım).
- **Tek biriktirici** (2026-11-04, F6, Tuzaklar 8dj): `sabit_adim(hz, en_cok)` / `sim_fixed` (`eng_sim_fixed`)
  oyun tik'ini ve fiziği **aynı sayaçtan** sürer (`sim::TickClock`: double, tik biriminde, 1e-6 eşik). Oyun her
  kare `for k < sim_tikleri(): tik()` koşar; `frame_end` **tam o kadar** fizik adımı atar. Sayı karenin ilk
  `sim_tikleri()` çağrısında, **o anki** zaman ölçeğiyle hesaplanır (oyun ölçeği yazıp sonra sorar), karede
  sonraki çağrılar aynı değeri verir. Tavan ölçek 1'de `en_cok` (ölçekle `ceil(ölçek)`'e çıkar, en çok 64);
  aşan tik atılır ve `sim_atilan()`'da sayılır. Her `sabit_adim` çağrısı birikimi sıfırlar (bölüm başı),
  `hz <= 0` kapatır. Elle kip açıkken o kazanır (`sim_tikleri()` 0). Kapı
  `bridge_sim_fixed_game_ticks_equal_physics_steps` (pozitif kontrol: ölçek kare başında okunsaydı toplam
  tutmazdı; tek biriktirici kapalıyken FixedStep kare başına 4 karede saptı) ve `tick_clock_matches_game_formula_and_drops_excess`.
- **Fizik sıfırlama** (2026-10-18, Tuzaklar 8dg): `fizik_sifirla()` / `physics_reset` sahne boşaltıldıktan sonra,
  gövdeli varlık kalmamışken Jolt dünyasını ve sabit adım birikimini sıfırdan kurar. Bundan sonra bir bölüm,
  önceki bölümler oynanmış olsun ya da olmasın aynı gövde kimliklerini, aynı olay sırasını ve aynı sonucu alır.
  Koşul tutmazsa HATA + `false` döner ve hiçbir şey değişmez. Kare dışında çağrılır (kapı
  `physics_reset_world_makes_history_irrelevant`).
- **Yerel takvim günü** (2026-10-18): `yerel_gun()` / `local_day` cihazın saat dilimi ve yaz saatiyle
  1970-01-01'den beri gün sayısını döner (`localtime`). Günlük içerik bunu "bugün" diye okur. UTC günü
  Türkiye'de gece 03:00'te değişirdi. Duvar saati oyuncunun elinde: belirlenimli sim bunu **okumaz**, oyun
  yalnız gözlem/ödül katmanında kullanır. Motor kurulmadan da çalışır (kapılar
  `platform_local_day_follows_timezone`: aynı an UTC+3'te 18 Ekim, UTC'de 17 Ekim; `bridge_local_day_matches_platform`).
- **Metin glifleri** (Geri bildirim #20): HUD fontu ASCII + Latin-1 + Türkçe + **U+2010..U+2026** (– — ‘ ’ “ ” • …).
  Aralık dışı kod noktası en yakın ASCII'ye eşlenir (→ `>`, − `-`, ≈ `~` …; `content/font.hpp`
  `kFontAsciiFallback`), o da yoksa `?` çizilir ve **sayılır**: ilk seferde `UYARI font: U+XXXX fontta yok`,
  kapanışta `kapanis (font)`. Derleme kapısı `tools/glyph_check.py`: `tulpar/**/*.tpr` dizelerindeki her kod
  noktası atlasta/eşlemede olmalı ve paketlenen DejaVuSans her atlas kod noktasını içermeli.
- **Kamera izdüşümü** (Geri bildirim #12): oyun projeksiyonu kopyalamaz, motora sorar. `gorus_acisi(derece)`
  (varsayılan 51.43 = π/3.5), `ekrandan_sec(sx, sy, uzaklik)` dokunulan varlığı bulur (sonra `isin_id()` /
  `isin_sahne()` / `isin_x()`…), `ekran_isini(sx, sy)` + `ekran_isini_baslangic()` / `ekran_isini_yon()`,
  `dunyadan_ekrana(x, y, z)` + `ekran_x()` / `ekran_y()` (can çubuğu). Ekran koordinatı = dokunma/fare
  koordinatı = `genislik()` × `yukseklik()` pikseli, sol üst (0,0); render ölçeği (iç çözünürlük) ve Android
  ön-döndürmesi bunu değiştirmez. Kapı `bridge_camera_fov_screen_ray_pick_world_to_screen` izdüşümü PİKSELDE
  doğrular (kürenin merkezi kırmızı; eski π/3.5 kopyası fov 30'da ıskalar).
  **LOD** (`model` varlıkları ve sahne blob'u) **görüş derinliğiyle** seçilir, öklid uzaklığıyla değil
  (2026-10-08, Tuzaklar 8cy): aynı derinlikteki birlik ekranın ortasında da kenarında da aynı seviyeyi
  alır. Eşikler (varlık 20 / 45 m, sahne 24 / 34 m) ekranın ortasında eskisiyle aynı; `gorus_acisi`
  daraltılınca (yakınlaştırma) model ekranda büyüdüğü için daha ince LOD seçilir.
- **Yatay kamera aynası** (N2c, 2026-10-23): `kamera_ayna(acik)` / `eng_camera_mirror` 3B sahneyi ekranda
  soldan sağa çevirir; HUD ve metin çevrilmez. Ağ 1v1'de katılan oyuncu kendi kalesini solda görsün diye var:
  kamera aynı yerde kalır, sim aynalanmaz. Ayna GÖRÜNÜM matrisine girer (`view' = S(-1,1,1)·view`), Android
  ön-döndürmesi ve jitter clip uzayında kalır. Işık, gölge ve kamera konumu dünya uzayında olduğu için aynalı
  kare, aynasız karenin piksel piksel yatay çevriğidir. Aynalama üçgen sarımını ters çevirir: arka yüz ayıklamalı
  sahne boru hatlarının (statik / iskeletli / dolaylı; derinlik + renk) CW ikizleri ilk açılışta bir kez kurulur
  (6 PSO). Gölge geçişi ışık uzayındadır, aynadan etkilenmez. `ekrandan_sec` / `ekran_isini` / `dunyadan_ekrana`
  aynı aynayı `cam_frame`'den (sağ vektör ters) kullanır: dokunuş ile izdüşüm tutarlıdır. Kapı:
  `bridge_camera_mirror_flips_scene_not_hud_pick_consistent`. Aynalı karenin aynasız karenin çevriğinden farkı
  0.0000. Seçme aynı varlığı buluyor ve x = w − x. Pozitif kontroller:
  - sarımı DÜZ boru hatlarıyla ayna (`TULPAR_ENGINE_AYNA_SARIM_ESKI=1`): fark 0.296, tek yüzlü zemin ayıklanıyor
  - aynasız konumdan seçme ıskalıyor
  - ayna kapanınca 0 bayt fark

  Ölçüm: RTX 5080, 2026-10-23. Hareket vektörü geçişi (temporal; köprü açmıyor) aynalanmaz.
- **Kare içi C++ ayırma** (Geri bildirim #13): AllocGate'in `operator new` sayacı Tulpar oyununa eklenti
  yapıştırıcısıyla gelir (`libengine_tulpar.a` / `libtulpar_engine_android.a` içinde
  `core/memory/alloc_gate_override.cpp`; yapıştırıcı onun işaretine başvurur, yani arşivden her zaman çekilir).
  Kurulumda bir yoklama (`::operator new`) sayacın bağlı olduğunu ölçer. Kapanış raporu dört kova basar:
  `motor` (frame_begin + frame_end gövdesi, YALNIZ çağıran iş parçacığı, kancalar ve GPU bölümü hariç — kararlı
  karede 0 olmalı), `betik kancasi`, `GPU/surucu` (acquire, fence beklemesi, kayıt + gönderim + sunum: sürücü de
  C++ — MoltenVK kare başına ~20, lavapipe ilk çizim durumunda yüzlerce, NVIDIA 0; CI 2026-10-07) ve `tum kare`
  (global sayaç: oyun kodu + kare içi `eng_*` + sürücü iş parçacıkları; sahne/model/ses yüklemesi burada). Oyundan:
  `kare_ici_ayirma()`, `kare_ici_ayirma_toplami()`, `ayirma_sayisi()`, `ayirma_sayaci_acik()`. `engine_aksiyon`
  bunu kapı yapar (`[kapi] ayirma: ...`). Pozitif kontrol: `TULPAR_ENGINE_ALLOC_KONTROL=N` frame_end'e kare başına
  N ayırma koyar.
- **Fizik:** kutu/küre gövdeleri Jolt'ta; `eng_set_pos` sabit ve kinematik gövdeyi **yerinde** taşır (yeniden
  kurmaz, ayırma yok: 68 ns/çağrı, eskiden 259 ns + 3 Jolt ayırması — RTX 5080 masaüstü, 2026-10-07), dinamik
  gövdeyi **yeniden kurar** ve hız sıfırlanır. Kapanış raporu iki yolu sayar (`kapanis (isinlama)`).
- **Kinematik gövde** (Geri bildirim #11): `kinematik_kutu` / `kinematik_kure` — sürülür, dinamikleri iter,
  kuvvet/yerçekimi etkilemez. Her kare `kinematik_tasi(id, x, y, z)` ile hedef ver: bu karenin sim adımlarına
  dağıtılır, hız türetilir (itme doğru); hedef gelmeyen karede durur. Sabit hızlı platform için `hiz_ver`.
  `durtu` kinematikte HATA.
- **Çarpışma grupları** (Geri bildirim #25): `carpisma_grubu(id, grup)` gövdeyi 0..15 gruplarından birine
  alır, `carpisma_cifti(a, b, false)` iki grubun gövdelerini birbirinin **içinden geçirir** (tepki, temas ve
  tetik olayı yok; Jolt `GroupFilter`, saf tablo okuması — belirlenimli, ayırmasız). Grup 0 atanmamış her şey
  (sahne, zemin) ve `(0, 0)` kapatılamaz; tablo başlangıçta hepsi açık, `eng_init` sıfırlar. Grup varlıkta
  tutulur: ışınlanıp yeniden kurulan dinamik gövdeye yeniden yazılır (`bridge_collision_groups_*` bunu ve
  pozitif kontrolü ölçer). Işın testi ve seçme grupları görmez. İlk kullanıcı: oyunda takım mermisi kendi
  birliklerinden geçer (telefonda 1029 mermide 0 dost değmesi; süzgeç kapalıyken 9600 karede 111 — 2026-10-08).
- **Hata ayıklama hızlı sarması** (2026-10-08): masaüstünde `TULPAR_ENGINE_HIZ=<1..8>`, Android'de **yalnız
  hata ayıklanabilir APK'da** `adb shell setprop debug.tulpar.hiz 4` (host ~yarım saniyede bir okur; oturum
  ortasında `1` ile normale dönülür). Zaman ölçeğini kurar: fizik kare başına DAHA ÇOK sabit adım atar (büyük
  adım yok; 4'ün üstünde kare başına `ceil(ölçek)+1` adım tavanı), oyun kendi mantık adımını
  `zaman_olcegi_al()` ile çarpar. `debug.tulpar.env = "AD=değer;AD2=değer2"` aynı kapıyla oyunun ortam
  değişkenlerini verir (örnek: oyunun otopilotu telefonda). Yayın APK'sı ikisini de okumaz (`YOK SAYILDI`
  basar). Kapı: `bridge_debug_speed_env_runs_more_fixed_steps` (x4: 60 karede 240 adım, x8: 10 karede 80;
  pozitif kontrol değişkensiz 60). Ölçüldü P20 Pro: oyunun 345 s'lik savaşı ~86 s'de.
- **Cihaz dili** (2026-10-13, oyunun İngilizce yerelleştirmesi): Android host her `android_main`'de
  glue'nun `AConfiguration_getLanguage`'ından iki harfli ISO 639 kodunu (`tr`, `en`, …) `TULPAR_ENGINE_LANG`
  ortam değişkenine yazar (masaüstündeki `LANG`'in karşılığı; okunamazsa siler, logda `cihaz dili …`).
  Oyun `env("TULPAR_ENGINE_LANG")`, yoksa `env("LANG")` okur; yeni builtin gerekmedi (C ABI değişmedi).
  `debug.tulpar.env` sonra uygulandığı için debug APK'da ezilebilir. Bizim kod: kodu kurar. Sürücü/platform:
  hangi kodun döndüğü cihaz verisi — emülatörde/telefonda log satırından okunur, burada iddia edilmez.
- **Sahne varlığını gizle/göster** (2026-10-08, yıkılan kale): `sahne_gorunur(i, false)` varlığı çizmez,
  ışığını eklemez ve gövdesini fizik dünyasından çıkarır (Jolt `RemoveBody`; çarpışmaz, ışın görmez);
  `true` hepsini geri getirir, sahne yeniden yüklenince hepsi görünür. `sahne_olcek_x/y/z`, `sahne_renk`,
  `sahne_ilkel` parçanın boyunu, rengini ve ilkel yuvasını verir: oyun yıkılan parçanın yerine aynı boy ve
  renkte dinamik parçalar kurar. Kapı: `bridge_scene_entity_hide_removes_draw_and_body` (ışın duvara 4.50 m →
  gizliyken ıska → geri 4.50 m; çizim 6 → 5 → 6; pozitif kontrol gizlemeden önceki isabet).
- **Sahne varlığını taşı / döndür** (2026-11-11, EDITOR-UYGULAMA-PLANI U10 B4b: "Döndür", "Yukarı-aşağı salla"
  hazırları).
  - `sahne_konum_ver(i, x, y, z)`, `sahne_donus_ver(i, rx, ry, rz)` (derece, editörün kuralı: önce X, sonra Y,
    sonra Z), `sahne_dondur(i, dx, dy, dz)` (DÜNYA eksenlerinde ekler; her kare `dy = hız * dt`).
    `sahne_ilk_x/y/z(i)` editörde yerleştirilen yeri verir; taşınsa da değişmez.
  - Gövdesiz, sabit gövdeli ve tetik varlıklar için. Çizim, ışık, parçacık ve 3B ses `entity_matrix`'ten
    okuduğu için birlikte gider. Sabit gövde yerinde ışınlanır (`set_transform`): üstündeki dinamik gövdeleri
    İTMEZ; itecek hareketli platform kinematik gövde ister. Tetik `move_sensor` ile taşınır.
  - Dinamik gövdeli varlık ve karakter HATA + `false`: onları fizik taşır (`sahne_hiz_ver`,
    `sahne_karakter_yuru`). Çocuklar birlikte GELMEZ (blob dünya matrisini pişirmiş tutar, ebeveyn bilgisi
    yok). Sahne yeniden yüklenince hepsi yazarın yerine döner.
  - Kapı: `bridge_scene_entity_move_and_rotate_with_control` (duvar 10 m taşınınca ışın eski yerde ıska, yeni
    yerde isabet; 90° dönünce uzun ucu boşalır, yan isabet eder; 45+45 = 90; dinamik küp ve sınır dışı
    reddedilir; yeniden yükleme yazarın yeri). Pozitif kontrol: aynı ışınlar hareketten önce ölçer; gövde
    taşıma kapatılınca 3 denetim düşüyor (ölçüldü). Oyunda: `tests/arayuz/hazirlar.txt` (`arayuz_kapi.sh`).
- **Sahnenin kamera ve ses bileşenleri** (2026-11-06, blob v10, EDITOR-UYGULAMA-PLANI U9).
  - **Kamera:** sahne yüklenince ilk kamera bileşeni uygulanır, betiklerin `baslat`ından önce.
    - Göz varlığın dünya konumu, bakış varlığın −Z ekseni.
    - Açı ve yakın/uzak kırpma bileşenden gelir; yakın/uzak artık köprü alanı, sabit değil.
    - `sahne_kamera_kullan(i)` başka bir kamera varlığına geçer.
  - **Ses:** cihaz açıksa (`ses_ac`) klipler sahne dizinine göre yüklenir ve döngülü kaynaklar başlar.
    - 3B olanlar her kare varlığın konumunu izler.
    - `sahne_ses_cal(i)` bileşenin ayarlarıyla çalar ve ses id döner.
    - Boşaltma, sahnenin döngülü seslerini durdurur.
    - Cihaz kapalıyken yüklenen sahne çalmaz ve bunu bir kez bilgi satırıyla söyler.
  - **Perde taşınmaz:** mikserde çalma hızı yok.
  - **Kapı:** `bridge_scene_camera_and_audio_components`.
- **Dönme kilidi** (Geri bildirim #26): `donme_kilidi(id, true)` dinamik gövdeyi devrilmez yapar (Jolt
  `EAllowedDOFs` öteleme, kilitlenince dik konum + açısal hız sıfır); yeniden kurulan gövdede korunur.
  Üstüne gövdesiz kafa/kalkan modeli taşıyan birlik için: devrilen gövde parçaların içine geçiyordu.
- **Müzik yuvası sayısı/süresi** (2026-10-26, karar 12): `muzik_yuvalari(sayi, saniye)` / `eng_music_slots`
  `ses_ac`'tan ÖNCE (A2: kapasite init'te). Varsayılan 2 × 64 s (s16 stereo 48 kHz arenadan 24.6 MB); 0 = yuva
  yok, ses açılışında tampon hiç alınmaz. Ses açıkken ya da aralık dışında (0..2 yuva, 1..600 s) HATA + false.
  Kapı `bridge_music_slots_option_sizes_buffers_before_audio_open`: arena 0 / 24576064 / 1920032 B (0 yuva /
  varsayılan / 1 × 10 s; varsayılanın > 20 MB alması pozitif kontrol). Ölçüldü (RTX 5080, NULL arka uç): ses
  açılışında RSS +552 / +4128 / +2080 KB — dokunulmayan tampon sayfası büyük ölçüde RSS'e girmiyor.
- **Düğme yazısı sığar** (Geri bildirim #15): etiket ölçeği yükseklikten gelir, kutuya sığmazsa motor
  **küçültür** (yükseklik ölçeğinin en az %55'ine kadar), yine sığmazsa kod noktası sınırında kesip `...` ekler
  (ilk kırpma `UYARI`). Düğme, onay kutusu ve kaydırıcı etiketi (kaydırıcıda değer yazısının solunda kalır).
  Sayaçlar `ui_yazi_kucultulen()` / `ui_yazi_kirpilan()`; kapanış raporu `kapanis (arayuz yazisi)`.
  Kapı `bridge_ui_button_label_fits_width` telefonun penceresinde (2159x1080, oyunun 6 düğmelik çubuğu)
  sarı yazı piksellerinin kutu dışına taşmadığını ölçer (düzeltmesiz: 258 piksel taşar).
- **Sahne karartma** (Geri bildirim #16): duraklat/ayar ekranında 3B sahneyi koyultmak için tam ekran yarı
  saydam dikdörtgen yerine `sahne_karart(0.4)` (1.0 = normal). Parlama açıkken birleştirme (compose) geçişinin
  poz çarpanına biner — o geçiş her pikseli zaten okuyor, ek bedel yok; arayüz compose'dan SONRA çizildiği için
  karartılmaz. Parlama kapalıyken yedek: tek tam ekran harmanlı dörtgen (oyunun yaptığıyla aynı bedel).
  Oyunun kendi tam ekran yarı saydam katmanı sayılır (`tam_ekran_saydam_kare()`), ilk görülüşte bilgi satırı,
  kapanışta `kapanis (arayuz katmani)`. Ölçüldü (Huawei P20 Pro / Mali-G72, 2159x1080, parlama açık, ölçek 1.0,
  2026-10-08, sıra karışık 3 tur x 360 kare): p50 karartmasız 18.63 ms, `sahne_karart(0.45)` 18.63 ms, tam ekran
  yarı saydam dörtgen 21.20 ms (**+2.57 ms**). Masaüstünde (RTX 5080) fark gürültü içinde.
- **Fizik:** kutu/küre gövdeleri Jolt'ta; `eng_set_pos` dinamik gövdede **gövdeyi yeniden kurar** (Jolt'ta
  konum yazma yok) ve hız sıfırlanır — log satırı bunu söyler.
- **HUD** kare içinde kuyruklanır (`eng_text`/`eng_rect`), `eng_frame_end` çizer. Kare dışında çağrı hata loglar.
- **Sahne:** `eng_scene_load("x.sahneb")` derlenmiş sahneyi (engine_sahnec / editörde **Derle**) yükler;
  modeller, ışıklar, gövdeler, **parçacık yayıcıları** (blob v9: renk, yerçekimi, türbülans, çarpışma,
  alt yayıcı — editörle aynı çevirim; sim adımıyla güncellenir, Geri bildirim #3) ve dünya ayarları
  oradan gelir. Şerit (ribbon) isteyen yayıcı derlenmiş oyunda çizilmez: yüklemede `UYARI`. `eng_scene_unload` + yeniden yükleme =
  **bölüm geçişi**; `eng_scene_watch(1)` **sıcak yükleme** (dosya damgası izlenir, değişim görüldükten
  sonra bir kontrol daha beklenir ki yarım yazılmış blob yüklenmesin).
- **Çıktı parametresi yok:** Tulpar'da işaretçi/çıktı parametresi olmadığı için onay kutusu ve kaydırıcı
  **yeni değeri döndürür** ve betik geri yazar (`ses = kaydirici(..., ses, 0, 1)`).
- **Kalıcı kayıt motor kurulmadan da çalışır:** parlama gibi ayarlar `eng_init`'ten **önce** okunur.
- **Kare belleği:** `kare_basla()` ile `kare_bitir()` arasında Tulpar'ın ayırdığı metin, dizi ve
  nesne kare sonunda **geri sarılır** (§3.1). Kareler arası yaşayacak durum **global**'de durur.

### 3.1 Kare belleği (2026-09-25)

Tulpar'ın AOT çalışma zamanı metni (`t"..."`, `+`, `toString`, motorun döndürdüğü metin, kanca
çağrısı başına kurulan ad) bir bump arenasından, dizi/nesne literallerini malloc'tan ayırır ve
ikisini de kendiliğinden **hiç** geri vermez. Ölçüldü (RTX 5080 masaüstü, #52 sonrası):
`engine_aksiyon` kare başına ~2.5 KB büyüyordu (saatte ~550–680 MB). `engine.tpr` artık her
`kare_basla`'da `arena_save`, her `kare_bitir`'de **önce** `eng_frame_end` (kancalar onun içinde
koşar), **sonra** `arena_drop` yapıyor — wings'in istek başına, tame `run()`'ının kare başına
yaptığının karşılığı. Kare **dışında** (kurulum, iki kare arası, döngüden sonra) ayrılan kalıcıdır.
Sonra: 12000 karede 5, 20000 karede 2 KB/1000 kare (19000 karede +40 KB).

Neden tame'in "bir kez save, her kare restore" modeli değil: o modelde iki kare **arasında**
üretilen değer de bir sonraki restore'da silinir (sonda: `str s = ...; kare(); print(s)` çöp
basıyor). Test koşucusu ve döngü dışı kod tam bunu yapar.

Kural, sondalarla (kare içinde yaz → geri sar → arenayı çöple ez → oku; TulparLang 3eee948):

| kalıp | sonuç |
|---|---|
| global'e düz atama: `g = t"..."`, `g = [..]`, `g = {..}`, str alanlı struct | **güvenli** — derin kopya (ama her atama bir kalıcı malloc: her karede atanan global metin sızar) |
| global dizi/nesne öğesi, push, iç içe dizi: `g[i] = s`, `push(g, s)`, `g[i] += s` | **güvenli** — yazma bariyeri kopyalar |
| skaler/enum global, `Vec3` gibi kutusuz struct ve alanları, str alanlı struct'ın alanı | **güvenli** |
| kareden **önce** kurulmuş tipli struct dizisine push / öğe yazma / `g[i].can -= 50` | **güvenli** |
| kareden önce kurulmuş **yerel** diziye push / öğe yazma | **güvenli** |
| global metne bileşik atama `g_metin += x` | **güvenli** (TulparLang v3.15.5+, #347) — önceden kalıcılaştırılmıyordu |
| tipli struct dizisini kare içinde yeniden atamak (`g = []`) ya da kare içinde kurulmuşunu kalıcı bir kaba koymak | **güvenli** (TulparLang v3.15.5+, #347) — önceden dizi kare sonunda serbest kalıyordu; eski derleyiciyle yuvaları yeniden kullan |
| döngü **dışında** bildirilmiş yerel'e kare içinde metin/dizi/nesne atayıp sonraki karede okumak | **GÜVENSİZ** — global yap |

Eskiden GÜVENSİZ olan `+=` ve struct dizisi satırlarının sebebi derleyicideydi (`+=` global
kalıcılaştırmasına girmiyordu, `aot_persist` struct dizisini tanımıyordu); TulparLang #347
(v3.15.5, 2026-09-27) ikisini de düzeltti ve `tests/arena_kalicilik.test.tpr` ile kilitledi.
Kalan tek GÜVENSİZ satır (döngü dışında bildirilmiş yerel) hâlâ açık — TulparLang envanterinde
K131. Ayrıntı `docs/TUZAKLAR.md` 8ch.

Kapatmak: ilk kareden **önce** `kare_bellegi(false)` (EN `frame_memory(false)`) ya da
`TULPAR_KARE_BELLEK=0`; kapalıysa motor logu bunu bir kez söyler. `kare_bellegi_acik()`,
`kare_bellegi_kare()` (geri sarılan kare sayısı) ve `bellek_kb()` (`eng_rss_kb`, süreç RSS'i)
kapı içindir. Ham `eng_frame_begin`/`eng_frame_end` kare belleğini **kullanmaz**.

Kapı: `engine_aksiyon.tpr` `[kapi] bellek:` satırı — RSS eğimi 1000. kareden son kareye, sınır
600 KB/1000 kare, ve geri sarılan kare = koşan kare. Pozitif kontrol `TULPAR_KARE_BELLEK=0`:
3200 karede 1805, 12000 karede 2522 KB/1000 kare → BAŞARISIZ.

## 4. Hata ayıklama yüzeyi (kullanıcı isteği: "olabildiğince her şeyi logla")

Her `teng_*` çağrısı log seviyesine göre basılır ve **her seviyede** 64 satırlık halkaya yazılır:

| seviye | `TULPAR_ENGINE_LOG` | ne çıkar |
|---|---|---|
| 0 | `0` | yalnız HATA (hata her zaman basılır) |
| 1 | `1` (varsayılan) | kurulum, sahne, kapanış raporu, betiğin `logla()`'ları |
| 2 | `2` | durum değişiklikleri: her spawn/despawn, kamera, ışık, swapchain, 120 karede bir kare raporu |
| 3 | `3` | **her API çağrısı** argümanlarıyla |

- Satır biçimi: `[engine_bridge] k<kare> <seviye> <mesaj>` — hangi karede olduğu her satırda var.
- Kapanışta hata varsa **halka dökülür** (`--- log halkasi (…; son cagri teng_x; hata 3) ---`): patlamadan
  önceki son 64 olay ve son API çağrısının adı. "Nerede patladı" sorusunun cevabı budur.
- Betikten: `logla("…")` → `[tpr]` önekiyle aynı akışa. (`log()` Tulpar'da **doğal logaritmadır**, ad çakışır.)
- Android'de aynı akış logcat'e (`tulpar` etiketi) ve `files/engine_log.txt`'ye gider.
- Pencere açılamazsa motor **headless'a düşer** ve bunu UYARI olarak yazar — betik yine koşar.
- `TULPAR_ENGINE_GOVDE_DENETIM=1`: gövde → varlık eşlemesinin her sorgusu eski doğrusal taramayla
  karşılaştırılır, fark HATA (§7.9). Kapanış satırları kanca çözümünü (`betik cozumu`: hızlı yol /
  adla) ve kanca dağıtımının duvar saatini (`betik dagitimi`: çağrı başına ns) de basar.

## 5. Doğrulama kipi (pencere açmadan)

```bash
TULPAR_ENGINE_HEADLESS=120 TULPAR_ENGINE_OUT=/tmp/oyun.ppm ./tulpar examples/engine_ilk_oyun.tpr
```

Pencere yerine offscreen render pass, N kare, son kare PPM. Kural aynı: **ben pencere açmam**, görsel
doğrulamayı kullanıcı ya da emülatör/cihaz ekran görüntüsü yapar (`no-raylib-windows-verify` ile aynı disiplin).

### 5.1 Gömülü kip (editörün F5'i)

`TULPAR_ENGINE_GOMULU=<kanal adı>` tanımlıysa `teng_init` pencere açmaz. Editörün açtığı paylaşımlı
belleğe (`platform/game_channel.hpp`) bağlanır ve oyunu editörün **Oyun sekmesinin içinde** oynatır:

| ne | nasıl |
|---|---|
| çizim | headless yolu (offscreen); her kare kanala yazılır, editör onu Oyun sekmesinde gösterir |
| ölçü | kanalın ölçüsü (editörün Oyun sekmesi); `motor_ac`'ın istediği ölçü **yerine** geçer ve loglanır |
| girdi | editör, Oyun sekmesi odaktayken kendi tuşlarını ve fareyi (kare pikselinde) yollar; `tus`, `fare_x`, dokunuş aynı yoldan okunur |
| zaman | gerçek saat, 60 Hz tempo (ölçüldü: 59.7 kare/s; tempo kapatılınca aynı sahne 6851 kare/s — kapı üst sınırla tempoyu ölçüyor) |
| `teng_headless` | **0**: kullanıcı var, oyunlar otopilota geçmesin |
| duraklat / tek adım | oyunun kendi döngüsü `kare_basla` içinde bekler; betik, fizik, zaman aynı yerde durur |
| durdur | `calisiyor()` bir sonraki karede 0 döner, oyun kendi `bitir` yolundan kapanır |
| editör ölürse | kalp atışı 5 s durursa oyun kendini kapatır (`TULPAR_ENGINE_GOMULU_ZAMAN_ASIMI_MS` ile değişir) |

F5 → Durdur → F5 her seferinde **yeni bir oyun süreci** başlatır (`app/editor_game.hpp`, `game_run_start_embedded`);
oyun süreci içinde `teng_init` bir kez çağrılır. Yani F5 aynı süreçte ikinci oturum yolunu kullanmaz
(o yol §3'te; Android'de süreç canlıyken etkinliğin yeniden yaratılması onu kullanabilir).

Kanal açılamazsa oyun **pencereye düşmez**, `motor_ac` false döner ve sebep loglanır: editör görüntünün
sekmesine gelmesini bekliyor, ayrı bir pencere "F5 ne yaptı" sorusunu cevapsız bırakırdı. Kapılar
`tests/test_game_channel.cpp`: protokol (tek süreç, iki eşleme), gerçek süreç sınırı (GPU'suz kobay) ve
gerçek köprü (kutu çizer, editörden gelen W rengini değiştirir).

## 6. Android

`tulpar build --target=android --ext yapi/tulpar-ext oyun.tpr out --apk`. Eklentiyi kullanan program
bildirimin `link.android` arşivlerini bağlar ve TulparLang'in eklentisiz programlar için bağladığı
NativeActivity kabuğunu (`libtulpar_android_kabuk.a`) **bağlamaz** — kabuk eklentiden gelir (paketin
`android/<abi>/` dizini; TulparLang runtime arşivi derleyicinin kendi arama yolundan,
`TULPAR_ANDROID_LIB_DIR`). Giriş noktası: `android_host.cpp`'deki
`android_main` → Tulpar objesinin `main`i (raylib'in `rcore_android` deseni; sembol doğrudan bildirilir,
yoksa `-Wl,--no-undefined` **link'te** patlar, cihazda sessiz kalmaz).

Arşivler (gitignore'lu, bir kez üretilir):
```bash
android/build_runtime_android.sh         # TulparLang: libtulpar_runtime_android.a (+ libtulpar_android_kabuk.a)
tools/build_bridge_android.sh     # libtulpar_engine_android.a + libengine_*.a -> yapi/tulpar-ext/android/<abi>/
```
Font: APK varlığı yoksa `/system/fonts/Roboto-Regular.ttf` yedeği devreye girer; denenen her aday loglanır.
Varlıklar ilk açılışta **uzantıya göre** süzülerek çıkarılır (`bridge/asset_filter.hpp`): ses için WAV/MP3/FLAC
(Ogg çözülmez); listede olmayan uzantılı dosya cihazda yoktur. 2026-10-07'ye kadar `.mp3`/`.flac` yoktu (Tuzaklar 8cu).

## 6.1 Editörde sahne, Tulpar'da oyun (döngünün kapanışı)

```bash
engine_editor --scene examples/assets/arena.sahne   # düzenle (kullanıcı açar)
engine_sahnec examples/assets/arena.sahne           # -> arena.sahneb (elle; ornekler derlemede uretilir)
./tulpar examples/engine_arena.tpr                  # oyna
```

`tulpar/examples/assets/*.sahne` motor derlenirken `.sahneb`'e çevrilir (CMake hedefi `engine_example_scenes`,
`engine_sahnec`'e ve modellere bağlı): temiz klonda da blob hazırdır, blob sürümü değişince örnekler kendiliğinden
yeniden derlenir. Bu yüzden `engine_aksiyon.tpr` haritayı ikinci kez kodda kurmaz; blob yoksa nedenini söyleyip kapanır.
Bölüm verisini de (oyuncu başlangıcı, kapı, düşmanlar ve sayıları) sahnedeki işaretlerden okur (§7.11, E7).

`eng_scene_load` blob'u açar: modeller, ışıklar, gövdeler ve dünya ayarları (güneş, ortam, gölge hacmi)
sahneden gelir; **kamera betiğin** (oyun onu her kare sürer). Sahne varlıkları `eng_scene_find(ad)` ile
bulunur, konumları `eng_scene_x/y/z` ile okunur — dinamik gövdeler sim'den, sabitler yazar konumundan.
`examples/engine_arena.tpr` bunu kullanıyor: duvarlar, kasalar, ışıklar ve hedef şeridi sahneden, oyuncu
topu ile skor mantığı betikten.

`.sahneb` türetilmiş ve gitignore'lu olduğu için örnek, dosya yoksa aynı areni **kodda** kurar ve derleme
komutunu loglar. Böylece örnek her koşulda çalışır ve iki yolu da gösterir.

Android'de varlıklar APK'dan çıkarılır (alt dizinler dahil, JNI ile; Tuzaklar 8ag) ve çalışma dizini çıkarma
kökü yapılır: `examples/assets/arena.sahneb` yolu masaüstünde de cihazda da aynı şekilde çözülür.

## 7. Ölçülen (2026-09-15)

| ne | nerede | sonuç |
|---|---|---|
| ilk oyun, pencersiz | masaüstü RTX 5080 | 120 kare, 11 çizim, p50 13.1 ms, hata 0 |
| ilk oyun, cihaz | Android emülatörü (x86_64, GFXStream) | **60 fps** (p50 16.66 ms), 11 çizim, 11 gövde |
| dokunmatik | emülatör | sanal joystick yürüttü, sağ yarım tap `zipla` logladı |
| oyun mantığı | emülatör | kutu devrildi → **puan 1** (Tulpar tarafındaki skor döngüsü) |
| arena, cihaz | Android emülatörü | 59–60 fps, 13 çizim, 12 gövde, sahne APK'daki blob'dan (özet masaüstüyle aynı) |
| arena, oynanış | emülatör | kasa yeşil şeridi geçti, skor 1/6; 2880 karede **temiz kapanış**, 0 hata |
| C++ kapısı | `engine_tests` | `bridge_runs_a_scripted_game_headless` dahil; tam koşu **141/141, 0 atlandı** (2026-09-15 akşamı). Bu kapı kapanışta 14 hata logluyor ve yine de PASS: hepsi bilerek koşturulan hata yolları (ölü nesil, sabit gövdeye kuvvet, kare dışında çizim, bilinmeyen tuş, kapalı ses cihazı) |
| Tulpar kapısı | `tests/engine_bridge.test.tpr` | **17** test (kurulum, varlık, fizik, itme, ölçüm, hata sayacı, tuş adı, renk, ses, animasyon, sahne+bölüm, ışın, yakınlık, navmesh, arayüz, kalıcı kayıt, sıcak yükleme) |
| "Gölge Salonları" otopilotu | masaüstü, pencersiz | `kare=3200 bolum=2 gecis=1 oldurulen=9 kalan_dusman=0 can=26 skor=900 navmesh=true hata=0` (p50 12.9 ms) |
| ses, cihaz | Android emülatörü | AAudio açıldı, WAV klip APK'dan yüklendi, oyun 60 fps sürdü |
| parlama | masaüstü | açık/kapalı 26 857 piksel fark (arka plan eşitlendikten sonra) |

Kapıların kontrolleri: kutu **zeminli** y=0.480 / **zeminsiz** y=−15.13; sahne karesi ile boş kare arasında
37 402 piksel fark, **iki boş kare arasında 0** (yazıcı sabit çıktı vermiyor); ölü id çağrısı hata sayacını
**tam bir** artırır, canlı id **artırmaz**; geçersiz tuş adı hata, geçerli ad sessiz.

## 7.9 Motor → Tulpar: betik yaşam döngüsü

Köprü uzun süre **tek yönlüydü** (Tulpar çağırır, motor cevap verir) ve sebebi FFI'nin callback
taşımamasıydı. Bu yön **dil tarafından** kurulur, çünkü Tulpar zaten bir fonksiyonu **adıyla** çözüp
çağırabiliyor (`call()` builtin'inin mekanizması). Motor için yeni bir derleyici özelliği gerekmedi.

Motor **Tulpar tipi görmez**. `bridge/engine_api.h` dört işlev işaretçisi alır:

```c
typedef struct TengScriptVm {
  int (*has)(const char *fn);                                   // böyle bir fonksiyon var mı
  int (*call)(const char *fn, const double *args, int argc);    // adla çağır (argc <= 8)
  // hızlı yol (2026-09-25; ikisi birden ya da hiç):
  void *(*resolve)(const char *fn, int *arity);                 // YÜKLEMEDE çöz: opak giriş noktası + arite
  int (*invoke)(void *fn, int arity, const double *args, int argc); // kare içinde ADSIZ çağır
} TengScriptVm;
void teng_set_script_vm(const TengScriptVm *vm);     // YALNIZ has/call okunur
void teng_set_script_vm_v2(const TengScriptVm *vm);  // dört alan (Tulpar yapıştırıcısı bunu çağırır)
```

**Hızlı yol.** `call` yolu Tulpar'da adı her çağrıda yeni bir `ObjString`'e kopyalıyordu
(`aot_call_dynamic_n` adı dizgi olarak istiyor) ve o dizgi hiç sıfırlanmayan AOT arenasında
kalıyordu. Artık motor her kanca türünü (`baslat` … `bolge_cikti`, 8 tür) **yüklemede** `resolve`
ile bir kez çözüp işaretçi + aritesini varlık başına saklıyor; kare içindeki çağrı `invoke(fn,
arity, args, argc)` — ad kurma, hash, ayırma yok. Yapıştırıcı (`bridge/tulpar_kopru.cpp`) `resolve`'u
TulparLang runtime'ının `tulpar_ext_func_lookup`'ına (= `aot_func_lookup`: çağrı önbelleği, sonra
`dlsym("t_<ad>")`), `invoke`'u `tulpar_ext_call_f64`'e bağlar; o tam `arity` işaretçiyle çağırır (eksik
parametre VOID, fazlası düşer; arite -1 ise argc). Kurallar:
- `resolve`/`invoke` null bırakılırsa (`{has, call}` sahte VM'leri) eski yol.
- **Sürüm kayması:** eski `teng_set_script_vm` yapının yalnız ilk iki alanını okur. Motordan önce
  kurulmuş bir derleyicinin runtime'ı (2 alanlı `kEngScriptVm`) yeni motor arşiviyle linklenirse
  motor o yapının sonundaki belleği işaretçi diye okumaz; adla çalışır ve bunu bir kez söyler
  ("betik VM'i ESKI kurulumla geldi …"). Ters yön (yeni bağlama + eski
  motor arşivi) `teng_set_script_vm_v2` sembolü olmadığı için link'te adıyla düşer.
- Kancayı çözen VM sonradan **değişirse** saklanan işaretçi yeni VM'e verilmez; çağrı adla gider.
- 8'den fazla parametreli kanca hızlı yolda **reddedilir** (HATA; eski yol 8'de sessizce kesiyordu).
- `tulpar_ext_*` içermeyen (K303 öncesi) bir TulparLang runtime'ıyla yapıştırıcı linklenmez ve link
  hatası sembolü adıyla verir; o derleyici zaten `--ext`'i tanımaz (`tools/tulpar_dogrula.sh` ve editör
  bunu önce sınar).

Ölçüldü (2026-09-25, RTX 5080 + Ryzen 7 9800X3D masaüstü, `tools/kanca_olcumu.py`: 200 köprü
varlığı, boş `guncelle`, 2000 pencersiz kare, 700 kare ısınma, kancasız kontrol koşumuna göre; beş
oturum × üç koşum, son ikisi kare belleği (#56) üzerinde — oturumlar arası sapma ns'de, bellekte değil):

| | kanca başına | kare başına kalıcı büyüme, kare belleği KAPALI (`TULPAR_KARE_BELLEK=0`, #56 öncesi) | kare belleği açık (varsayılan) |
|---|---|---|---|
| eski (`call`, adla) | 51.6–67.6 ns | **+14.4 KB** (çağrı başına 72 bayt) | kontrolle aynı: dizgi kare sonunda geri sarılıyor |
| hızlı (`resolve`/`invoke`) | 4.5–9.2 ns | kontrolle aynı (fark −5…−9 bayt/kare) | kontrolle aynı |

Kare belleği (#56) eski yolun dizgisini kare sonunda geri veriyor; kare **dışında** çağrılan kanca
(sahne yüklemesindeki `baslat`, kare arasında `betik_ata`) ve kare belleğini kapatan oyun için
kalıcıydı. Hızlı yolda ayırma hiç yok.

Kapı: `tests/test_bridge.cpp` 10c2 — aynı betikli sahne (sahne + kodla bağlanan, sekiz kanca
türünün hepsi) eski ve hızlı sahte VM'le koşar, iki çağrı izi argüman argüman aynı olmalı;
**pozitif kontrol** hızlı VM'den bir kancayı düşürür ve iz ayrışmalı. Hızlı koşumda `has`/`call`
**0** kez çağrılmalı (yol gerçekten ayrı).

**Telefonda (Geri bildirim #14, Tuzaklar 8cv).** İlk gerçek oyunun kapanış satırı Huawei P20 Pro'da
(Kirin 970, Mali-G72, Android 10) `cagri basina 6636 ns` dedi, masaüstünde aynı oyun 397 ns. Sayı
**kanca aşamasının duvar saati / çağrı**: seyrek çağrılı oyunda (kare başına ~4 çağrı) aşamanın kare
başına sabit bedelini de çağrılara bölüyor. Ayrıştırma (`tools/android_kanca_olcumu.sh`, 2026-10-07/08):
- Dağıtımın kendisi telefonda **sıcak** önbellekle 31–60 ns/çağrı (masaüstü 5.5–6 ns; donanım farkı).
- Aynı döngü **kare içinde** 8–10 kat yavaş (sıcak 200 çağrı 7.7 µs, kare içinde 75–80 µs): vsync
  beklemesi ve çizim, aşamalar arasında L1/L2'yi boşaltıyor. Telefonda penceresiz (vsync'siz) koşum
  aynı ölçümde 3–4 kat daha iyi — bedel **soğuk önbellek**, kod değil.
- Soğuk önbellekte asıl bedel **taramaydı**: `guncelle` dağıtımı her kare bütün varlık yuvalarını
  (`ent_high` × 100 baytlık `Ent`) ve bütün sahne varlıklarını geziyordu; bağlı olmayan her yuva bir
  soğuk satır, telefonda yuva başına ~200 ns (masaüstünde ölçülemez).

Düzeltme: `guncelle` için yuva/sahne sıralı **dağıtım listeleri** (bağla/çöz yalnız `bound_dirty` kurar,
liste aşamanın başında bir kez kurulur; kanca içinden değişen her şey çağrı anında eskisiyle aynı
koşullarla doğrulanır) ve sıcak alanlar öne (`Ent::bound` ilk satırda, `ScriptHook`'ta ad sonda). Kapanış
satırı artık **kare başına** süreyi de basar (`asama N kare, kare basina X us`). Aynı APK içeriği, eski
ve yeni motor arşivi sırayla ikişer tur (P20 Pro, 2026-10-08):

| oturum (600 kare, vsync) | eski: ns/çağrı (µs/kare) | yeni: ns/çağrı (µs/kare) | masaüstü eski → yeni (ns/çağrı) |
|---|---|---|---|
| F: 497 yuva, 30 bağlı `guncelle` + 6 çarpışma kancası | 2824–3492 (85–105) | 1060–1506 (32–45) | 36 → 22 |
| A: 200 boş `guncelle`, hepsi bağlı | 482–566 | 372–572 | 5.8–6.2 → 5.9–6.1 |
| C: 4 boş `guncelle` | 2663–3443 | 2793–4912 | 52–62 → 58–79 |

Dürüst not: kazanç kanca aşamasında; tarama yapmayan aşamanın bıraktığı soğuk satırları ardından gelen
animasyon ve çizim döngüsü (onlar da bütün yuvaları geziyor) ödüyor. F'de "kanca + animasyon" 96–126 →
70–77 µs/kare, `teng_frame_end`'in ana thread CPU zamanı 2.83–2.87 → 2.66–2.78 ms (fark gürültü
düzeyinde). Oyunun kendi telefon bedeli kare başına ~26 µs (16.7 ms'lik karenin %0.16'sı) idi.

Kurulum `teng_tulpar_init` içinde (yapıştırıcı), `teng_init`ten **önce** yapılır — bu yüzden VM işaretçisi
`Bridge`in **dışında** bir dosya-kapsamlı değişkende durur; içinde saklansaydı o anda `Bridge`
henüz yok olduğu için kurulum sessizce kaybolurdu.

**Ad sözleşmesi:** `betik "davranis/kovala.tpr"` → taban `kovala` → dört kanca:

| kanca | imza | ne zaman |
|---|---|---|
| `baslat` | `kovala_baslat(id)` | sahne yüklenince bir kez |
| `guncelle` | `kovala_guncelle(id, dt)` | her kare, **sim adımlarından sonra** |
| `carpisma` | `kovala_carpisma(id, diger, olay, x, y, z, hiz)` | her çarpışma olayı, `guncelle`den **önce** |
| `bitir` | `kovala_bitir(id)` | sahne boşalırken / sıcak yüklemede / kapanışta |
| `tetik_girdi` / `tetik_cikti` | `alarm_tetik_girdi(id, diger, kopru)` | **bölgenin** betiği: bir gövde tetik hacmine girdi/çıktı |
| `bolge_girdi` / `bolge_cikti` | `devriye_bolge_girdi(id, bolge)` | **girenin** betiği: kendisi bir tetik hacmine girdi/çıktı |

Dördü de **isteğe bağlı**: motor hangisini bulursa onu çağırır. Hiçbiri bulunamazsa bu ayrı bir
durumdur ve görünür hata basar (aşağı bak).

Kancalar **yükleme anında** çözülür, kare içinde değil: `has`/`resolve` bir sembol araması ve
ikili koşum boyunca değişmiyor. Sıcak yükleme (boşalt → yükle) yeniden çözer.

**Gövde → varlık eşlemesi.** Çarpışma, tetik ve ışın sonuçlarındaki Jolt gövdesinden köprü
varlığına (`diger`), sahne dizinine (`diger_sahne`) ve betikli yuvaya geçiş eskiden olay başına
**doğrusal taramaydı** (`ent_high` ≤ 4096, betik havuzu 512, sahne varlıkları). Artık gövde
**indeksiyle** O(1): köprü init'te fiziğin gövde tavanı kadar tablo ayırır (A2), girdi tam
kimliği (indeks + sıra numarası) taşır ve bayat girdi reddedilir; her gövde kurma/silme noktası
tabloyu günceller. `TULPAR_ENGINE_GOVDE_DENETIM=1` her sorguyu eski taramayla da yapar ve farkı
HATA sayar (kapanış satırı: `kapanis (govde eslemesi): N sorgu denetlendi, M uyusmazlik`).
Ölçüldü (2026-09-25): engine_aksiyon 3200 karede 5028, engine_dalga 594, engine_betik_dagitimi
33, engine_bridge.test.tpr 34, köprü C++ kapısı 442 sorgu — **0** uyuşmazlık; kapının pozitif
kontrolü bir girdiyi bozar (`teng_debug_body_map_corrupt`) ve tam bir uyuşmazlık + bir HATA görür.

**`guncelle` sim adımlarından SONRA**: betiğin okuduğu konum ve hız o karenin fizik sonucu olsun.
Önce çağrılsaydı betiğe **bir kare eski** durum görünürdü ve "kovalama neden geriden geliyor" diye
aranırdı.

**`carpisma` `guncelle`den ÖNCE**: olay bu karenin sim adımlarında oluştu, betik aynı karenin
`guncelle`sinde ona göre davranabilsin.

- `diger` = karşı tarafın **sahne indisi**; köprü varlığı ya da sahne dışı bir gövde ise **-1**.
- `olay` = çarpışma halkasındaki indis. Yüzey normali argüman olarak **yok**, çünkü 7 + 3 = 10 ve
  dinamik çağrının tavanı 8; ayrıntı aynı kare içinde `carpisma_ny(olay)` … ile okunur (halka bir
  sonraki karenin sim adımlarına kadar duruyor).
- **Motor tekilleştirmez.** Aynı çift bir karede birden çok olay üretebilir (temas noktası başına,
  sim adımı başına) ve kanca her olay için çağrılır; zemin üstünde duran bir gövde her kare temas
  üretir. Süzgeç betiğin işi: "üç noktadan çarptı" ile "üç kez çarptı" farkını yalnız oyun bilir.
- İki taraf da betikliyse **ikisi de** haber alır: bir olay, iki çağrı.
- Kancası olmayan bir oyun halkayı hiç taramaz (ayrı bayrak; `guncelle` kullanan bir oyunda da
  açık olan `script_any` yetmezdi).

**`bitir` yıkımdan ÖNCE** çağrılır: betik bu çağrı sırasında sahneyi hâlâ sorgulayabilir
(`sahne_adi(id)`, konum, gövde). `despawn`dan sonra çağrılsaydı betiğe **boş** bir sahne görünürdü.
Kapanışta da iş sistemi/fizik/cihaz sökülmeden önce çalışır, yani kanca içinden motor çağırmak
güvenlidir. Çağrıldıktan sonra kanca tablosu **kapanır**: boşaltma ve kapanış üst üste gelebilir ve
kapanmasaydı `bitir` ikinci kez koşardı. Sıcak yükleme de buradan geçer: `bitir` → yeniden yükle →
`baslat`.

**Tetik (bölge) kancaları.** Gövde kartında "Tetik" işaretli gövde (metinde govde satırının ardından
tek başına `tetik`, blobda `SceneBlobBody::flags` bit0) çarpışma **tepkisi üretmez**, içinden geçilir.
İki taraf ayrı adlarla haber alır: bölgenin betiği `<ad>_tetik_girdi(id, diger, kopru)` — `diger` giren
gövdenin sahne indisi ya da -1, `kopru` köprünün ürettiği varlığın id'si ya da 0 (oyuncu çoğu oyunda
kodla üretiliyor) — girenin betiği `<ad>_bolge_girdi(id, bolge)`. Aynı olayda önce bölgenin kancası.

- Sensör **kinematik ve hep uyanık** kuruluyor, statik değil: Jolt'ta statik sensör yalnız aktif
  gövdeleri görür ve içinde **uyuyan** gövde için "çıktı" üretir. Ölçüldü (2026-09-23): sensörü geçici
  olarak statik yapınca zemine inip uyuyan top için sahte bir çıkış geldi; kinematik ile 0.
- Kendi nesne katmanında: statik gövdeler (zemin) bölgeye **girmez**, sensörler birbirini görmez.
- Işın testi sensörü **görmez** (görünmez bir hacim görüş hattını kesmez); sensör teması çarpışma
  halkasına **girmez** (bölgeden geçmek çarpmak değil).
- Jolt geri çağrımları iş parçacıklarından belirsiz sırada geliyor; köprü olayları (adım, sensör,
  diğer) ile sıralayıp dağıtıyor — aynı sahne her koşumda aynı kanca sırasını görür (iki koşumun
  `[tpr]` satırları aynı çıktı).
- Başlangıçta içeride duran gövde ilk adımda "girdi" sayılır; içindeyken silinen gövde bir "çıktı"
  bırakır. `tetik_*` yazılmış ama varlık tetik değilse motor bunu yüklemede **hata** olarak söyler.
- **Kodla üretilen tetik:** `tetik_kutu(x, y, z, hx, hy, hz)` / `tetik_kure(x, y, z, r)` —
  görünmez, yakınlık sorgusunda hedef değil; `isinla` tetiği **taşır**, yeniden kurmaz (yeniden
  kurmak içeride duran gövde için sahte bir "girdi" üretiyordu — ölçüldü). Betiği yok; olayları
  `tetik_olay_*` kuyruğunda. Kuyruk sahne tetiklerini de taşır, betik atamayan oyun için.
- **Karakter denetleyicisi tetikler:** sanal karakterin dünyada gövdesi yok; ona kendi katmanında
  (yalnız sensörlerle eşleşen) kinematik bir **iç gövde** veriliyor. Ölçüldü: iç gövdesiz karakter
  geçitten geçerken 0 giriş üretti, iç gövdeyle 1 giriş + 1 çıkış; içeride uzun süre dururken sahte
  çıkış yok. İç gövde dinamik/statik gövdelerle **rijit temas kurmaz** (itmeyi sanal karakter
  kendisi yapıyor; ikinci bir iten gövde kutuları iki kat iterdi).

Sahne varlıkları tek tek silinemediği için `bitir`in tetikleyicisi **sahne boşalması**dır, varlık
ölümü değil. Köprünün kendi ürettiği varlıklar (`kutu`, `kure`, `karakter`, `tetik_kutu` …) bu
tabloya girmez; onlara betik **kodla** bağlanır — §7.10.

**AOT SINIRI — en önemli madde.** Tulpar'da yorumlayıcı yok: bir betik ancak oyunun ikilisine
**derlenmişse** (yani oyun onu `import` etmişse) çalışır. Tasarımcının editörde atamış olması
yetmez. Motor bunu yükleme anında **görünür hata** ile söyler:

```
HATA betik kancasi YOK: "davranis/henuz_yazilmadi.tpr" ->
     henuz_yazilmadi_baslat/_guncelle/_bitir/_carpisma bulunamadi (oyun bu dosyayi import etti mi?)
```

Sessiz kalsaydı nesne hiçbir şey yapmaz ve sebebi "acaba fizik mi bozuk" diye aranırdı.

Kapalı betik (editördeki "Etkin" kutusu) hiç çözülmez.

**Ölçüldü** (2026-09-22, `tulpar/examples/engine_betik_dagitimi.tpr`, 240 kare pencersiz):

```
[tpr] kovala basladi: kovalayan
[tpr] devriye basladi: devriye
HATA betik kancasi YOK: "davranis/henuz_yazilmadi.tpr" -> ... (oyun bu dosyayi import etti mi?)
betik kancalari: 2 cagri, 1 eksik
[tpr] kovala YAKALADI: hiz 2.4979166984558105 normal y 7.361173288700229e-07   (kare 192)
[tpr] kovala bitti: kovalayan, 1 kez yakaladi                                   (kare 240)
[tpr] devriye bitti: faz 4.000000208616257
betik: 2 varlikta `bitir` calisti (kapanis)
```

Normal y'nin ~0 olması yan yana iki kürenin yatay teması demek — sayı halkadan `carpisma_ny(olay)`
ile, yani kancaya verilen indisin **canlı** olduğunun kanıtı. Zemin temasları log'da yok: betiğin
`diger != kovala_hedef` süzgeci onları eliyor.

Motor tarafı kapısı Tulpar'a hiç ihtiyaç duymaz — `tests/test_bridge.cpp` sahte bir `TengScriptVm`
kurar ve dört kancanın da argüman sayısını, hedefini ve `olay` indisinin okunabilirliğini ölçer.

## 7.10 Kodla üretilen varlığa betik bağlama (2026-09-24)

Sahne kancaları yalnız editörde yerleştirilen varlıklara gidiyordu; `kutu`, `kure`, `karakter`,
`tetik_kutu` ile **kodla** üretilen varlıkları oyun kendi dizisinde tutup her karede elle
dolaşıyordu. Aynı yaşam döngüsü artık onlara da bağlanıyor:

```tulpar
int d = kure(x, 0.5, z, 0.4, true, KIRMIZI);
betik_ata(d, "dusman");          // ya da "davranis/dusman.tpr": taban ad, sahneyle aynı kural
```

| builtin | Tulpar | ne yapar |
|---|---|---|
| `eng_script_attach(id, ad)` | `betik_ata` / `script_attach` | bağla; `<ad>_baslat(id)` **hemen**. false = reddedildi (sebep HATA olarak logda) |
| `eng_script_detach(id)` | `betik_kaldir` / `script_detach` | çöz; önce bağlantı kalkar, sonra `<ad>_bitir(id)`. false = bağlı betik yoktu (hata değil) |
| `eng_script_name(id)` | `betik_adi` / `script_name` | bağlı betiğin taban adı, yoksa `""` |
| `eng_script_count()` | `betikli_sayisi` / `script_count` | betik bağlı köprü varlığı sayısı |

**Kancalar** sahne kancalarının adlarıyla, **aynı yerde ve aynı aşama sırasıyla** çağrılır —
`eng_frame_end` içinde, sim adımlarından SONRA: tetik → çarpışma → güncelle. Her aşamada önce
sahne kancaları (eski yerlerinde, eski sıralarıyla), sonra kodla bağlananlar.

| kanca | imza | ne zaman / sıra |
|---|---|---|
| `baslat` | `dusman_baslat(id)` | `betik_ata` çağrısının içinde, hemen |
| `guncelle` | `dusman_guncelle(id, dt)` | her kare, **yuva sırasıyla** (bağlama sırasıyla değil) |
| `carpisma` | `dusman_carpisma(id, diger, olay, x, y, z, hiz, diger_sahne)` | her temas olayı; **(yuva, karşı gövde, nokta, şiddet) ile sıralı** |
| `tetik_girdi` / `tetik_cikti` | `tuzak_tetik_girdi(id, diger, diger_sahne)` | varlık kodla üretilmiş bir **tetik**se: biri girdi/çıktı |
| `bolge_girdi` / `bolge_cikti` | `dusman_bolge_girdi(id, bolge, bolge_sahne)` | varlık bir tetiğe (sahneden ya da koddan) girdi/çıktı |
| `bitir` | `dusman_bitir(id)` | `betik_kaldir`, `sil`, ikinci `betik_ata`, kapanış |

**Kimlik kuralı — `diger` ne?** İkinci argüman `id` ile **aynı uzaydadır**: sahne kancasında sahne
indisi (-1 = değil), kodla bağlananda **köprü id'si** (0 = köprü varlığı değil). Son argüman
aynı tarafın **karşı uzaydaki** kimliği: köprü kancasında sahne dizini (-1 = değil). Sahnedeki
`tetik_girdi(id, diger, kopru)` ile aynı desen, uzaylar yer değiştirmiş. Böylece kodla üretilen
bir düşman, köprü varlığı oyuncuya da (`diger` = oyuncu), editörde yerleştirilmiş bir duvara da
(`diger` = 0, `diger_sahne` = duvarın dizini) çarptığını tek kancada ayırır. Sondaki argüman
**isteğe bağlı**: Tulpar'ın dinamik çağrısı callee'nin aritesine göre fazlasını düşürür (ölçüldü:
7 parametreli `sonda_carpisma` 8 argümanla hatasız çağrıldı), `tuzak_tetik_girdi(id, diger)`
yazmak yeter. Çarpışmada 8 argüman dinamik çağrının tavanı; yüzey normali sahnedeki gibi
`carpisma_nx(olay)` ile okunur.

**Yaşam döngüsü kuralları** (hepsi `tests/test_bridge.cpp` 10d'de ölçülü):
- **Her `baslat`a tam bir `bitir`.** `bitir` sırasında varlık hâlâ canlı (konum, hız, ad okunur),
  bağlantı ise çoktan kalkmıştır — kanca içinden aynı varlığa `sil` / `betik_kaldir` ikinci bir
  `bitir` doğurmaz. Kapı sonda `baslat` toplamı = `bitir` toplamı ölçüyor (551 = 551).
- **İkinci `betik_ata` öncekinin YERİNE geçer**: önce eskinin `bitir`i, sonra yeninin `baslat`ı.
  Durum makinesi böyle kurulur (`betik_ata(d, "kovala")` düşman oyuncuyu görünce). Aynı adla tekrar
  bağlamak betiği yeniden başlatır. **Reddedilen** bağlama öncekine dokunmaz.
- **`sil(id)`** bağlı betiğin `bitir`ini yıkımdan ÖNCE çağırır; **kapanışta** (`motor_kapat`)
  bağlı kalan her varlık yuva sırasıyla `bitir` alır — iş sistemi ve fizik sökülmeden önce.
- **Kanca içinden** üretip bağlamak serbest; yeni bağlantı o karenin kalan kancalarını görmez
  (olaylar ondan önce oluştu), ilk `guncelle`si bir sonraki karede (ölçüldü: doğduğu kare 1216,
  ilk güncelle 1217). Oyun kodundan (kare içinde) bağlanan ise aynı karenin sonunda her şeyi görür.
- Kendi `bitir`inin içinden varlığa betik bağlanamaz (HATA); kendini silmek yok sayılır (dıştaki
  `sil` tamamlar, çift serbest bırakma yok).
- Sahne geçişi (`sahne_bosalt` / sıcak yükleme) kodla bağlananları **etkilemez**: ömürleri köprü
  varlığınınki. Sayaçları da ayrı (`teng_script_call_count` sahne yüklemesinde sıfırlanıyor).

**Görünür hatalar** (sessiz 0 yok): hiç kancası bulunamayan ad
(`HATA betik kancasi YOK: #262145 "yok_boyle" -> yok_boyle_baslat/_guncelle/.../_bolge_* bulunamadi (oyun bu dosyayi import etti mi?)`
— sahnedekinin aynısı), ölü id (her üç çağrıda), id 0 ile bağlama, VM kurulu değil, `tetik_*`
kancalı betik tetik olmayan varlığa (bağlanır ama kanca çağrılmaz — sahneyle aynı kural), kapanışta
bağlama, havuz dolu. **Kapasite sabit**: 512 bağlantı (`kMaxBoundScripts`, köprü nesnesinde sabit
dizi); dolunca HATA + false, reddedilenler kapanış raporunda sayılır. `betik_adi(0)` ve
`betik_kaldir(0)` ailenin "0 = yok" kuralıyla sessizdir — kanca içinde `betik_adi(diger)` diger = 0
iken güvenle çağrılsın.

**Belirlenimlilik.** `guncelle` yuva sırası; tetik olayları zaten (adım, sensör, diğer) ile
sıralıydı. Çarpışma halkası ise **değildi**: Jolt temasları iş parçacıklarından yazıyor, aynı sahne
her koşumda aynı olayları **farklı sırada** veriyor (Tuzaklar 8cc). Kodla bağlanan çarpışma
kancaları bu yüzden toplanıp sıralanarak çağrılıyor. Ölçüldü (2026-09-24, masaüstü, 8 koşum, 48
küre aynı adımda zemine): kanca çağrı izi **1/8** farklı, aynı karelerin halka izi **8/8** farklı.
Sahne `carpisma` kancaları eski (halka) sırasında kaldı — davranışları bu işte değişmesin diye.

**Örnek: `tulpar/examples/engine_dalga.tpr`** — dört dalga düşman (4 + 6 + 8 + 10), her biri
`betik_ata(d, "dusman")`, dört görünmez tuzak `betik_ata(tetik_kutu(...), "tuzak")`. Oyunun
döngüsünde düşman dizisi ve düşman döngüsü **yok**; dalganın bittiğini `dusman_canli` sayacından
okur (betik değişkeni: varlık başına değil, betik başına). Satır sayısı (yorumlar dahil / yorumsuz
kod): oyun 76 / 53, `davranis/dusman.tpr` 40 / 19, `davranis/tuzak.tpr` 17 / 6. Pencersiz kipte
kendi oynar:

```
$ TULPAR_ENGINE_HEADLESS=2400 DISPLAY= ./tulpar examples/engine_dalga.tpr
[kapi] kare=972 dalga=4 dogan=28 tuzakta=25 carpan=3 kalan=0 bagli=4 can=7 hata=0
```

(4 koşumda bayt bayt aynı; `bagli=4` kapanışa kalan dört tuzak, onlar da `motor_kapat`ta `bitir`
alıyor.) Kapılar: C++ `bridge_runs_a_scripted_game_headless` bölüm 10d (sahte VM: sıra, argüman,
yeniden giriş, havuz tavanı, kapanış), Tulpar `tests/engine_bridge.test.tpr` →
`run_betik_bagla` (gerçek Tulpar kancaları, float gelen id'nin köprü id'sine eşitliği).

Kapsam dışı: karakter denetleyicisinin sanal temasları çarpışma halkasına girmediği için
**karakter**e bağlı betik `carpisma` almaz (tetik ve `guncelle` alır); sahne varlığının `bolge_*`
kancası yalnız sahne bölgelerinde çalışır (kodla üretilen bölgeye giren sahne varlığını bölgenin
kendi `tetik_girdi`si `diger_sahne` ile görür).

## 7.11 Nesne özellikleri: editörde varlık başına değer (2026-09-25, E4)

Tasarımcı aynı betiği on düşmana verir ve her birine editörde **kendi** değerini yazar
(`can = 250`, `hiz = 5`, devriye noktası) — kod yazmadan. Veri modeli ve `.sahne` biçimi E3'te
geldi (`ozellik_tam "can" 250` …); bu adımda değerler `.sahneb`'ye (blob **v8**) ve köprüye
girdi. E3'ten beri `engine_sahnec` ile editörün **Derle**'si "özellikler `.sahneb`'ye girmiyor"
uyarısı basıyordu; o uyarı kalktı.

**Yalnız üstüne yazılanlar taşınır.** Varsayılan betiğin KODUNDA yaşar ve çağrıya argüman
olarak gelir; sahnede kayıt yoksa o argüman **değişmeden** döner ve bu **hata değildir**.

```tulpar
func muhafiz_baslat(i) {                                   // examples/davranis/muhafiz.tpr
    int can = ozellik_tam(i, "can", 100);
    float hiz = ozellik_sayi(i, "hiz", 3.5);
    bool kalkan = ozellik_bayrak(i, "kalkan", false);
    Vec3 a = ozellik_nokta(i, "devriye_a", v3(-2.0, 0.0, 0.0));
}
```

Adı ve varsayılanı **literal** olan bir çağrı bildirimin kendisidir: editör betiği tarayıp
denetçide gösterir (E5, aşağıda "Editör"). Ad bir değişkenden gelirse değer oyunda yine okunur,
yalnız denetçi onu **listeleyemez** (tarama "adı literal değil" diye sayar). Varsayılan literal
değilse (`ozellik_sayi(i, "hiz", HIZ)`) satır **yine listelenir** — tasarımcı üstüne yazabilir —
ama varsayılanı "kodda" diye gösterilir; sayı uydurulmaz.

| builtin | Tulpar (TR / EN) | ne yapar |
|---|---|---|
| `eng_scene_prop_num(i, ad, vars)` | `ozellik_sayi` / `prop_num` | `sayi` (float); yazılmamışsa `vars` |
| `eng_scene_prop_int(i, ad, vars)` | `ozellik_tam` / `prop_int` | `tam` (\|v\| ≤ 2^24, float'ta tam) |
| `eng_scene_prop_flag(i, ad, vars)` | `ozellik_bayrak` / `prop_flag` | `bayrak` (evet/hayır) |
| `eng_scene_prop_point(i, ad, lx, ly, lz)` + `_px/_py/_pz` | `ozellik_nokta` / `prop_point` (→ `Vec3`) | `nokta`, **dünya** konumu; "hesapla sonra oku" |
| `eng_scene_prop_has(i, ad)` | `ozellik_var` / `prop_has` | üstüne yazılmış mı (herhangi tür) |

**`nokta` dünya uzayında.** Blob düzleştirilmiş bir sahne (§ sahne ağacı): üstüne yazılmış nokta
derlemede `scene_prop_point_world` ile çevrilir — varlığın dünya konumu + dünya dönüşü × yerel
ofset, **ölçek yok** ("2 m ileride" varlık büyütülünce 4 m olmasın). Yazılmamış noktanın
varsayılanı (betikteki yerel ofset) köprüde **aynı kuralla** çevrilir
(`SceneBlobView::point_world`: blob'daki `pos` + `quat`, aynı işlem sırası). Sonuç ölçüldü:
aynı yerel ofsetten varsayılan ve üstüne yazılmış nokta **bit-tam aynı** dünya noktasını verir
(C++ 4.8 ve Tulpar `run_ozellik`). Nokta varlığın **yazar** pozuna bağlı: düşman yürüse de devriye
noktası tasarımcının koyduğu yerde kalır. Geçersiz dizinde çevrilecek dönüşüm yoktur:
`(lx, ly, lz)` olduğu gibi döner.

**Hata kuralları** (sayaç artar, varsayılan döner — oyun durmaz): sınır dışı/sahnesiz dizin; tür
uyuşmazlığı (`tam`ı nokta olarak okumak; noktada varsayılan yine dünyaya çevrilir); 23
karakteri aşan ya da `[a-z0-9_]` dışı ad — editör böyle bir ad yazamaz, yani o çağrı **hiç**
eşleşmez ve sessiz kalsaydı bir yazım hatası "tasarımcı değer girmedi" gibi görünürdü. Eksik
özellik (`ozellik_tam(i, "zirh", 0)`, kayıt yok) hata **değildir**.

**Doğumda oku** (`_baslat`), karede değil. Değerler sahne boyunca değişmez. Köprü yüklemede
varlık başına bir **aralık** kurar (`prop_first/prop_n[256]`, sabit dizi, tek geçiş; blob kayıtları
`(varlık, ad)` ile sıralı olduğu için) — ve bunu `_baslat` kancalarından **önce** yapar, çünkü
okumanın beklenen yeri orası (kapı: sahte VM'in `_baslat`ı `can = 250` okuyor; aralık sonra
kurulsaydı -1, yani varsayılan okunurdu, sessizce). Aynı sebeple **navmesh** de artık kancalardan
önce kuruluyor: eskiden kanca döngüsünün sonundaydı ve `baslat` içinde `nav_var()` navmesh'li
sahnede de false dönüyordu (Tuzaklar 8cg). Okuma aralık içinde ada göre tarar
(≤ 16 kayıt), **ayırma yok**: karesiz 1.5 M okuma döngüsü AllocGate'te 0 (bizim kod, her cihazda);
okuyan 10 kare de 0 (RTX 5080 — sürücü kare içinde `new` çağırıyorsa, test_rhi'nin ölçtüğü
MoltenVK gibi, kare sayısı cihaz verisidir ve kapı onu basıp ATLANDI der).

Ölçülen okuma maliyeti (AMD Ryzen 7 9800X3D / RTX 5080 masaüstü, GCC 16.2.1 Release,
2026-09-25; `bridge_runs_a_scripted_game_headless` 4.8, 1e5 okuma × 5 koşumun medyanı, C
ABI doğrudan — Tulpar çağrı yükü hariç; beş koşumun en düşüğü–en yükseği, masaüstü yalıtılmış
değil): bulunan özellik **6.6–8.2 ns**, eksik özellik (4 kaydın tamamı taranır) **12.4–17.7 ns**,
varsayılan nokta (tarama + dünya çevirisi) **17.4–21.8 ns**. Doğumda okunan birkaç değer için ihmal edilebilir;
yine de kare içinde okumanın gerekçesi yok.

**Blob v8** (`content/scene_blob.hpp`): `SceneBlobProp {entity, type, v[3], name[24], reserved}`
= **48 B**; başlık büyümedi (v7'nin `script_reserved0/1`'i `prop_count/prop_offset` oldu), tablo
en sonda (özelliksiz sahnenin bölüm ofsetleri v7'dekiyle aynı), özet aralığı değişmedi. Ad
**kayıtta**, metin tablosunda değil — metin muhasebesine (`plan_of`/`intern`) 16 kalem daha eklemek
v7'de belgelenen "eksik sayılırsa komşu bölümü ezer, özet yakalamaz" riskini büyütürdü.
`scene_blob_open` her kaydı doğrular ve köprünün her varsayımını ölçer: tablo sınırı/hizası,
varlık dizini, tür (1..4), ad (24 baytta NUL, `[a-z0-9_]{1,23}`, NUL sonrası sıfır), değer (sonlu;
`tam` tamsayı ve ≤ 2^24; `bayrak` 0|1; kullanılmayan bileşen +0), sıra `(varlık, ad)`, tekillik,
varlık başına ≤ 16. Her dal bir bozulma fixture'ıyla koşuyor (`scene_blob_open_rejects_corrupt_prop_records`,
23 vaka). `engine_sahnec --dump` tabloyu basar (nokta dünya değeriyle).

Örnek: `tulpar/examples/assets/ozellik.sahne` — dönük (0 90 0), ölçekli (2) bir kaidenin
çocuğu olan "muhafiz" (dört tür üstüne yazılmış) ve dönüşsüz "muhafiz_2" (hepsi varsayılan);
ikisine de `davranis/muhafiz.tpr`. Muhafızın `devriye_a`sı yerel (-2 0 -1.5) → dünya
(8.5 3 -4); dönüşsüz hesap (konum + yerel) 3.54 m ötede olurdu — kapının pozitif kontrolü.

**Editör (E5).** "Tulpar Betik" kartının **Özellikler** bölümü betiğin bildirdiği her özelliği
bir satır olarak gösterir (tür başına alan: sayı / tamsayı / onay kutusu / X-Y-Z). Üstüne
yazılmamış değer soluk ve "varsayılan" yazılı; alanı değiştirmek bu varlığa üstüne yazma
oluşturur, ↺ onu siler (varsayılana döner). Hepsi geri alınabilir ve çoklu seçimde **aynı
betiği taşıyan** diğer varlıklara ada göre yayılır (E3 kuralı). Sahnede olup betiğin okumadığı
ya da başka türle okuduğu üstüne yazma **yetimdir**: uyarı tonunda, salt okunur, sil düğmeli —
çünkü oyunda etkisizdir (betikte ad değişince eski ad sahnede sessizce kalırdı). Betik bileşeni
olmayan varlığın özellikleri ham gösterilir. Taramanın sorunları (literal olmayan varsayılan,
çatışan bildirim, 32 bildirim tavanı, geçersiz ad) ilk satır numarasıyla tek satırda yazılır.
Görünümde seçili varlığın `nokta`ları çizilir: varlıktan çizgi + eşkenar dörtgen + ad (büyük =
üstüne yazılmış, küçük = varsayılan, turuncu = yetim).

**Nokta sürükleme (E6).** Nokta satırındaki ✥ düğmesi ya da görünümde işaretin eşkenar
dörtgenine tık (varlık seçiminden ÖNCE, ekran uzayında) o noktayı **kipe** alır: editörün tek
gizmosu varlığın yerine noktanın dünya konumunda durur (yalnız taşıma; Yerel eksen kipinde oklar
varlığın dönüşüne hizalı; Yakala açıksa ImGuizmo'nun taşıma adımı). Her sürükleme karesi
`content::scene_prop_point_local` ile yerel ofsete çevrilir — `scene_prop_point_world`'un tam
tersi: yerel = ters(dünya dönüşü) × (dünya − varlığın dünya konumu), ölçek yok. Nokta
varsayılandaysa ilk kare üstüne yazmayı yaratır; bırakınca günlüğe **tek** işlem girer, varlığın
dönüşümü değişmez. Çoklu seçimde yalnız **ana seçilinin** noktası taşınır (aynı delta başka
varlığın yerel ekseninde başka bir yer demek). Kural denetçi satırıyla aynı: kilitli varlık,
taranmamış betik, yetim ya da varsayılanı kodda hesaplanan (üstüne yazması olmayan) nokta, 16
özelliği dolu varlıkta varsayılan nokta sürüklenemez — ✥ kapalı, ipucu sebebi söyler. Kipten
çıkış: Esc (seçimi temizlemeden önce), ✥'ye tekrar tık, seçim değişince, oynatma başlayınca
ya da nokta artık kurala uymayınca (durum çubuğu sebebi yazar); ↺ ile varsayılanı bilinen
noktaya dönmek kipi kapatmaz, gizmo varsayılana atlar. Görünümün sağ altında kip ipucu
(`✥ nokta: muhafiz.devriye_a · Esc çık`), işaretin çevresinde halka.
Kapılar: `scene_prop_point_local_inverts_point_world_through_parent_chain` (üç katlı dönük ve
eşit olmayan ölçekli zincirde gidiş-dönüş, ölçüldü en kötü 2.9e-6 < 1e-5; pozitif kontrol: ebeveyn
dönüşünü unutan ters 0.41, dünya matrisinin tersi 0.89 sapar), `editor_props_point_*` /
`editor_props_marker_hit_*` / `editor_props_panel_point_button_*` ve penceresiz editörün iki
kapısı: `nokta isaret tiklama kapisi` (kare 34–39, ≥ 40 kare; tık kipi açar, seçim aynı;
kontrol: kilitliyken aynı tık açmaz) ve `nokta surukleme kapisi` (kare 51–59, **≥ 60 kare**;
aynı sentetik sürükleme kip kapalıyken varlığı + yan seçiliyi aynı deltayla taşır, kipte yalnız
noktayı: dönüşüm bit-tam aynı, yerel değer gizmonun dünya deltasının bağımsız yoldan — dünya
matrisinin normlanmış sütunları — çevrilmiş hali kadar değişir, günlüğe 1 işlem, geri al baytları
getirir). Ölçüldü (RTX 5080, 2026-09-25, `ozellik.sahne`): muhafızın `devriye_a`sı yerel
(-2 0 -1.5) → (-2.697 -0.382 -2.197), beklenenden sapma 7.2e-7; `salon1.sahne` ve
`tests/assets/editor.sahne` fikstürle (üstüne yazma yokken — yaratma yolu) aynı kapıdan geçti.

Tarayıcı Tulpar'ın sözcükleyicisini izler (`//` ve iç içe **girmeyen** `/* */`, `"..."` ve
`t"...{ifade}..."` dizeleri atlanır; `func`/`fonksiyon`/`fonk`/`islev` ardındaki ad TANIMDIR;
`.` ardındaki ad üyedir) — gramer ve sınırlar `app/editor_props.hpp`'nin başında. Betik dosyası
kart açıkken en çok 30 karede bir (60 Hz'de 0.5 s) damgasıyla (`platform::fs_file_stamp`:
mtime ns + boyut) sorulur, değişince yeniden taranır; kod editöründe kaydedip dönen tasarımcı
değişikliği yarım saniyede görür. Kapılar: `editor_props_*` (her literal biçimi; yorum/dize/tanım
tuzakları, her biri aynı çağrının tuzak dışında bulunduğu pozitif kontrolle; depo: örnek sahnelerde
yetim yok, bellek içi yetim fikstürü aynı ölçümle yakalanıyor) ve penceresiz editörün
`ozellik isaret kapisi` (kare 46–50): `nokta` pikseli çizildi, üstüne yazma kaldırılınca **aynı**
piksel işaretini kaybetti, betiğin varsayılan noktasında işaret belirdi. Ölçüldü (RTX 5080,
2026-09-25, `ozellik.sahne`): işaret pikseli beklenen renkten 0 uzakta, kaldırınca 255, varsayılan
noktada 0 (önce 255).

**Bölüm verisi sahnede (E7, 2026-09-25).** "Gölge Salonları" bölümlerini artık kodda kurmuyor:
oyuncunun doğduğu yer, kapı ve dokuz düşmanın her biri editörde yerleştirilen bir **işaret** —
tipini betiği söyleyen varlık. Tipler `tulpar/examples/davranis/`'te: `oyuncu_baslangic.tpr` (boş
varlık), `kapi.tpr` (kapının görünen şeridine, `kapi_serit`, atanır; `yaricap`), `dusman_yeri.tpr`
(boş varlık; `can`, `yaricap`, `hiz_devriye`, `hiz_kovala`, `hasar`, `devriye_a/_b`). Boş işaretin
modeli ve gövdesi yok: çizim ve gövde sayısı değişmedi (11 / 10), navmesh özetleri aynı. Tipin
`_baslat`ı sahne dizinini modülün listesine yazar (sahne sırasıyla), `_bitir`i siler — liste yüklü
sahneyi yansıtır, sıcak yüklemede eski dizin kalmaz. Oyun yükledikten sonra listeyi **erişimci
fonksiyonlarla** okur (modül global'ine doğrudan dokunmaz) ve köprü varlıklarını üretir; bölümde
başlangıç ya da kapı yoksa (ya da birden çoksa) nedenini söyleyip kapanır. Erişimcinin gövdesi
bildirimin kendisi: `func dusman_yeri_can(i): int { return ozellik_tam(i, "can", 100); }`.
Düşmanın sayıları `Dusman` kaydında örnek başına durur; temas menzili yarıçapla büyür
(yarıçap + 0.75 — eski sabit 1.25 = 0.5 + 0.75). Yani patron bir `.sahne` değişikliğidir, kod değil.
Ölçüldü (RTX 5080, 2026-09-25, 3200 kare penceresiz): `[kapi]` özetinin ilk dört satırı ve 40
satırlık olay günlüğü eskisiyle **bayt bayt aynı**; tek fark bölüm başındaki sahne varlık sayısı
(13 → 18 / 19). Kapının `yaricap` üstüne yazması (salon2: 2.4) f32'de 2.4000000953674316 —
günlükte fark doğurmadı (geçiş karesi aynı: k1735). Tip dosyası import edilmezse yükleme işaret
başına "betik kancasi YOK" HATA'sı basar; bu yüzden salon1'i yükleyen köprü testi de üçünü import
ediyor.

## 8. Kapsam: `SPEC` = `engine_api.h` = **256 builtin**

Sayı iki yerde birden durur ve birbirine karşı denetlenebilir: `bridge/engine_api.h`'deki `teng_*`
bildirimleri ve `tools/gen_engine_bindings.py`'deki `SPEC` satırları. Aile dağılımı (başlıktaki
bölüm yorumlarına göre):

| aile | adet | ne verir |
|---|---:|---|
| yaşam döngüsü | 27 | `eng_init` / `running` / `frame_begin` / `frame_end` / `shutdown`, dt, zaman, kare, fps, ölçü, pencersiz kip, **log ve log seviyesi**, ekran görüntüsü, GPU adı, son hata, **hata ve uyarı sayacı**, **arka planda mı** (`eng_app_paused`; motor sesi arka planda kendisi durdurur) ve **düşük bellek uyarısı sayısı**, **güvenli alan** (ekran çentiği boşlukları, `eng_safe_inset_*`) |
| fizik zamanı | 5 | **duraklat** / duraklı mı, **zaman ölçeği** (yaz/oku), sim adımı sayacı — duraklatma birikimi dondurur, devam bit-tam aynı sonuca varır (Geri bildirim #10) |
| dünya / kamera | 27 | güneş, ortam, gölge hacmi, yerçekimi, **parlama (bloom)**, **sahne karartma** + tam ekran saydam katman sayacı, **iç çözünürlük ölçeği** (`eng_render_scale`, parlama açıkken), kamera (göz+hedef ya da yörünge), kamera konumu, **görüş açısı**, **ekran ışını** (+ başlangıç/yön), **seçme** (`eng_pick`), **dünya→ekran** (+ x/y) |
| derlenmiş sahne (`.sahneb`) | 21 | yükle / boşalt / yüklü mü (**bölüm geçişi**), sayı, ada göre bul, konum, ad, hız, dinamik mi, hız ver, dürtü, **atanmış betik yolu + etkin mi**, **sahne karakteri** (karakter mi, yürü + zıpla, zeminde mi, zıplama hızı) |
| varlıklar (köprü sahibi) | 35 | kutu / küre / zemin / model / ışık / **tetik kutusu / tetik küresi** / **kinematik kutu / küre** (+ sür, kinematik mi) üret, sil, canlı mı, konum, renk, ölçek, yaw, hız, dürtü, dinamik mi, uyanık mı, **çarpışma grubu** (yaz/oku, grup çifti yaz/oku), **dönme kilidi** (yaz/oku) |
| nesne özellikleri | 8 | `sayi` / `tam` / `bayrak` / `nokta` (dünya; + `_px/_py/_pz`) / var mı — editörde üstüne yazılan değer, yoksa betiğin varsayılanı (§7.11) |
| kodla betik bağlama | 4 | bağla (`baslat` hemen), çöz (`bitir`), bağlı betiğin adı, bağlı varlık sayısı — kancalar sahneninkilerle aynı yerde (§7.10) |
| model animasyonu | 6 | klip sayısı / süresi / adı, varlığa klip ata (hız, döngü), klip zamanı, bitti mi — klip atanmamış iskeletli model **bind pozunda** çizilir (eskiden görünmezdi, Tuzaklar 8da); köprü 128 model (2026-10-09, M4; tavan dolunca -1 + sayaç, `kapanis (model bedeli)` satırı yuva ve arena bedelini basar), renderer 256 mesh / 128 doku tutar (kapanış raporu: `kapanis (kaynak havuzu)`) |
| girdi | 14 | tuş basılı / bu karede basıldı, **geri** (Android geri tuşu / masaüstünde Esc; ilk soru geri tuşunu oyuna bağlar) + pencersiz enjekte, dokunmatik (sayı + konum + **parmak kimliği** `eng_touch_id` — dizin kayar, kimlik kalır; M6, 2026-10-09, `bridge_touch_id_survives_index_shift`), sanal joystick (x/y/eylem), bakış deltası, fare (§8.3) |
| 2B arayüz (HUD) | 3 | `eng_text`, `eng_rect`, `eng_text_width` — kare içinde kuyruklanır, `frame_end` çizer |
| anlık-kip arayüz | 14 | `ui_begin`/`ui_end`, tema, etkin/pasif, panel, etiket, **düğme**, **onay kutusu**, **kaydırıcı**, basılı mı, tıklama sayacı, pencersiz doğrulama için **enjekte tıklama**, **yazı sığdırma sayaçları** (küçültülen / kırpılan) |
| kalıcı kayıt | 10 | dosya bağla, yol, sayı/metin yaz-oku, var mı, diske yaz, temizle, sayı |
| sahne sıcak yeniden yükleme | 6 | izlemeyi aç, yenilendi mi (bir kez), yenileme sayısı, yol, dosya kopyala, dosya değişim zamanı |
| arayüz resmi | 11 | **döndürme / pivot / ayna** `eng_image_rot`, `eng_image_cell_rot` (F3, §12.1); 9 dilim, ızgara + hücre, titretme; `eng_image_load` (PNG/JPG → **sRGB** doku, mip yok, sabit 32 yuva, aynı yol aynı tutamaç, tavan dolunca -1 + sayaç), `eng_image` / `eng_image_uv` (HUD sırasında; renk tint çarpanı, atlas hücresi uv ile; opak resim + alfa 255 harmanlamasız yoldan), `eng_image_w/h` — HudCmd tür 2, renderer değişmedi (M1, 2026-10-09; `bridge_ui_image_draws_srgb_png_like_rect`: resim ile aynı renkli dikdörtgen piksel piksel aynı ton) |
| ses | 14 | cihaz aç/kapat/durum/arka uç, klip yükle (WAV/FLAC/MP3; mono kaynak **mono** saklanır — 2026-10-09, M2: SFX arena payı yarıya iner, `bridge_mono_wav_stays_mono_clip_same_peak`), sentetik ton, çal, bip, durdur, hepsini durdur, ana seviye, **tek sesin seviyesi** (`eng_audio_gain` / `ses_kazanc`, rampalı; M3), **tek sesin perdesi** (`eng_audio_pitch` / `ses_perde`, S1; §28), çalan ses, tepe genlik — klip tavanı 128 (M3, 2026-10-09; `bridge_clip_pool_128_and_voice_gain_halves_peak`) |
| sorgular: ışın + yakınlık + süpürme | 15 | **küre / kutu süpürme** `eng_sphere_cast`, `eng_box_cast` (F2, §29); `eng_raycast` (+ nokta / normal / çarpılan köprü varlığı / çarpılan sahne varlığı), **küre örtüşmesi** (yakından uzağa sıralı), en yakın |
| navmesh (blob'daki bake) | 13 | bake var mı, poligon sayısı, yol iste, yol kısmi mi, yol noktaları, **en yakın nokta** (mesh dışındaki konumu yapıştır), **doğru görüş** (`raycast` + çarpma parametresi) |
| çarpışma olayları | 13 | sayı, düşen, iki taraf (köprü id + sahne dizini), temas noktası, normal, şiddet — kuyruk |
| tetik olayları | 7 | sayı, düşen, bölge ve giren/çıkan (köprü id + sahne dizini), girdi mi — kuyruk, **belirlenimli sıra** |
| karakter denetleyicisi | 5 | üret (sanal kapsül), yürü + zıpla isteği, zeminde mi, zemin durumu, zıplama hızı — konum/hız/ışınla/sil/yakınlık/ışın/tetik mevcut varlık fonksiyonlarıyla |
| ölçüm | 12 | **kare içi C++ ayırma** (sayaç bağlı mı, süreç toplamı, son karede motor, motor toplamı — Geri bildirim #13), çizim / gövde / ışık sayısı, son kare p50, **süreç RSS** (`eng_rss_kb` = `bellek_kb()`, kare belleği kapısının aleti), **sanal boyut / thread sayısı / canlı Vulkan nesnesi** (`eng_virtual_mb` / `eng_thread_count` / `eng_vk_live`: aynı süreçte oturum aç/kapa kaçak kapısının aletleri, Tuzaklar 8ct) |

(Çarpışma ailesi 2026-09-23'e kadar bu tabloda YOKTU: satırların toplamı 164 veriyordu,
başlık 177 diyordu. Toplam artık başlıkla eşit.)

**İç çözünürlük ölçeği** (`cozunurluk_olcegi(s)` / `render_scale(s)` → `eng_render_scale`, 2026-10-07):
renderer'ın dinamik çözünürlüğü (`set_render_scale`, Faz 5) köprüye açıldı. Sahne iç HDR hedefin
0.5..1.0 ölçekli alt-dikdörtgenine çizilir, birleştirme tam ekrana büyütür; 2B arayüz tam
çözünürlükte kalır. **İç hedef = parlama açık** (`parlama(true, …)`, `motor_ac`'tan önce); kapalıysa
çağrı 1.0 döner ve UYARI sayar (oyun "düşürdüm" sanıp aynı bedeli ödemesin). Aralık dışı (≤ 0, > 1)
HATA sayar ve ölçeği değiştirmez; 0.5'in altı kenetlenir. Neden: ilk gerçek oyun ("Küpler ile
Kürelerin Savaşı") Huawei P20 Pro / Mali-G72'de 2159x1080'de **boş sahnede** bile 60 fps tutamadı —
ölçüldü 2026-10-07, 600 karelik aralıklar: parlama açık 43.8 fps (p50 22.7 ms), parlama kapalı
55.6 fps (p50 17.6 ms), parlama açık + ölçek 0.7 **59.6 fps** (p50 16.5 ms; 60 birlikli savaşta da
59.6). Kapı: `bridge_render_scale_draws_scene_smaller_and_reports_when_unavailable` (ölçekli kare boş
kareden 37224 px, tam kareden 11397 px farklı — RTX 5080; pozitif kontrol: köprü ölçeği uygulamazsa
5 kontrol KIRMIZI; parlama kapalıyken kare 0 px değişir).

**Geri tuşu** (`geri_basildi()` / `back_pressed()` → `eng_back_pressed`, Geri bildirim #8, 2026-10-08):
Android'de sistem geri tuşu, masaüstünde Esc; o kare bir kez `true`. Android host'u olayı eskiden
**tüketmiyordu**, NativeActivity `onBackPressed` → `finish()` yapıyordu: oyuncu savaşın ortasında
geriye basınca etkinlik kapanıyor, savaş kayboluyordu (P20 Pro: `android cmd DESTROY`). Artık oyunun
**ilk** geri sorusu tuşu oyuna bağlar: host olayı tüketir, etkinlik kapanmaz, karar oyunun (duraklat /
menü; çıkmak için `cikis_iste()`). Geri tuşunu **hiç sormayan** oyunda sistem eski davranışla kapatır
(o eski oyun telefonda kapanabilir kalsın) ve bunu bir kez söyler ("oyun dinlemiyor"). Android'de
klavye yok: `tus_basildi("ESC")` / `tus("ESC")` aynı basışı görür ve aynı bağlamayı yapar — Esc'i
duraklat diye işleyen oyun değişiklik istemez (`"GERI"`/`"BACK"` da geçerli tuş adı). Host basışı
**sayar** (`bridge/android_lifecycle.hpp` `BackKeyLatch`): `input keyevent` ve hızlı parmak DOWN ile
UP'ı aynı pompada verir, "şu an basılı mı" örneği basışı kaybederdi. `geri_test()` pencersiz
doğrulamada sonraki kareye bir basış enjekte eder. Kapılar: `bridge_back_key_latch_keeps_press_released_in_same_pump`,
`bridge_back_pressed_is_one_frame_edge_headless`; cihazda `tools/android_yasam_dongusu.sh` (P20 Pro:
`geri_basildi` ve `ESC` kipinde GEÇTİ, sormayan oyunda sistem kapattı; pozitif kontrol main'in
arşiviyle DÜŞTÜ — ilk GERİ'de etkinlik kapandı, oyun basışı görmedi).

**Arka planda ses** (`arka_planda()` / `app_paused()` → `eng_app_paused`, Geri bildirim #9, 2026-10-08):
Android'de ana ekrana dönünce oyunun AAudio akışı `state:started` kalıyordu (`dumpsys audio`, P20 Pro;
oyun ana seviyeyi 0 yaparak geçici çözüm uyguluyordu — sessiz akış da pil yer ve ses odağını tutar).
Host `APP_CMD_PAUSE`..`RESUME` aralığını işaretler, çekirdek geçişi **kare başında** görür (arka planda
döngü ~10 Hz sürüyor, yani en geç ~100 ms) ve ses cihazını **kendisi** durdurur (`ma_device_stop`),
dönüşte sürdürür; çalan sesler kaldıkları yerden devam eder, oyunun ses çağrıları arka planda da
geçerli (hata değil). Arka plandayken açılan ses hemen durdurulur. Oyun `arka_planda()`yı duraklatma
kararı için okur. `dusuk_bellek_sayisi()` (`eng_low_memory_count`): sistemin `onLowMemory` uyarı
sayısı (#18), artarsa oyun önbellek/efekt bırakabilir. Kapanış satırı: `kapanis (yasam dongusu): N kez
arka plan, ses N kez durduruldu, dusuk bellek uyarisi N`. Kapılar: `audio_device_pause_stops_callbacks_resume_restarts`
(NULL arka uç: duraklamada callback sayacı sabit), `bridge_app_pause_stops_and_resumes_audio_headless`
(`teng_debug_app_pause` ile; pozitif kontrol: geçiş sesi durdurmayınca 2 kontrol KIRMIZI); cihazda
`tools/android_yasam_dongusu.sh` — P20 Pro: oyuncu `started` → ana ekranda `stopped` → dönünce
`started`; main'in arşiviyle ana ekranda `started` (DÜŞTÜ).

**Güvenli alan / ekran çentiği** (`guvenli_sol/ust/sag/alt()` / `safe_left…` → `eng_safe_inset_left/top/right/bottom`,
Geri bildirim #17, 2026-10-08): P20 Pro'da pencere 2240 yerine 2159 piksel açılıyordu, solda çentik şeridi
siyah. Pencere çentiğe ancak **tema** izin verirse uzanır: TulparLang `tulpar.toml [android] cutout =
"short_edges"` (ya da `TULPAR_ANDROID_CUTOUT=short_edges`) `windowLayoutInDisplayCutoutMode`'u
`res/values-v28`'e yazar — TulparLang'de varsayılan **değişmedi**, oyun açıkça ister. Çentik pencerenin
içine girince arayüz onun altında kalmasın diye köprü boşlukları verir: Android host'u
`DisplayCutout.getSafeInset*`'i (API 28+, JNI) pencere/içerik/yön değişince **bir kez** okur (kare başına
JNI yok), çekirdek `genislik()/yukseklik()` birimine ölçekler; değişince `guvenli alan: sol N ust N sag N
alt N` loglanır. Çentik yoksa, varsayılan temada (sistem pencereyi çentikten uzak tutar), masaüstünde ve
penceresizde 0. Yön değişince (sensorLandscape) çentik öbür kenara geçer, değer de geçer. Kapı:
`bridge_safe_insets_follow_host_each_frame_headless` (`teng_debug_safe_insets`; KONTROL taklitsiz 0);
cihazda `tools/android_yasam_dongusu.sh` ekran satırı (`TULPAR_YD_CENTIK=1`: pencere ekranın uzun kenarı
kadar olmalı).

**Kayıt dosyası adb ile** (Geri bildirim #19, 2026-10-08): kayıt varsayılan olarak çıkarma kökünde
(`/data/user/0/<paket>/files/assets/tulpar_kayit.txt`) — adb okuyamaz, Huawei'de `run-as` da çalışmıyor
(Tuzaklar 8n). Tanı seçeneği **yalnız hata ayıklama derlemesinde**: APK hata ayıklanabilir ise
(TulparLang `TULPAR_ANDROID_DEBUGGABLE=1 tulpar build …`) ve `adb shell setprop debug.tulpar.kayit dis`
kuruluysa varsayılan kayıt yolu dış uygulama dizinine gider:
`/sdcard/Android/data/<paket>/files/tulpar_kayit.txt` — `adb pull` / `adb push` ile okunur ve yazılır; ilk
açılışta iç kayıt oraya kopyalanır (mevcut ayarlar görünsün). Yayın (hata ayıklanamaz) APK'da özellik
**yok sayılır** ve bu loglanır: oyuncunun kaydı başka uygulamaların okuyabildiği dizine taşınmaz. Oyunun
kendi `kayit_ac(yol)`u ve `TULPAR_ENGINE_SAVE` her şeyi ezer. Cihaz kapısı `tools/android_kayit_dis.sh`
(sayaç oyun → adb → oyun gidiş-dönüşü; KONTROL: özellik kapalıyken dış dosya oluşmaz).

**Karakter denetleyicisi** (`karakter(x, y, z, r, boy, renk)`): Jolt `CharacterVirtual` — rampada
kaymaz, 0.4 m'ye kadar basamağı yürüyerek çıkar, zemine yapışır, dinamik gövdeleri en çok 100 N ile
iter. Konum **ayak tabanı**. Hız `karakter_yuru(id, vx, vz, zipla)` ile verilir: yatay istek
**kalıcı** (durmak için 0, 0), zıplama kenar-tetikli, dikey hız motorun. `konum_*`, `hiz_*`,
`isinla` (hız sıfır), `sil`, `en_yakin`, ışın (karaktere **çarpar**) ve tetikler karakterde de
çalışır; `hiz_ver`/`itme` karakterde **hata** verir (sessizce yok sayılsaydı "neden itilmiyor"
diye aranırdı). Işının `skip_id`'si her türde **tam**: o gövde Jolt filtresiyle yok sayılır. Eski
yaklaşım (çarpınca gövdeyi kuşatan küre kadar ileriden yeniden at) gövdeye bitişik ~1 m'lik bir kör
bölge bırakıyordu; `engine_aksiyon` farkında olmadan buna göre dengelenmişti — düşmanın engel
yoklaması oyuncudan **sekiyordu**. Tam filtreye geçince oyun yeniden ayarlandı (engel yoklaması
yalnız sahne geometrisini engel sayar, vuruş hasarı 34 → 50); ölçüm tablosu oyunun başında. Örnek:
`tulpar/examples/engine_karakter.tpr` (merdiven, tetik, zıplanan duvar; penceresiz kipte kendi
oynar, `[kapi]` satırı iki koşumda aynı). Kapsam dışı: karakterin kendi çarpışma olayları
(sanal temaslar) çarpışma kuyruğuna girmiyor.

**Sahne karakteri:** editörde "Karakter Kontrolcüsü" bileşeni olan varlık sahne yüklenince karakter
olarak doğar (blob v6'dan beri karakter tablosunu yazıyordu, okuyan yoktu). Kapsül yazar konumuna
**ortalı** — gövde bileşeni gibi; `sahne_y(i)` merkezi verir (koddan üretilen karakterde konum ayak
tabanı: iki sözleşme bilerek farklı, biri yazarın yerleştirdiği nesneye, öteki koda uyuyor). Aynı
varlıkta gövde bileşeni de varsa (editörün hazır nesnesi ikisini birden koyuyor) gövde
**doğurulmuyor**: ölçüldü, ikisi birden doğunca iç içe kutu karakteri itti ve 3.00 m'lik yürüme
3.79 m çıktı. Sürmek için `sahne_karakter_yuru(i, vx, vz, zipla)`; betik kancaları ve tetikler sahne
dizinleriyle çalışır. Örnek: `engine_betik_dagitimi`'ndeki "nobetci" (`davranis/nobet.tpr`).

**Ne verilmez (bilinçli):** struct, callback, işaretçi, çıktı parametresi — Tulpar'ın bugünkü FFI'si
taşımıyor. Bunun görünür sonuçları var: (1) **çarpışma olayı geri çağrım değil kuyruktur** — fizik
adımındaki temaslar sabit boy halkaya yazılır, oyun karede okur (2026-09-16); (2) çok değerli sorgular
"hesapla + erişimci" kalıbıyla verilir (`eng_nav_nearest` sonra `eng_nav_near_x/y/z`), çünkü çıktı
parametresi yok; (3) onay kutusu ve kaydırıcı **yeni değeri döndürür**, betik geri yazar;
(4) motor **Tulpar'a geri çağrı yapabilir** ama bunu KENDİSİ kuramaz — köprüyü dil tarafı kurar
(aşağı bak).

**Ne motorda YOK ve bilerek yok:** yol TAKİBİ. Motor yol ARAR (Detour); ajanı yolda yürütmek
`lib/engine.tpr` içinde saf Tulpar'dadır (`ajan_olustur` / `ajan_hedef` / `ajan_ilerlet`). Takip oynanış
politikasıdır — hız, varış yarıçapı, yeniden arama sıklığı her oyunda farklıdır; motora gömmek her oyunu
aynı davranışa mahkûm ederdi. Beğenmeyen bu katmanı kopyalar, motoru değiştirmez. Yol noktaları ajan
başına **kopyalanır**: motorun nokta tamponu tektir, iki ajan aynı karede yol ararsa kopyalamayan bir
tasarım sessizce birbirinin yolunu takip ederdi (kapı bunu ölçüyor — `tests/engine_bridge.test.tpr`).

**Tulpar kitaplığındaki oyun parçaları (2026-09-24).** Köprü düz skaler kalıyor; vektör ve oynanış
yardımcıları `lib/engine.tpr`'de, Tulpar'ın kendisinde:
- `Vec3` (dilin kutusuz struct'ı): `konum(id)`, `yuru_v`, `itme_v`, `isinla_v`, `yon_xz`, `uzaklik_xz`,
  `normal_xz`, `yaw_yonu` / `yon_yaw`, `kameraya_gore`. Bileşenleri tek tek okuyup ayrı değişkende
  tutmak "Gölge Salonları"nda 27 satırdı.
- `yol_yonu(id, hedef)`: navmesh varsa Detour yolunun ilk köşesi, yoksa düz çizgi; önündeki SAHNE
  geometrisinden normal boyunca kayar (köprü varlıkları engel sayılmaz).
- `goruyor_mu(bakan, hedef, yaw, menzil, cos_esik)`: menzil + bakış konisi + görüş hattı.

Hepsinin kapısı `tests/engine_bridge.test.tpr` (`run_vektor`, `run_yol_gorus`). Aksiyon oyunu bunlarla
yeniden yazıldı: 1187 satırdan 729'a; 3200 karelik doğrulama özeti bayt bayt aynı kaldı. Oyun kodu
struct alanına bileşik atama kullanıyor (`dusmanlar[i].can -= 50`); bu TulparLang #344'ten önce sessizce
hiçbir şey yapmıyordu. `tools/tulpar_dogrula.sh` bunu bir sonda programıyla doğrular.

**Arayüz yerleşimi (2026-09-24, yalnız `lib/engine.tpr`; köprü değişmedi).** Anlık-kip widget'ları
(`dugme(ad, x, y, w, h)` …) her düğmenin yerini ister; menü kodu yerleri elle topluyordu
(`y + 70`, `y + 140`) ve pencersiz doğrulama her düğmenin tıklama noktasını ayrı bir globalde
saklıyordu. Kitaplık artık bir **dikey yığın** veriyor: imleç (x, y, genişlik, satır yüksekliği,
aralık) widget'ları alt alta dizer.
- `ui_pencere(baslik, w, h, renk)` ekranda ortalanmış başlıklı panel kurar ve imleci içine koyar;
  `ui_dugme(ad)`, `ui_kaydirici(ad, deger, en_az, en_cok)`, `ui_onay_kutusu(ad, deger)`,
  `ui_etiket(yazi, olcek, renk)` / `ui_etiket_orta`, `ui_bosluk(h)`, `ui_satir(h)` / `ui_ara(a)`
  koordinat almaz. `ui_pencere_bitir()` içerik panele sığmadıysa **UYARI** verir ve gereken
  yüksekliği söyler (panel içerikten ÖNCE çizilir; önceki karenin ölçüsüyle otomatik boy seçilseydi
  ilk karedeki konum farklı olur, o karede istenen test tıklaması ıskalardı). Panelsiz yığın:
  `ui_yerlesim(x, y, w, satir, ara)`. EN ikizleri `ui_window`, `layout_button`, `layout_slider` …
- **Ölçek:** yerleşimdeki her sayı 720p'lik tasarım birimidir, `ui_olcek()` = `yukseklik() / 720` ile
  çarpılır; köprünün fontu da yükseklikle yüklendiği için (1080p'de 28 px) düğme ve yazısı birlikte
  büyür. Koordinatlı widget'lar ham piksel almaya devam eder, onlar için `ui_px(v)`. Dikdörtgenler tam
  piksele yuvarlanır: oranlı tıklama float'ta TAM düşer (izin %25'i 0.25 verir; 0.3 ise
  0.30000001192092896 — float32 izin hesabı, ölçüldü).
- **Adla test tıklaması:** her widget (koordinatlılar da) dikdörtgenini adıyla kaydeder.
  `ui_test_tikla_ad("Basla")`, kaydırıcıda `ui_test_tikla_oran("Ses", 0.25)` (izin payı 12 px:
  `teng_ui_slider`'daki `pad` ile aynı olmalı, `run_yerlesim` ölçer). Kayıt adın **en son** çizildiği
  yeri tutar (Gölge Salonları "Basla"yı menünün çizilmediği karede istiyor; tıklama sonraki karede menü
  gelince tüketiliyor). Hiç çizilmemiş ad, yanlış tür, [0, 1] dışı oran false döner + UYARI +
  `ui_uyari_sayisi()`; kayıt 128 adla sınırlı, dolunca UYARI.

Kapı `run_yerlesim` (konumlar, adla/oranla tıklama; KONTROL: komşu düğme tetiklenmez, ıskalayan ad
tıklama enjekte etmez, taşan pencere uyarır). Kitaplık üç kez bilerek bozuldu (pay 12 -> 10, tıklama
noktası kaydırıldı, ıskalama sessiz yapıldı): üçünde de test kırmızı. Gölge Salonları'nın üç ekranı
bununla yazıldı — koordinat alan widget çağrısı 21 -> 0, kod satırı 49 -> 38; otopilotun menü
kısmı 17 -> 8. Enjekte tıklamalar eskisiyle **kare kare** aynı (k0 Ayarlar, k1 kaydırıcı, k2 Geri,
k3 Başla) ve 3200 karelik `[kapi]` özeti bayt bayt aynı. Kapsam dışı: HUD hâlâ sabit piksel
(2400x1080'de "CAN" yazısı çubuğa sığmıyor), yatay (yan yana) yerleşim yok.

### 8.1 Bir oyunun tam yaşam döngüsü (gerçek çağrı adlarıyla)

`lib/engine.tpr` sarmalayıcıları ve `examples/engine_aksiyon.tpr`'nin akışı:

```tulpar
import "engine";

func main() {
    // 1) Kurulumdan ÖNCE: kalıcı ayarlar okunur, parlama burada açılır
    //    (iç HDR hedefi kurulumda kurulur; kare içinde yalnız eşik/yoğunluk değişir).
    kayit_ac("oyunum_kayit.txt");                  // boş yol HATA; hiç çağırmazsan varsayılan
    float ses_ayari = kayit_oku_sayi("ses", 0.7);  // (TULPAR_ENGINE_SAVE ya da tulpar_kayit.txt)
    parlama(true, 1.0, 0.55);
    if (!motor_ac("Oyunum", 1280, 720)) { print(eng_last_error()); return; }

    // 2) Dünya: ya kodda kurulur, ya editörde hazırlanmış blob'dan gelir.
    gunes(0.4, 1.0, 0.3, 0.9);
    ortam(renk(38, 42, 52));
    if (!sahne_yukle("examples/assets/salon1.sahneb")) { zemin_kur(20, ACIK_GRI); }
    sahne_izle(true);                              // editörde "Derle" -> oyun kendini yeniler
    int oyuncu = kure(0, 1, 0, 0.5, true, KIRMIZI);
    int skor = 0;
    if (ses_var()) { ses_seviyesi(ses_ayari); }

    // 3) Kare döngüsü
    while (calisiyor()) {
        kare_basla();
        float d = dt();
        if (sahne_yenilendi()) { logla("sahne yenilendi"); }

        // girdi: klavye VEYA sanal joystick (yon_x/yon_y ikisini de okur)
        yuru(oyuncu, yon_x() * 5.0, -yon_y() * 5.0);
        if (eylem_basildi() && yerde(oyuncu)) { itme(oyuncu, 0, 6, 0); }

        // sorgu tabanlı oynanış: önde küre sorgusu = vuruş
        Vec3 p = konum(oyuncu);
        int n = yakinlar(p.x, p.y, p.z, 2.0, oyuncu);
        for (int i = 0; i < n; i++) { itme(yakin_id(i), 0, 3, 0); }

        // kamera + HUD
        kamera_takip(p.x, p.y, p.z, 9.0, 4.0, 0.0);
        yazi(t"skor {skor}", 16, 16, 2.0, BEYAZ);

        // menü/ayar: anlık-kip arayüz (aynı kare içinde)
        ui_basla();
        if (dugme("Duraklat", 16, 60, 140, 40)) { logla("duraklat"); }
        ses_ayari = kaydirici("Ses", 16, 110, 200, 28, ses_ayari, 0.0, 1.0);
        ui_bitir();

        kare_bitir();
    }

    // 4) Kapanış: ayar + rekor diske, sonra motor
    kayit_yaz_sayi("ses", ses_ayari);
    kayit_kaydet();
    motor_kapat();
}
```

Pencersiz doğrulama aynı betikle: `TULPAR_ENGINE_HEADLESS=600 TULPAR_ENGINE_OUT=/tmp/x.ppm DISPLAY= ./tulpar oyun.tpr`
(menü akışı da ölçülsün diye enjekte tıklama: `ui_test_tikla(x, y)` ya da koordinatsız
`ui_test_tikla_ad("Basla")`; "Gölge Salonları" ikincisiyle koşuyor).

### 8.2 Hâlâ olmayanlar
- ~~Çarpışma olayı yok~~ — bayattı: çarpışma **kuyrukla** veriliyor ve `<ad>_carpisma` kancası
  var (yukarıda "Ne verilmez" ve §3). Kalan: callback FFI yok — motor Tulpar'ı yalnız dil tarafının
  kurduğu köprüden çağırabiliyor.
- **Ajan / yol takibi köprüde yok**: navmesh **sorgusu** var (`eng_nav_*`, blob'daki bake), ama motorun
  ajan sistemi (kalabalık, kaçınma) dışarı verilmiyor — yolu betik kendisi takip eder.
- Tek motor örneği (global bağlam): iki pencere / iki dünya yok, gerekmedi.
- Kaynak (model) 16, varlık 4096, ses klibi ve arayüz durumu sabit kapasiteli — diziler sabit, 0 ayırma.
- Parlama açıkken pencere yeniden boyutlanırsa iç hedef init ölçüsünde kalır (birleştirme gerilir).

### 8.3 Masaüstünde girdi: fare bir faredir

Masaüstünde (pencere ve editörün gömülü kipi) girdi klavye ve fareden gelir. Dokunmatik
API'leri masaüstünde boş döner: `dokunus_sayisi()` 0, sanal çubuk 0, `eylem()` false.

| ne | masaüstü | dokunmatik (Android ya da `TULPAR_ENGINE_DOKUNMATIK=1`) |
|---|---|---|
| yürü (`yon_x` / `yon_y`) | WASD ve ok tuşları | + sol yarım ekran sürükleme |
| bakış (`eng_look_dx`) | sağ fare tuşu basılıyken yatay sürükleme | sağ yarım ekran sürükleme |
| eylem (`eylem()`) | yok (oyun bir tuşa bağlar) | sağ yarıma kısa dokunuş |
| fare (`fare_x`, `eng_mouse_down`) | var | var |

Eskiden fare parmak 0'dı: masaüstünde sol tıkla sürüklemek sanal çubuğu oynatıyor,
sağ yarıma tıklamak "eylem" sayılıyordu ve fareyle bakış yoktu. Kullanıcı (2026-09-24)
"kontroller garip" dedi. Mobil kontrolleri masaüstünde denemek için taklit hâlâ var:
`TULPAR_ENGINE_DOKUNMATIK=1` fareyi parmak 0 yapar. Kapılar:
`bridge_embedded_game_draws_into_the_editor_channel` (sağ tuş sürükleme bakış verir, sol tık
dokunuş değildir) ve `bridge_embedded_touch_emulation_is_opt_in` (taklit açıkken sol tık
dokunuştur: aynı kontrolün pozitif kontrolü).

## 9. Para: ödüllü reklam + uygulama içi satın alma (2026-10-13, yayın adımı 5)

Play'e hazırlık için **soyut sağlayıcı**, düz skaler ABI'nin içinde: `eng_ads_*` (9), `eng_iap_*` (10),
`eng_store_test*` (2) — 21 satır `SPEC`'te, Tulpar yüzü `engine.tpr`'de (`reklam_kur`, `reklam_goster`,
`satin_al`, `satin_olay`, `satin_bitir`, `satin_geri_yukle`...). Callback yok: **durum sorgusu**
(`eng_ads_state`), **tek seferlik sonuç** (`eng_ads_result`, okununca 0) ve **olay kuyruğu**
(`eng_iap_poll` + `eng_iap_event_product`; 16 yuvalık sabit halka, dolarsa olay düşer, HATA sayılır).
Motor kurulmadan da çalışır; saat her `eng_frame_begin`'de **gerçek** kare süresiyle ilerler (zaman
ölçeği uygulanmaz: reklam oyuncunun saatinde sürer). Ayırma yok, ürün tavanı 8.

**Sağlayıcılar.** Bugün yalnız `"test"` ve `"yok"`. `"admob"` / `"play"` istenirse `false` + bilgi
satırı (hata değil: gerçek sağlayıcı bu derlemede yok). Test sağlayıcısı gerçek SDK'ların oyunu
etkileyen davranışını benzetir:

| benzetilen | Play/AdMob'daki karşılığı |
|---|---|
| yükleme gecikmesi, `yukle=hata` → durum 4 | `RewardedAd.load` / `onAdFailedToLoad` |
| reklam tek kullanımlık (gösterimden sonra durum 0) | `RewardedAd` bir kez gösterilir |
| `reklam=odul` / `iptal` / `hata`, `kapat` | `onUserEarnedReward` / ödülsüz `onAdDismissed` / `onAdFailedToShow` |
| alım → olay 1, oyun ödülü verip `eng_iap_finish` | `acknowledgePurchase` (kalıcı) / `consumeAsync` (tüketilir); **3 gün içinde onaylanmayan alım iade edilir** |
| bitirilmemiş alım geri yüklemede **yeniden** olay 1 | `queryPurchasesAsync` onaylanmamışı da döndürür |
| `satin=bekle` → olay 4, sonra 1 | `PurchaseState.PENDING` (nakit / sonra öde): ödül **verilmez** |
| kalıcı ürün tekrar alınınca olay 7 | `ITEM_ALREADY_OWNED` |
| `sahip=<id>` (yeniden kurulum) | yeni cihazda `queryPurchasesAsync` |

Test sağlayıcıda kalıcı sahiplik kayıt deposunun `_para_test_sahip` anahtarındadır (Play'de Google'da).
Kurallar `TULPAR_ENGINE_PARA_TEST` ya da `eng_store_test` ile verilir. Biçim `yukle=..;reklam=a,b;satin=..;gecikme=s;izle=s;sahip=id,id`.
Liste sırayla döner. Bilinmeyen anahtar ya da değer **HATA** sayar, sessiz varsayılan yoktur.

**Yayın APK'sında test kapalı.** Android'de izin varsayılan olarak kapalıdır. `android_host.cpp` izni
yalnız hata ayıklanabilir APK'da açar (`bridge_store_test_allowed`). Yayın APK'sında
`eng_ads_init("test")` / `eng_iap_init("test")` `false` döner, oyun da düğmeleri göstermez. Sahte reklam
ya da bedava alım oyuncuya hiç görünmez. Debug APK'da kurallar `debug.tulpar.env` ile
`TULPAR_ENGINE_PARA_TEST=...` olarak verilir.

**Politika kancaları.** `eng_ads_init(sağlayıcı, çocuğa_yönelik, en_yüksek_derece)`. Aileler
programındaki bir oyun `çocuğa_yönelik=1` ve `"G"` verir. Gerçek sağlayıcı bunları AdMob
`RequestConfiguration`'a taşır: `setTagForChildDirectedTreatment(TRUE)`, `setMaxAdContentRating(G)`.
Kişiselleştirilmiş reklam istenmez. Ödüllü reklamı **yalnız oyuncu isteyince** göstermek ABI'de
zorlanamaz, oyunun işidir: `eng_ads_show` yalnız `state == 2` iken çağrılır, aksi halde HATA sayar.

**Kapılar:** `tests/test_bridge_para.cpp`, 3 test, Vulkan gerekmez:
- `bridge_para_rewarded_ad_test_provider`
- `bridge_para_iap_purchase_finish_restore`
- `bridge_para_release_gate_and_errors`

Testlerin kendisi bozulma yakalıyor mu diye üç bozma denendi (2026-10-13, masaüstü):
- sonucu tüketmeme
- sahipliği kayda yazmama
- yayın iznini yok sayma

Üçü de ilgili testi kırmızıya çevirdi. Gerçek AdMob / Play Billing burada **ölçülmez**: cihaz, hesap ve
Play Console ürünleri ister. Takma planı `.claude/hikaye/yayin/5_para_entegrasyon.md`'dedir
(JNI köprüsü, Gradle'sız NativeActivity).

## 10. Teşhis raporu: çökme / HATA, ağsız (2026-10-13, yayın adımı 6)

Motor hiçbir şeyi kendiliğinden göndermez. Ağ kodu yok, Data safety formu buna göre "veri toplanmıyor" der.
Akış:

1. **Yazma:**
   - Oyun açılışta `eng_report_setup(sürüm)` çağırır.
   - Oturumun **ilk HATA'sında** ve HATA'lı `teng_shutdown`'da rapor dizinine `tulpar_rapor.txt` yazılır. İçeriği: sürüm, cihaz, hata/uyarı sayısı, son çağrı, son 64 log satırı. Yazım geçici dosya + rename ile yapılır.
   - **Çökmede** `platform/crash` işleyicisi `crash_<pid>_<sinyal>.txt` dosyasını yazar. Çerçevelerden sonra aynı gövde eklenir (`crash_reporter_set_extra`, async-signal-safe: yalnız `write()` ve hazır tamponlar).
2. **Bulma:** sonraki açılışta `eng_report_pending()` önceki oturumlardan kalan en yeni raporun yolunu verir. Bu oturumun raporu sayılmaz.
3. **Paylaşma:** `eng_report_share(yol)` çağrılır.
   - Android'de `ACTION_SEND` + `text/plain` seçicisi açılır (en çok 16 KB metin). Hedefi oyuncu seçer.
   - Dosya URI'si FileProvider ister, NativeActivity manifestinde provider olmadığı için metin olarak gönderilir.
   - Masaüstünde paylaşım yolu yok: `false` döner ve bilgi satırı basılır, dosya yerinde kalır.
4. **Silme:** `eng_report_dismiss(yol)`.
   - Yol yalnızca rapor dizinindeki rapor adı olabilir (`crash_*.txt`, `tulpar_rapor.txt`). Başka bir yol HATA verir ve hiçbir dosyaya dokunulmaz.

**Dizin ve cihaz:**
- Android'de host verir (`bridge_report_host`). Dizin çökme raporlarıyla aynıdır: `externalDataPath`, yoksa `internalDataPath`. Örnek: `/sdcard/Android/data/<paket>/files/`, buradan `adb pull` ile alınır.
- Cihaz bilgisi: üretici, model, Android sürümü, API ve ABI. Seri numarası ve reklam kimliği **okunmaz**.
- Masaüstünde dizin `TULPAR_ENGINE_RAPOR` ya da çalışma dizini, cihaz bilgisi `uname`.
- **Penceresiz koşumda rapor yalnızca `TULPAR_ENGINE_RAPOR` verilirse açılır.** Kapı ve otopilot koşumları oyun dizinine rapor dökmesin diye.

**Ölçülenler:**
- `tests/test_bridge_rapor.cpp`:
  - HATA olmadan dosya oluşmuyor (kontrol).
  - İlk HATA'da surum/cihaz/log satırı dosyada; sonraki setup onu bekleyen buluyor.
  - Paylaşım yolu yokken dosya yerinde kalıyor; sahte paylaşım metni alıyor.
  - Rapor dışı yol HATA veriyor; silme bekleyeni boşaltıyor.
  - Çökme eki gövdesi.
- `tests/test_crash.cpp`: ek gövde yalnızca kurulunca, çerçevelerden sonra ve `=== end ===`'den önce yazılıyor. Fiber kipinde kurulmuyor, satır yok.
- Android'in seçicisi burada **ölçülmez** (cihaz ister).

## 11. Yerel ağ: engellemesiz UDP (2026-10-23, N2a)

**Neden:** ağ 1v1 (oyun TASARIM §21). Aynı Wi-Fi'da sunucusuz, kilit adımlı komut alışverişi. TulparLang'de yalnız engelleyen TCP var (`socket_*`); UDP, yayın, engellemesiz kip ve yerel IP yok. Kilit adım kaybolan pakete kendi protokolüyle (yedek + onay) dayanır, TCP'nin sıralı teslimi bir kayıpta bütün kareleri dondururdu.

**Katmanlar:** `platform/net.{hpp,cpp}` (L0, POSIX + Winsock; Windows'ta `ws2_32`, eklenti bildiriminde `-lws2_32`) ince sarmalayıcı. Tutamaç, kapasite ve sayaçlar köprüde (`bridge/engine_api.cpp`, "Yerel ag"). Motor **kurulmadan da** çalışır (lobi motordan önce açılabilir). `eng_shutdown` bütün soketleri kapatır ve Wi-Fi kilidini bırakır. Böylece aynı süreçteki ikinci oturum (Tuzaklar 8ct) aynı portu yeniden bağlayabilir.

| Tulpar (TR / EN) | eng_* | ne |
|---|---|---|
| `udp_ac(port, yayin)` / `net_open` | `eng_net_open` | 0.0.0.0:port'ta engellemesiz UDP soketi (port 0 = sistem seçer). Tutamaç, 0 = hata. En çok **4** soket |
| `udp_kapat(h)` / `net_close` | `eng_net_close` | kapatır; tutamaç ölür (nesil etiketi: `(nesil<<8)|yuva+1`) |
| `udp_port(h)` / `net_port` | `eng_net_port` | bağlı yerel port |
| `udp_gonder(h, ip, port, yuk)` / `net_send` | `eng_net_send` | tek datagram; `false` = düştü (sayılır) |
| `udp_yayinla(h, port, yuk)` / `net_broadcast` | `eng_net_broadcast` | yerel alt ağın yayın adresine; soket `yayin=1` ile açılmış olmalı |
| `udp_al(h)` / `net_recv` | `eng_net_recv` | bekleyen bir paketi okur (engellemez). `true` ise alanlar aşağıda |
| `udp_son_yuk/udp_son_ip/udp_son_port(h)` | `eng_net_last_*` | "hesapla sonra oku" alanları |
| `udp_yerel_ip()` / `udp_yayin_ip()` | `eng_net_local_ip` / `_broadcast_ip` | Wi-Fi tercihli IPv4 ve `ip | ~maske` (yoksa `""` / `255.255.255.255`). **Ayırır** (getifaddrs): kare içinde değil, lobide çağrılır |
| `udp_sayac(i)` / `net_stat` | `eng_net_stat` | 0 açık, 1 gönderilen, 2 alınan, 3 gönderim düştü, 4 uzun yük reddi, 5 kesik alım düştü, 6 NUL'lu alım düştü, 7 soket tavanı reddi, 8 ölü tutamaç, 9 açılamayan soket, 10 alım hatası |
| `udp_wifi_kilidi(ac)` / `net_wifi_lock` | `eng_net_wifi_lock` | Android `WifiManager.MulticastLock` al/bırak. Masaüstünde `true` (gerekmez) |

**TR adlar `udp_*`, `ag_*` değil.** İlk taslakta `ag_ac` idi. Oyunun N1 ekran açıcısı da `ag_ac()` adını taşıyor ve APK derlemesi `[typecheck] 'ag_ac' ... programin TAMAMINDA golgeliyor` uyarısını verdi. Tulpar'da oyunun fonksiyonu modülünkini bütün programda gölgeliyor. Bu ad çakışması N2a'da ölçüldü; çözmek için ad değiştirildi.

Kare başına alım kalıbı: `while udp_al(h) { yuk = udp_son_yuk(h); ... }`. Bozuk paketler (kesik, NUL'lu) **aynı çağrıda** atlanır, döngü onlarda durmaz.

**Yük metindir (ölçüldü, 2026-10-23, Linux AOT, `engine_gpusuz.test.tpr` run_ag):**
- UTF-8 Türkçe ve ham `chr(255)+chr(128)` baytları gidip geliyor (4 bayt gitti, 4 bayt geldi).
- `"A"+chr(0)+"B"` (3 bayt) karşıya `"A"` (1 bayt) olarak varıyor. Tulpar str'i NUL taşıyabiliyor ama eklenti çağrısı `const char *` veriyor ve C tarafı dizgiyi orada bitiriyor.
- Bu yüzden alımda NUL içeren datagram **düşürülür ve sayılır** (6). Kesilmiş haliyle Tulpar'a gitmez. Protokol metin olmalı (ondalık/onaltılık alanlar).
- Yük tavanı **1200 bayt** (1500 MTU − 28 başlık, parçalanmasız pay). Daha uzunu gönderilmez (4); daha uzun gelen kesilir ve düşer (5).

**Kare içinde ayırma yok:** gönder/al yalnız sistem çağrısı + memcpy (BSS'te sabit yuvalar, 4 × 1201 bayt).

**Android:**
- Soket için `INTERNET` izni gerekir. `apk_derle.sh` `INTERNET=1` (TulparLang `TULPAR_ANDROID_INTERNET=1`).
- Yayın almak için `udp_wifi_kilidi(true)`. Bu `CHANGE_WIFI_MULTICAST_STATE` ister: TulparLang `TULPAR_ANDROID_LAN=1`, `yerel/aab` e0e4200f. `TULPAR_ANDROID_LAN=1` INTERNET'siz verilirse derleme durur.
- İzin yoksa `acquire` SecurityException atar → `false` + logcat'te `Wi-Fi yayin kilidi dustu: asama acquire`.
- Kilit uygulama bağlamından yaratılır, GlobalRef'te durur (etkinlik yeniden yaratılınca da geçerli).
- Yerel IP için `ACCESS_WIFI_STATE` **gerekmez**: getifaddrs kullanılıyor, WifiManager değil.
- **Cihazda ölçülmedi** (N2c).

**Ölçülenler:**
- `tests/test_net.cpp`:
  - ipv4 ayrıştırma; bozuk biçimler reddediliyor (kontrol).
  - Loopback değiş tokuşu; boş kuyrukta -1 (kontrol).
  - Kesilme bayrağı; sığan paket kesik sayılmıyor (kontrol).
  - Yayın: 127.255.255.255 yerel dinleyiciye ulaşıyor. SO_BROADCAST'sız soketin yayını EACCES ile reddediliyor (kontrol).
  - Alt ağ yayını (192.168.1.255) bu makinede **ulaşmadı**, test bunu görünür ATLANDI olarak basıyor. Sebep büyük olasılıkla ufw'nin varsayılan DROP'u (gelen yayın INPUT zincirinden geçiyor), lo serbest.
- `tests/test_bridge_net.cpp`:
  - Değiş tokuş ve sayaçlar.
  - Tavan: 5. soket 0 döner ve sayılır.
  - Nesil: eski tutamaç HATA verir ve sayılır.
  - 1201 bayt reddediliyor, 1200 gidiyor (kontrol).
  - NUL'lu ve uzun ham datagramlar tek recv'de atlanıyor, `A\x01B` teslim ediliyor (kontrol).
  - Kapanış portu bırakıyor; kapanıştan önce aynı port bağlanamıyor (kontrol).
- **İki süreç** (`tulpar/examples/engine_ag_ping.tpr`, kapı `tools/tulpar_dogrula.sh`):
  - 2026-10-23, RTX 5080 makinesi, Linux, 127.0.0.1, 500 ping: kayıp 0. Sıkı yoklamada RTT p50 0.004 ms, p95 0.005 ms, max 0.048 ms.
  - 16 ms kare temposunda p50 16.07 ms; ölçülen artık kare temposu.
  - Pozitif kontrol: yanıtlayıcı yokken 0/5, rc 1.
- **Cihazda ölçülmedi** (N2c): gerçek Wi-Fi gecikmesi, yayın süzme, MulticastLock.

## 11.1 Kilit adım (lockstep) çekirdeği (2026-11-04, F6)

Küp-küre'nin ağ 1v1'inde (N2b/N2c, telefon ↔ masaüstü ölçüldü) Tulpar'da yazılmış çekirdeğin motora taşınmış
hali: `sim/lockstep` (L4, ağsız, saatsiz, ayırmasız; zaman ms olarak dışarıdan) + `teng_ls_*` düz ABI.
**Taşıma oyunda kalır:** motor paketi metin olarak verir, oyun kendi ön ekiyle `eng_net_send`'e koyar; gelen
G paketini `kilit_al`'a verir. Lobi, el sıkışma, kayıp/gecikme taklidi, bekleme perdesi, kopma kuralı ve rapor
biçimi oyunun işidir. Motor kurulmadan da çalışır; `teng_shutdown` oturumu kapatır.

```tpr
kilit_basla(koltuk, gecikme, grup, oturum, 30, bayrak)   // bayrak 1 çevrimiçi, 2 sıra ters (pozitif kontrol)
int n = kilit_kare();                                    // grup hazırsa grup, değilse 0
for (int k = 0; k < n; k++) {
    int c = kilit_vade();                                // bu tik'in komutları, kanonik sıra
    for (int i = 0; i < c; i++) { uygula(kilit_vade_koltuk(i), kilit_vade_tur(i), kilit_vade_a(i), kilit_vade_b(i)); }
    kilit_tik_sonu(ozet);                                // her 30 tik'te özet saklanır + karşılaştırılır
}
fizik_adim(n);
udp_gonder(h, ip, port, "ONEK " + kilit_paket());        // her kare bir paket
```

| kural | ne |
|---|---|
| yerel komut | `kilit_komut(tur, a, b)` → tik `tick + gecikme`; kendi kuyruğu + (çevrimiçi) gönderim günlüğü. Koltuk başına bir tik'te en çok 20; aşan **düşer**, -1 + HATA |
| kare | çevrimiçi: grubun karşı taraf komutları kesinse `grup`, değilse 0 (ayrışmadan sonra hep 0). >0 ise yerel komutlar `tick + n - 1 + gecikme`'ye kadar kapanır |
| sıra | her tik koltuk 0 sonra 1 (iki eşte aynı, kimin yerel olduğundan bağımsız) |
| paket | `G <oturum> <onay> <ilk> <son> <öztik0> <öz0> <öztik1> <öz1> [<tik>:<tur>:<a>:<b> ...]`; onaylanmamış bütün tikler (yedek). **`son` = paketin TAM taşıdığı son tik**: 60 komut ya da bayt tavanı bir tik'in ortasına düşerse `son` o tik'in öncesine iner, alan `son`'dan büyük tik'li komutu almaz |
| alım | 1 yeni, 0 yedek, -1 boşluk (aradaki kayıp; sonraki yedek kapatır), -2 başka oturum, -3 bozuk, -4 kapalı |
| özet | `hash_every`'nin katı tik'lerde; ilk fark `kilit_ayrisma()` + HATA |
| RTT | yerel tik'in **ilk** gönderildiği an → karşının onayının o tik'e ulaştığı an (1 ms'lik histogram) |

`kilit_sayac(ne)`: 0 paket, 1 alınan, 2 yedek, 3 boşluk, 4 bozuk, 5 başka oturum, 6 uzak komut, 7 yerel komut,
8 düşen, 9 özet karşılaştırma, 10 bekleme karesi, 11 RTT örnek, 12 RTT azami, 13 RTT p50, 14 RTT p95, 15 yerel
son kesin tik, 16 uzak son kesin tik, 17 karşının onayı, 18 özet sayısı, 19 gönderim günlüğü.

**Ölçülenler** (2026-11-04, RTX 5080 makinesi):
- `tests/test_lockstep.cpp`, iki eş tek süreçte, belirlenimli kanal, sıra-duyarlı oyuncak sim:
  - Kayıpsız 1500 kare: 50/50 özet karşılaştırması aynı, her uzak komut tam bir kez.
  - %15 kayıp + 3 kare gecikme + sıra bozma, grup 2: 475 paket düştü, 65 özet aynı, yedek kayıpları kapattı.
  - 30 kare boyunca kare başına 25 komut (4 kare gecikme): 55 kesik paket, ayrışma yok.
  - **Bulgu:** ilk sürüm (oyundaki protokolle aynı) tavan tik ortasına düşünce `son`u yine tam yazıyordu, alan
    eksik komutla tik'i kesin sayıp tik 60'ta ayrıştı. Oyunda tek tik'te 60'tan çok komut birikmediği için
    görülmemişti (TUZAKLAR 8dn).
  - Pozitif kontroller: yolda bir komut bozulunca iki eş de tik 120'de ayrışmayı görüyor; bir eş sırayı ters
    uygulayınca tik 30'da.
- `tests/test_bridge_net.cpp`: düz ABI gidiş-dönüş, paket metni biçimi, kanonik sıra; karşının özeti farklıyken
  `teng_ls_desync_tick` ve HATA (kontrol).

## 12. Arayüz alfa titretmesi (2026-11-04, E1c)

`resim_titret(r, true)` / `image_dither` (`eng_image_dither`): resmin **harmanlı** arayüz çizimlerinde alfa,
fragment başına ±0.5/255 oynatılır. Gürültü IGN'dir ve ekran pikseline bağlıdır, yani kareden kareye
kıpırdamaz. Düşük alfalı geniş yumuşak geçişlerde (ışıltı, gölge) 8 bitlik hedefin halka çizmesini kırar
(TUZAKLAR 8do).

- Varsayılan kapalı. Opak çizimde etkisizdir. Alfa 0 olan piksele dokunmaz.
- Bayrak resmin malzemesinde durur, grup başına bir push sabiti yazılır (`ui.frag`'de `v_encode` = kodla + 2 × titret).
- Kapı `bridge_ui_image_dither_breaks_bands_default_unchanged`: alfa rampası koyu zeminde, en uzun düz koşu
  37 → 13 px. Ortalama ton değişmiyor (46.284 → 46.298). Varsayılan bayt bayt aynı, resmin dışı aynı.
  Kontrol: titretmesiz koşu ≥ 12 px.

### 12.1 Resim döndürme / pivot / ayna (2026-12-04, F3)

| Tulpar (TR / EN) | köprü | ne yapar |
|---|---|---|
| `resim_dondur(r, x, y, w, h, aci, renk)` / `image_rotate_e` | `eng_image_rot` | merkez etrafında döndürür (derece, ekranda **saat yönü**) |
| `resim_ayna(r, x, y, w, h, ayna, renk)` / `image_flip_e` | `eng_image_rot` | ayna: 1 yatay (sola bakan karakter), 2 dikey, 3 ikisi |
| `resim_ciz_don(r, x, y, w, h, aci, pivot_u, pivot_v, ayna, renk)` / `image_draw_rot_e` | `eng_image_rot` | pivot kutuya göreli: 0.5,0.5 merkez, 0,0 sol üst köşe; 0..1 dışı da olur (yörünge) |
| `resim_hucre_don(r, i, x, y, w, h, aci, pivot_u, pivot_v, ayna, renk)` / `image_cell_rot_e` | `eng_image_cell_rot` | atlas hücresi (`resim_izgara`) aynı kurallarla |

- Ayna dönmeden **önce**, resmin kendi eksenlerinde uygulanır (UV takası).
- Açı 0 + ayna 0, `resim_ciz` / `resim_hucre` ile **bayt bayt aynı** yoldan çizilir.
- Renderer dörtgeni pivot etrafında döndürür (`Renderer::ui_quad_rot`). Opak öne alma, atlas gruplama ve tam ekran
  denetimi döndürülmüş şeklin **sınır kutusunu** kullanır (TUZAKLAR 8fh).
- **Kırpma** (`kirp_ac`): döndürülmüş dörtgen eksen hizalı kutuyla kesilemez, çünkü kesit çokgen olur. Tamamen dışarıda
  kalan çizilmez. Kutuyu **kısmen** aşan kesilmeden çizilir, `kirpma_sayaci(2)` sayar ve oturumda bir kez log düşer.
- Sonlu olmayan açı / pivot ya da 0..3 dışı ayna HATA verir, çizim olmaz.
- Kapı `bridge_ui_image_rotate_pivot_flip` (piksel, penceresiz) şunları ölçer:
  - 0/360 derece bayt bayt aynı; 90 derece saat yönü (ters yön kontrol).
  - Ayna 1/2/3; pivot (0,0); 45 derecede köşe boş, baklava ucu dolu.
  - Harmanlı dikdörtgenin önünde opak döndürülmüş resim üstte; atlas gruplamada sıra korunur.
  - Kırpma sayaçları; üç hata yolu.
  - Bozmalar: döndürülmemiş kutu (öne alma 1, gruplama 1 kontrol) ve ters dönüş yönü (3 kontrol) kırmızı.
- Tulpar tarafı: `engine_bridge.test.tpr` "resim dondur" (TR + EN sarmalayıcılar; geçersiz ayna ve ızgarasız hücre HATA).


## 13. 3B ses ve HRTF (2026-11-04)

Karıştırıcının uzamsal yolu (mesafe sönümü, sabit-güç panlama, kafa gölgesi,
oklüzyon) köprüde yoktu: oyunlar yalnız düz ses çalabiliyordu. Dört fonksiyon:

| Tulpar | C | ne yapar |
|---|---|---|
| `cal_3b(klip, x, y, z, seviye, dongu)` | `eng_audio_play_3d` | dünya konumunda çal → ses id'si |
| `ses_konum(id, x, y, z)` | `eng_audio_position` | hareket eden kaynağı taşı |
| `dinleyici(x, y, z, bx, by, bz)` | `eng_audio_listener` | elle dinleyici; bakış (0,0,0) → yeniden KAMERAYI izle |
| `ses_3b(en_yakin, en_uzak, hrtf)` | `eng_audio_3d` | SONRAKİ 3B seslerin sönüm aralığı + HRTF |

- **Dinleyici varsayılan olarak kamera**: her kare `eng_camera`'nın göz/hedefi
  (yukarı +Y). Elle verilince kamera takibi kapanır.
- **HRTF** (`audio/hrtf.hpp`, MIT KEMAR compact): kaynak başına, `ses_3b(..., true)`
  sonrası çalınanlarda. Panlamanın taşıyamadığı ön/arka ve yükseklik ipucu gelir;
  düzey farkı (ILD) frekansa bağlıdır — 300 Hz'de sağ/sol 1.7x, 3 kHz'de 2.6x
  (ölçüldü, `bridge_audio_3d_direction_follows_listener`). Bedel ses başına ~40 ns/kare
  (RTX 5080 makinesi; telefonda ölçülmedi).
- Kapanış satırı: `kapanis (3B ses): N cal (HRTF|panlama), dinleyici elle|kamera, HRIR degisimi K blok`.
- Kapı `bridge_audio_3d_direction_follows_listener`: +X sağda, taşınınca solda,
  kamera +X'e bakarken -X'teki ses arkada (iki kanal yakın — panlama ön/arkayı
  AYIRAMAZ), HRTF'de 3 kHz sağ > 2x sol, geçersiz aralık HATA. KONTROL: düz ses iki
  kanalda eşit.

## 14. Warlords of Era ekleri (2026-11-08): HTTP(S), kirpma, metin girisi, kare hizi

Ilk cevrimici yonetim oyunu (Warlords of Era) motorda dort eksik buldu (oyun deposu `PLAN.md` §3, M1–M5).

| ek | API (Tulpar) | sozlesme | kapi |
|---|---|---|---|
| **HTTP(S) istemcisi** (M1a/M1b) | `http_istek` / `http_durum` / `http_kod` / `http_govde` / `http_hata` / `http_birak` (`eng_http_*`) | Engellemez: istek kuyruga, motorun TEK is parcacigi `platform::http_exchange` ile yapar; 8 yuva, istek govdesi 64 KB, yanit 1 MB (statik tampon, ayirma yok). Tutamac nesil etiketli: birakilan tutamac HATA + 0. Connection: close, Content-Length + chunked; yanit tampona sigmazsa HATA (kesik govde basari verilmez). **https**: vendored mbedTLS 3.6.8 LTS (`third_party/mbedtls`, Apache-2.0), sertifika + ad dogrulamasi ZORUNLU; kok paket `TULPAR_CA_BUNDLE` > Linux paket yollari > Android `/system/etc/security/cacerts`; bulunamazsa HATA (dogrulamasiz baglanti yok). `platform::http_tls_ca_set` kok zinciri degistirir (sertifika pinleme / test). | `platform_http_url_parse`, `platform_http_exchange_against_local_server` (uzunluk, chunked, 404, tasma, red), `bridge_http_queue_is_async_and_handles_die`, `platform_https_verifies_certificate_and_name` (testin kendi mbedTLS sunucusu: guvenilen kok A -> 200; KONTROL kok B -> red, KONTROL ad uyusmaz -> red). `TULPAR_HTTPS_ONLINE=1` ile https://example.com (2026-11-08: 200, 577 bayt). |
| **Kirpma** (M2) | `kirp_ac(x, y, w, h)` / `kirp_kapat()`, `kirpma_sayaci(0|1)` | HUD komutu (tur 3/4), flush'ta `Renderer::ui_clip`: her dortgen CPU'da kutuya kesilir, UV orantili daralir (eksen hizali dortgenlerde kesin; boru hatti/scissor ve batch degismez). Ic ice 8, kesisim. Dokunma alanlari kirpilmaz (cagiran yok sayar). Kare sonunda acik kalan kirpma HATA. | `renderer_ui_clip_cuts_quads_and_uv`: 200x100 dikdortgen 60x40 kutuda tam 2400 px; kutu disindaki dortgen uretilmez (sayilir); KONTROL kirpmasiz 20000 px. |
| **Metin girisi** (M3) | `metin_girisi(ac)`, `metin_uygula(eski)`, `metin_enter()`, `metin_enjekte(s)` | Android: motorun Java sinifi `Klavye` (2026-11-12) etkinlige gorunmez bir metin duzenleyici ekleyip klavyeyi ona acar; yazilanlar (commitText, oneri/composing metni sil+yaz olarak, deleteSurroundingText, editor eylemi = Enter) kod noktasi kuyruguna duser, kopru her karede bosaltir. Eskiden `ANativeActivity_showSoftInput` idi: NativeContentView metin duzenleyici olmadigi icin bircok cihazda klavye HIC acilmiyordu (WoE kullanici telefonu; emulator API 31 `mInputShown=false`). Sinif APK'da yoksa eski yola duser. Fiziksel tus olaylari yine JNI `KeyEvent.getUnicodeChar` ile. Klavye yatayda tam ekran olmaz (IME_FLAG_NO_EXTRACT_UI). Masaustu: GLFW char + silme/enter kenari. `metin_uygula` silmeyi UTF-8 guvenli uygular (TulparLang `"\b"`yi 'b' okur — betik kontrol karakteri karsilastirmaz). Penceresiz: `metin_enjekte("abc<SIL>d<ENTER>")`. Olculen (emulator API 31, Gboard): alana dokununca klavye acildi (`mInputShown=true`), 3 silme + "kak" yazildi, ✓ klavyeyi kapatip girisi bitirdi. | Oyun deposunda `tools/ag_dogrula.py`: ferman metni enjekte -> sunucuya UTF-8 "Merhaba dünya!" ulasir. |
| **Kare hizi siniri** (M5) | `kare_hizi_siniri(fps)`, `kare_hizi_uyku(0|1)` | Kare basinda kalan sure kadar uyunur (pencerede); penceresizde uyunmaz, sayilir. 0 kapali. | Oyun otopilotu `fps=30` ve uyku sayaci. |
| Kapasite | — | `kMaxImages` 32 -> 96 (renderer doku havuzu 128, sahneyle ortak), `kMaxHud` 1024 -> 4096, `engine.tpr _UI_KAYIT_MAX` 128 -> 512. | — |

Windows linki `-lbcrypt` alir (mbedTLS entropisi BCryptGenRandom). Android arsiv listesine `engine_mbedtls` eklendi
(`tools/build_bridge_android.sh`, `ANDROID_LIBS`). Cihazda olculdu (2026-11-09, emulator API 37): Android cacerts
dizininden kok yukleme + gercek sunucuya https 200 (oyun deposu `tools/android_ag_dene.sh HTTPS=1`).

## 15. Yerel bildirim ve baglanti acma (WoE M6, 2026-11-09)

Yonetim oyununda olaylar oyuncu uygulamada degilken biter (insaat, egitim, sefer). Motor bunlari **bildirim
cubuguna** yazar; oyun ne zaman yazacagina kendisi karar verir (Warlords of Era `ag/bildirim.tpr`: `arka_planda()`
iken durum farki).

| ABI | Tulpar | Davranis |
|---|---|---|
| `teng_notify(baslik, metin, id)` | `bildirim_gonder` / `notify` | Android: `Notification.Builder` + `NotificationManager.notify`; kanal `tulpar_oyun` (API 26+, IMPORTANCE_DEFAULT); kucuk simge uygulama simgesi (yoksa `android.R.drawable.ic_dialog_info`); dokununca uygulama acilir (`getLaunchIntentForPackage`, `PendingIntent.FLAG_IMMUTABLE`). Ayni `id` oncekinin yerine gecer. Bos baslik / `id < 0` HATA. Izin yoksa **gondermeden** 0 (Android izinsiz `notify`'i sessizce yutar; yanlis "gonderildi" olmasin diye once izin bakilir). Masaustu: bilgi satiri + sayac, 1. |
| `teng_notify_permission(sor)` | `bildirim_izni` / `notify_permission` | 1 = izin var (API 33+ `checkSelfPermission(POST_NOTIFICATIONS)` ve `areNotificationsEnabled`). `sor=1` ve izin yoksa `Activity.requestPermissions` (oyun thread'inden; sonuc asenkron, oyun sonra yeniden bakar). Masaustu 1. |
| `teng_notify_stat(0..5)` | `bildirim_sayac` | 0 gonderilen, 1 basarisiz, 2 izin sorgusu, 3 izin istegi (4/5 zamanli: §15.1). |
| `teng_notify_last()` | `bildirim_son` | Son gonderilenin `baslik|metin` ozeti (penceresiz dogrulama). |

Manifest izni derleyiciden: `tulpar.toml [android] bildirim = true` ya da `TULPAR_ANDROID_BILDIRIM=1` (TulparLang
`dil/kacis-duzeltmeleri`, PR #496; varsayilan kapali). Host yolu `bridge_notify_host(post, permission)`
(`bridge/bridge_host.hpp`); testler sahte host verir.

Sinirlar: **uzak (push) bildirim degil** (FCM, Gradle + Google hesabi ister): sunucuda olup istemcinin bilmedigi
olay (gelen saldiri) icin arka plan yoklamasi (§15.2) ve FCM (§15.3) var. Oyun arka plandayken kare dongusu `HostPoll::NoWindow` ile surdugu icin surec
yasadikca olaylar yakalanir; surec olurse zamani BILINEN olaylar icin §15.1.

Olculen: `tests/test_bridge_net.cpp bridge_notify_desktop_and_host_paths` (masaustu yolu, sahte host izin var/yok,
gecersiz girdi host'a ulasmaz). Cihaz (emulator API 37, oyun deposu `tools/android_dene.sh`): otopilot turunda 3
bildirim `dumpsys notification`'da (Insaat bitti / Egitim bitti / Savas raporu geldi); POZITIF KONTROL
`BILDIRIM_IZIN=0` (izin geri alinir) -> 0 bildirim, kapi KIRMIZI, log "bildirim GOSTERILMEDI — izin yok". Izin
istegi oyun thread'inden sistem penceresini acti ("Allow Warlords of Era to send you notifications?"), "Allow"
sonrasi `granted=true`.

### 15.1 Zamanli bildirim (WoE, 2026-11-10)

Insaat, egitim, sefer varisi gibi olaylarin bitis zamani istemcide bellidir. Oyun arka plana gecince bunlari
sisteme birakir; surec oldurulse de (oyuncu son uygulamalardan kaydirdi, sistem bellek icin oldurdu) bildirim gelir.

| ABI | Tulpar | Davranis |
|---|---|---|
| `teng_notify_at(baslik, metin, id, sn)` | `bildirim_zamanla` / `notify_at` | `sn` saniye sonra (1..2592000) bildirim. Ayni `id` oncekinin yerine gecer. Bildirim kimligi de `id`: oyun ayni olay icin `teng_notify`'da ayni kimligi kullanirsa (surec yasiyorsa once o yazar) cift bildirim olmaz. Bos baslik / `id < 0` / gecersiz `sn` HATA, host'a ulasmaz. Izin yoksa ya da APK'da alici yoksa 0. |
| `teng_notify_cancel(id)` | `bildirim_iptal` / `notify_cancel` | Iptal; `id < 0` hepsi. Doner: iptal edilen kayit sayisi. |
| `teng_notify_due(id)` | `bildirim_kalan` / `notify_due` | Kalan saniye; kayit yoksa (kurulmadi, gosterildi, iptal) -1. |
| `teng_notify_stat(4/5)` | `bildirim_sayac` | 4 kurulan zamanli, 5 iptal edilen. |

**Android:** Java alicisi `dev.tulparlang.engine.ZamanliBildirim` (`platform/android/java/`). `kur` kaydi
SharedPreferences'a (`tulpar_zamanli`) yazar ve `AlarmManager.setAndAllowWhileIdle(RTC_WAKEUP)` kurar. Bu alarm
kesin degildir: `SCHEDULE_EXACT_ALARM` izni istemez, Doze'da birkac dakika kayabilir. Suresi gelince sistem aliciyi
(gerekirse sureci yeni baslatip) uyandirir. Alici bildirimi `teng_notify` ile ayni kanal, simge ve "dokununca ac"
niyetiyle kendisi kurar, kaydi siler; Tulpar kodu kosmaz. Yeniden baslatma alarmlari siler: alici
`BOOT_COMPLETED` / `MY_PACKAGE_REPLACED`'de kayitlari yeniden kurar, suresi gecmisleri hemen gosterir. Alici disa
acik degil (`exported=false`); PendingIntent ve sistem yayini (system uid) yine ulasir. Sinif ve manifest
parcalari (alici + `RECEIVE_BOOT_COMPLETED`) APK'ya motorun Java paketiyle girer (`tools/android_google.py`,
`MOTOR_*`). Paket yoksa `teng_notify_at` 0 doner, oyun surecteki `teng_notify` ile yetinir. Kopru sinifi
etkinligin sinif yukleyicisinden bulur (§16 ile ayni).

**Masaustu:** bildirim cubugu yok. Motor kendi tablosunda (64 kayit) tutar; suresi gelen kayit bilgi satiri
yazilip silinir. Boylece `teng_notify_due` Android'deki gibi -1'e doner ve oyun ayni kodla penceresiz dogrulanir.
Host yolu `bridge_notify_sched_host(at, cancel, due)`; testler icin `bridge_notify_test_clock(sn)`.

Olculen: `tests/test_bridge_net.cpp bridge_notify_scheduled_paths`. Kapsam: masaustu tablosu test saatiyle (kur,
yerine gecme, suresi gelince silinme, tek/hepsi iptal), sahte host, gecersiz girdinin host'a ulasmamasi.
Cihazda (emulator API 37, 2026-11-10; oyun deposu `tools/android_dene.sh`):
- Oyun #999'u 30 sn sonraya kurdu, betik `am kill` ile sureci oldurdu (`pidof` bos), bildirim 53 sn sonra geldi.
- POZITIF KONTROL `ZAMANLI=-30` (kurulup hemen iptal): gelmedi, kapi KIRMIZI.
- Yeniden baslatma: 150 sn'lik kayit, emulator `adb reboot` ile 66. sn'de yeniden basladi, bildirim 208. sn'de geldi.

**Baglanti ac** (`teng_open_url(url)` / Tulpar `baglanti_ac`, `teng_open_url_stat`): Android'de
`Intent(ACTION_VIEW, Uri.parse(url))` ile sistem tarayicisi. Yalniz `http://` ve `https://`, kontrol karakteri yok,
<= 2048 bayt — adres sunucudan gelebilir; `intent:` / `javascript:` / `file:` HATA ve host'a ulasmaz. Masaustunde
tarayici ACILMAZ (penceresiz testler tarayici baslatmasin): bilgi satiri + 0, oyun adresi ekranda gosterir. Ilk
kullanici: Warlords of Era "Google ile bagla" (OAuth cihaz akisi; `google.com/device`). Olculen:
`bridge_open_url_scheme_guard` (sahte host; 7 kotu adres reddedildi); emulatorde (oyun deposu
`tools/android_ag_dene.sh`) Chrome on plana geldi (`topResumedActivity=...ChromeTabbedActivity`) ve oyun arka
planda sunucuyu yoklayip baglamayi tamamladi.

### 15.2 Arka plan yoklamasi (WoE, 2026-11-12)

Uzak (push/FCM) bildirim Firebase projesi + Google hesabi ister; yok. Sunucuda olup istemcinin bilmedigi olay (gelen
saldiri) icin `ZamanliBildirim` alicisi oyun kapaliyken sunucuyu araliklarla **yoklar**. Yeni ABI yok: oyun kayit
dizinine (goreli yol; Android'de motorun calisma dizini `files/assets`) `tulpar_yoklama.json` yazar:

```json
{"surum": 1, "url": "https://ornek/api/uyarilar", "govde": {"jeton": "...", "dil": "tr"}, "aralik_sn": 900}
```

Alici `govde`'yi `url`'ye POST eder; yanit `{"bildirimler": [{"id", "baslik", "metin"}]}`. Her biri `teng_notify`
ile ayni kanal ve "dokununca ac" niyetiyle gosterilir; ayni `id` 24 saat icinde bir kez (SharedPreferences `y<id>`).
Oyun on plandaysa gosterilmez (oyun kendisi yazar). Zincir: her `teng_notify_at` kurulumunda ve `BOOT_COMPLETED`'da
alarm (kurulu degilse) `aralik_sn` sonraya kurulur (`setAndAllowWhileIdle`, kesin degil; Doze'da uzar); her yoklama
bir sonrakini kurar. Ayar dosyasi silinir/bosaltilirsa zincir durur. "Kurulu mu" sorusu kaydedilen zamana bakar:
PendingIntent alarm tetiklendikten sonra da sistemde kalir (ilk surumde zincir bu yuzden yeniden kurulmuyordu).
`https://` HttpsURLConnection ile; `http://` (yerel test sunucusu, emulator `10.0.2.2`) duz soketle — Android'in
cleartext yasagi HttpURLConnection'a uygulanir. Logcat (`tulpar`): `yoklama: N bildirim`, `yoklama: X sn sonra kuruldu`.

Paket: sinif `tools/android_google.py hazirla` ile `yapi/tulpar-ext/android/google/classes.dex`'e girer (oyunun APK'si
hazir paketi kullanir: Java degisince `hazirla` yeniden kosulmali).

Olculen (emulator API 31, oyun deposu `tools/android_uyari_dene.sh`, 2026-11-12): oyun sunucuya girip ayari yazdi,
ana ekrana atildi, surec `am kill` ile olduruldu, rakip saldirdi; "You are under attack! — Bozkurt's army arrives in
3 min" bildirimi geldi (iki ardisik tur TAMAM). POZITIF KONTROL `POZITIF=1` (saldiri yok): yoklama kostu
(`0 bildirim`), bildirim gelmedi, KIRMIZI.

### 15.3 Firebase Cloud Messaging — anlik uzak bildirim (WoE, 2026-11-12)

§15.2'nin yoklamasi 15 dk'ya kadar gecikir. Anlik bildirim icin FCM (Firebase Spark plani: ucretsiz). Gradle ve
google-services eklentisi yok; yeni ABI yok:

- `tools/android_google.py` giris profiline `com.google.firebase:firebase-messaging` (kilitli agac) ve motorun
  `Fcm` saglayicisini ekler (`provider`, `initOrder 90`, disa kapali). Saglayici her surec basinda oyunun APK
  varliklarindaki `firebase.json`'u okur — `{"proje", "gonderici", "uygulama", "api_anahtari"}` (google-services.json
  alanlari) — ve Firebase'i ELLE baslatir. Dosya yoksa hicbir sey yapmaz (FCM kullanmayan oyun etkilenmez; Firebase'in
  kendi FirebaseInitProvider'i kaynak dizgeleri olmadigi icin sessizce atlar).
- Jeton calisma dizinine (`files/assets/tulpar_fcm.txt`, §15.2 ile ayni yer) yazilir; oyun okuyup kendi sunucusuna
  birakir. Surec her basladiginda yeniden alinir (yenilenen jeton dosyaya duser).
- Gosterim: sunucunun `notification` yuklu mesajlari oyun arka plandayken / surec olmusken Firebase'in
  FirebaseMessagingService'i bildirim cubuguna yazar; mesajda `android.notification.channel_id = "tulpar_oyun"`
  (motorun kanali) onerilir. On plandaki oyun mesaji gormez (olayi kendisi gosterir).
- Gonderme sunucu isi: FCM HTTP v1, hizmet hesabiyla OAuth (RS256). WoE'de Tulpar sunucusu yan konteynere
  (`sunucu/fcm`, google-auth) iletir.
- Paketleyici duzeltmeleri: ayni `service` birden cok kutuphanede tanimliysa meta-data cocuklari birlesir (Firebase
  `ComponentDiscoveryService` kayitcilari; yoksa "Firebase Messaging component is not present"); oyunun manifestinde
  zaten olan izinler ikinci kez yazilmaz. FCM ek izinleri: `ACCESS_NETWORK_STATE`, `WAKE_LOCK`,
  `com.google.android.c2dm.permission.RECEIVE`.

Olculen (emulator API 31, Google Play hizmetli imaj, 2026-11-12, oyun deposu `tools/android_uyari_dene.sh`):
`fcm: jeton yazildi (142 karakter)`, oyun jetonu yerel test sunucusuna kaydetti (`fcm_jeton` tablosunda 1 satir).
Gercek gonderim, hizmet hesabina projede "Firebase Cloud Messaging API Admin" rolu verilince olculecek.

## 16. Google ile giriş — yerli hesap seçici (WoE, 2026-11-09)

`eng_google_signin(client_id)` Android'de Google'ın **alttan açılan hesap seçicisini** (Credential Manager,
"Sign in with Google") açar; Chrome açılmaz. `client_id` sunucunun Google Cloud **"Web uygulaması"** istemci
kimliğidir: seçici ona (aud) bir `id_token` (JWT) verir, oyun onu sunucuya yollar, **sunucu Google'da doğrular**
(`oauth2.googleapis.com/tokeninfo`). İstemcide doğrulama yok, istemcide gizli yok.

- Durum (`eng_google_state`): 0 boş, 1 sürüyor, 2 tamam (`eng_google_token`), 3 vazgeçildi, 4 hata
  (`eng_google_error`), 5 cihazda hesap yok, 6 kullanılamaz. `eng_google_signin` -1 dönerse (masaüstü, APK'da
  paket yok) oyun tarayıcı yoluna düşmeli. Google'ın yapılandırma reddi ("[16] Account reauth failed": paket adı
  / SHA-1 Google Cloud'daki **Android** istemcisinde kayıtlı değil) de 3 gelir; metinde "by the user" yoksa
  oyuncu vazgeçmemiştir.
- **Java**: `platform/android/java/dev/tulparlang/engine/GoogleGiris.java`. NativeActivity'de Java yok; sınıf
  APK'ya `tools/android_google.py` ile girer: Maven'dan kilitli (`tools/android_google.kilit`, sha256)
  androidx.credentials 1.6.0 + play-services-auth + googleid 1.2.1 (52 kütüphane) → R8 ile tek `classes.dex`
  (~0,8 MB), kütüphane kaynakları aapt2 ile derlenir. R sınıfları dex'e GİRMEZ: kaynak kimlikleri ancak oyunun son
  `aapt2 link`'inde belli olur — TulparLang `android/package_apk.sh` staging'deki `android_lib/`'i görünce
  kaynakları `-R` ile bağlar, `--extra-packages` ile R'yi son kimliklerle üretir, javac + d8 ile kütüphane
  dex'ine katar.
  - `tools/android_google.py hazirla` → `yapi/tulpar-ext/android/google/`
  - `tools/android_google.py ekle STAGE` → manifest `hasCode="true"` + kütüphane bileşenleri (HiddenActivity,
    SignInHubActivity, androidx.startup ...) + `android_lib/`. Biyometri izinleri yazılmaz.
- **JNI**: NativeActivity'nin yerel iş parçacığındaki `FindClass` uygulama sınıflarını görmez; sınıf
  etkinliğin `getClassLoader()`'ından yüklenir (GlobalRef). Yerel geri çağrı kaydı yok: `basla / durum / jeton /
  hata / sifirla` statik yöntemleri yoklanır.
- Masaüstü: hesap seçici yok (-1/6). Penceresiz doğrulama için `TULPAR_ENGINE_GOOGLE_SAHTE=<id_token>` verilirse
  `eng_google_signin` anında 2 + o jeton (Android'de yok sayılır).
- Kapı `bridge_google_signin_paths` (masaüstü -1/6, sahte jeton, sahte host: sürüyor → tamam / vazgeçildi,
  geçersiz istemci kimliği host'a ulaşmaz). Ölçüm (2026-11-09, API 37 emülatör, Google hesabı açık): seçici
  "Choose an account — to continue to Warlords of Era" açıldı; sahte istemci kimliğiyle hesaba dokununca
  `GetCredentialCancellationException: [16] Account reauth failed` JNI'den oyuna ulaştı, oyun tarayıcı yoluna
  düştü ve turu tamamladı. Gerçek istemci kimliğiyle `id_token` yolu kullanıcı Google Cloud'u kurunca ölçülecek.

## 17. Google Play Oyunlar — giriş + kayıtlı oyun (Küpler ile Küreler, 2026-11-10)

Oyuncunun ilerlemesi Play Games Services v2 **kayıtlı oyun** (Snapshots) ile oyuncunun Drive'ındaki gizli
uygulama klasörüne yazılır; Play yönetir. Sunucu yok, istemcide gizli yok, oyun kimden ne aldığını bilmez
(yalnız Play'in verdiği görünen ad). §16'dan farkı: id_token / sunucu doğrulaması yok; giriş Play Oyunlar
hesabıdır ve v2'de çoğu cihazda **kendiliğinden** açıktır.

- Tulpar: `oyunlar_giris(etkilesimli)` (0 sessiz sorgu = isAuthenticated, 1 Play'in giriş penceresi) → 1
  başladı, 0 sürüyor, -1 bu platformda / APK'da yok. `oyunlar_durum()`: 0 sorulmadı, 1 sürüyor, 2 girişli
  (`oyunlar_oyuncu()`), 3 girişsiz, 4 hata (`oyunlar_hata()`), 6 kullanılamaz. Kayıt: `oyunlar_oku(ad)` /
  `oyunlar_yaz(ad, veri, aciklama, ilerleme)` başlatır (girişsizken 0, host'a ulaşmaz), `oyunlar_islem()`
  yoklar (0 boş, 1 sürüyor, 2 tamam, 4 hata, 5 kayıt yok), `oyunlar_veri()` okunan metin. Ad 1-100,
  `[A-Za-z0-9-._~]`; kayıt en çok 64 KB metin (UTF-8).
- **Çatışma**: politika `RESOLUTION_POLICY_HIGHEST_PROGRESS` — iki cihaz çevrimdışı yazdıysa `ilerleme`si
  büyük olan kalır (oyun anlamlı bir ölçü verir: taç, açılan bölüm...). Play karar veremezse sunucudaki sürüm
  seçilir ve işlem sürer. Oyun yine kendi birleştirmesini yapmalı (bulut + yerel, ilerisi kazanır).
- **Java**: `platform/android/java/dev/tulparlang/engine/PlayOyunlar.java` (giris / oku / yaz / durumlar;
  yerel geri çağrı yok, §16 gibi yoklanır). APK'ya `tools/android_google.py` **oyunlar profiliyle** girer:
  - `tools/android_google.py hazirla --profil oyunlar` → `yapi/tulpar-ext/android/oyunlar/`
    (play-services-games-v2 22.1.0 + 20 bağımlılık, kilit `tools/android_oyunlar.kilit`, R8 → ~290 KB dex).
    Bu profilde ZamanliBildirim YOK: izin kümesine yeni izin girmez (yalnız `<queries>` gms + vending).
  - `tools/android_google.py ekle STAGE [PAKET] --oyunlar-kimligi <sayı>`: manifeste
    `com.google.android.gms.games.APP_ID` (değer `res/values/tulpar_oyunlar.xml` dizgesinden; sayısal değer
    doğrudan `android:value`'ya yazılırsa tamsayı olur). Kimlik Play Console > Play Games Services >
    Yapılandırma'da. SDK kendini `PlayGamesInitProvider` ile başlatır.
  - AAB için TulparLang `package_aab.sh` `android_lib/`'i okumalı (TulparLang #498; öncesinde AAB'de dex
    sessizce düşerdi).
- Play Console (kullanıcı, bir kez): Play Games Services'ı aç, Android kimlik bilgisi (Play uygulama imzalama
  SHA-1'i; yerel test için yükleme anahtarınınki de), **Kayıtlı oyunlar: Açık**, test kullanıcıları (yayınlanana
  dek yalnız onlar girebilir).
- Masaüstü: Play Oyunlar yok (-1/6). Penceresiz doğrulama: `TULPAR_ENGINE_PGS_SAHTE=<dizin>` → "Sahte Oyuncu"
  girişli, kayıtlar `<dizin>/<ad>.txt` (işlem anında biter); `-` → girişsiz.
- Kapı `bridge_pgs_paths`: masaüstü -1/6; sahte bulut yazılanı AYNEN geri okur (UTF-8), olmayan kayıt 5,
  girişsizken kayıt işlemi yok; geçersiz ad / 64 KB üstü HATA ve yazılmaz; sahte host ile giriş ve oku/yaz
  sürüyor → tamam, ikinci istek sürerken host'a ulaşmaz, `ilerleme` host'a iletilir.

### 17.1 Play uygulama içi değerlendirme — `degerlendirme_iste` (Küpler ile Küreler, 2026-11-27)

Play'in yıldız/yorum penceresi (In-App Review): oyuncu oyundan çıkmadan puan verir. Pencereyi Play çizer.
**Kota Play'dedir:** aynı oyuncuya kısa sürede bir kez gösterilir, gerisi sessizce yutulur. API pencerenin
gösterilip gösterilmediğini ya da oyuncunun puan verip vermediğini **söylemez**. Oyun anlamlı bir anda (ilk büyük
zafer gibi) **bir kez** istesin ve kaydına yazsın; ödül karşılığı puan istemek Play politikasına aykırıdır.

- Tulpar: `degerlendirme_iste()` / `review_request()` → 1 başladı, 0 sürüyor, -1 bu platformda / APK'da yok.
  `degerlendirme_durum()`: 0 boş, 1 sürüyor, 2 akış bitti (gösterildi **ya da** kota), 4 hata
  (`degerlendirme_hata()`), 6 kullanılamaz. `degerlendirme_sayac()` başlatılan istek sayısı.
- **Java**: `platform/android/java/dev/tulparlang/engine/PlayDegerlendirme.java` (`iste` / `durum` / `hata`; §17 gibi
  yoklanır). `com.google.android.play:review` 2.0.2 (+ `core-common` 2.0.4) **oyunlar profiline** girer
  (`tools/android_oyunlar.kilit`); manifeste `PlayCoreDialogWrapperActivity` gelir, yeni izin gelmez.
- Pencere yalnız **Play'den kurulmuş** sürümde açılır (dahili test kanalı dahil; yan yükleme APK'da akış hatasız
  biter ama pencere çıkmaz). Dahili uygulama paylaşımında kota yoktur: deneme orada.
- Masaüstü: yok (-1/6). Penceresiz doğrulama: `TULPAR_ENGINE_DEGERLENDIRME_SAHTE=1` → istek anında 2.
- Kapı `bridge_review_paths`: masaüstü -1/6 ve sayaç artmaz; sahte anında 2; sahte host ile sürüyor → bitti,
  sürerken ikinci istek host'a ulaşmaz, bittikten sonra host yoklanmaz.

## 18. Animasyon geçişi — `eng_anim_crossfade` (A2, 2026-11-13)

`eng_anim_crossfade(id, klip, hız, döngü, süre_s)` (Tulpar: `animasyon_gecis` / `anim_crossfade`; `eng_anim_fading` →
`animasyon_geciyor` / `anim_fading`): çalan klip `süre_s` saniyede yenisine **smoothstep** ağırlıkla karışır
(eklem başına ötelenme/ölçek doğrusal, dönüş **slerp**, antipodal güvenli). Kurallar:

- Çalan klip yoksa ya da `süre_s <= 0`: `eng_set_anim` gibi **anında** (hata değil).
- `eng_set_anim` açık geçişi **iptal eder** (anında değişim).
- İki klip **aynı iskelete** ait olmalı; değilse yeni klibe anında geçilir (`BDBG`).
- Geçişin ortasında yeni geçiş: önceki **hedef** klip kaynak olur; kaynak pozu yakalanmaz, o anda küçük sıçrama olabilir.
- Çekirdek: `content::model_pose_blend` (w = 0 / 1 uçlarında `model_pose_evaluate` ile **bit eşit**), kare içi ayırma yok.
- Ölçüm (masaüstü CPU, tek parçacık, 2026-11-13): 200 karakter × 60 eklem geçiş sırasında **0,82 ms** (geçişsiz 0,47 ms); mobil ölçülmedi.
- Kapılar: `content_pose_blend_endpoints_and_midpoint` (uçlar bit eşit, orta = 45°), `bridge_runs_a_scripted_game_headless` (geçiş süresi, sıfır süre, klipsiz, `set_anim` iptali).

## 19. Animatör — `.animator` (A3, 2026-11-13)

Durum makinesi + hıza göre 1B karışım + geçiş koşulu; klip adları modelden çözülür. Çekirdek `sim/animator` (klip İNDEKSLİ, GPU/model bilmez),
karışım `content::model_pose_mix` (N klibin ağırlıklı karışımı; tek girdi `model_pose_evaluate` ile bit eşit). Köprü: `eng_animator_set(id, yol)`
(Tulpar `animator_ata` / `animator_set`; false ⇒ neden Konsol'da: satır numarası ya da modelde olmayan klip adı), `eng_animator_param(id, ad, v)`,
`eng_animator_trigger(id, ad)`, `eng_animator_state(id)` → durum adı, `eng_animator_fading(id)`, `eng_animator_clear(id)`.
Animatör **`eng_set_anim` / `eng_anim_crossfade`'i ezer** (varlık animatörle yönetilir).

Dosya (`.animator`, `#` yorum): `tulpar-animator 1` · `param <ad> sayi [varsayılan]` / `param <ad> tetik` · `durum <ad> klip <klip> [hiz h] [dongu|tek]` ·
`durum <ad> karisim <param>` + `nokta <eşik> <klip> [hiz h]` satırları (en çok 4, eşikler artan) + `son` ·
`gecis <kaynak|herhangi> <hedef> [sure s] eger <param> <op> <değer>` (`> < >= <= ==`) | `tetik <param>` | `bitince` · `baslangic <durum>`.
Kapasite: 16 durum, 48 geçiş, 16 parametre, 4 karışım noktası; bridge: 8 tanım + 256 çalışma yuvası (dolunca reddedilir, sayılır). Koşulsuz geçiş,
bilinmeyen durum/parametre, tetiği sayı gibi kullanma, artmayan eşikler, tanımsız klip adı **HATA** (sessiz değil).

Kurallar: karışım durumunun iki klibi **normalleşmiş fazla senkron** ilerler (yürü/koş adımları birlikte); geçiş **smoothstep** ağırlıklı ve sürerken yeni
geçiş başlamaz (sıçramasız); tetik geçişle **tüketilir** (bir tetik bir geçiş); `bitince` yalnız `tek` klipte (bittiğinde) sağlanır; ilk sağlanan geçiş
(liste sırası) kazanır. Belirlenimli (yalnız float toplama/çarpma), kare içi ayırma yok (`kare ici ayirma 0` bridge kapanış satırı).
Kapılar: `animator_parse_ve_bind`, `animator_bozuk_tanimlar_reddedilir` (9 kötü tanım + sağlam kontrol), `animator_hiza_gore_gecis_ve_karisim_agirliklari`,
`animator_tetik_tuketilir_ve_bitince_doner`, `animator_gecis_smoothstep_ve_belirlenimli`, `content_pose_mix_kurallari`, köprü testi (durum/geçiş/bitince/clear).
Deneme: `~/TulparOyunlari/animasyon_deneme/animator_deneme.tpr` (örnek yerel dizin; YUKARI/ASAGI hız, SPACE zıpla).
**A4 (2026-11-14) — olay ve kök hareketi:** `olay <durum> <faz 0..1> <ad>` (en çok 16): durumun normalleşmiş fazı bu değeri GEÇİNCE olay kuyruğa girer
(döngüde her turda; sarma karesinde iki aralık taranır). Kuyruk 8, dolunca olay düşer ve `events_dropped` SAYILIR. Tulpar: `animator_olay(id)` / `animator_event(id)` →
olay adı (boşsa kuyruk boş; çarpışma kuyruğu kalıbı, callback yok). `durum <ad> klip <klip> ... kok`: klibin kök (eklem 0) yatay (x,z) ötelenmesi varlığı
yürütür (yaw ile döner, ölçekle çarpılır; dinamik gövdede uygulanmaz) ve poz'dan KİLİTLENİR (karakter yerinde kaymaz, çift hareket yok). Kapılar:
`animator_olaylar_faz_gecisinde_kuyruga_girer`, `content_kok_hareketi_okuma_ve_kilit`, köprü testi (kök z=2.000, olay 2 adet).
**A8 (2026-11-16) — sahne animatörü, kodsuz:** `.sahne` varlığında `animator "dosya.animator"` (animasyon satırının ardından, sahne dizinine göre;
blob v13). `teng_scene_load` onu `SceneRuntime` içinde bağlar ve her sim adımında `hiz` (yatay m/s) ile `dikey`i (m/s) varlığın dünya konumundan
yazar (fizik, karakter ya da `sahne_konum_ver` ezmesi) — tanımda o adla sayı parametresi varsa. Günlük: `sahne animatorleri: N`; bağlanamayan
`HATA sahne: N animator baglanamadi, son hata: <dosya satir n: neden>` (varlık klibine düşer). Klip adı yerine `#N` (sıra numarası; ardından rakam
gelen `#` yorum sayılmaz). **Kök hareketi (2026-11-16):** `durum ... kok` sahne varlığını da yürütür — yerel kök ilerlemesi varlığın ölçeği ve
dönüşüyle dünyaya çevrilip ezme (`sahne_konum_ver` ile aynı yol) olarak uygulanır, pozda kök kilitlenir; dinamik gövdede ve karakterde
KAPALI (fizik sahibi; klibin kendi yürüyüşü görünür). Sabit gövdeli varlıkta gövde taşınmaz. **Olaylar:** `sahne_animator_olay(i)` /
`eng_scene_animator_event` kuyruktan en eski olay adı ("" = boş); okunmazsa 8'de dolar, düşen sayılır. Kapılar:
`sahne_runtime_kok_hareketi_ve_olay` (1 s'de z 1,000; kontrol `kok`suz z 0), köprü testinde `darbe` olayı. Editörün iç fizik önizlemesinde
kök hareketi uygulanmaz (klibin yürüyüşü görünür); gömülü oyun (Oynat) köprüden geçtiği için uygular.
Kapılar: `sahne_runtime_animatoru_blobdan_kurar_ve_hareketle_besler`, `sahne_animatorleri_hareketten_hiz_besler`.
Betikten: `sahne_animator_tetik(i, ad)` / `scene_animator_trigger` (tetik; ilgili geçiş bir sonraki adımda tüketir), `sahne_animator_param(i, ad, v)`
(sayı parametresi; `hiz`/`dikey` her adım hareketten yeniden yazılır — kendi değerini sürmek için başka ad), `sahne_animator_durum(i)` → geçerli durum
("" = animatör yok). Animatör ya da o adla o türde parametre yoksa HATA + false. `i` = `sahne_bul("ad")`. Kapı: `bridge_scene_animator_tetik_param_durum`
(bekle → tetik → vur; kontrol: olmayan tetik / tetiğe sayı / animatörsüz varlık → 3 HATA). Editörde grafikten düzenleme: A8b (MODEL-ANIMASYON-PLANI).
**A8c — kodsuz tuş:** `param <ad> tetik tus <TUŞ>` (ad kümesi `eng_key_pressed` ile aynı: A-Z, 0-9, SPACE, ENTER, SHIFT, CTRL, ALT, TAB). Köprü her
karede, sim adımlarından önce, o karede basılan tuşun tetiğini o animatörü kullanan HER varlığa verir — betik gerekmez. Yüklemede bilinmeyen tuş adı
`HATA sahne animatoru: bilinmeyen tus` (sessizce hiç çalışmamasın), bilinenler `sahne animatorleri: N tuslu tetik`. Penceresiz doğrulama:
`eng_key_test_press(ad)` / `teng_key_test_press` — sonraki kare o tuş basılı + yeni basıldı sayılır (`eng_key_pressed` de görür). Klip adları
artık 63 karaktere kadar aynen yazılır (`#N` yalnız boşluklu adlar; sıra kayınca yanlış klibi göstermesin). Kapı: aynı test (tuşsuz kareler
bekle'de kalır — kontrol; tuş 1 → vur; bilinmeyen ad → 1 HATA).
**Henüz yok:** katman maskeleri, IK.

## 20. Kodla mesh (P1, 2026-11-14)

Prosedürel geometri: kırılan duvar, dalga, el yapımı çokgen oyunda üretilir ve model gibi çizilir. Düz skaler ABI (struct/dizi yok), "kur sonra bitir":
`eng_mesh_begin()` → `eng_mesh_vertex(x,y,z,u,v)` (köşe indeksi) + `eng_mesh_tri(a,b,c)` (CCW = dışa bakan) · `eng_mesh_color(c)` ·
`eng_mesh_poly_point(x,z)` + `eng_mesh_poly_extrude(h)` (XZ çokgeni kulak kesmeyle üçgenler; h>0 kapaklı kati: üst +Y, taban −Y, yan yüzler sert kenarlı dış normal; h<=0 yalnız üst yüz) →
`eng_mesh_end()` = model tutamacı (`eng_spawn_model` ile çizilir; `-1` hata). Tulpar: `mesh_basla/kose/ucgen/renk/cokgen_nokta/cokgen_yukselt/bitir` (+EN ikizler `mesh_begin/vertex/tri/...`).
Sayaçlar: `mesh_kose_say`, `mesh_ucgen_say`, `mesh_reddedilen`.

Tavan (sessiz değil): **4096 köşe, 8192 üçgen, 32 çokgen noktası**; aşan ekleme REDDEDİLİR, hata loglanır ve `mesh_reddedilen` sayar (aralık dışı/negatif indeks, tavan, geçersiz çokgen
(alan ≈ 0, NaN, <3 nokta), `basla`sız çağrı, bitirilmiş kurucuya ikinci `bitir`). Boş mesh (üçgensiz) `bitir`de reddedilir. Model havuzu (`kMaxModels` 128) `model_yukle` ile ortaktır.
Çekirdek `content::mesh_from_triangles` (STL/OBJ ile aynı kurucu: yumuşak normal 60°, meshopt, LOD; dönüşüm YOK) ve `content::polygon_triangulate_xz` (giriş yönü ne olursa +Y sarımı).
Kapılar: `import_cokgen_ucgenleme_alan_ve_sarim` (içbükey L: üçgen alanları toplamı 3, hepsi +Y; ters giriş yönü; alan 0 / NaN / <3 nokta reddi),
`import_mesh_from_triangles_kutu_ve_reddedilenler`, köprü testi 10a (L-çokgen 20 üçgen/36 köşe, 5 kasıtlı red sayıldı, 4096 köşe tavanı, model gerçekten çizildi: 1 → despawn → 0 çizim).
Ölçüm: masaüstü (başsız) L-çokgen mesh `bitir` + 20 kare p50 7,6 ms; P20 Pro'da (2026-11-14) içerik testleri geçti. Deneme: `tulpar/examples/engine_mesh_kodla.tpr`.
**Henüz yok:** editörde çokgen çizimi (P2), UV/malzeme çoklu, kodla mesh'in `.sahne`ye kaydı (yalnız çalışma zamanı modeli).

## 21. Morph target (A5, 2026-11-14)

glTF morph hedefleri (POSITION farkı) iskeletsiz **ve iskeletli** mesh'te (iskeletli: 2026-11-14). `eng_model_morph_count(model)` (0 = yok) · `eng_morph_weight(id, hedef, w)` (hedef = glTF `weights` sırası, en çok 8;
w tavansız, [0,1] dışı "abartma" geçerli) · `eng_morph_get` · `eng_morph_rejected`. Tulpar: `morph_sayisi/morph_agirlik/morph_oku/morph_reddedilen` (+EN ikizler).
Hata (loglanır, durum bozulmaz): model varlığı değil, modelde morph yok, hedef aralık dışı, NaN.

Mekanizma: yükleyici hedefleri `ModelMesh::morph_deltas`'a okur; **morph'lu mesh'te meshopt/LOD/DAG atlanır** (köşe sırası deltalarla gider), `model_compact` taban
köşe + indeks + deltayı saklar. İlk `morph_weight` varlığa **kopya mesh'ler** (renderer `create_dynamic_mesh`: kare yuvası başına ayrı host-görünür tampon) verir; ağırlık
değişince taban + Σ w·delta CPU'da karılır (`content::blend_morph_targets`) ve o karenin tamponuna yazılır (`update_dynamic_mesh`: bekleme/staging yok; GPU'nun okuyabildiği
önceki karenin tamponuna dokunulmaz — fence halkası garanti eder). Ağırlık değişmeyen karede iş yok. Havuz **16 varlık**; yuva ayrılınca (despawn) AYNI modelde kopya mesh'ler yeniden
kullanılır, başka modelde **yanar** (mesh tutamacı geri verilmez; `morph_burned`). Dolunca ya da mesh havuzu bitince varlık taban şekille kalır ve `eng_morph_rejected` sayar.

Sınırlar (sessiz değil): 8 hedef/mesh (fazlası `Model::morph_dropped`), 16384 köşe/mesh (aşan mesh morph'suz yüklenir, `morph_meshes_dropped`), iskeletli mesh'te morph atlanır
(`morph_skipped`). **Normal farkı** (hedef `NORMAL`, 2026-11-14): varsa normaller de aynı ağırlıkla karılıp birim uzunluğa normalize edilir
(`content::blend_morph_normals`; sıfıra inen normal tabanda kalır, NaN yok); hiçbir hedefte `NORMAL` yoksa taban normal kalır.

**İskeletli + morph (yüz animasyonu, 2026-11-14):** farklar BIND uzayında tabana eklenir, deri GPU'da giydirilir (glTF sırası: morph → skin). Kopya mesh
renderer'ın **dinamik iskeletli mesh**'i (`create_dynamic_skinned_mesh` / `update_dynamic_skinned_mesh`: aynı kare halkası, 32 baytlık iskeletli köşe; düz/iskeletli
güncelleme birbirinin mesh'ine reddedilir). Köprüde üç çizim yolu (animatör, klip, statik) aynı kopyayı kullanır (`morph_kare`): eskiden pozlu yol modelin ortak
mesh'ini çizdiği için `morph_weight` klip çalan varlıkta görünmezdi. **glTF kuralı:** `weights` kanalı mesh'in BÜTÜN hedeflerini sürer — kanallı klip çalarken elle
ağırlık o mesh'te tamamen ezilir; yalnız iskelet izli klipte elle ağırlık geçerli kalır. `model_compact` iskeletli morph mesh'inde `skin_verts`'i de saklar.
`Model::morph_skipped` artık hep 0 (eski sayaç).

**Morph klibi (glTF `weights` kanalı, 2026-11-14):** `weights` kanallı animasyon normal bir klip olarak yüklenir (iskeletsiz de olur: `skin = -1`; eskiden iskeletsiz klip
hiç yüklenmezdi — böyle bir animasyonu olan modelde sonraki kliplerin indeksi bu yüzden kayabilir). `eng_set_anim(id, klip, hız, döngü)` / `anim_oynat` ile çalınır;
ağırlıklar klibin hızında (30 Hz) örneklenmiş izden doğrusal okunur (`content::model_clip_morph_weights`) ve her kare kopya mesh'e karılır. Morph yuvası ilk karede
kendiliğinden alınır (`morph_weight` gerekmez). Klip çalarken **izi olan mesh'te klip, `morph_weight`'i ezer**; klip kapanınca elle verilen ağırlığa döner. Klip başına en
çok 4 iz (`Model::morph_tracks_dropped`). **Yok:** geçiş (`anim_crossfade`) ve animatörde (A3) morph izi karışımı (yalnız geçerli klip), editörde/sahne çalışma
zamanında morph çizimi (editör Animasyon kartı klibi listeler ama küp şekil değiştirmez).
Kapılar: `content_morph_klibi_weights_kanali` (ağırlık örnekleri, kenetleme, NaN, compact; normal farkı: w=1'de bütün normaller yukarı, ara ağırlık birim, karşıt delta
tabanda; kontrol: klipsiz/normalsiz `morph_kup.gltf` 0 klip, normal dizisi yok), köprü 10a0b (t=1 s'de 10010 piksel fark — normal farkı eklenmeden önce 9228, fazlası yalnız ışıktan;
klip kapanınca 0; hata sayısı değişmez; kontrol: hız 0'da an ilerlemez). Deneme varlığı: `tests/assets/morph_kup_anim.gltf`.
İskeletli kapılar: `content_iskeletli_morph_yuklenir_ve_compact_korur` (skin_verts/verts aynı sıra, LOD yok, compact saklar; kontrol: iskeletsiz morph_kup skin_verts taşımaz),
`render_dinamik_mesh_kare_halkasi` (dinamik iskeletli: 6 kare, mesh sayısı artmaz, `skin_verts` sayılır, çapraz güncelleme reddi; **P20 Pro'da geçti**), köprü 10a0c
(pozlu yolda elle genişlet 4922 piksel, geri 0, `salla` t=1 s 5774; **kontrol:** aynı pozdaki izsiz `don` klibine göre 5619 piksel = farkı morph izi yapıyor). Varlık:
`tests/assets/morph_iskelet.gltf` (2 eklem, `salla` = dönüş + weights, `don` = yalnız dönüş). Köprü piksel kapıları masaüstünde (köprü testi Android derlemesinde yok).
Kapılar: `content_morph_hedefleri_yuklenir_ve_compact_korur` (delta değerleri, LOD yok, compact saklaması + morph'suz kontrol), `render_dinamik_mesh_kare_halkasi` (6 kare/2 yuva, mesh sayısı artmaz,
statik/yanlış-köşe reddi; **P20 Pro'da geçti 2026-11-14**), köprü testi 10a0 (ağırlık 1 → 5770 piksel fark, 0'a dönüş 0 piksel fark = doğru yeniden karışım, 4 kasıtlı hata sayıldı, yuva yeniden kullanımı).
Deneme varlığı: `tests/assets/morph_kup.gltf` (`tools/make_test_morph.py`).

## 22. Çalışma anında LOD mesafesi ve cihaz sınıfı (A7, 2026-11-22)

| fonksiyon | Tulpar | anlam |
|---|---|---|
| `eng_model_lod(m, lod1, lod2) -> int` | `model_lod` | modelin LOD geçiş derinlikleri (m); 0 = varsayılan eşik. `.ayar` `lod1/lod2`'yi ezer, bir sonraki çizimde etkili. Hata (+0): olmayan model, negatif/NaN, ikisi de > 0 iken lod2 < lod1 — model değişmez |
| `eng_device_tier() -> int` | `cihaz_sinifi` | 0 düşük / 1 orta / 2 yüksek (`content/device_tier`, GPU adından) |
| `eng_skin_budget() -> int` | `karakter_butcesi` | o sınıfın kare başına iskeletli köşe bütçesi: düşük 50 000 (P20 Pro ölçümü), orta 100 000 / yüksek 200 000 (tahmin, ölçülmedi) |
| `eng_skin_verts() -> int` | `karakter_kosesi` | son karede çizilen iskeletli köşe (LOD seçildiyse seçilen seviyenin tekil köşesi) |

Kalıp: oyun `karakter_kosesi() > karakter_butcesi()` görünce kalabalık modellerin LOD'unu kısaltır (`model_lod(m, 8, 14)`).


## 23. Çeviri metni ve shaping — `eng_text_table_*` (2026-11-25)

HUD fontu (`content::Font`) kod noktasıyla dizinlenir: ASCII + Latin-1 + Türkçe. Arapça/Farsça bitişik biçimler,
lam-elif, sağdan sola sıra ise fontun **glif kimliği** ister (`content/text_shape.hpp`, kb_text_shape). Çeviri metni
motorda yok: oyun kendi yerelleştirme tablosunu (topluluk çevirileri) yüklemede verir, motor o metinlerin gliflerini
atlasa koyar.

| C / SPEC | Tulpar | ne yapar |
|---|---|---|
| `eng_text_table_add(s) -> bool` | `metin_tablosu_ekle` | UTF-8 metni tabloya ekler. Yüklemeden ÖNCE, kare dışında. Dolunca (512 metin / 64 KB) HATA + false |
| `eng_text_table_load() -> bool` | `metin_tablosu_yukle` | Tablonun gliflerinden shaping'li atlası kurar (HUD fontuyla aynı dosya ve boy, 1024² atlas). Bir kez, kare dışında |
| `eng_text_shaped_stat(k) -> int` | `shaping_sayaci` | 0 shaping'le çizilen metin, 1 tablo yüklüyken eski fonta düşen metin, 2 atlastaki glif |

Kural: `eng_text` (ve widget etiketleri) metnin **bütün** glifleri shaping'li atlastaysa onunla çizer, biri bile yoksa
eski fonta düşer (o fontun '?' kuralıyla). `eng_text_width` ve widget hizalaması aynı kuralla ölçer. Tabloda olmayan
Latin metin bugünkü gibi çizilir — mevcut oyunlar değişmez.

```tulpar
metin_tablosu_ekle("سلام عليكم");
metin_tablosu_ekle("שלום עולם");
metin_tablosu_yukle();
// ...kare içinde:
yazi("سلام عليكم", 40, 30, 2.0, BEYAZ);
```

Sınırlar: "…" ile kısaltma (sığmayan widget etiketi) kod noktası sınırında keser ve eski fontu kullanır — RTL metinde
yanlış uçtan keser; satır kırma yok; editör (ImGui) bağlı değil. Kapı `bridge_text_table_shapes_arabic` (sayaçlar +
eski fontun '?' sayacına shaping'li çizimin bir şey eklemediği + piksel genişliği), `shaping_rtl_paragraph_word_order`.

## 24. Rüzgâr — `eng_wind` (H5, 2026-12-04)

Sahnedeki rüzgâr bileşenleri (konumsuz, bütün sahneyi kaplar; birden çoğu vektörel toplanır, en fazla 8) iki yerde
tüketilir: `SceneRuntime` parçacıkların yatay hızını rüzgâr hızına yaklaştırır (`kParticleWindCoupling` 1,5/s; hız
rüzgârı aşmaz) ve betik aynı alanı aynı anda okur:

```tulpar
if (ruzgar(x, z)) {          // eng_wind: false = sahnede rüzgâr yok (vektör 0)
    let vx = ruzgar_x();     // m/s, yatay (eng_wind_x / eng_wind_z)
    let vz = ruzgar_z();
}
```

Sıfır yönlü ya da şiddeti 0 olan rüzgâr etkisizdir; sahne yüklenirken köprü bunu HATA olarak basar (editör kartı da
söyler). Editör önizlemesi aynı kümeyi (`scene_wind_set_of(SceneDesc)`) kullanır, oyunun kümesiyle bit-tam aynı alan
(`scene_wind_editor_and_game_see_the_same_field`). Yok: bitki/yaprak vertex animasyonu (rüzgârın görsel tüketicisi
yalnız parçacıklar). Kapılar: `tests/test_wind.cpp`, `bridge_runs_a_scripted_game_headless` (`teng_wind`),
`tools/arayuz_kapi.sh` "rüzgar" (önizlemede parçacık ağırlık merkezi rüzgâr yönüne kayar; bağlantı kaldırılınca iki ekran
aynı → KIRMIZI ölçüldü).

## 25. Betikten parçacık — `eng_particle_*` (G3, 2026-12-04)

Parçacığın **görünüşü editörde** tasarlanır (varlığa Parçacık bileşeni: renk, ömür, hız, alt yayıcı); betik yalnız
**ne zaman, nerede, ne kadar** der. Ayrı bir "betik yayıcısı" yok: görünüşü betikte sayılarla kurmak "belge okumadan,
fareyle" ilkesini bozardı. Yoğunluğu 0 kaydedilen yayıcı kendiliğinden hiç yaymaz, yalnız patlatılır.

```tulpar
let k = sahne_bul("kivilcim");
parcacik_patlat(k, 30);                    // varlığın şu anki yerinde, bir anda (eng_particle_burst)
parcacik_patlat_konum(k, 30, x, y, z);     // verilen dünya noktasında (çarpma noktası) (eng_particle_burst_at)
parcacik_yogunluk(k, 0.0);                 // sürekli yaymayı sustur; eksi değer sahnedekine döndürür (eng_particle_rate)
let n = parcacik_sayisi();                 // canlı parçacık (sahne + betik, tek havuz) (eng_particle_alive)
```

- Patlatma gerçekten doğanların sayısını döndürür: havuz (4096) dolunca az doğar, sahne başına bir kez **UYARI** basılır
  ve `SceneRuntimeStats::particles_burst_dropped` sayar.
- Parçacık bileşeni olmayan varlık, 1..havuz dışı sayı, NaN hız: **HATA** + 0.
- Patlatma sahnenin kalıcı üretecini kullanır: aynı betik + aynı adımlar = bit-tam aynı parçacıklar
  (`scene_particles_burst_is_deterministic`).
- Hız ezmesi ve sayaçlar sahne yeniden yüklenince kalkar.
- Editör: "Davranış ekle" → **Çarpınca parçacık patlat** hazırı (`BetikSablon::Patlat`). Nesnede Parçacık kartı yoksa
  editör kıvılcım görünüşüyle, yoğunluk 0 ekler (`betik_sablon_varlik_hazirla`). Hazır `hiz < EN_AZ` temasları eler:
  üstünde duran gövde her kare ~0 hızla temas üretir (motor tekilleştirmez, §7.9).

Kapılar: `tests/test_particle_script.cpp` (renk/konum sahneden, yoğunluk 0 → hiç doğmaz, hız ezmesi, havuz dolu; ezme
satırı kaldırılınca KIRMIZI ölçüldü), `bridge_runs_a_scripted_game_headless` (`teng_particle_*`, hatalı çağrı başına bir
HATA), `tools/arayuz_kapi.sh` "hazirlar" (editörde hazır seçilir → kart eklenir → oyunda 25 parçacık; kontrol: eşik 100
→ 0). Yok: derlenmiş oyunda parçacıklar hâlâ küp çiziliyor (G2).

## 26. Büyük HUD metni SDF'le — kendiliğinden (G8, 2026-12-04)

Betik için yeni çağrı yok: `eng_text(s, x, y, olcek, renk)` **ölçek ≥ 1,5** iken metni aynı yazı tipinin SDF atlasıyla
çizer (başlık, skor, geri sayım). Altında bitmap atlas kalır: 1x'te SDF'in kazancı yok. HUD fontu ekran
yüksekliğinden ölçeklenir (1080p'de 28 px, 200 px headless'te 12 px), bu yüzden büyük başlık bitmap büyütmesiyle
bulanıklaşıyordu. Ölçüldü (RTX 5080, 2026-12-04, `bridge_large_text_draws_sharp_with_sdf`): "BOS" ölçek 6'da
kenar/dolu piksel oranı SDF 0,535, bitmap 10,0. `eng_text_width` aynı kuralla ölçer: iki yolda genişlik aynı
(130,4 px), ortalanan başlık kaymaz.

- Atlas init'te kurulur (kare içinde arenadan ayırmak yasak): 32 px, 8 px pay, 1024². Kurulum stb'nin glif başına
  SDF hesabı yüzünden ~55 ms (236 glif, masaüstü CPU). Bu yüzden **disk önbelleği** var:
  `<PSO önbellek dizini>/sdf_<anahtar>.bin` (anahtar: TTF içeriği + ayarlar). Sonraki açılış diskten 1,4–2,5 ms.
  Bozuk ya da kısa dosya reddedilir ve yeniden yazılır. PSO önbelleği kapalıysa (`TULPAR_ENGINE_PSO_CACHE=0`) atlas
  her açılışta kurulur. Telefonda ilk açılış süresi ÖLÇÜLMEDİ.
- `TULPAR_ENGINE_SDF_TEXT=0` kapatır (pozitif kontrolün yolu). `eng_text_shaped_stat(3)`: SDF'le çizilen büyük metin
  sayısı.
- Shaping'li çeviri metni (§23) SDF'e girmez (kendi atlası). Eksik glif uyarısı iki atlası tek sayaçla sayar.
- SDF boru hattı kurulamazsa bir kez UYARI basılır (`UiStats::sdf_reason`).

Kapılar: `bridge_large_text_draws_sharp_with_sdf`: ölçek 1 SDF'e girmez, kapalıyken sayaç 0. Mutasyon: `ui_set_sdf`
çağrısı kaldırılınca kapı KIRMIZI (dolu 0 / ara 10 135). Ayrıca `content_sdf_atlas_is_sharper_when_magnified` ve
`renderer_ui_sdf_sampling_keeps_edge_sharp`.

## 27. Sahne sisi oyunda — kendiliğinden (G5, 2026-12-04)

Betik için yeni çağrı yok: editörün Dünya sekmesindeki sis (`.sahne` `sis` satırı) blob'a (v17) girer ve
`eng_scene_load` onu açar. Eskiden sis yalnız editördeydi: blob'a girmiyordu ve editör onu ortam ışığını karıştırarak
taklit ediyordu. Oyunda sis hiç yoktu (Tuzaklar 8fd).

- Çizim `mesh.frag` / `mesh_vtfb.frag` `apply_fog`: ışımadan sonra, sRGB'den önce, doğrusal renkte. Editörün 16 türü
  dört modelle çizilir: 0 doğrusal (başlangıç–bitiş), 1 üstel, 2 üstel kare, 3–15 yükseklik sisi (Inigo Quilez'in
  analitik integrali; taban kotu + düşüş katsayısı). Güneşe bakan ışınlar sıcak renge kayar (saçılım çarpanı). Eşleme
  tek fonksiyonda (`content::scene_world_fog`): editör önizlemesi ve oyun aynı.
- Sis açıkken arka plan sis rengidir (sonsuz uzaklık tam sislidir): pencerede swapchain temizliği, penceresizde
  offscreen temizliği, parlama açıkken HDR hedefi.
- `eng_scene_unload` sisi kapatır: boş ekran ve sonraki bölüm sisi devralmaz. Sissiz sahne yüklemek de kapatır.
- Kapalıyken shader rengi değiştirmez: sissiz sahnenin karesi bit-tam eskisidir (ölçüldü: kapalı sis + uçuk
  parametreler 0 piksel fark).
- TEST kancası (SPEC'te yok): `teng_debug_fog(what)`: 0 model, 1 yoğunluk, 2..4 renk.

Ölçüldü (RTX 5080, 2026-12-04, `renderer_fog_fades_far_keeps_near`): doğrusal 10..40'ta yakın küre bit-tam aynı, uzak
küre sis rengine %67 yaklaşır (beklenen %52–72, kürenin uzaklığından). Üstel 0,03'te uzak değişim yakınınkinin 4,9 katı.
Yükseklik sisi taban 0'da uzak fark 84; taban −50'de (y=0'da yoğunluk a·e^−25) 0 piksel fark. Mutasyon: `apply_fog`
çağrısı kaldırılınca 4 kontrol KIRMIZI. `bridge_scene_fog_reaches_game`: arka plan boş (56,79,96) → sisli
(124,203,244) → boşaltınca yine (56,79,96); `apply_world`'den `set_fog` kaldırılınca KIRMIZI. Mali-G72'de maliyeti
**ölçülmedi** (parça başına yaklaşık 20 ALU işlemi, dal kare başına tekdüze).

## 28. Ses perdesi — `eng_audio_pitch` (S1, 2026-12-04)

| Tulpar | EN | C | ne yapar |
|---|---|---|---|
| `ses_perde(id, perde)` | `voice_pitch(id, pitch)` | `teng_audio_pitch` | çalan TEK sesin çalma hızı oranı |

- Perde 2 bir oktav ince ve iki kat kısa, 0,5 bir oktav kalın ve iki kat uzun. Sınır 0,1..4: dışı kenetlenir ve HATA
  loglanır, NaN / ≤ 0 1 olur. Blok sınırında geçer (rampa yok). Bitmiş sesin id'si karıştırıcıda yok sayılır.
- Sahnedeki ses bileşeninin perdesi (editör "Perde (hız)", `.sahne` `ses` satırının üçüncü sayısı) blob v19 ile oyuna
  gelir. `eng_scene_load` / `eng_scene_sound_play` sesi o perdede başlatır (perde komutu çal komutundan hemen sonra
  kuyruğa girer, ilk blok zaten o perdededir).
- Ara değer doğrusal: ucuz, SFX için yeterli. Yüksek perdede örnek atlandığı için aliasing olur; müziği perdeyle
  hızlandırmayın.
- Perde 1'de çıkış eskisiyle bit-tam aynı (`audio_pitch_one_is_bit_identical`): perde kullanmayan oyunun sesi değişmez.
- TEST kancası (SPEC'te yok): `teng_debug_audio_pitch(id)`, köprünün o sese son gönderdiği perde (ölü id 0).

Örnek (motor sesi gaza göre):

```tulpar
let motor = cal(motor_klibi, 0.6, true);
// her kare:
ses_perde(motor, 0.8 + gaz * 0.9);
```

## 29. Süpürme — `eng_sphere_cast` / `eng_box_cast` (F2, 2026-12-04)

| Tulpar | EN | C | ne yapar |
|---|---|---|---|
| `kure_supur(ox, oy, oz, dx, dy, dz, yaricap, uzaklik, atla)` | `sphere_cast` | `teng_sphere_cast` | küre süpürür |
| `kutu_supur(ox, oy, oz, dx, dy, dz, yx, yy, yz, yaw, uzaklik, atla)` | `box_cast` | `teng_box_cast` | Y'de `yaw` derece dönük kutu süpürür |

Işın "bir nokta geçer mi" sorusunu cevaplar, süpürme "bu kalınlıkta bir şey geçer mi" sorusunu: 1 m'lik aralıktan ışın
geçer, 0,7 m yarıçaplı küre köşeye takılır. Kullanım: kılıç savurma (kutu), kalın mermi, kameranın duvara girmemesi (küre).

- Dönüş, merkezin ilk dokunuşa kadar aldığı yoldur; -1 ıska, başlangıçta zaten değiyorsa 0.
- Ayrıntı ışınla **aynı** okuyuculardan gelir (`isin_x/y/z`, `isin_nx/ny/nz`, `isin_id`, `isin_sahne`). "Son sorgu"
  ışın da olabilir, süpürme de.
  - Nokta dokunulan yüzeydedir, normal o yüzeyin bize bakan normalidir.
- Tetik (sensör) gövdeleri ve `atla` gövdesi yok sayılır. Geçersiz yarıçap / yarı kenar / yön / mesafe / sonlu
  olmayan açı HATA verir, -1 döner ve sonuç alanlarını sıfırlar (önceki isabet okunmaz).
- Şekil yığında kurulur, Jolt'a ayırma yoktur (`physics_sphere_and_box_cast_sweep_known_geometry`: 200 süpürmede 0).
  Kapanış satırı: `kapanis (sorgu): N supurme (kure/kutu), M isabet`.
- Kapılar (RTX 5080 + lavapipe CI):
  - `physics_sphere_and_box_cast_sweep_known_geometry` (sim) ve `bridge_sphere_box_cast_sweep` (köprü). Ölçülenler:
    küre zemine 4,5 (ışın 5,0); kalın küre köşeye 4,0101 (hesap); kutu düz geçer, 45° takılır; `atla`; tetik; gömülü
    başlangıç 0 ve normal yukarı.
  - Bozmalar kırmızı: ters normal, yok sayılan kutu dönüşü, unutulan `atla` filtresi.
  - Tulpar `engine_bridge.test.tpr` "supurme".
- Bugün yalnız küre ve kutu var. Kapsül, üçgen mesh ve heightfield çarpıştırıcı YAPILACAKLAR F2'de açık.

```tulpar
// kilic: oyuncunun onunden 1.2 m, 0.6 x 0.4 x 0.1 kutu, bakis yonunde
float d = kutu_supur(x, y + 1.0, z, ileri_x, 0, ileri_z, 0.6, 0.4, 0.1, aci, 1.2, oyuncu);
if (d >= 0.0 && isin_id() != 0) { hasar_ver(isin_id()); }
```
