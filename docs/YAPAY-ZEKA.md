# Yapay zekâ ile editörü sürmek

Bir yapay zekâ editörü insan gibi piksel arayarak değil, varlıkları **adıyla** okuyup yazarak sürer; ekran
görüntüsünü doğrulamak için alır. İki yol vardır, ikisi de aynı komutları kullanır:

| yol | ne zaman |
|---|---|
| MCP sunucusu `tools/mcp_sunucu.py` | MCP destekleyen istemci (depo kökündeki `.mcp.json` tanıtır) |
| Kabuk istemcisi `tools/arayuz.py` | kabuk çalıştırabilen her ajan, betikler, kapılar |

Hazırlık: `cmake -S . -B yapi && cmake --build yapi --target engine_editor`. Python 3 standart kitaplığı yeter.
Editör penceresizdir. Windows'ta `python3` yoksa `.mcp.json` içindeki komutu `python` yapın.

## Kendi oyun projende

Editörün "Yeni oyun"u (ve `engine_editor --yeni-oyun`) projeye üç dosya koyar; yapay zekâ istemcisini **oyun klasöründe**
açmak yeter, motor deposu gerekmez:

| dosya | iş |
|---|---|
| `AGENTS.md` | ajanın okuduğu giriş: dosyalar, akış, davranış yazma, bilinen sınırlar |
| `.mcp.json` | MCP sunucusunu tanıtır |
| `tools/yapay_zeka.py` | motoru `.motor` bağlantısından (ya da `TULPAR_ENGINE_DIR`) bulur; argümansız MCP sunucusu, argümanla `arayuz.py` |

Göreli yollar projeye göredir, sahne verilmezse projenin ana sahnesi açılır. Araçlar sürüm paketinde ve AppImage'da da
vardır. Proje başka makineye klonlanınca `.motor` gelmez: editörde bir kez F5 ya da
`TULPAR_ENGINE_DIR=<editörün dizini> tools/ortam.sh`. Bu dosyalardan önce üretilmiş bir projeye, yeni üretilen bir projeden
üçü kopyalanabilir (`AGENTS.md`'deki oyun adını düzeltin).

## Akış

1. **Aç:** `editor_baslat(sahne)` ya da `tools/arayuz.py baslat -- --scene x.sahne`.
2. **Bak:** `durum`, `varliklar`, `varlik "ad"`, `ekran`.
3. **Değiştir:** `varlik_ayarla`, `varlik_ekle`, `varlik_sil`, `dunya`; çok varlıkta `sahne_oku` → metni düzenle → `sahne_uygula`.
4. **Doğrula:** komutun yanıtı, `konsol uyari`, `ekran`.
5. **Kaydet:** `sahne_kaydet`. Kaydetmeden kapatmak MCP'de reddedilir (`zorla`).

```bash
tools/arayuz.py baslat -- --scene tests/assets/editor.sahne
tools/arayuz.py varlik_ekle "Kule" "konum 2 1 0" "olcek 1 4 1" "model ilkel 10 0.8 0.3 0.2"
tools/arayuz.py varlik_ayarla "Kule" "govde kutu 0.5 2 0.5 dinamik"
tools/arayuz.py varlik_ayarla "Kule" "-govde" "donus 0 45 0"
tools/arayuz.py ekran kule
tools/arayuz.py bitir
```

Satırların dili `.sahne` metnidir: [SAHNE-BICIMI.md](SAHNE-BICIMI.md). `-anahtar` o satırı siler
(varlıkta yoksa HATA),
`ebeveyn "Ad"` adla bağlar. Bütün komutlar: `tools/arayuz.py yardim`, tablo: [ARAYUZ-SURUCUSU.md](ARAYUZ-SURUCUSU.md).

## Güvenceler

- Her komut `tamam` ya da `HATA` ile **tek** yanıt alır; hata ne yapılacağını söyler (benzer ad, satır, kullanım).
  Tanınmayan seçenek, fazla argüman ve taşan satır hatadır, sessizce atılmaz.
- Her düzenleme **bir** geri al adımıdır (`komut duzen.geri_al`). Reddedilen düzenleme sahneyi değiştirmez.
- `sahne_uygula` yalnız farkı uygular ve sayar: `1 degisti, 1 eklendi, 0 silindi`.
- `varliklar` her varlığın dünya konumunu ve **ekrandaki yerini** verir; o piksele `tikla` varlığı seçer.
- Eksik betik, ses ve animatör dosyası için hemen `UYARI` gelir; oyunda çalışmayan bileşenler de söylenir.
- Paralel çağrılar karışmaz (`@kimlik`). Çöken editör beklemede bırakmaz: istemci hatayı ve günlüğün sonunu verir.

## Oyunu oynamak

`tulpar` derleyicisi PATH'te olmalı (`tools/tulpar_indir.sh <dizin>`).

```bash
tools/arayuz.py komut oynat.baslat_durdur     # F5: Oyun sekmesinde açılır
tools/arayuz.py durum                         # "oyun_kare_geldi":true olana kadar bekle
tools/arayuz.py ekran oyun
tools/arayuz.py tikla 780 496                 # oyuna odak + düğmeye basma
tools/arayuz.py tus W kare=60                 # 60 kare basılı tut
tools/arayuz.py tus_bas W                     # tus_birak'a kadar; bu arada başka komut verilebilir
tools/arayuz.py konsol uyari                  # derleme ve oyun hataları
```

Oyun **oyuncuyla** açılır. `TULPAR_GOMULU_OYUNCU=0` verilirse şablon oyunları otopilota geçer ve verilen
tuşlardan bağımsız kendi kendine oynar. Ses her iki durumda da hoparlöre gitmez.

## MCP notları

- Her sunucu süreci kendi editörünü açar; iki ajan birbirini kapatmaz. İstemci gidince editör de kapanır.
- `TULPAR_ARAYUZ_DIZIN` verilirse oturum `tools/arayuz.py` ile paylaşılır.
- `rehber(konu)` bu belgeleri araçtan okutur.
- Araçlarda karşılığı olmayan her şey `arayuz(komutlar=[…])` ile sürülür (menü, diyalog, sürükleme).

## Sınırlar

- Windows'ta motor ya da proje Türkçe karakterli bir yoldaysa (`C:\Users\Çağrı`) F5 için `tulpar` v3.49.2 ya da yenisi gerekir; eskisinde
  editör `tulpar update` önerir. Ağ klasöründeki (`\\sunucu\…`) Türkçe karakterli yolda derleme çalışmaz.
- `ebeveyn` değişince yerel dönüşüm korunur, yani varlık dünyada yer değiştirebilir; gerekirse `konum` da verin.
- Yazılımla çizimde (GPU yok) oyunun ilk karesi on saniyeyi geçebilir; `oyun_kare_geldi` beklenmelidir.
- Komutlar sırayla koşar; bir `bekle` sürerken gelen komut bekler.
- Oyun çalışırken `bitir` oyunu durdurup kapanır; oyunun bitmesini beklemez.
- Windows ve macOS'ta yalnız paket kapısının yolu (proje → MCP → editör aç, düzenle, kaydet) CI'da koşar; çöken editör ve
  paralel istemci davranışı orada **ölçülmedi** (Linux'ta ölçüldü).

Kapı: `tools/ajan_kapi.py` (yerel CI'da koşar). Neden var: TUZAKLAR 8fk.
