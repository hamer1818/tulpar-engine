# `.sahne` biçimi — başvuru

Editörün kaydettiği, elle ve yapay zekâyla yazılabilen metin biçimi. Tek doğru kaynak ayrıştırıcının
kendisidir (`content/scene.cpp`); bu sayfadaki örnek `tools/ajan_kapi.py` ile her koşumda editöre uygulanır.
Aynı satırlar `varlik_ayarla`, `varlik_ekle` ve `dunya` komutlarında da kullanılır ([YAPAY-ZEKA.md](YAPAY-ZEKA.md)).

## Kurallar

- İlk satır `tulpar-sahne 1`. Satır başına bir bildirim; sözcükler boşlukla ayrılır, adlar ve yollar `"tırnak"` içinde.
- Birim metre, saniye, kilogram. Y yukarı. `donus` ve açılar **derece**. Renkler 0..1.
- Sınırlar: 256 varlık, 64 kaynak, 32 doku, ad en çok 31 bayt, yol en çok 127 bayt (Türkçe harf 2 bayt).
- Yollar **sahne dosyasının dizinine** görelidir.
- Bilinmeyen satır ya da bozuk değer dosyanın tamamını reddeder; hata satır numarasını söyler.
- **Sıra önemlidir:** bir satırın devamı olan satırlar (aşağıda "sonra gelir") ana satırın ardından yazılır.
- Editör kaydederken kanonik biçimde yeniden yazar: elle eklenen boşluk düzeni ve yorumlar korunmaz.

## Örnek

```sahne
tulpar-sahne 1
isik-yon -0.4 -1 -0.3
isik-ortam 0.3 0.35 0.45
isik-gunes 1
zaman 14 2
sis acik 1 0.02 10 80 0 0 0.6 0.7 0.8 0.3
nesne "zemin"
  konum 0 -0.1 0
  donus 0 0 0
  olcek 20 0.2 20
  model ilkel 10 0.4 0.5 0.4
  malzeme 0 0.9 0.5 0 0 0 0
  govde kutu 10 0.1 10 sabit
son
nesne "top"
  konum 0 3 0
  model ilkel 11 1 0.4 0.3
  govde kure 0.5 dinamik
  ozellik_sayi "hiz" 4.5
  ozellik_bayrak "acik" evet
son
nesne "lamba"
  konum 0 1.5 0
  ebeveyn 1
  isik 1 0.9 0.7 3 8 spot
  spot_koni 20 35
  isik_golge acik
son
nesne "bolge"
  konum 4 1 0
  govde kutu 1 1 1 sabit
  tetik
son
nesne "goz"
  konum 0 4 9
  kamera 60 0.1 200
son
```

## Dünya satırları (varlıklardan önce)

| satır | anlamı |
|---|---|
| `isik-yon x y z` | güneş ışığının yönü |
| `isik-ortam r g b` | ortam ışığı |
| `isik-gunes f` | güneş şiddeti |
| `golge cx cy cz yaricap derinlik` | güneş gölgesinin kapladığı hacim |
| `kamera tx ty tz yaw pitch yaricap` | editör kamerası (radyan) |
| `huzme acik\|kapali yogunluk agirlik sonum parlaklik` | güneş hüzmeleri |
| `zaman saat bulaniklik` | gün saati ve atmosfer bulanıklığı |
| `sis acik\|kapali tur yogunluk basla bitir yukseklik taban r g b sacilim` | tür: 0 doğrusal, 1 üstel, 2 üstel², 3 yükseklik, 4 çift kademeli, 5 toksik |
| `kaynak "yol"` | model tablosu; 0'dan sayılır |
| `doku "yol"` | doku tablosu; 0'dan sayılır |

## Varlık: `nesne "ad"` … `son`

### Temel

