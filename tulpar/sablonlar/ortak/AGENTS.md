# {{OYUN_TR}} — yapay zekâ ajanları için giriş

Tulpar Engine oyunu. Dil Tulpar (`.tpr`), sahne düz metin (`.sahne`). Motor bu klasörde değil: `.motor` bağlantısı gösterir.

## Nerede ne var

| dosya | iş |
|---|---|
| `oyun.tpr` | oyunun kuralları ve ekranları |
| `assets/*.sahne` | görünen dünya. Editör araçlarıyla değiştir; biçimi: `rehber(konu="sahne")` |
| `assets/betikler/*.tpr` | nesnelere atanan davranışlar |
| `assets/betikler.tpr`, `*.sahneb` | **üretilir**, elle yazma |
| `assets/sesler/`, `assets/resimler/` | ses ve resim |
| `.motor/tulpar-ext/engine.tpr` | motorun bütün işlevleri; bir ad uydurmadan önce burada ara |
| `.motor/tulpar-ext/kit/*.tpr` | hazır parçalar: kayıt, dil, ses, açılış, arayüz |

## Editörü sür

Editör penceresiz açılır; projenin sahnesi kendiliğinden yüklenir.

- **MCP** (`.mcp.json`, sunucu `tulpar-engine`): `editor_baslat` → `varlik_listele` → `varlik_ayarla` / `varlik_ekle`
  → `ekran` ile gözle doğrula → `sahne_kaydet`.
- **Kabuk:** aynı komutlar `tools/yapay_zeka.py` ile (Windows: `python tools/yapay_zeka.py`):

```bash
tools/yapay_zeka.py baslat
tools/yapay_zeka.py varliklar
tools/yapay_zeka.py varlik_ekle "Kule" "konum 2 1 0" "olcek 1 4 1" "model ilkel 10 0.8 0.3 0.2"
tools/yapay_zeka.py ekran kule                  # PNG'nin yolunu basar
tools/yapay_zeka.py sahne_kaydet
tools/yapay_zeka.py bitir
```

Akışın tamamı: `rehber(konu="yapay_zeka")`; bütün komutlar: `tools/yapay_zeka.py yardim`.

## Davranış ekle

`assets/betikler/don.tpr` yaz; işlev adları dosya adıyla başlar, `id` nesnenin kendisidir:

```
func don_baslat(id) { logla("don: " + sahne_adi(id)); }
func don_guncelle(id, dt) { sahne_dondur(id, 0.0, 90.0 * dt, 0.0); }
```

Nesneye ata: `varlik_ayarla "Kule" 'betik "betikler/don.tpr" etkin'`, sonra `sahne_kaydet`. Diğer kancalar:
`_carpisma(id, diger, olay, x, y, z, hiz)`, `_tetik_girdi(id, diger, kopru)`, `_bitir(id)`.

## Oyna ve doğrula

`tulpar` derleyicisi PATH'te olmalı (tulparlang.dev).

1. `editor_komut("oynat.baslat_durdur")` (F5). `editor_durum`'da `"oyun_kare_geldi":true` olana kadar bekle.
2. `ekran` ile bak; `arayuz(["tikla 640 400", "tus W kare=60"])` ile oyna.
3. `konsol(duzey="uyari")`: derleme ve oyun hataları.
4. `tools/dogrula.sh`: oyunun kapıları (penceresiz; Windows'ta Git Bash). Oyunun kuralı değişince eşiği de güncelle.

## Bil

- `oyun.tpr` bazı nesneleri **adıyla** arar (`sahne_bul("…")`); adı değiştirmeden önce orada ara.
- Hareket edecek nesnenin gövdesi `dinamik`, elle döndürülecek olanınki `sabit` ya da yok olmalı.
- `can`, `yetenek`, `envanter`, `ajan`, `eklem`, `yansima`, `yanki` bileşenleri oyunda henüz çalışmaz: aynı işi betikte yaz.
- Araçlar "motor bulunamadı" derse projeyi Tulpar Editör'de açıp bir kez F5'e bas
  ya da `TULPAR_ENGINE_DIR=<editörün dizini> tools/ortam.sh`.
