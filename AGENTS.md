# Yapay zekâ ajanları için giriş

Tulpar Engine: C++17, Vulkan; editör (`engine_editor`), köprü (`bridge/`) ve Tulpar dili tarafı (`tulpar/`).

## Ne yapmak istiyorsun?

| iş | oku |
|---|---|
| Sahne kurmak, editörü sürmek, oyunu oynamak | [docs/YAPAY-ZEKA.md](docs/YAPAY-ZEKA.md) |
| `.sahne` metni yazmak | [docs/SAHNE-BICIMI.md](docs/SAHNE-BICIMI.md) |
| Oyun kodu (`.tpr`) yazmak | [tulpar/README.md](tulpar/README.md), `tulpar/engine.tpr` |
| Motorda bir şeyin nerede olduğunu bulmak | [docs/OZELLIK-HARITASI.md](docs/OZELLIK-HARITASI.md) (üretilir, elle yazılmaz) |
| Açık iş, bilinen tuzak | [docs/YAPILACAKLAR.md](docs/YAPILACAKLAR.md), [docs/TUZAKLAR.md](docs/TUZAKLAR.md) |

## Derle ve sına

```bash
cmake -S . -B yapi && cmake --build yapi -j
./yapi/engine_tests surucu        # ada göre süzülür; argümansız hepsi
python3 tools/layer_check.py      # katman kuralları
tools/arayuz_kapi.sh              # editör arayüzü, uçtan uca
tools/ajan_kapi.py                # yapay zekâ denetimi, uçtan uca
tools/yerel_ci.sh                 # hepsi (uzun)
```

## Kurallar

- STL kapsayıcısı, istisna ve RTTI yok (testlerde de). Kare içinde bellek ayrılmaz; `SceneDesc` yığına konmaz (`static`).
- Pencere açma: doğrulama penceresiz yapılır (`--headless`, `--surucu`, `tools/arayuz.py`).
- Koşmayan kapı yeşil değildir: `ATLANDI` satırlarını oku ve bildir. Test atlatılarak yeşil elde edilmez.
- Her kapının, bozulunca kırmızı verdiğini gösteren bir pozitif kontrolü olur.
- Hata düzeltince `docs/TUZAKLAR.md`'ye belirti, kök sebep, ölçüm ve kural yazılır.
- Dosya, test ya da belge ekleyince `python3 tools/ozellik_haritasi.py` koşulur.
- Kod yorumları ASCII Türkçe, belgeler tam Türkçe.
