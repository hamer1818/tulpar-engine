#!/usr/bin/env bash
# MALI DENETIMLERI YENI DOGRULAMA KATMANIYLA (Tuzaklar 8fo).
#
# Linux paketi Ubuntu 24.04'te derlenir (eski dagitimlarda acilsin diye), ama oranin dogrulama katmani (1.3.275) Arm
# BestPractices kurallarini tanimaz: dort *_mali_best_practices* testi orada ATLANIR. Ayni engine_tests ikilisi burada
# ubuntu:26.04 kabinda (katman 1.4.341) kosar. Yan olcum: 24.04'te derlenen ikili yeni dagitimda da acilir.
# POZITIF KONTROL: katman gizliyken ayni dort test atlama satiri basmali; basmazsa asagidaki "atlama yok" bos bir grep'tir.
#
#   tools/mali_kap_kapisi.sh [yapi-dizini]     docker ister; yoksa KIRMIZI (CI'da var)
set -euo pipefail
cd "$(dirname "$0")/.."
yapi="$(cd "${1:-yapi}" && pwd)"; kok="$(pwd)"
IMAJ="${TULPAR_MALI_IMAJ:-ubuntu:26.04}"
BEKLENEN=4
command -v docker >/dev/null 2>&1 || { echo "HATA: docker yok — Mali denetimleri KOSMADI"; exit 1; }
gun="$(mktemp -d)"; trap 'rm -rf "$gun"' EXIT
# Kaynak ve yapi SALT OKUNUR ve AYNI yolda: testler varliklarini derlendikleri mutlak yoldan bulur.
docker run --rm -i -v "$kok:$kok:ro" -v "$yapi:$yapi:ro" -v "$gun:/cikti" -w /tmp ${TULPAR_KAP_EK:-} "$IMAJ" \
  bash -s "$yapi/engine_tests" > "$gun/kap.log" 2>&1 <<'KAP' || { echo "HATA: kap dustu"; tail -30 "$gun/kap.log"; exit 1; }
set -eu
export DEBIAN_FRONTEND=noninteractive
apt-get update -q
apt-get install -y -q --no-install-recommends libvulkan1 mesa-vulkan-drivers vulkan-validationlayers libglfw3 libstdc++6
mkdir -p /tmp/bos
VK_LAYER_PATH=/tmp/bos VK_ADD_LAYER_PATH=/tmp/bos "$1" mali_best_practices > /cikti/kontrol.log 2>&1 || true
rc=0; "$1" mali_best_practices > /cikti/sonuc.log 2>&1 || rc=$?
echo "rc=$rc" >> /cikti/sonuc.log
chmod -R a+rwX /cikti
KAP
k="$(grep -c 'ATLANDI:.*VK_LAYER_KHRONOS_validation' "$gun/kontrol.log" || true)"
if [ "$k" -ne "$BEKLENEN" ]; then
  echo "HATA: pozitif kontrol — katman gizliyken $BEKLENEN yerine $k atlama satiri (test eklendi/silindiyse BEKLENEN'i guncelle)"; tail -20 "$gun/kontrol.log"; exit 1
fi
ozet="$(grep -E '^engine tests: [0-9]+ passed' "$gun/sonuc.log" | tail -1 || true)"
if ! grep -qx 'rc=0' "$gun/sonuc.log" || ! grep -qE "^engine tests: $BEKLENEN passed, 0 failed, 0 atlandi" <<< "$ozet"; then
  echo "HATA: Mali denetimleri ($IMAJ): ${ozet:-ozet yok}"; grep -E 'ATLANDI|FAIL|rc=' "$gun/sonuc.log" | head -20; tail -20 "$gun/sonuc.log"; exit 1
fi
echo "Mali denetimleri ($IMAJ): $ozet; pozitif kontrol: katman gizliyken $k atlama"
