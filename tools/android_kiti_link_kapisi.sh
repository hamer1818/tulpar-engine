#!/usr/bin/env bash
# Android kiti LINK KAPISI (A7, 2026-12-12): yayinlanacak kit kurulu bir motorda gercekten APK
# kutuphanesi uretiyor mu.
#
#   tools/android_kiti_link_kapisi.sh <kit.tar.gz> <tulpar> <ndk>
#
# Kurulu bir editorun tulpar-ext'ini taklit eder: depodaki bildirim + engine.tpr + kit/*.tpr +
# yazi tipi (CMake engine_tulpar_ext ile ayni icerik, lib/ haric) ve kitin KENDISI acilarak
# android/. Sonra kurulu `tulpar build --target=android --ext <o dizin>` bir ornek oyunu iki ABI
# icin linkler: her ABI'nin libtulpargame.so'su olusmali. Kit arsivinin YAYINLANACAK baytlari
# olculur (paketleyicinin girdisi degil).
#
# POZITIF KONTROL: ayni derleme kit (android/) cikarilinca DUSMELI ve linker motor arsivini
# aramis olmali (-ltulpar_engine_android). Dusmezse kapi KIRMIZI: .so baska bir yerden
# geliyor / kapi kiti olcmuyordur.
#
# NDK: TulparLang'in runtime arsivi (tulpar'in yanindaki android/dist) hangi NDK ile
# derlendiyse en az o surum gerekir — v3.48 runtime'i NDK 30'un libc++'ini istiyor
# (std::__ndk1::__hash_memory; NDK 27/28 ile link DUSER, olculdu 2026-12-12). Motor kiti
# bilerek ESKI (sabit) NDK ile derlenir: eski NDK'nin urettigi arsiv yeni NDK'nin libc++'iyla
# linklenir (27.0 kit + NDK 30 link olculdu), tersi linklenmez.
set -euo pipefail
[ $# -eq 3 ] || { echo "kullanim: $0 <kit.tar.gz> <tulpar> <ndk>" >&2; exit 2; }
KIT="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; TULPAR="$2"; NDK="$3"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
[ -f "$KIT" ] || { echo "HATA: kit yok: $KIT" >&2; exit 1; }
[ -x "$TULPAR" ] || TULPAR="$(command -v "$TULPAR" || true)"
[ -n "$TULPAR" ] && [ -x "$TULPAR" ] || { echo "HATA: tulpar yok: $2" >&2; exit 1; }
[ -d "$NDK/toolchains/llvm" ] || { echo "HATA: NDK yok: $NDK" >&2; exit 1; }

G="$(mktemp -d)"; trap 'rm -rf "$G"' EXIT
EXT="$G/kurulum/tulpar-ext"
mkdir -p "$EXT/assets/fonts" "$G/oyun"
cp "$ROOT/tulpar/generated/tulpar-ext.json" "$ROOT/tulpar/engine.tpr" "$EXT/"
cp -r "$ROOT/tulpar/kit" "$EXT/kit"
cp "$ROOT/assets/fonts/DejaVuSans.ttf" "$ROOT/assets/fonts/DejaVu-LICENSE.txt" "$EXT/assets/fonts/"
tar -xzf "$KIT" -C "$EXT"
[ -f "$EXT/android/SURUM" ] || { echo "HATA: kitte android/SURUM yok" >&2; exit 1; }
echo "kit: $(cat "$EXT/android/SURUM") ($(wc -c < "$KIT") bayt)"
echo "tulpar: $("$TULPAR" --version 2>&1 | head -1); NDK: $(basename "$NDK")"
# Ornek oyun depo agacinin DISINDA (tulpar/tulpar.toml'un [ext] paths'i yapi/tulpar-ext'e
# isaret eder; kapi yalniz --ext ile verilen paketi olcmeli).
cp "$ROOT/tulpar/examples/engine_ilk_oyun.tpr" "$G/oyun/"

derle() {  # derle <log>
    (cd "$G/oyun" && rm -rf ilk_oyun_apk && TULPAR_ANDROID_NDK="$NDK" "$TULPAR" build --target=android \
        --ext "$EXT" engine_ilk_oyun.tpr ilk_oyun) > "$1" 2>&1
}

if ! derle "$G/kitli.log"; then
    tail -30 "$G/kitli.log"
    echo "HATA: kitli tulpar-ext ile Android linki DUSTU" >&2
    exit 1
fi
for abi in arm64-v8a x86_64; do
    so="$G/oyun/ilk_oyun_apk/lib/$abi/libtulpargame.so"
    [ -s "$so" ] || { tail -30 "$G/kitli.log"; echo "HATA: $abi icin libtulpargame.so yok" >&2; exit 1; }
    echo "  gecti  $abi: libtulpargame.so $(wc -c < "$so") bayt"
done

# Pozitif kontrol: kit cikarilinca ayni derleme dusmeli ve motor arsivini aramis olmali.
mv "$EXT/android" "$G/android.kenar"
if derle "$G/kitsiz.log"; then
    echo "HATA: pozitif kontrol — kit CIKARILDIGI halde Android linki gecti; kapi kiti olcmuyor" >&2
    exit 1
fi
grep -q 'tulpar_engine_android' "$G/kitsiz.log" || {
    tail -20 "$G/kitsiz.log"
    echo "HATA: pozitif kontrol — kitsiz derleme baska bir sebeple dustu (motor arsivi aranmadi)" >&2
    exit 1
}
echo "  gecti  pozitif kontrol: kitsiz derleme dustu ($(grep -m1 'tulpar_engine_android' "$G/kitsiz.log" | tr -s ' '))"
echo "android kiti link kapisi: gecti"
