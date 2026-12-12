#!/usr/bin/env bash
# Android kiti paketleyici: tulpar-engine-android-kit.tar.gz (surum varligi, A7, 2026-12-12).
#
#   tools/android_kiti_paketle.sh <tulpar-ext dizini> <etiket> <cikti.tar.gz>
#
# NEDEN: `tulpar build --target=android` motorun Android arsivlerini eklenti paketinin
# android/<abi>/ dizininde arar (tulpar-ext.json link.android, lib_dirs "android/{abi}").
# Masaustu surum paketi bunlari TASIMIYOR (~100 MB/ABI) — kurulu editorle APK uretilemiyordu
# (2026-12-12, Windows PC, editor v0.36.34). Kit Release'e ayri varlik olarak girer; editor
# `engine_editor --guncelleme android` ile <kurulum>/tulpar-ext/android/'a kurar ve sonraki
# her surum guncellemesi kurulu kiti de yeniler (app/updater.hpp "ANDROID KITI").
#
# Girdi: <tulpar-ext>/android/<abi>/lib<ad>.a — tools/build_bridge_android.sh'in ciktisi
# (TULPAR_EXT_DIR ile ayni dizin). Arsiv listesi TEK KAYNAKTAN: tulpar/generated/tulpar-ext.json
# link.android.libs (gen_engine_bindings.py SPEC'i). Guncelleyicinin listesi (app/updater.cpp
# kKitLibs) onunla engine_tests'te karsilastirilir (updater_android_kit_list_matches_manifest).
#
# Cikti: android/SURUM ("Tulpar Engine <etiket>\n" — guncelleyici bunu calisan surumle TAM
# karsilastirir; uyusmazsa kit reddedilir, eski kit yerinde kalir) + android/<abi>/lib<ad>.a.
# Eksik / bos / ar olmayan arsiv = HATA (yarim kit yayinlanmaz).
set -euo pipefail
[ $# -eq 3 ] || { echo "kullanim: $0 <tulpar-ext dizini> <etiket> <cikti.tar.gz>" >&2; exit 2; }
EXT="$1"; ETIKET="$2"; CIKTI="$3"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# release.yml'in surum kalibi (hazirlik isi): dosya adina ve SURUM'a giren tek dize.
printf '%s' "$ETIKET" | grep -Eq '^v[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z][0-9A-Za-z.-]*)?$' \
    || { echo "HATA: etiket '$ETIKET' vX.Y.Z[-onek] kalibina uymuyor" >&2; exit 2; }
ABIS="arm64-v8a x86_64"
LIBS="$(python3 -c '
import json, sys
d = json.load(open(sys.argv[1], encoding="utf-8"))
a = d["link"]["android"]
assert a["lib_dirs"] == ["android/{abi}"], a["lib_dirs"]
print(" ".join(a["libs"]))' "$ROOT/tulpar/generated/tulpar-ext.json")"
[ -n "$LIBS" ] || { echo "HATA: tulpar-ext.json'da link.android.libs bos" >&2; exit 1; }

G="$(mktemp -d)"; trap 'rm -rf "$G"' EXIT
adet=0
for abi in $ABIS; do
    mkdir -p "$G/android/$abi"
    for l in $LIBS; do
        f="$EXT/android/$abi/lib$l.a"
        [ -s "$f" ] || { echo "HATA: kit: $f yok ya da bos" >&2; exit 1; }
        [ "$(head -c 8 "$f")" = "$(printf '!<arch>\n')" ] || { echo "HATA: kit: $f bir ar arsivi degil" >&2; exit 1; }
        cp "$f" "$G/android/$abi/"
        adet=$((adet + 1))
    done
done
printf 'Tulpar Engine %s\n' "$ETIKET" > "$G/android/SURUM"
# Deterministik sira + sahiplik: ayni girdiden ayni liste (arsiv baytlari gzip zaman damgasi tasir).
tar -C "$G" --sort=name --owner=0 --group=0 --numeric-owner -czf "$CIKTI" android
LISTE="$(tar -tzf "$CIKTI")"
grep -qx 'android/SURUM' <<<"$LISTE" || { echo "HATA: kit: android/SURUM arsivde yok" >&2; exit 1; }
for abi in $ABIS; do
    for l in $LIBS; do
        grep -qx "android/$abi/lib$l.a" <<<"$LISTE" || { echo "HATA: kit: android/$abi/lib$l.a arsivde yok" >&2; exit 1; }
    done
done
echo "android kiti: $CIKTI ($(wc -c < "$CIKTI") bayt, $adet arsiv, Tulpar Engine $ETIKET)"
