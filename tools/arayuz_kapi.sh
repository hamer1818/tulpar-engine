#!/usr/bin/env bash
# Arayuz surucusu kapisi (docs/ARAYUZ-SURUCUSU.md): penceresiz editor tests/arayuz/temel.txt
# senaryosunu kosar (menu, hiyerarsi tiklamasi, Delete/Ctrl+Z, metin girisi) — cikis 0 olmali.
# tests/arayuz/sade_dil.txt (U11 A1): Basit kipte Konsol sade (motor satiri, uzun yol, fps yok); Gelismis'te
#   gorunur (pozitif kontrol). tulpar yoksa ATLANDI.
# tests/arayuz/hazirlar.txt (U10 B4b): Dondur + Salla hazirlari oyunda hareket ettirir (sonda _bitir kancasi);
#   pozitif kontrol: hiz/yukseklik 0 -> yerinde. G3: Patlat haziri Parcacik kartini ekler, carpma sondasi 25 parcacik
#   patlatir; kontrol: esik 100 -> 0. tulpar yoksa ATLANDI.
# tests/arayuz/kaynaklar.txt (U11 B5): bos Kaynaklar eylemli, Model ice aktar kopyalar; kontrol: once karo yok.
# tests/arayuz/ilk_adimlar{,_gizli}.txt (U11 B4): kart sablonu anlatir, adimlar isaretlenir, gizle kalici.
# tests/arayuz/izgara.txt (U11 C4): Izgara dugmesi gercekten cizer; kontrol: kapaliyken goruntu duz.
# tests/arayuz/sahne_ozeti.txt (U11 C5): secimsiz Ozellikler sahne ozeti; kontrol: ayarlar Dunya sekmesinde.
# tests/arayuz/model_ayar.txt (M1): Kaynaklar sag tik -> ice aktarma ayarlari, cm canli onizleme, Kaydet .ayar yazar.
# tests/arayuz/animator_grafik.txt (A3): .animator cift tik -> durum grafigi; etikete tik satira gider; kontrol: kapali -> etiket yok.
# tests/arayuz/kullanici_karakter.txt (A8): yeni oyun + model -> otomatik animator -> Devriye -> oyunda yurur; kontrol: hiz 0.
# tests/arayuz/animator_grafik_duzenle.txt (A8b): grafikten Durum ekle / Gecis ekle / red / Geri al; dosya diskte denetlenir.
# tests/arayuz/animator_kart.txt (A8c): Animasyon karti Hareketler: roller, Hareket ekle, Geri al; dosya kabukta denetlenir.
# tests/arayuz/animator_otomatik.txt (A8): Animasyon karti tek tik otomatik animator, onizleme hizi, canli grafik, kaldir/geri al, Ctrl+S.
# tests/arayuz/oynat_kok{,_kontrol}.txt (A4): F5 fizik onizlemesinde `kok` durumu varligi yurutur (kartta 2.0 m/s); kontrol: kok'suz 0.0.
# tests/arayuz/kaynak_onizleme.txt: sahnede olmayan model karoda onizlenir (ThumbCache); kontrol: bozuk.glb hata sayilir, simgede kalir.
# tests/arayuz/cokgen.txt (P2): Ekle > Cokgen tikla-nokta cizer, Enter yazar, tutamac surukler, geri al tohuma doner.
# tests/arayuz/ekle_menu.txt (U11 B2): Basit kipte sade "+"/Ekle, secim varken ekleme; kontrol: Gelismis tam liste.
# tests/arayuz/tercihler{,_kalici}.txt (U11 B1): yazi boyu kalici (menu ogesi boyu buyur), otomatik kayit, duzen
#   sifirla; kontrol: varsayilan boyla ilk kosum + aralik dolmadan "otomatik kaydedildi" yok.
# tests/arayuz/karsilama.txt (U11 A3): sablon karti + Ingilizce ad bos -> Turkce ad; kontrol: ad yokken uyari satiri.
# tests/arayuz/ana_betik.txt (U10 B7): Oynat > Ana betigi ac -> oyun.tpr Kod panelinde, "nesneye ekle" yok (kontrol:
#   siradan betikte var).
# tests/arayuz/betik_karti.txt (U10 B5): kart kancalari isaretler, bagli degil -> Bagla -> bagli; Kod panelinde
#   _guncelle eklenince "her karede" isaretlenir. Pozitif kontrol senaryonun icinde: ayni satir once cizgili.
# tests/arayuz/yeni_betik.txt (U10 B4): Davranis ekle -> hazir + Turkce ad -> olusan betik oyunda calisir.
# tests/arayuz/hata_satiri.txt (U10 B3): bozuk betik -> Oynat -> "Kodu ac (satir 3)" -> Kod paneli o satirda.
# tests/arayuz/ana_kod_nesne.txt: oyun.tpr nesneyi adiyla aniyorsa Ozellikler karti; anmiyorsa yok (kontrol).
# tests/arayuz/kod.txt (U10 B2): cift tik Kod panelinde acar, panelden nesneye ekler, Ctrl+S yazar.
# tests/arayuz/betik_{yeni,eski}.txt (U10 B1): atanan betik oyunda GERCEKTEN calisir; eski projede editor baglar.
#   Pozitif kontrol: baglanmamis eski projede ayni betik CALISMAZ ("betik kancasi YOK"). tulpar yoksa ATLANDI.
# tests/arayuz/ornek.txt: karsilamadaki Ornek: Bilardo gecici oyun dizinine uretilip acilmali.
# tests/arayuz/klavye_acilis{,_bos}.txt: karsilama yalniz klavyeyle (odak + yaz + Enter); bos adla Enter olusturmaz.
# tests/arayuz/dil_en.txt (TULPAR_EDITOR_DIL=en): menuler/paneller Ingilizce, Turkce basliklar kalmaz.
# tests/arayuz/animasyon_onizleme.txt (A1): Animasyon karti klip secici + Onizle; goruntu farki (acikken degisir, durdurunca sabit).
# tests/arayuz/arazi_yontma{,_yeniden}.txt (H3): damga + Ctrl+S -> .yontma + `arazi_yontma 0`, engine_sahnec gomer,
#   ac + kaydet BAYT-ESIT; kontrol: yontmasiz sahnede .yontma yaratilmaz.
# tests/arayuz/arazi_geri_al.txt + arazi_firca.txt (E12): damga/darbe/sifirla tek tek geri alinir (sonuc yalniz-tepe
#   dosyasiyla bayt-esit); kontrol: tepe + 1 darbe farkli (firca yontuyor).
# tests/arayuz/malzeme_doku{,_yeniden}.txt (H4): deneme dokusu sec + Ctrl+S -> `doku` + `malzeme_doku` satiri ve PNG,
#   engine_sahnec okur ve gomer, ac + kaydet BAYT-ESIT; kontrol: PNG silinince sahnec durur, editor uyarir.
# tests/arayuz/ruzgar.txt (H5): ruzgarli/ruzgarsiz ates sahnesi; onizlemede parcacik agirlik merkezi ruzgar yonune kaymali.
# tests/arayuz/kaydet.txt GECICI KOPYA sahneyle: iki Ctrl+S, yol unutulmamali, dosya 7 varlikla yazilmali.
# POZITIF KONTROL: tests/arayuz/pozitif_kontrol.txt (olmayan oge) cikis 1 + HATA satiri vermeli.
#   tools/arayuz_kapi.sh [cikti-dizini]
set -uo pipefail
KOK="$(cd "$(dirname "$0")/.." && pwd)"
ED="${ED:-$KOK/yapi/engine_editor}"
D="${1:-$(mktemp -d)}"; mkdir -p "$D/temel" "$D/pk" "$D/kaydet" "$D/ornek" "$D/klavye" "$D/klavye_bos" "$D/dil_en" "$D/anim"
[ -x "$ED" ] || { echo "HATA: $ED yok"; exit 2; }
kos() {  # kos <senaryo> <dizin> [editor argumanlari...]
  local s="$1" d="$2"; shift 2
  ( cd "$KOK" && DISPLAY= WAYLAND_DISPLAY= TULPAR_ENGINE_HEADLESS=60 timeout 300 "$ED" --size 1600x900 \
      --surucu "$KOK/tests/arayuz/$s" --surucu-dizin "$d" "$@" > "$d/editor.log" 2>&1 )
}
# Kaydet senaryosu depodaki sahneye YAZMASIN: kaynaklariyla birlikte gecici kopya.
cp -r "$KOK/tests/assets" "$D/kaydet/assets"
kos temel.txt "$D/temel" & p1=$!
kos pozitif_kontrol.txt "$D/pk" & p2=$!
kos kaydet.txt "$D/kaydet" --scene "$D/kaydet/assets/editor.sahne" & p3=$!
# Ornek bilardo kullanicinin ~/TulparOyunlari'na DEGIL gecici dizine uretilsin.
TULPAR_OYUNLAR_DIZINI="$D/ornek/oyunlar" kos ornek.txt "$D/ornek" --karsilama & p4=$!
TULPAR_OYUNLAR_DIZINI="$D/klavye/oyunlar" kos klavye_acilis.txt "$D/klavye" --karsilama & p5=$!
TULPAR_OYUNLAR_DIZINI="$D/klavye_bos/oyunlar" kos klavye_acilis_bos.txt "$D/klavye_bos" --karsilama & p6=$!
TULPAR_EDITOR_DIL=en TULPAR_DIL_EKSIK="$D/dil_en/eksik.txt" kos dil_en.txt "$D/dil_en" --scene "$KOK/tests/assets/editor.sahne" & p7=$!
# A1 animasyon onizleme: iskeletli sallanan karakter, Oynat'a basmadan Onizle.
python3 "$KOK/tools/make_test_karakter.py" 12 600 "$D/anim/karakter.gltf" > /dev/null
printf '%s\n' "tulpar-sahne 1" "isik-yon 0.5 1 0.35" "isik-ortam 0.4 0.4 0.45" "isik-gunes 0.85" "golge 0 1 -1 6 20" \
  "kamera 0 0.6 0 0.0 0.3 3" 'kaynak "karakter.gltf"' 'nesne "k0"' "  konum 0 0 0" "  donus 0 0 0" "  olcek 2 2 2" \
  "  model kaynak 0 1 1 1" "  animasyon 0 0 1" "son" > "$D/anim/k.sahne"
kos animasyon_onizleme.txt "$D/anim" --scene "$D/anim/k.sahne" & p8=$!
wait $p1; r1=$?; wait $p2; r2=$?; wait $p3; r3=$?; wait $p4; r4=$?; wait $p5; r5=$?; wait $p6; r6=$?; wait $p7; r7=$?; wait $p8; r8=$?
kirmizi=0
n=$(grep -c '^\.son .* tamam' "$D/temel/yanit.txt" 2>/dev/null || echo 0)
if [ $r1 = 0 ] && [ -s "$D/temel/menu.png" ] && [ -s "$D/temel/secili.png" ]; then
  echo "  temel senaryo: $n komut tamam, ekranlar $D/temel/{menu,secili}.png"
else
  echo "  KIRMIZI temel senaryo (cikis $r1):"; grep -E 'HATA|^> ' "$D/temel/yanit.txt" 2>/dev/null | tail -4 | sed 's/^/      /'
  tail -5 "$D/temel/editor.log" | sed 's/^/      /'; kirmizi=1
fi
nk=$(grep -c '^nesne ' "$D/kaydet/assets/editor.sahne" 2>/dev/null || echo 0)
if [ $r3 = 0 ] && [ "$nk" = 7 ]; then
  echo "  kaydet senaryosu: iki Ctrl+S, yol korundu, dosyada $nk varlik"