| satır | anlamı |
|---|---|
| `konum x y z` · `donus x y z` · `olcek x y z` | dönüşüm; ebeveyn varsa **ebeveyne göre** |
| `ebeveyn <indeks>` | dosyadaki sıraya göre (0'dan). Komutlarda `ebeveyn "Ad"` da yazılır. Döngü reddedilir |
| `bayrak n` | 1 = gizli, 2 = kilitli (toplanır) |

### Görünüm

| satır | anlamı |
|---|---|
| `model kaynak <indeks> r g b` | tablodaki model, renk çarpanıyla (-1 = model yok) |
| `model ilkel <yuva> r g b` | 8 düzlem, 10 küp, 11 küre, 20 kapsül, 21 silindir, 22 koni, 23 dörtgen, 24 simit. Editör bunu `model kaynak -1 r g b` + `ilkel <yuva>` diye iki satır yazar; ikisi aynıdır |
| `renk r g b` | yalnız modelsiz arazi, voksel, su, çokgen için |
| `malzeme metalik puruz yansitma er eg eb siddet` | `e*` = ışıma rengi |
| `malzeme_doku renk normal orm isima normal_olcek ao` | doku tablosu indeksleri (-1 = yok) |
| `animasyon klip faz hiz [dongu\|tek]` | model klibi; `animator "dosya"` sonra gelir |
| `partikul hiz omur_min omur_max boy_bas boy_son vx vy vz jx jy jz` | sonra: `partikul_renk br bg bb sr sg sb`, `partikul_fizik yercekimi billboard`, `partikul_teps curl_siddet curl_frekans surtunme carpisma sekme alt_yayici serit` |

### Işık

| satır | anlamı |
|---|---|
| `isik r g b siddet yaricap [nokta\|yonlu\|spot\|alan\|tup\|disk]` | ışık |
| `spot_koni ic dis` · `isik_boyut g y` · `isik_huzmesi acik\|kapali [siddet]` · `isik_golge acik\|kapali` | sonra gelir |

### Fizik, kamera, ses, betik

| satır | anlamı |
|---|---|
| `govde kutu hx hy hz dinamik\|sabit` | yarı ölçülerle kutu |
| `govde kure r dinamik\|sabit` | küre |
| `tetik` | çarpışmayan algılama bölgesi; `govde … sabit`'ten sonra gelir |
| `karakter yaricap yukseklik kutle egim` | karakter kapsülü |
| `kamera fov yakin uzak` | oyun kamerası (0 < fov < 180) |
| `ses "klip" duzey perde [dongu\|tek] [uzamsal\|2b]` | perde 0.1..4 |
| `betik "dosya.tpr" [etkin\|kapali]` | davranış; kancalar `<dosya>_baslat`, `<dosya>_guncelle` … |
| `ozellik_sayi "ad" v` · `ozellik_tam "ad" n` · `ozellik_bayrak "ad" evet\|hayir` · `ozellik_nokta "ad" x y z` | betiğin okuduğu değerler, en çok 16 |
| `ruzgar dx dy siddet dalgalanma frekans tohum` | parçacıkları sürükler |

### Zemin ve su

| satır | anlamı |
|---|---|
| `arazi en boy hucre genlik frekans oktav tohum` | gürültülü arazi; `arazi_yontma <kayıt>` sonra gelir (kaydı editör üretir) |
| `voksel nx ny nz hucre` | voksel hacmi |
| `cokgen yukseklik n x z …` | 3..32 nokta; sonra: `cokgen_yukseklik n dy …`, `cokgen_delik n x z …` (en çok 4 delik, 16 nokta), `cokgen_uv olcek aci` |
| `su dalga_boyu genlik sivrilik hiz dx dy` | dalgalı su |

### Kaydedilir ama oyunda henüz çalışmaz

`ajan`, `eklem`, `gokyuzu`, `yansima`, `yanki`, `can`, `yetenek`, `envanter`. Editörde veri olarak durur, derlenen
oyuna girmez (`content::kSceneNotInGameMask`, YAPILACAKLAR H2). `varlik_ayarla` bunlar için UYARI basar
(`gokyuzu` hariç: onu editör görüntüsü kullanır).

| satır |
|---|
| `ajan hx hy hz hiz donus_hizi` |
| `eklem hedef ax ay az alt ust motor` |
| `gokyuzu ["dosya"]` |
| `yansima yaricap siddet` · `yanki sonumlenme oda_boyu` |
| `can mevcut maks` · `yetenek id hasar menzil bekleme` · `envanter` |