else
  echo "  KIRMIZI kaydet senaryosu (cikis $r3, dosyada $nk varlik):"; grep -E 'HATA|^> ' "$D/kaydet/yanit.txt" 2>/dev/null | tail -4 | sed 's/^/      /'
  kirmizi=1
fi
ob="$D/ornek/oyunlar/Ornek_Bilardo"
if [ $r4 = 0 ] && [ -s "$ob/assets/bilardo.sahneb" ] && grep -q 'func oto_nisan' "$ob/oyun.tpr" 2>/dev/null; then
  echo "  ornek senaryosu: Ornek: Bilardo uretildi + acildi (41 varlik), bilardo.sahneb derlendi"
else
  echo "  KIRMIZI ornek senaryosu (cikis $r4):"; grep -E 'HATA|^> ' "$D/ornek/yanit.txt" 2>/dev/null | tail -4 | sed 's/^/      /'
  ls "$ob" "$ob/assets" 2>&1 | head -6 | sed 's/^/      /'; kirmizi=1
fi
if [ $r5 = 0 ] && [ -s "$D/klavye/oyunlar/klavye_kapisi/assets/arena.sahne" ]; then
  echo "  klavye acilis: yalniz klavyeyle (odak + yaz + Enter) proje olustu"
else
  echo "  KIRMIZI klavye acilis (cikis $r5):"; grep -E 'HATA|^> ' "$D/klavye/yanit.txt" 2>/dev/null | tail -4 | sed 's/^/      /'; kirmizi=1
fi
if [ $r6 = 0 ] && [ ! -e "$D/klavye_bos/oyunlar" ]; then
  echo "  klavye acilis pozitif kontrol: bos adla Enter proje olusturmadi"
else
  echo "  KAPI BOZUK: bos adla Enter proje olusturdu (cikis $r6)"; kirmizi=1
fi
if [ $r7 = 0 ] && [ -s "$D/dil_en/dil_en.png" ]; then
  echo "  dil English: ana pencere + menuler Ingilizce cizildi, Turkce basliklar kalmadi"
  # Kapsam tavani (ratchet): turda Turkce KALAN metin sayisi tavani asmamali; ceviri eklendikce tavan INER.
  if python3 "$KOK/tools/dil_kapsam.py" "$D/dil_en/eksik.txt" 1 > "$D/dil_en/kapsam.txt" 2>&1; then
    echo "  $(tail -1 "$D/dil_en/kapsam.txt")"
  else
    echo "  KIRMIZI dil kapsam: $(tail -1 "$D/dil_en/kapsam.txt")"; head -8 "$D/dil_en/kapsam.txt" | sed 's/^/      /'; kirmizi=1
  fi
else
  echo "  KIRMIZI dil English (cikis $r7):"; grep -E 'HATA|^> ' "$D/dil_en/yanit.txt" 2>/dev/null | tail -4 | sed 's/^/      /'; kirmizi=1
fi
if [ $r8 = 0 ]; then
  fark() { python3 - "$1" "$2" <<'PY'
import sys
from PIL import Image, ImageChops
a, b = Image.open(sys.argv[1]).convert("L"), Image.open(sys.argv[2]).convert("L")
box = (340, 170, 1230, 860)   # gorunum bolgesi (1600x900)
d = ImageChops.difference(a.crop(box), b.crop(box))
print(sum(1 for v in d.getdata() if v > 24))
PY
  }
  fa="$(fark "$D/anim/anim_a.png" "$D/anim/anim_b.png")"; fc="$(fark "$D/anim/anim_c.png" "$D/anim/anim_d.png")"
  if [ "${fa:-0}" -gt 150 ] && [ "${fc:-9999}" -lt 20 ]; then
    echo "  animasyon onizleme: Onizle acikken kareler degisti ($fa piksel), Durdur'dan sonra sabit ($fc piksel; kontrol)"
  else
    echo "  KIRMIZI animasyon onizleme: onizleme farki $fa piksel (>150 beklenir), durdurunca $fc (<20 beklenir)"; kirmizi=1
  fi
else
  echo "  KIRMIZI animasyon onizleme (cikis $r8):"; grep -E 'HATA|^> ' "$D/anim/yanit.txt" 2>/dev/null | tail -4 | sed 's/^/      /'; kirmizi=1
fi
if [ $r2 = 1 ] && grep -q 'HATA: "Boyle Bir Menu Ogesi Yok"' "$D/pk/yanit.txt" 2>/dev/null; then
  echo "  pozitif kontrol: olmayan oge dustu (cikis 1)"
else
  echo "  KAPI BOZUK: olmayan oge dusmedi (cikis $r2)"; kirmizi=1
fi
# --- A4: kok hareketi F5 FIZIK onizlemesinde (tulpar gerekmez; oyun projesi degil -> gomulu degil, ic onizleme) ---
# skin_karakter.gltf 'yuru' koku 1 m/s, olcek 2 -> kartta canli hiz 2.0 m/s. Kontrol: ayni sahne `kok`suz animatorle 0.0 m/s.
KK="$D/kok"
for t in kok kontrol; do
  mkdir -p "$KK/$t/ui"; cp "$KOK/tests/assets/skin_karakter.gltf" "$KK/$t/k.gltf"
  printf '%s\n' "tulpar-sahne 1" "isik-yon 0.5 1 0.35" "isik-ortam 0.4 0.4 0.45" "isik-gunes 0.85" "golge 0 1 -1 6 20" \
    "kamera 0 0.6 0 0.0 0.3 6" 'kaynak "k.gltf"' 'nesne "k0"' "  konum 0 0 0" "  donus 0 0 0" "  olcek 2 2 2" \
    "  model kaynak 0 1 1 1" "  animasyon 0 0 1" '  animator "k.animator"' "son" > "$KK/$t/k.sahne"
done
printf 'tulpar-animator 1\nparam hiz sayi 0\ndurum y klip yuru dongu kok\n' > "$KK/kok/k.animator"
printf 'tulpar-animator 1\nparam hiz sayi 0\ndurum y klip yuru dongu\n' > "$KK/kontrol/k.animator"
kos oynat_kok.txt "$KK/kok/ui" --scene "$KK/kok/k.sahne"; rkk=$?
kos oynat_kok_kontrol.txt "$KK/kontrol/ui" --scene "$KK/kontrol/k.sahne"; rkc=$?
if [ $rkk = 0 ] && [ $rkc = 0 ]; then echo "  kok hareketi (F5 fizik onizlemesi): varlik kokle 2.0 m/s yurudu, durunca hiz satiri gitti (kontrol: kok'suz 0.0 m/s)"
else echo "  KIRMIZI kok hareketi (cikis $rkk / kontrol $rkc):"; grep -hE 'HATA|> ' "$KK"/*/ui/yanit.txt 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
# --- U10 B1: betik baglama (yeni ve eski proje) ---
betik_proje() {  # betik_proje <dizin> : arena projesi + duvara dondur.tpr
  "$ED" --yeni-oyun "$1" --kimlik bk --onek BK --tr "Betik Kapisi" --en "Script Gate" > /dev/null 2>&1 || return 1
  mkdir -p "$1/assets/betikler"
  printf 'func dondur_baslat(id) {\n    logla("BETIK_KAPI_CALISTI " + sahne_adi(id));\n}\n' > "$1/assets/betikler/dondur.tpr"
  python3 - "$1/assets/arena.sahne" <<'PY'
import sys
p=sys.argv[1]; s=open(p).read()
s=s.replace('nesne "duvar_dogu"\n','nesne "duvar_dogu"\n  betik "betikler/dondur.tpr" etkin\n',1)
open(p,'w').write(s)
PY
}
# --- U11 B5: bos Kaynaklar + model ice aktar (tulpar gerekmez) ---
KY="$D/kaynak"; mkdir -p "$KY/ui"
"$ED" --yeni-oyun "$KY/p" --kimlik kay --onek KY --tr "Kaynak" --en "Asset" > /dev/null 2>&1
TULPAR_DOSYA_SECICI="sabit:$KOK/tests/assets/checker_cube.gltf" kos kaynaklar.txt "$KY/ui" --scene "$KY/p/assets/arena.sahne" --kip basit; rky=$?
if [ $rky = 0 ] && cmp -s "$KOK/tests/assets/checker_cube.gltf" "$KY/p/assets/checker_cube.gltf"; then
  echo "  kaynaklar: bos durum eylemli, Model ice aktar -> checker_cube.gltf proje klasorunde ve listede"
else echo "  KIRMIZI kaynaklar (cikis $rky):"; grep -E 'HATA|> ' "$KY/ui/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
# --- Kaynaklar: sahnede olmayan modelin onizlemesi (2026-11-17; tulpar gerekmez) ---
KO="$D/karo_onizleme"; mkdir -p "$KO/ui"
"$ED" --yeni-oyun "$KO/p" --kimlik ko --onek KO --tr "Karo" --en "Tile" > /dev/null 2>&1
cp "$KOK/tests/assets/checker_cube.gltf" "$KOK/tests/assets/skin_karakter.gltf" "$KO/p/assets/" 2>/dev/null
printf 'glTF bozuk dosya' > "$KO/p/assets/bozuk.glb"
kos kaynak_onizleme.txt "$KO/ui" --scene "$KO/p/assets/arena.sahne" --kip basit; rko=$?
kos_satir=$(grep 'karo onizleme:' "$KO/ui/editor.log" 2>/dev/null | tail -1)
if [ $rko = 0 ] && echo "$kos_satir" | grep -q 'son karede 2 karo | onbellek yuklenen 2, hata 1,'; then
  echo "  kaynak onizleme: sahnede olmayan 2 model gercek onizlemeyle cizildi; bozuk.glb simgede kaldi, hata sayildi (kontrol)"
else echo "  KIRMIZI kaynak onizleme (cikis $rko): ${kos_satir:-satir yok}"; grep -E 'HATA|> ' "$KO/ui/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
# --- U11 B4: Ilk adimlar karti (yeni fabrika projesi; tulpar gerekmez) ---
# Proje yolu BILEREK uzun (>128 bayt sahne yolu, Tuzaklar 8dh tekrari 2026-11-17): kesik ia_sahne her karede "sahne degisti"
# sayip adimlari sifirliyordu; kisa mktemp yolunda kapi bunu goremiyordu.
IA="$D/ilk/uzun_yol_kapisi_$(printf '%080d' 0)"; mkdir -p "$IA/ui1" "$IA/ui2"
"$ED" --yeni-oyun "$IA/p" --kimlik ilk --onek IL --tr "Ilk Adim" --en "First Step" > /dev/null 2>&1
TULPAR_EDITOR_AYAR_DIZINI="$IA/ayar" kos ilk_adimlar.txt "$IA/ui1" --scene "$IA/p/assets/arena.sahne" --kip basit; ria1=$?
TULPAR_EDITOR_AYAR_DIZINI="$IA/ayar" kos ilk_adimlar_gizli.txt "$IA/ui2" --scene "$IA/p/assets/arena.sahne" --kip basit; ria2=$?
if [ $ria1 = 0 ] && [ $ria2 = 0 ] && grep -qE "^26 .*/p$" "$IA/ayar/ilk_adimlar.txt" 2>/dev/null; then
  echo "  ilk adimlar: kart sablonu anlatti, nesne ekle + kaydet isaretlendi, gizle kalici (bitler 26)"
else echo "  KIRMIZI ilk adimlar (cikis $ria1/$ria2):"; grep -hE 'HATA|> ' "$IA"/ui*/yanit.txt 2>/dev/null | tail -3 | sed 's/^/      /'; cat "$IA/ayar/ilk_adimlar.txt" 2>&1 | head -2 | sed 's/^/      /'; kirmizi=1; fi
# --- U11 C4: zemin izgarasi gercekten cizilir (tulpar gerekmez) ---
IZ="$D/izgara"; mkdir -p "$IZ/ui"; cp -r "$KOK/tests/assets" "$IZ/assets"
kos izgara.txt "$IZ/ui" --scene "$IZ/assets/editor.sahne" --kip basit; riz=$?
izs=$(python3 - "$IZ/ui/izgara_acik.png" "$IZ/ui/izgara_kapali.png" <<'PYI' 2>/dev/null
import sys
from PIL import Image, ImageStat
v=[]
for f in sys.argv[1:3]:
    im=Image.open(f).convert('L'); w,h=im.size
    v.append(ImageStat.Stat(im.crop((int(w*0.22),int(h*0.2),int(w*0.75),int(h*0.9)))).stddev[0])
print('%.1f %.1f' % (v[0], v[1]))
PYI
)
ia=${izs%% *}; ik=${izs##* }
if [ $riz = 0 ] && [ -n "$izs" ] && awk "BEGIN{exit !($ia > $ik + 4.0)}"; then
  echo "  izgara: acikken gorunum dokulu (sapma $ia), kapaliyken duz ($ik)"
else echo "  KIRMIZI izgara (cikis $riz, sapma acik/kapali: ${izs:-olculemedi})"; grep -E 'HATA|> ' "$IZ/ui/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
# --- U11 C5: secimsiz Ozellikler = sahne ozeti; gizmolar Gorunum menusunde (tulpar gerekmez) ---
SO="$D/ozet"; mkdir -p "$SO/ui"; cp -r "$KOK/tests/assets" "$SO/assets"
kos sahne_ozeti.txt "$SO/ui" --scene "$SO/assets/editor.sahne" --kip basit; rso=$?
if [ $rso = 0 ]; then echo "  sahne ozeti: secimsiz Ozellikler dunya ayarlarini tekrarlamiyor; Dunya sekmesinde var (kontrol); gizmolar Gorunum'de"
else echo "  KIRMIZI sahne ozeti (cikis $rso):"; grep -E 'HATA|> ' "$SO/ui/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
# --- U11 B2: sade "+" / ana menu "Ekle" (tulpar gerekmez) ---
EK="$D/ekle"; mkdir -p "$EK/ui"; cp -r "$KOK/tests/assets" "$EK/assets"
kos ekle_menu.txt "$EK/ui" --scene "$EK/assets/editor.sahne" --kip basit; rek=$?
if [ $rek = 0 ]; then echo "  ekle menusu: Basit kipte sade agac, secim varken Ekle > Sekiller > Kup eklendi; Gelismis'te tam liste (kontrol)"
else echo "  KIRMIZI ekle menusu (cikis $rek):"; grep -E 'HATA|> ' "$EK/ui/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
# --- P2: cokgen cizim araci (tikla-nokta, Geri sil, Enter, tutamac surukle, geri al; tulpar gerekmez) ---
CK="$D/cokgen"; mkdir -p "$CK/ui"
cp -r "$KOK/tests/assets" "$CK/assets"
kos cokgen.txt "$CK/ui" --scene "$CK/assets/editor.sahne" --kip basit --size 1280x720; rck=$?  # tiklar Gorunum koordinatinda: boyut sabit
if [ $rck = 0 ]; then echo "  cokgen araci: 6 tik -> Geri sil -> Enter 5 nokta, tutamac suruklendi, iki Ctrl+Z tohum kareye dondu (kontrol: Enter oncesi 4 nokta)"
else echo "  KIRMIZI cokgen araci (cikis $rck):"; grep -E 'HATA|> ' "$CK/ui/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
# --- P2 duzenleme: nokta sec, kenari bol, delik ac (geri al kontrolu), Ctrl+S; dosya burada denetlenir ---
CD="$D/cokgen_duzenle"; mkdir -p "$CD/ui"
cp -r "$KOK/tests/assets" "$CD/assets"
kos cokgen_duzenle.txt "$CD/ui" --scene "$CD/assets/editor.sahne" --kip basit --size 1280x720; rcd=$?
if [ $rcd = 0 ] && grep -qE '^  cokgen [0-9.]+ 6 ' "$CD/assets/editor.sahne" && [ "$(grep -c '^  cokgen_delik 4 ' "$CD/assets/editor.sahne")" = 2 ]; then
  echo "  cokgen duzenleme: nokta secildi, kenar bolundu (6 nokta), iki delik acildi ve kaydedildi (kontrol: Ctrl+Z deligi geri aldi)"
else echo "  KIRMIZI cokgen duzenleme (cikis $rcd):"; grep -E 'HATA|> ' "$CD/ui/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; grep -E '^  cokgen' "$CD/assets/editor.sahne" 2>/dev/null | sed 's/^/      dosya:/'; kirmizi=1; fi
# --- Cokgenler arasi boolean: Ctrl+A iki cokgen -> Birlestir (8 nokta) -> Ctrl+Z (TEK adim, kontrol) -> Cikar (6 nokta) -> Ctrl+S ---
CB="$D/cokgen_boolean"; mkdir -p "$CB/ui"
cp -r "$KOK/tests/assets" "$CB/assets"
kos cokgen_boolean.txt "$CB/ui" --scene "$CB/assets/cokgen_boolean.sahne" --kip basit --size 1280x720; rcb=$?
if [ $rcb = 0 ] && [ "$(grep -c '^nesne ' "$CB/assets/cokgen_boolean.sahne")" = 1 ] && grep -qx 'nesne "cokgen_a"' "$CB/assets/cokgen_boolean.sahne" \
   && grep -qE '^  cokgen [0-9.]+ 6 ' "$CB/assets/cokgen_boolean.sahne"; then
  echo "  cokgen boolean: birlestir 8 nokta, Ctrl+Z iki cokgeni tek adimda geri getirdi (kontrol), A - B 6 nokta, tek nesne kaydedildi"
else echo "  KIRMIZI cokgen boolean (cikis $rcb):"; grep -E 'HATA|> ' "$CB/ui/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; grep -E '^nesne|^  cokgen' "$CB/assets/cokgen_boolean.sahne" 2>/dev/null | sed 's/^/      dosya:/'; kirmizi=1; fi
# --- M1: model ice aktarma ayarlari (sag tik -> pencere -> cm -> Kaydet; dosya icerigi burada denetlenir) ---
MA="$D/model_ayar"; mkdir -p "$MA/ui"
cp -r "$KOK/tests/assets" "$MA/assets"
rm -f "$MA/assets/checker_cube.gltf.ayar"
kos model_ayar.txt "$MA/ui" --scene "$MA/assets/editor.sahne" --kip basit --size 1280x720; rma=$?  # sag tik karo koordinatinda
if [ $rma = 0 ] && grep -qx 'birim cm' "$MA/assets/checker_cube.gltf.ayar" 2>/dev/null && grep -qx 'lod1 24' "$MA/assets/checker_cube.gltf.ayar" && grep -qx 'lod2 34' "$MA/assets/checker_cube.gltf.ayar"; then
  echo "  model ayari: sag tik -> pencere, cm secince boyut 1 -> 0.01 m (canli), Kaydet checker_cube.gltf.ayar'a 'birim cm' + lod1 24 / lod2 34 yazdi, Istatistik'te karakter yuku (kontrol: once 1 m, kayitli, LOD alani kapali)"
else echo "  KIRMIZI model ayari (cikis $rma, dosya: $(tr '\n' ' ' < "$MA/assets/checker_cube.gltf.ayar" 2>/dev/null || echo yok))"; grep -E 'HATA|> ' "$MA/ui/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
# --- A3: animator durum grafigi (Kaynaklar cift tik -> Kod panelinde grafik, tik satira gider, tablo, bozuk metin; tulpar gerekmez) ---
AG="$D/animator_grafik"; mkdir -p "$AG/ui"
cp -r "$KOK/tests/assets" "$AG/assets"
printf '%s\n' "tulpar-animator 1" "param hiz sayi 0" "param ziplama tetik" "durum bekle klip salla" "durum kos karisim hiz" \
  "  nokta 0 salla" "  nokta 3 egil" "son" "durum zipla klip egil tek" "durum yalniz klip salla" \
  "gecis bekle kos sure 0.3 eger hiz > 0.5" "gecis kos bekle sure 0.3 eger hiz < 0.5" \
  "gecis herhangi zipla sure 0.1 tetik ziplama" "gecis zipla bekle sure 0.2 bitince" "baslangic bekle" > "$AG/assets/yuru.animator"
kos animator_grafik.txt "$AG/ui" --scene "$AG/assets/editor.sahne"; rag=$?
if [ $rag = 0 ]; then echo "  animator grafigi: 4 durum/4 gecis, kosul etiketi, ulasilamaz uyarisi, etikete tik -> satir 13, tablo, bozuk metinde son gecerli hal (kontrol: grafik kapali -> etiket yok)"
else echo "  KIRMIZI animator grafigi (cikis $rag):"; grep -E 'HATA|> ' "$AG/ui/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
# --- A8: kodsuz animator (Animasyon karti tek tik -> <model>.animator + bagla, onizleme hizi, Duzenle -> canli grafik, Kaldir/geri al,
# Ctrl+S sahneye `animator` satiri). Olcut: senaryo cikisi 0 VE dosya yazildi VE sahnede satir var (yalniz senaryo yetmez: Ctrl+S'in
# dosyaya ne yazdigini senaryo goremez). Kontrol senaryonun icinde: olusturmadan once durum satiri yok.
A8="$D/anim8"; mkdir -p "$A8"
cp "$KOK/tests/assets/karakter_kup.gltf" "$A8/"
printf '%s\n' "tulpar-sahne 1" "isik-yon 0.5 1 0.35" "isik-ortam 0.4 0.4 0.45" "isik-gunes 0.85" "golge 0 1 -1 6 20" \
  "kamera 0 0.6 0 0.0 0.3 3" 'kaynak "karakter_kup.gltf"' 'nesne "k0"' "  konum 0 0 0" "  donus 0 0 0" "  olcek 1 1 1" \
  "  model kaynak 0 1 1 1" "  animasyon 0 0 1 dongu" "son" > "$A8/k.sahne"
kos animator_otomatik.txt "$A8" --scene "$A8/k.sahne"; ra8=$?
if [ $ra8 = 0 ] && [ -s "$A8/karakter_kup.animator" ] && grep -q '^  animator "karakter_kup.animator"$' "$A8/k.sahne"; then
  echo "  kodsuz animator: tek tik olustur+bagla, hiz 3 -> 'hareket · 3.0 m/s', grafikte 'su an', kaldir/geri al, sahnede animator satiri"
else
  echo "  KIRMIZI kodsuz animator (cikis $ra8, dosya $([ -s "$A8/karakter_kup.animator" ] && echo var || echo YOK), sahne satiri $(grep -c animator "$A8/k.sahne" 2>/dev/null)):"
  grep -E 'HATA|> ' "$A8/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1
fi
# --- A8b: animatoru grafikten duzenleme (Durum ekle varsayilanlari, tetikli gecis, red edilen 'bitince', Geri al). Olcut: senaryo
# cikisi 0 VE diskteki dosya beklenen satirlari tasir VE reddedilen/geri alinan 'bitince' satiri YOK (grafik her islemi hemen kaydeder).
A8B="$D/anim8b"; mkdir -p "$A8B"
cp "$KOK/tests/assets/karakter_kup.gltf" "$A8B/"
printf '%s\n' "tulpar-sahne 1" "isik-yon 0.5 1 0.35" "isik-ortam 0.4 0.4 0.45" "isik-gunes 0.85" "golge 0 1 -1 6 20" \
  "kamera 0 0.6 0 0.0 0.3 3" 'kaynak "karakter_kup.gltf"' 'nesne "k0"' "  konum 0 0 0" "  donus 0 0 0" "  olcek 1 1 1" \
  "  model kaynak 0 1 1 1" "  animasyon 0 0 1 dongu" "son" > "$A8B/k.sahne"
kos animator_grafik_duzenle.txt "$A8B" --scene "$A8B/k.sahne"; ra8b=$?
af="$A8B/karakter_kup.animator"
if [ $ra8b = 0 ] && grep -q '^durum saldiri klip saldiri tek$' "$af" && grep -q '^gecis herhangi saldiri sure 0.2 tetik zipla$' "$af" \
   && grep -q '^param zipla tetik$' "$af" && ! grep -q 'bitince' "$af"; then
  echo "  animator grafik duzenleme: Durum ekle (saldiri, Tek) + tetikli gecis dosyada; karisimdan 'bitince' reddedildi; Geri al geri aldi"
else
  echo "  KIRMIZI animator grafik duzenleme (cikis $ra8b):"; grep -E 'HATA|> ' "$A8B/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'
  sed 's/^/      | /' "$af" 2>/dev/null; kirmizi=1
fi
# --- A8c: Animasyon karti HAREKETLER (roller + Hareket ekle + Geri al). Olcut: senaryo cikisi 0 VE dosyada tek seferlik durum,
# tetik ve iki gecis VE 'saldiri' durumu TEK kez (Geri al'dan sonra yeniden ekleme cift yazmadi).
A8C="$D/anim8c"; mkdir -p "$A8C"
cp "$KOK/tests/assets/karakter_kup.gltf" "$A8C/"
printf '%s\n' "tulpar-sahne 1" "isik-yon 0.5 1 0.35" "isik-ortam 0.4 0.4 0.45" "isik-gunes 0.85" "golge 0 1 -1 6 20" \
  "kamera 0 0.6 0 0.0 0.3 3" 'kaynak "karakter_kup.gltf"' 'nesne "k0"' "  konum 0 0 0" "  donus 0 0 0" "  olcek 1 1 1" \
  "  model kaynak 0 1 1 1" "  animasyon 0 0 1 dongu" "son" > "$A8C/k.sahne"
kos animator_kart.txt "$A8C" --scene "$A8C/k.sahne"; ra8c=$?
cf="$A8C/karakter_kup.animator"
if [ $ra8c = 0 ] && [ "$(grep -c '^durum saldiri klip saldiri tek$' "$cf")" = 1 ] && grep -q '^param saldiri tetik tus 1$' "$cf" \
   && grep -q '^gecis herhangi saldiri sure 0.1 tetik saldiri$' "$cf" && grep -q '^gecis saldiri hareket sure 0.2 bitince$' "$cf"; then
  echo "  animator karti: Bekle/Yuru/Kos satirlari, Hareket ekle (saldiri: tek + tetik + tus 1 + giris/donus), Geri al kaldirdi, yeniden eklendi"
else
  echo "  KIRMIZI animator karti (cikis $ra8c):"; grep -E 'HATA|> ' "$A8C/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'
  sed 's/^/      | /' "$cf" 2>/dev/null; kirmizi=1
fi
# --- U11 B1: Tercihler (yazi boyu kalici, otomatik kayit, duzen sifirla; tulpar gerekmez) ---
TR="$D/tercih"; mkdir -p "$TR/ui1" "$TR/ui2" "$TR/ui0" "$TR/ayar"
cp -r "$KOK/tests/assets" "$TR/assets"
TULPAR_EDITOR_AYAR_DIZINI="$TR/ayar0" kos tercihler_kalici.txt "$TR/ui0" --scene "$TR/assets/editor.sahne"; r0=$?  # kontrol: varsayilan boy
TULPAR_EDITOR_AYAR_DIZINI="$TR/ayar" TULPAR_EDITOR_OTO_KAYIT_SN=2 kos tercihler.txt "$TR/ui1" --scene "$TR/assets/editor.sahne"; r1=$?
TULPAR_EDITOR_AYAR_DIZINI="$TR/ayar" kos tercihler_kalici.txt "$TR/ui2" --scene "$TR/assets/editor.sahne"; r2=$?
boy() { grep -m1 '^"Dosya" @' "$1" | sed -E 's/.* ([0-9]+)x([0-9]+)\).*/\2/'; }
b0=$(boy "$TR/ui0/yanit.txt"); b2=$(boy "$TR/ui2/yanit.txt"); nk=$(grep -c '^nesne ' "$TR/assets/editor.sahne")
# U11 C6: tema kalici — ikinci acilista panel zemini ACIK; kontrol kosusunda (varsayilan) KOYU.
tz=$(python3 - "$TR/ui0/tema.png" "$TR/ui2/tema.png" <<'PYT' 2>/dev/null
import sys
from PIL import Image
v=[]
for f in sys.argv[1:3]:
    im=Image.open(f).convert('L'); w,h=im.size; v.append(im.getpixel((int(w*0.08), int(h*0.45))))
print(v[0], v[1])
PYT
)
t0=${tz%% *}; t2=${tz##* }
if [ $r0 = 0 ] && [ $r1 = 0 ] && [ $r2 = 0 ] && grep -q '^yazi = 115$' "$TR/ayar/tercihler.txt" && grep -q '^oto_kayit_dk = 1$' "$TR/ayar/tercihler.txt" \
   && [ "$nk" = 9 ] && [ -n "$b0" ] && [ -n "$b2" ] && [ "$b2" -gt "$b0" ] && grep -q '^tema = 1$' "$TR/ayar/tercihler.txt" \
   && [ -n "$tz" ] && [ "$t2" -gt 150 ] && [ "$t0" -lt 60 ]; then
  echo "  tercihler: Buyuk + 1 dk + Acik tema yazildi, kup otomatik kaydedildi (9 varlik), menu boyu $b0 -> $b2 px, panel zemini $t0 -> $t2 (kalici), duzen sifirlandi"
else echo "  KIRMIZI tercihler (cikis $r0/$r1/$r2, varlik $nk, boy $b0 -> $b2):"; grep -hE 'HATA|> ' "$TR"/ui*/yanit.txt 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
# --- U11 A3: karsilama formu (sablon karti, Ingilizce ad istege bagli; tulpar gerekmez) ---
KR="$D/karsilama"; mkdir -p "$KR/ui"
TULPAR_OYUNLAR_DIZINI="$KR/oyunlar" kos karsilama.txt "$KR/ui" --karsilama --kip basit; rkr=$?
kp="$KR/oyunlar/kart_deneme"
if [ $rkr = 0 ] && grep -q 'func oto_nisan' "$kp/oyun.tpr" 2>/dev/null && head -1 "$kp/oyun.tpr" | grep -q '^// Kart Deneme — Kart Deneme$'; then
  echo "  karsilama: Bilardo karti secildi, Ingilizce ad bos -> Turkce ad kullanildi, proje uretildi"
else echo "  KIRMIZI karsilama (cikis $rkr):"; grep -E 'HATA|> ' "$KR/ui/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; head -1 "$kp/oyun.tpr" 2>&1 | sed 's/^/      /'; kirmizi=1; fi
# --- U10 B7: Oynat > Ana betigi ac (tulpar gerekmez) ---
A="$D/ana"; mkdir -p "$A/ui"
if betik_proje "$A/p"; then
  ( kos ana_betik.txt "$A/ui" --scene "$A/p/assets/arena.sahne" ); rab=$?
  if [ $rab = 0 ]; then echo "  ana betik: Oynat menusu oyun.tpr'yi Kod panelinde acti, nesneye ekle onermedi; siradan betikte onerdi"
  else echo "  KIRMIZI ana betik (cikis $rab):"; grep -E 'HATA|> ' "$A/ui/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
else echo "  KIRMIZI ana betik: proje uretilemedi"; kirmizi=1; fi
# --- Ana kodun adla yonettigi nesne: Ozellikler'de bilgi karti (tulpar gerekmez) ---
AK="$D/anakod"; mkdir -p "$AK/ui"
"$ED" --yeni-oyun "$AK/p" --kimlik ak --onek AK --tr "Ana Kod" --en "Main Code" > /dev/null 2>&1
( kos ana_kod_nesne.txt "$AK/ui" --scene "$AK/p/assets/arena.sahne" ); rak=$?
if [ $rak = 0 ]; then echo "  ana kod nesnesi: oyuncu/parilti_1 secilince bilgi karti + oyun.tpr acilir; duvar_bati'da kart yok (kontrol)"
else echo "  KIRMIZI ana kod nesnesi (cikis $rak):"; grep -E 'HATA|> ' "$AK/ui/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
# --- U10 B5: Betik karti (tulpar gerekmez: yalniz editor) ---
K="$D/kart"; mkdir -p "$K/ui"
if betik_proje "$K/p"; then
  sed -i '/^import "assets\/betikler";/d' "$K/p/oyun.tpr"     # bagli DEGIL baslasin; kart Bagla'yi gostermeli
  ( kos betik_karti.txt "$K/ui" --scene "$K/p/assets/arena.sahne" ); rkk=$?
  if [ $rkk = 0 ] && grep -q '^import "assets/betikler";' "$K/p/oyun.tpr" && grep -q 'func dondur_guncelle(id, dt)' "$K/p/assets/betikler/dondur.tpr"; then
    echo "  betik karti: baslarken isaretli, bagli degil -> Bagla -> bagli; _guncelle eklenince her karede isaretlendi"
  else echo "  KIRMIZI betik karti (cikis $rkk):"; grep -E 'HATA|> ' "$K/ui/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
else echo "  KIRMIZI betik karti: proje uretilemedi"; kirmizi=1; fi
oyun_kos() {  # oyun_kos <proje> <gunluk>
  ( cd "$1" && TULPAR_ENGINE_DIR="$KOK" bash tools/ortam.sh > /dev/null 2>&1; \
    DISPLAY= WAYLAND_DISPLAY= TULPAR_ENGINE_HEADLESS=40 timeout 200 tulpar --ext "$KOK/yapi/tulpar-ext" oyun.tpr ) > "$2" 2>&1
}
if ! command -v tulpar > /dev/null; then
  echo "  ATLANDI: betik baglama — tulpar kurulu degil (oyun kosturulamaz)"
else
  B="$D/betik"; mkdir -p "$B/ui_yeni" "$B/ui_eski" "$B/ui_kod" "$B/ui_hata" "$B/ui_yb"
  "$ED" --yeni-oyun "$B/yb" --kimlik yb --onek YB --tr "Yeni Betik" --en "New Script" > /dev/null 2>&1
  betik_proje "$B/yeni" && betik_proje "$B/eski" && betik_proje "$B/kod" && betik_proje "$B/hata" || { echo "  KIRMIZI betik: proje uretilemedi"; kirmizi=1; }
  printf 'func dondur_baslat(id) {\n    logla("x");\n    y = = 3;\n}\n' > "$B/hata/assets/betikler/dondur.tpr"
  ( cd "$B/hata" && TULPAR_ENGINE_DIR="$KOK" bash tools/ortam.sh > /dev/null 2>&1 )
  sed -i '/^import "assets\/betikler";/d' "$B/eski/oyun.tpr"   # eski proje: baglanti satiri YOK
  oyun_kos "$B/eski" "$B/eski_once.log"                          # pozitif kontrol: betik calismamali
  ( kos betik_yeni.txt "$B/ui_yeni" --scene "$B/yeni/assets/arena.sahne" ); ry=$?
  ( kos betik_eski.txt "$B/ui_eski" --scene "$B/eski/assets/arena.sahne" ); re=$?
  ( kos kod.txt "$B/ui_kod" --scene "$B/kod/assets/arena.sahne" ); rk=$?
  ( kos hata_satiri.txt "$B/ui_hata" --scene "$B/hata/assets/arena.sahne" ); rh=$?
  ( kos yeni_betik.txt "$B/ui_yb" --scene "$B/yb/assets/arena.sahne" ); rb=$?
  oyun_kos "$B/yb" "$B/yb.log"
  # --- U11 A1: Basit kipte sade dil (oynat/durdur sonrasi Konsol + goruntu) ---
  mkdir -p "$B/ui_sd"
  "$ED" --yeni-oyun "$B/sd" --kimlik sd --onek SD --tr "Sade Dil" --en "Plain Words" > /dev/null 2>&1
  ( kos sade_dil.txt "$B/ui_sd" --scene "$B/sd/assets/arena.sahne" --kip basit ); rsd=$?
  if [ $rsd = 0 ]; then echo "  sade dil: Basit kipte Konsol'da motor satiri / uzun yol / fps yok; Gelismis'te var (kontrol)"
  else echo "  KIRMIZI sade dil (cikis $rsd):"; grep -E 'HATA|> ' "$B/ui_sd/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
  # --- U10 B4b: Dondur + Salla hazirlari oyunda GERCEKTEN hareket ettirir ---
  mkdir -p "$B/ui_hz"
  "$ED" --yeni-oyun "$B/hz" --kimlik hz --onek HZ --tr "Hazirlar" --en "Presets" > /dev/null 2>&1
  ( kos hazirlar.txt "$B/ui_hz" --scene "$B/hz/assets/arena.sahne" ); rhz=$?
  hb="$B/hz/assets/betikler"
  # Olcum kancasi (_bitir; hazirlarda yok): donen duvarin eski ucuna isin, sallanan duvarin yuksekligi.
  sonda() {
    printf '\nfunc dondur_kapi_bitir(id) {\n    float d = isin(sahne_ilk_x(id) + 7.0, 6.0, sahne_ilk_z(id), 0.0, -1.0, 0.0, 20.0, 0);\n    if (d >= 0.0 && isin_sahne() == id) { logla("KAPI_DONDUR uc_dolu"); } else { logla("KAPI_DONDUR uc_bos"); }\n}\n' >> "$hb/dondur_kapi.tpr"
    printf '\nfunc patlat_baslat(id) {\n    patlat_carpisma(id, -1, 0, sahne_x(id), 2.0, sahne_z(id), 5.0);\n    logla(t"KAPI_PATLAT {parcacik_sayisi()}");\n}\n' >> "$hb/patlat.tpr"
    printf '\nfunc salla_kapi_bitir(id) {\n    float f = sahne_y(id) - sahne_ilk_y(id);\n    if (f * f > 0.0025) { logla("KAPI_SALLA oynadi"); } else { logla("KAPI_SALLA yerinde"); }\n}\n' >> "$hb/salla_kapi.tpr"
  }
  if [ $rhz = 0 ] && [ -f "$hb/dondur_kapi.tpr" ] && [ -f "$hb/salla_kapi.tpr" ] && [ -f "$hb/patlat.tpr" ]; then
    sonda
    oyun_kos "$B/hz" "$B/hz.log"
    # Pozitif kontrol: hiz / yukseklik 0 -> ayni sonda "yerinde" demeli.
    sed -i 's/^float dondur_kapi_HIZ = 90.0;/float dondur_kapi_HIZ = 0.0;/; ' "$hb/dondur_kapi.tpr"
    sed -i 's/^float salla_kapi_YUKSEKLIK = 0.5;/float salla_kapi_YUKSEKLIK = 0.0;/' "$hb/salla_kapi.tpr"
    sed -i 's/^float patlat_EN_AZ = 1.0;/float patlat_EN_AZ = 100.0;/' "$hb/patlat.tpr"
    oyun_kos "$B/hz" "$B/hz_pk.log"
  fi
  # --- A8: kullanici akisi — model -> otomatik animator -> Devriye -> oyunda yurur (tulpar gerekir) ---
  mkdir -p "$B/ui_kk"
  "$ED" --yeni-oyun "$B/kk" --kimlik kk --onek KK --tr "Karakter" --en "Character" > /dev/null 2>&1
  cp "$KOK/tests/assets/karakter_kup.gltf" "$B/kk/assets/"
  ( kos kullanici_karakter.txt "$B/ui_kk" --scene "$B/kk/assets/arena.sahne" ); rkk=$?
  kb="$B/kk/assets/betikler/devriye.tpr"
  if [ $rkk = 0 ] && [ -f "$kb" ]; then
    printf '\nfunc devriye_bitir(id) {\n    float d = sahne_z(id) - sahne_ilk_z(id);\n    if (d > 0.4) { logla("KAPI_DEVRIYE yurudu " + sahne_animator_durum(id)); } else { logla("KAPI_DEVRIYE yerinde"); }\n}\n' >> "$kb"
    oyun_kos "$B/kk" "$B/kk.log"
    sed -i 's/^float devriye_HIZ = 1.5;/float devriye_HIZ = 0.0;/' "$kb"
    oyun_kos "$B/kk" "$B/kk_pk.log"
  fi
  if [ $rkk = 0 ] && grep -q 'KAPI_DEVRIYE yurudu hareket' "$B/kk.log" && grep -q 'sahne animatorleri: 1' "$B/kk.log" && grep -q 'kapanis: .* hata 0,' "$B/kk.log" \
     && grep -q 'KAPI_DEVRIYE yerinde' "$B/kk_pk.log"; then
    echo "  kullanici karakter: model -> otomatik animator -> Devriye -> oyunda yurudu (animator bagli, hata 0); kontrol: hiz 0 -> yerinde"
  else
    echo "  KIRMIZI kullanici karakter (cikis $rkk):"; grep -E 'HATA|> ' "$B/ui_kk/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'
    grep -E 'KAPI_DEVRIYE|animator|HATA' "$B/kk.log" "$B/kk_pk.log" 2>/dev/null | head -6 | sed 's/^/      /'; kirmizi=1
  fi
  if [ $rhz = 0 ] && grep -q 'KAPI_DONDUR uc_bos' "$B/hz.log" && grep -q 'KAPI_SALLA oynadi' "$B/hz.log" && grep -q 'kapanis: .* hata 0,' "$B/hz.log" \
     && grep -q 'KAPI_DONDUR uc_dolu' "$B/hz_pk.log" && grep -q 'KAPI_SALLA yerinde' "$B/hz_pk.log" \
     && grep -qE '^ *partikul 0 ' "$B/hz/assets/arena.sahne" && grep -q 'KAPI_PATLAT 25' "$B/hz.log" && grep -q 'KAPI_PATLAT 0' "$B/hz_pk.log"; then
    echo "  hazirlar: Dondur duvari cevirdi, Salla oynatti, Patlat 25 parcacik (kart editorde eklendi, yogunluk 0; hata 0); pozitif kontrol: hiz/yukseklik 0 -> yerinde, esik 100 -> patlamadi"
  else echo "  KIRMIZI hazirlar (cikis $rhz):"; grep -E 'HATA|> ' "$B/ui_hz/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'
    grep -hE 'KAPI_|hata:| hata [1-9]|kanca' "$B/hz.log" "$B/hz_pk.log" 2>/dev/null | head -6 | sed 's/^/      /'; kirmizi=1; fi
  if [ $rb = 0 ] && grep -q 'betik "betikler/deneme_davranis.tpr" etkin' "$B/yb/assets/arena.sahne" && grep -q 'deneme_davranis başladı: duvar_guney' "$B/yb.log"; then
    echo "  yeni betik: Davranis ekle -> Bos -> 'Deneme Davranis' -> deneme_davranis.tpr oyunda calisti"
  else echo "  KIRMIZI yeni betik (cikis $rb):"; grep -E 'HATA|> ' "$B/ui_yb/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; grep -E 'hata:|kanca' "$B/yb.log" | head -2 | sed 's/^/      /'; kirmizi=1; fi
  if [ $rh = 0 ]; then echo "  hata satiri: Oynat -> hata penceresi -> Kodu ac -> Kod paneli 3. satirda"
  else echo "  KIRMIZI hata satiri (cikis $rh):"; grep -E 'HATA|> ' "$B/ui_hata/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
  oyun_kos "$B/yeni" "$B/yeni.log"; oyun_kos "$B/eski" "$B/eski_sonra.log"
  if [ $rk = 0 ] && grep -q 'KOD_PANELI_YAZDI' "$B/kod/assets/betikler/dondur.tpr"; then
    echo "  kod paneli: cift tik acti, nesneye ekledi, Ctrl+Z sahneyi geri almadi, Ctrl+S yazdi"
  else echo "  KIRMIZI kod paneli (cikis $rk):"; grep -E 'HATA|> ' "$B/ui_kod/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
  # Kod paneli Tulpar'a gore yazar (girinti, Tab, }): kaydedilen dosyada dizilimi ara.
  mkdir -p "$B/ui_ky"
  if betik_proje "$B/ky"; then
    ( kos kod_yazim.txt "$B/ui_ky" --scene "$B/ky/assets/arena.sahne" ); rky2=$?
    if [ $rky2 = 0 ] && python3 - "$B/ky/assets/betikler/dondur.tpr" <<'PY2'
import sys
m = open(sys.argv[1], encoding='utf-8').read()
sys.exit(0 if 'func dondur_baslat(id) {\n    a\n    b\n}\n    t' in m else 1)
PY2
    then echo "  kod yazimi: Enter girintiyi korudu ({ sonrasi +4), } geri aldi, Tab 4 bosluk"
    else echo "  KIRMIZI kod yazimi (cikis $rky2):"; grep -E 'HATA|> ' "$B/ui_ky/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; sed -n 1,8p "$B/ky/assets/betikler/dondur.tpr" | cat -A | sed 's/^/      /'; kirmizi=1; fi
  else echo "  KIRMIZI kod yazimi: proje uretilemedi"; kirmizi=1; fi
  # Oneri listesi + parantez kapatma (motor kutuphanesinden oneri; Tab acar; kapanisin ustunden atlanir).
  mkdir -p "$B/ui_kz"
  if betik_proje "$B/kz"; then
    ( kos kod_zeka.txt "$B/ui_kz" --scene "$B/kz/assets/arena.sahne" ); rkz=$?
    if [ $rkz = 0 ] && python3 - "$B/kz/assets/betikler/dondur.tpr" <<'PY3'
import sys
m = open(sys.argv[1], encoding='utf-8').read()
sys.exit(0 if 'func dondur_baslat(id) {\n    kure(0);\n    logla("x");\n' in m else 1)
PY3
    then echo "  kod onerisi: 'kur' -> kure() oneri listesi, Tab kabul + parantez, logla(\"x\") kapanislar kendiliginden, kapanista atlandi"
    else echo "  KIRMIZI kod onerisi (cikis $rkz):"; grep -E 'HATA|> ' "$B/ui_kz/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; sed -n 1,6p "$B/kz/assets/betikler/dondur.tpr" | cat -A | sed 's/^/      /'; kirmizi=1; fi
  else echo "  KIRMIZI kod onerisi: proje uretilemedi"; kirmizi=1; fi
  # Oneri etkilesimi: klavye gezinme + Enter, fareyle satir secme, tek harfte Ctrl+Bosluk, Esc.
  mkdir -p "$B/ui_ke"
  if betik_proje "$B/ke"; then
    printf 'func qa_bir() {\n}\nfunc qa_iki(zzz_iki) {\n}\nfunc qa_uc() {\n}\nfunc dondur_baslat(id) {\n    logla("BETIK_KAPI_CALISTI " + sahne_adi(id));\n}\n' > "$B/ke/assets/betikler/dondur.tpr"
    ( kos kod_oneri_etkilesim.txt "$B/ui_ke" --scene "$B/ke/assets/arena.sahne" ); rke=$?
    if [ $rke = 0 ] && python3 - "$B/ke/assets/betikler/dondur.tpr" <<'PY4'
import sys
m = open(sys.argv[1], encoding='utf-8').read()
# 1) Asagi+Enter: 2. oneri qa_bir ; 2) fare: 3. satir qa_iki ; 3) Esc: tek harf y yerinde
ok = m.rstrip('\n').endswith('qa_bir()\nqa_iki()\ny')
sys.exit(0 if ok else 1)
PY4
    then echo "  kod oneri etkilesimi: Asagi+Enter ikinciyi, fare tiklamasi ucuncuyu yazdi, Ctrl+Bosluk tek harfte acti, Esc kapatti"
    else echo "  KIRMIZI kod oneri etkilesimi (cikis $rke):"; grep -E 'HATA|> ' "$B/ui_ke/yanit.txt" 2>/dev/null | tail -4 | sed 's/^/      /'; tail -6 "$B/ke/assets/betikler/dondur.tpr" | cat -A | sed 's/^/      /'; kirmizi=1; fi
  else echo "  KIRMIZI kod oneri etkilesimi: proje uretilemedi"; kirmizi=1; fi
  # Kaynaklar: betik varken rol satiri + karo ipucu (betiksiz projede satir yok: kaynaklar.txt).
  mkdir -p "$B/ui_kb"
  if betik_proje "$B/kb"; then
    ( kos kaynaklar_betik.txt "$B/ui_kb" --scene "$B/kb/assets/arena.sahne" ); rkb=$?
    if [ $rkb = 0 ]; then echo "  kaynaklar betik: rol satiri ve karo ipucu (cift tik: kodunu ac, surukle: ata) gorundu"
    else echo "  KIRMIZI kaynaklar betik (cikis $rkb):"; grep -E 'HATA|> ' "$B/ui_kb/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
  else echo "  KIRMIZI kaynaklar betik: proje uretilemedi"; kirmizi=1; fi
  # Kod paneli SEKME olarak acilir (kenetli): Kod penceresinin dikey araligi Ozellikler'inkiyle ayni; Oynat'ta gizlenir.
  mkdir -p "$B/ui_ks"
  if betik_proje "$B/ks"; then
    ( kos kod_sekme.txt "$B/ui_ks" --scene "$B/ks/assets/arena.sahne" ); rks=$?
    if [ $rks = 0 ] && python3 - "$B/ui_ks/yanit.txt" <<'PY5'
import re, sys
t = open(sys.argv[1], encoding='utf-8').read()
def pen(ad):
    m = re.search(r'@ ?[^()\n]*' + re.escape(ad) + r' \((\d+),(\d+) (\d+)x(\d+)\)', t)  # adin basinda ikon karakteri olabilir
    return tuple(int(x) for x in m.groups()) if m else None
kod, oz = pen('dondur.tpr###kod_paneli'), pen('Özellikler###Ozellikler')
ok = bool(kod and oz and abs(kod[1] - oz[1]) <= 2 and abs(kod[3] - oz[3]) <= 2 and kod[2] > 600)
sys.exit(0 if ok else 1)
PY5
    then echo "  kod sekmesi: Gorunum'un yanina kenetlendi (Ozellikler ile ayni dikey aralik), Oynat'ta gizlendi"
    else echo "  KIRMIZI kod sekmesi (cikis $rks):"; grep -E 'HATA|> ' "$B/ui_ks/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; grep -E "kod_paneli\" @|Ozellikler###Ozellikler\" @" "$B/ui_ks/yanit.txt" | head -3 | sed 's/^/      /'; kirmizi=1; fi
  else echo "  KIRMIZI kod sekmesi: proje uretilemedi"; kirmizi=1; fi
  # Ayri pencerede ac: sekme kapanir, kod BAGIMSIZ surecte acilir; ana editor kapandiktan sonra cocuk yasar (kare dosyasi olusur).
  mkdir -p "$B/ui_ka"
  if betik_proje "$B/ka"; then
    KARE="$B/ka/ayri_kare.ppm"; rm -f "$KARE"
    ( export TULPAR_KOD_PENCERESI_EK="--headless 2500 --out $KARE"; kos kod_ayir.txt "$B/ui_ka" --scene "$B/ka/assets/arena.sahne" ); rka=$?
    var_hemen=0; [ -f "$KARE" ] && var_hemen=1     # ana editor KAPANDIKTAN hemen sonra: cocuk daha bitirmemis olmali (2500 kare)
    for i in $(seq 1 120); do [ -f "$KARE" ] && break; sleep 0.5; done
    if [ $rka = 0 ] && [ $var_hemen = 0 ] && [ -s "$KARE" ]; then
      echo "  kod ayirma: sekme kapandi, bagimsiz surec editor kapandiktan SONRA da yasadi ve karesini yazdi"
    else echo "  KIRMIZI kod ayirma (cikis $rka, kare hemen=$var_hemen, kare var=$([ -s "$KARE" ] && echo evet || echo hayir)):"; grep -E 'HATA|> ' "$B/ui_ka/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
  else echo "  KIRMIZI kod ayirma: proje uretilemedi"; kirmizi=1; fi
  # Bagimsiz kod penceresi (--kod): tam pencere kod paneli, yaz + Ctrl+S dosyaya.
  mkdir -p "$B/ui_kp" "$B/kp"
  printf 'func dondur_baslat(id) {\n    logla("selam");\n}\n' > "$B/kp/dondur.tpr"
  ( cd "$KOK" && DISPLAY= WAYLAND_DISPLAY= timeout 200 "$ED" --kod "$B/kp/dondur.tpr" --size 1100x800 --surucu "$KOK/tests/arayuz/kod_pencere.txt" --surucu-dizin "$B/ui_kp" > "$B/ui_kp/editor.log" 2>&1 ); rkp=$?
  if [ $rkp = 0 ] && tail -c 20 "$B/kp/dondur.tpr" | grep -q 'x=1;'; then echo "  kod penceresi: --kod tam pencerede acildi (sahne/panel yok), yazi Ctrl+S ile dosyaya gitti"
  else echo "  KIRMIZI kod penceresi (cikis $rkp):"; grep -E 'HATA|> ' "$B/ui_kp/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
  # Geri birlestirme: (a) editor ACIKKEN istek dosyasi sekme olarak acilir ve tuketilir; (b) editor yokken pencere acik kalir.
  mkdir -p "$B/ui_kg" "$B/ui_ky2" "$B/kg_ayar"
  if betik_proje "$B/kg"; then
    mkdir -p "$B/kg_ayar/kod_istekleri"
    printf '%s\n%s\n' "$(date +%s)" "$B/kg/assets/betikler/dondur.tpr" > "$B/kg_ayar/kod_istekleri/istek_9_1.txt"
    printf '%s\n%s\n' "$(( $(date +%s) - 3600 ))" "/yok/bayat.tpr" > "$B/kg_ayar/kod_istekleri/istek_9_2.txt"       # bayat istek: yok sayilip silinmeli
    ( export TULPAR_EDITOR_AYAR_DIZINI="$B/kg_ayar"; kos kod_geri_al.txt "$B/ui_kg" --scene "$B/kg/assets/arena.sahne" ); rkg=$?
    if [ $rkg = 0 ] && [ ! -e "$B/kg_ayar/kod_istekleri/istek_9_1.txt" ] && [ ! -e "$B/kg_ayar/kod_istekleri/istek_9_2.txt" ]; then
      echo "  kod geri al (editor acik): istek sekme olarak acildi ve tuketildi; bayat istek silindi"
    else echo "  KIRMIZI kod geri al (cikis $rkg):"; grep -E 'HATA|> ' "$B/ui_kg/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; ls "$B/kg_ayar/kod_istekleri" | sed 's/^/      kalan: /'; kirmizi=1; fi
    printf 'func dondur_baslat(id) {\n    logla("selam");\n}\n' > "$B/ky2.tpr"
    ( export TULPAR_EDITOR_AYAR_DIZINI="$B/ky2_ayar"; cd "$KOK" && DISPLAY= WAYLAND_DISPLAY= timeout 200 "$ED" --kod "$B/ky2.tpr" --size 1100x800 --surucu "$KOK/tests/arayuz/kod_geri_al_yok.txt" --surucu-dizin "$B/ui_ky2" > "$B/ui_ky2/editor.log" 2>&1 ); rky=$?
    if [ $rky = 0 ] && [ -z "$(ls "$B/ky2_ayar/kod_istekleri" 2>/dev/null)" ]; then echo "  kod geri al (editor yok): pencere acik kaldi, uyardi, istegi geri aldi"
    else echo "  KIRMIZI kod geri al, editor yok (cikis $rky):"; grep -E 'HATA|> ' "$B/ui_ky2/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
  else echo "  KIRMIZI kod geri al: proje uretilemedi"; kirmizi=1; fi
  # CANLI KOD: oyun calisirken kod kaydedilince oyun yeniden baslar (tulpar gerekir); tercih kapaliyken baslamaz (kontrol).
  if command -v tulpar > /dev/null; then
    mkdir -p "$B/ui_kc" "$B/ui_kck" "$B/kc_ayar" "$B/kck_ayar"
    printf 'canli_kod = 0\n' > "$B/kck_ayar/tercihler.txt"
    if betik_proje "$B/kc" && betik_proje "$B/kck"; then
      oyun_ac() { ( cd "$KOK" && DISPLAY= WAYLAND_DISPLAY= TULPAR_ENGINE_HEADLESS=60 TULPAR_EDITOR_AYAR_DIZINI="$1" timeout 400 "$ED" --size 1600x900 --surucu "$KOK/tests/arayuz/$2" --surucu-dizin "$3" --scene "$4" > "$3/editor.log" 2>&1 ); }
      oyun_ac "$B/kc_ayar" kod_canli.txt "$B/ui_kc" "$B/kc/assets/arena.sahne"; rkc=$?
      oyun_ac "$B/kck_ayar" kod_canli_kapali.txt "$B/ui_kck" "$B/kck/assets/arena.sahne"; rkck=$?
      nkc=$(grep -c "gomulu kip: kanal" "$B/ui_kc/editor.log"); nkck=$(grep -c "gomulu kip: kanal" "$B/ui_kck/editor.log")
      # CANLI SAHNE (ayni projeler/ayar dizinleri): sahne degisince oyuna uygulanir, oyun yeniden BASLAMAZ; tercih kapaliyken uygulanmaz.
      mkdir -p "$B/ui_ks1" "$B/ui_ks2"
      oyun_ac "$B/kc_ayar" kod_sahne.txt "$B/ui_ks1" "$B/kc/assets/arena.sahne"; rks1=$?
      oyun_ac "$B/kck_ayar" kod_sahne.txt "$B/ui_ks2" "$B/kck/assets/arena.sahne"; rks2=$?
      nsa=$(grep -c "sahne yenilendi: 4 parilti" "$B/ui_ks1/editor.log"); nsb=$(grep -c "gomulu kip: kanal" "$B/ui_ks1/editor.log"); nsk=$(grep -c "sahne yenilendi" "$B/ui_ks2/editor.log")
      if [ $rks1 = 0 ] && [ $rks2 = 0 ] && [ "$nsa" -ge 1 ] && [ "$nsb" = 1 ] && [ "$nsk" = 0 ]; then
        echo "  canli sahne: sahne degisince oyuna uygulandi (4 parilti), oyun yeniden BASLAMADI; tercih kapaliyken uygulanmadi (kontrol)"
      else echo "  KIRMIZI canli sahne (cikis $rks1/$rks2, uygulandi=$nsa baslatma=$nsb kapali-uygulandi=$nsk):"; grep -hE 'HATA|> ' "$B/ui_ks1/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
      mkdir -p "$B/ui_ksb" "$B/ksb_ayar"
      "$ED" --yeni-oyun "$B/ksb" --kimlik ksb --onek KB --tur bilardo --tr "Canli Bilardo" --en "Live Pool" > /dev/null 2>&1
      oyun_ac "$B/ksb_ayar" kod_sahne_bilardo.txt "$B/ui_ksb" "$B/ksb/assets/bilardo.sahne"; rksb=$?
      nba=$(grep -c "sahne yenilendi: 16 top, 6 cep" "$B/ui_ksb/editor.log"); nbb=$(grep -c "gomulu kip: kanal" "$B/ui_ksb/editor.log")
      if [ $rksb = 0 ] && [ "$nba" -ge 1 ] && [ "$nbb" = 1 ]; then echo "  canli sahne (bilardo): masa yeniden okundu (16 top, 6 cep), oyun yeniden BASLAMADI"
      else echo "  KIRMIZI canli sahne bilardo (cikis $rksb, uygulandi=$nba baslatma=$nbb):"; grep -hE 'HATA|> ' "$B/ui_ksb/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
      if [ $rkc = 0 ] && [ $rkck = 0 ] && [ "$nkc" -ge 2 ] && [ "$nkck" = 1 ]; then
        echo "  canli kod: kod kaydedilince oyun yeniden basladi (baslatma $nkc), tercih kapaliyken baslamadi ($nkck) (kontrol)"
      else echo "  KIRMIZI canli kod (cikis $rkc/$rkck, baslatma acik=$nkc kapali=$nkck):"; grep -hE 'HATA|> ' "$B/ui_kc/yanit.txt" "$B/ui_kck/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
    else echo "  KIRMIZI canli kod: proje uretilemedi"; kirmizi=1; fi
  else echo "  ATLANDI: canli kod — tulpar kurulu degil (oyun kosturulamaz)"; fi
  # Gizmo Kod sekmesinin USTUNE cikmaz (secili nesne + Gorunum sekmesi ortulu). KONTROL: Gorunum aciksa gizmo GORUNUR (piksel sayimi).
  mkdir -p "$B/ui_kz2"
  if betik_proje "$B/kz2" && python3 -c "import PIL" 2> /dev/null; then
    ( kos kod_gizmo.txt "$B/ui_kz2" --scene "$B/kz2/assets/arena.sahne" ); rkz2=$?
    sonuc=$(python3 - "$B/ui_kz2" <<'PY6'
import sys
from PIL import Image
def say(yol):
    px = Image.open(yol).convert('RGB').load(); n = 0
    for y in range(140, 840):
        for x in range(310, 1240):
            r, g, b = px[x, y]
            if (r > 200 and g < 90 and b < 90) or (g > 170 and r < 90 and b < 110) or (b > 200 and r < 90 and g < 140): n += 1
    return n
print(say(sys.argv[1] + '/kod_gizmo_goruntu.png'), say(sys.argv[1] + '/kod_gizmo_kod.png'))
PY6
)
    set -- $sonuc
    if [ $rkz2 = 0 ] && [ "${1:-0}" -gt 300 ] && [ "${2:-9999}" -lt 5 ]; then echo "  gizmo: Gorunum acikken gorunur ($1 piksel), Kod sekmesi ortunce Kod'un ustune CIKMADI ($2 piksel)"
    else echo "  KIRMIZI gizmo (cikis $rkz2, gorunum=${1:-?} kod=${2:-?} piksel)"; kirmizi=1; fi
  else echo "  ATLANDI: gizmo kapisi — proje uretilemedi ya da PIL yok"; fi
  # Tanima git / yeniden adlandir (LSP; tulpar gerekir).
  if command -v tulpar > /dev/null; then
    mkdir -p "$B/ui_kt"
    if betik_proje "$B/kt"; then
      printf 'func qa_hesap(a) {\n    return a + 1;\n}\nfunc dondur_baslat(id) {\n    logla(t"{qa_hesap(1)}");\n    qa_hesap(2);\n}\n' > "$B/kt/assets/betikler/dondur.tpr"
      ( kos kod_tanim.txt "$B/ui_kt" --scene "$B/kt/assets/arena.sahne" ); rkt=$?
      nyeni=$(grep -o "qa_sonuc" "$B/kt/assets/betikler/dondur.tpr" | wc -l); neski=$(grep -o "qa_hesap" "$B/kt/assets/betikler/dondur.tpr" | wc -l)
      if [ $rkt = 0 ] && [ "$nyeni" = 3 ] && [ "$neski" = 0 ]; then echo "  kod tanim: F12 tanima gitti, Alt+Sol dondu, 'func' reddedildi, F2 ile 3 kullanim yeniden adlandirildi"
      else echo "  KIRMIZI kod tanim (cikis $rkt, yeni=$nyeni eski=$neski):"; grep -E 'HATA|> ' "$B/ui_kt/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; cat "$B/kt/assets/betikler/dondur.tpr" | sed 's/^/      | /'; kirmizi=1; fi
    else echo "  KIRMIZI kod tanim: proje uretilemedi"; kirmizi=1; fi
  else echo "  ATLANDI: kod tanim — tulpar kurulu degil"; fi
  # Gecmis paneli: eylemler listelenir, satira tiklamak o ana dondurur (sahne nesne sayisi izler).
  mkdir -p "$B/ui_gc"
  if betik_proje "$B/gc"; then
    ( kos gecmis.txt "$B/ui_gc" --scene "$B/gc/assets/arena.sahne" ); rgc=$?
    if [ $rgc = 0 ]; then echo "  gecmis: 3 eylem listelendi; Baslangic / 1. / 3. adima tiklayinca sahne o ana dondu (9 / 10 / 12 varlik)"
    else echo "  KIRMIZI gecmis (cikis $rgc):"; grep -E 'HATA|> ' "$B/ui_gc/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
  else echo "  KIRMIZI gecmis: proje uretilemedi"; kirmizi=1; fi
  # Surukle-birak: .tpr -> assets/betikler/ + Kod'da acilir; .gltf -> sahneye eklenir; baska tur uyarilir.
  mkdir -p "$B/ui_bb" "$B/bb_dis"
  if betik_proje "$B/bb"; then
    printf 'func birakilan_baslat(id) {\n    logla("birakildi");\n}\n' > "$B/bb_dis/Birakilan Betik.tpr"; printf 'x' > "$B/bb_dis/not.txt"
    # E6: iki kisa WAV (farkli icerik) — depoda ses varligi yok, stdlib wave ile uretilir.
    python3 -c 'import sys,wave,struct,math
for yol,hz in ((sys.argv[1],440),(sys.argv[2],660)):
    w=wave.open(yol,"wb"); w.setnchannels(1); w.setsampwidth(2); w.setframerate(22050)
    w.writeframes(b"".join(struct.pack("<h",int(8000*math.sin(2*math.pi*hz*i/22050))) for i in range(2205))); w.close()' "$B/bb_dis/Ruzgar Sesi.wav" "$B/bb_dis/adim.wav"
    sed -e "s|@BIRAK_TPR@|$B/bb_dis/Birakilan Betik.tpr|; s|@BIRAK_MODEL@|$KOK/tests/assets/checker_cube.gltf|; s|@BIRAK_TXT@|$B/bb_dis/not.txt|; s|@BIRAK_PNG@|$KOK/tests/assets/checker_64.png|; s|@BIRAK_WAV@|$B/bb_dis/Ruzgar Sesi.wav|; s|@BIRAK_WAV2@|$B/bb_dis/adim.wav|" "$KOK/tests/arayuz/birak.txt" > "$B/birak_s.txt"
    ( cd "$KOK" && DISPLAY= WAYLAND_DISPLAY= TULPAR_ENGINE_HEADLESS=60 timeout 200 "$ED" --size 1600x900 --surucu "$B/birak_s.txt" --surucu-dizin "$B/ui_bb" --scene "$B/bb/assets/arena.sahne" > "$B/ui_bb/editor.log" 2>&1 ); rbb=$?
    # E6 kaydedilen sahne: zemin'in albedo'su dokular/checker_64.png (tek kopya, _2 yok); yeni "Ruzgar_Sesi" ses kaynagi Ctrl+Z ile
    # ILK klibinde (adim.wav dosyasi projede kalir ama sahnede yok). Satirlar .sahne yaziciyla ayni bicim (content/scene.cpp).
    bsah="$B/bb/assets/arena.sahne"
    if [ $rbb = 0 ] && cmp -s "$B/bb_dis/Birakilan Betik.tpr" "$B/bb/assets/betikler/Birakilan_Betik.tpr" && [ -f "$B/bb/assets/checker_cube.gltf" ] && [ -f "$B/bb_dis/Birakilan Betik.tpr" ] \
       && cmp -s "$KOK/tests/assets/checker_64.png" "$B/bb/assets/dokular/checker_64.png" && [ ! -e "$B/bb/assets/dokular/checker_64_2.png" ] \
       && cmp -s "$B/bb_dis/adim.wav" "$B/bb/assets/sesler/adim.wav" && grep -q '^doku "dokular/checker_64.png"' "$bsah" \
       && grep -q '^nesne "Ruzgar_Sesi"' "$bsah" && grep -q '^  ses "sesler/Ruzgar_Sesi.wav"' "$bsah" && ! grep -q 'ses "sesler/adim.wav"' "$bsah" \
       && awk '/^nesne "zemin"/{z=1;next} /^nesne /{z=0} z && /^  malzeme_doku [0-9]/{d=1} END{exit !d}' "$bsah"; then
      echo "  birak: .tpr assets/betikler'e kopyalandi + Kod'da acildi, .gltf sahneye eklendi, .txt uyarildi; kaynaklar yerinde (kopya)"
      echo "  birak (E6): .png dokular/'a kopyalandi, secimsizken baglanmadi, zemin secilince Albedo oldu (tek kopya); .wav yeni ses kaynagi, ikinci .wav onun klibi, Ctrl+Z geri aldi"
    else echo "  KIRMIZI birak (cikis $rbb):"; grep -E 'HATA|> ' "$B/ui_bb/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; ls "$B/bb/assets" "$B/bb/assets/betikler" "$B/bb/assets/dokular" "$B/bb/assets/sesler" 2>&1 | sed 's/^/      /'; grep -nE '^doku|^nesne|^  ses|mat_doku|doku' "$bsah" 2>/dev/null | head -20 | sed 's/^/      | /'; kirmizi=1; fi
  else echo "  KIRMIZI birak: proje uretilemedi"; kirmizi=1; fi
  # Parametre ipucu: kure( icinde imza + parametre adlari; parantezden cikinca kaybolur.
  mkdir -p "$B/ui_ki"
  if betik_proje "$B/ki"; then
    ( kos kod_ipucu.txt "$B/ui_ki" --scene "$B/ki/assets/arena.sahne" ); rki=$?
    if [ $rki = 0 ]; then echo "  kod ipucu: kure( icinde imza ve parametre adlari gorundu, parantezden cikinca kayboldu (kontrol)"
    else echo "  KIRMIZI kod ipucu (cikis $rki):"; grep -E 'HATA|> ' "$B/ui_ki/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
  else echo "  KIRMIZI kod ipucu: proje uretilemedi"; kirmizi=1; fi
  # Canli soz dizimi denetimi (tulpar typecheck gerekir).
  if command -v tulpar > /dev/null; then
    mkdir -p "$B/ui_kh"
    if betik_proje "$B/kh"; then
      ( kos kod_hata.txt "$B/ui_kh" --scene "$B/kh/assets/arena.sahne" ); rkh=$?
      if [ $rkh = 0 ]; then echo "  kod hatasi: ayrisma, tip hatasi ve bilinmeyen islev (LSP) isaretlendi, 'tamam' kayboldu, duzelince geri geldi; betikte logla icin sahte alarm yok"
      else echo "  KIRMIZI kod hatasi (cikis $rkh):"; grep -E 'HATA|> ' "$B/ui_kh/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
    else echo "  KIRMIZI kod hatasi: proje uretilemedi"; kirmizi=1; fi
  else echo "  ATLANDI: kod hatasi — tulpar kurulu degil (typecheck kosturulamaz)"; fi
  if ! grep -q 'BETIK_KAPI_CALISTI duvar_dogu' "$B/eski_once.log" && grep -q 'betik kancasi YOK' "$B/eski_once.log"; then
    echo "  betik pozitif kontrol: baglanmamis projede betik calismadi (kanca YOK)"
  else echo "  KAPI BOZUK: baglanmamis projede betik calisti ya da hata yok"; kirmizi=1; fi
  if [ $ry = 0 ] && grep -q 'import "assets/betikler/dondur";' "$B/yeni/assets/betikler.tpr" && grep -q 'BETIK_KAPI_CALISTI duvar_dogu' "$B/yeni.log"; then
    echo "  betik (yeni proje): Derle baglandi, oyunda calisti"
  else echo "  KIRMIZI betik (yeni proje, cikis $ry):"; grep -E 'HATA|kanca' "$B/yeni.log" | head -3 | sed 's/^/      /'; kirmizi=1; fi
  if [ $re = 0 ] && grep -q '^import "assets/betikler";' "$B/eski/oyun.tpr" && grep -q 'BETIK_KAPI_CALISTI duvar_dogu' "$B/eski_sonra.log"; then
    echo "  betik (eski proje): editor sordu, Bagla satiri ekledi, oyunda calisti"
  else echo "  KIRMIZI betik (eski proje, cikis $re):"; grep -E 'HATA|> ' "$B/ui_eski/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
fi
# H3: arazi yontmasi kaydedilir, derleyiciye ve yeniden acilisa kayipsiz gider.
AY="$D/arazi"; mkdir -p "$AY/y" "$AY/k" "$AY/g" "$AY/f" "$AY/ui1" "$AY/ui2" "$AY/ui3" "$AY/ui4" "$AY/ui5"
for s in y k g f; do
  printf '%s\n' "tulpar-sahne 1" "kamera 8 0 8 0.7 0.6 30" 'nesne "zemin"' "  konum 0 0 0" "  donus 0 0 0" "  olcek 1 1 1" \
    "  arazi 32 32 0.5 2 0.05 3 7" "son" > "$AY/$s/a.sahne"
done
kos arazi_yontma.txt "$AY/ui1" --scene "$AY/y/a.sahne"; ray1=$?
cp "$AY/y/a.yontma" "$AY/ilk.yontma" 2>/dev/null
"$KOK/yapi/engine_sahnec" "$AY/y/a.sahne" > "$AY/sahnec.log" 2>&1; ras=$?
kos arazi_yontma_yeniden.txt "$AY/ui2" --scene "$AY/y/a.sahne"; ray2=$?
kos arazi_yontma_yeniden.txt "$AY/ui3" --scene "$AY/k/a.sahne"; ray3=$?
if [ $ray1 = 0 ] && [ $ray2 = 0 ] && [ -s "$AY/ilk.yontma" ] && grep -q '^  arazi_yontma 0$' "$AY/y/a.sahne" && [ $ras = 0 ] \
   && grep -q 'arazi yontmasi: 1 arazi' "$AY/sahnec.log" && cmp -s "$AY/ilk.yontma" "$AY/y/a.yontma"; then
  echo "  arazi yontmasi: damga + Ctrl+S -> $(stat -c %s "$AY/ilk.yontma") B .yontma, sahnec gomdu, ac+kaydet bayt-esit"
else echo "  KIRMIZI arazi yontmasi (editor $ray1/$ray2, sahnec $ras):"; grep -E 'HATA|> ' "$AY/ui1/yanit.txt" "$AY/ui2/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'
  tail -2 "$AY/sahnec.log" | sed 's/^/      /'; kirmizi=1; fi
if [ $ray3 = 0 ] && [ ! -e "$AY/k/a.yontma" ] && ! grep -q arazi_yontma "$AY/k/a.sahne"; then
  echo "  arazi yontmasi kontrol: yontmasiz sahnede .yontma yaratilmadi, satir yok"
else echo "  KIRMIZI arazi yontmasi kontrol (cikis $ray3): yontmasiz sahne dosya/satir uretti"; kirmizi=1; fi
# E12: firca darbeleri ve damgalar TEK TEK geri alinir (tepe + krater + 2 darbe + sifirla, 4 Ctrl+Z = yalniz tepe).
kos arazi_geri_al.txt "$AY/ui4" --scene "$AY/g/a.sahne"; ryg=$?
kos arazi_firca.txt "$AY/ui5" --scene "$AY/f/a.sahne"; ryf=$?
if [ $ryg = 0 ] && [ -s "$AY/ilk.yontma" ] && cmp -s "$AY/ilk.yontma" "$AY/g/a.yontma"; then
  echo "  arazi geri al: tepe + krater + 2 firca darbesi + sifirla, 4 Ctrl+Z -> .yontma yalniz-tepeyle BAYT-ESIT"
else echo "  KIRMIZI arazi geri al (editor $ryg): 4 Ctrl+Z sonrasi .yontma yalniz-tepe dosyasindan farkli ya da yok"
  grep -E 'HATA|> ' "$AY/ui4/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'; kirmizi=1; fi
if [ $ryf = 0 ] && [ -s "$AY/f/a.yontma" ] && [ -s "$AY/ilk.yontma" ] && ! cmp -s "$AY/ilk.yontma" "$AY/f/a.yontma"; then
  echo "  arazi firca kontrol: tepe + 1 darbe yalniz-tepeden farkli (firca gercekten yontuyor)"
else echo "  KIRMIZI arazi firca kontrol (editor $ryf): darbe hicbir sey yontmadi"; kirmizi=1; fi
# H4: malzeme dokusu sahneye kaydedilir; PNG projeye yazilir, derleyici okur, yeniden acilis kayipsiz.
MD="$D/malzeme"; mkdir -p "$MD/s" "$MD/ui1" "$MD/ui2"
printf '%s\n' "tulpar-sahne 1" "kamera 0 0.5 0 0.7 0.5 6" 'nesne "kup"' "  konum 0 0 0" "  donus 0 0 0" "  olcek 1 1 1" \
  "  model ilkel 10 1 1 1" "son" > "$MD/s/a.sahne"
kos malzeme_doku.txt "$MD/ui1" --scene "$MD/s/a.sahne"; rmd1=$?
cp "$MD/s/a.sahne" "$MD/ilk.sahne" 2>/dev/null
"$KOK/yapi/engine_sahnec" "$MD/s/a.sahne" > "$MD/sahnec.log" 2>&1; rms=$?
kos malzeme_doku_yeniden.txt "$MD/ui2" --scene "$MD/s/a.sahne"; rmd2=$?
# Pozitif kontrol: PNG silinince derleyici DURUR (oyunda sessizce duz renge donmez).
mv "$MD/s/dokular/dama.png" "$MD/dama.png" 2>/dev/null
"$KOK/yapi/engine_sahnec" "$MD/s/a.sahne" > "$MD/sahnec_yok.log" 2>&1; rmy=$?
if [ $rmd1 = 0 ] && [ $rmd2 = 0 ] && [ $rms = 0 ] && grep -q '^doku "dokular/dama.png"$' "$MD/ilk.sahne" \
   && grep -q '^  malzeme_doku 0 -1 -1 -1 1 1$' "$MD/ilk.sahne" && [ -s "$MD/dama.png" ] \
   && grep -q 'malzeme dokulari: 1 doku, 1 varlik' "$MD/sahnec.log" && cmp -s "$MD/ilk.sahne" "$MD/s/a.sahne"; then
  echo "  malzeme dokusu: secim + Ctrl+S -> doku satiri + $(stat -c %s "$MD/dama.png") B PNG, sahnec gomdu, ac+kaydet bayt-esit"
else echo "  KIRMIZI malzeme dokusu (editor $rmd1/$rmd2, sahnec $rms):"; grep -E 'HATA|> ' "$MD/ui1/yanit.txt" "$MD/ui2/yanit.txt" 2>/dev/null | tail -3 | sed 's/^/      /'
  tail -2 "$MD/sahnec.log" | sed 's/^/      /'; kirmizi=1; fi
# ... ve editor yuklenemeyen dokuyu SOYLER (yeniden acilis senaryosunun `metin_yok`u bu durumda dusmeli).
mkdir -p "$MD/ui3"; kos malzeme_doku_yeniden.txt "$MD/ui3" --scene "$MD/s/a.sahne"; rmd3=$?
if [ $rmy != 0 ] && grep -q 'malzeme dokusu okunamadi' "$MD/sahnec_yok.log" && [ $rmd3 != 0 ] \
   && grep -q 'Doku yüklenemedi' "$MD/ui3/yanit.txt"; then
  echo "  malzeme dokusu kontrol: PNG yokken sahnec durdu (cikis $rmy), editor uyardi"
else echo "  KIRMIZI malzeme dokusu kontrol: PNG yokken sahnec cikis $rmy, editor senaryosu cikis $rmd3"; kirmizi=1; fi
# H5: ruzgar editor onizlemesinde parcaciklari surukler (oyundaki SceneRuntime ile ayni kume; GPU'suz kapi test_wind).
RZ="$D/ruzgar"
for w in var yok; do
  mkdir -p "$RZ/$w"
  { printf '%s\n' "tulpar-sahne 1" "kamera 0 1.5 0 0.0 0.25 10" 'nesne "ates"' "  konum 0 0 0" "  donus 0 0 0" "  olcek 1 1 1" \
      "  partikul 60 2 3 0.3 0.1 0 2 0 0.3 0.3 0.3" "  partikul_fizik 0 0"
    [ $w = var ] && echo "  ruzgar 1 0 4 0 0.3 0"; echo "son"; } > "$RZ/$w/a.sahne"
done
kos ruzgar.txt "$RZ/var" --scene "$RZ/var/a.sahne"; rrz1=$?
kos ruzgar.txt "$RZ/yok" --scene "$RZ/yok/a.sahne"; rrz2=$?
# Gorunum alanindaki turuncu (parcacik) piksellerin x agirlik merkezi (1600x900 duzeni).
rz=$(python3 - "$RZ/var/ruzgar.png" "$RZ/yok/ruzgar.png" <<'PYR' 2>/dev/null
import sys
from PIL import Image
out = []
for f in sys.argv[1:]:
    im = Image.open(f).convert('RGB'); px = im.load(); sx = n = 0
    for y in range(200, 840):
        for x in range(335, 1235):
            r, g, b = px[x, y]
            if r > 70 and r > g + 25 and g > b + 10: sx += x; n += 1
    out.append("%d %.1f" % (n, sx / n if n else -1))
print(" ".join(out))
PYR
)
set -- $rz
if [ $rrz1 = 0 ] && [ $rrz2 = 0 ] && [ $# = 4 ] && [ "$1" -gt 200 ] && [ "$3" -gt 200 ] && python3 -c "import sys; sys.exit(0 if $2 - $4 > 40 else 1)"; then
  echo "  ruzgar: parcacik agirlik merkezi ruzgarli x $2, ruzgarsiz x $4 ($1 / $3 piksel)"
else echo "  KIRMIZI ruzgar (editor $rrz1/$rrz2, olcum: ${rz:-yok}): onizlemede parcaciklar ruzgarla kaymadi"; kirmizi=1; fi
[ $kirmizi = 0 ] && echo "ARAYUZ SURUCUSU: YESIL" || echo "ARAYUZ SURUCUSU: KIRMIZI"
exit $kirmizi
