#!/usr/bin/env bash
# Yayımlanacak paketi sınar: güncelleme, masaüstü, programlar, pencere boyutlandırma. Yaklaşık bir dakika sürer.
#   ./scripts/test_linux.sh [PAKET.tar.gz]     TESTLER="boyut pencere" yalnız bunları çalıştırır
# Kurulu Windows'a dokunmaz: her test onun geçici kopyasında, KWin'in sanal ekranında çalışır. Kopya btrfs ve XFS'te yer tutmaz.
# TESTLER=grafik için ayrıca padrosnt --proton-kur ve PNT_X64=1 scripts/build_driver.sh gerekir.
# Gerekenler: kwin_wayland, dbus-run-session, gcc, wayland-scanner, python3. İlk önce Windows kurulmuş ve kapalı olmalı.
set -uo pipefail
cd "$(dirname "$0")/.."
paket=$(readlink -f "${1:-build/paket/padrosnt-linux-x64.tar.gz}")
testler=${TESTLER-guncelleme boyut programlar pencere vulkan}
hata() { echo "test_linux.sh: $*" >&2; exit 2; }
for t in kwin_wayland dbus-run-session gcc wayland-scanner python3; do command -v $t >/dev/null || hata "$t gerekiyor."; done
[ -f "$paket" ] || hata "Paket yok: $paket (scripts/paketle.sh SÜRÜM)"
share=${XDG_DATA_HOME:-$HOME/.local/share}
root=$share/padrosnt/rootfs; [ -d "$root" ] || root=$share/pocketnt/rootfs
root=${POCKETNT_ROOTFS:-$root}
[ -d "$root" ] || hata "Kurulu Windows yok: $root"
durum=${XDG_RUNTIME_DIR:-/tmp}/pocketnt-$UID.oturum
if [ -f "$durum" ] && read -r _ pid <"$durum" && kill -0 "$pid" 2>/dev/null; then hata "Windows açık. Kopyası tutarlı olsun diye önce kapat: padrosnt --durdur"; fi

t=$(mktemp -d); kopya=$root-test-$$
temizle() { trap - EXIT; rm -rf "$t"; for f in "$kopya"-*; do [ ! -e "$f" ] || rm -rf "$f"; done; }
trap temizle EXIT; trap 'exit 130' INT TERM
mkdir "$t/p"; tar -xzf "$paket" -C "$t/p"; echo "PadrosNT $(cat "$t/p/SURUM")"
wayland-scanner client-header tests/linux/fake-input.xml "$t/fake-input.h"
wayland-scanner private-code tests/linux/fake-input.xml "$t/fake-input.c"
gcc -I"$t" tests/linux/fare.c "$t/fake-input.c" -o "$t/fare" -lwayland-client || hata "fare.c derlenemedi (wayland başlıkları gerekiyor)."

# Pencere, masaustu.py'nin istediği boyutla açılır: ikisi ayrı olunca son bağlanan kazanır ve ölçüler kayar.
calistir() {  # AD: çıktısı $t/AD.log
    local ad=$1 d=$t/$1 e
    [ "$ad" != guncelleme ] || { bash tests/linux/guncelleme.sh "$paket" && echo "BİTTİ 0"; return; }
    mkdir -p "$d/run" "$d/ayar/padrosnt"; chmod 700 "$d/run"; cp "$t/fare" "$d/"
    echo Deneme >"$d/ayar/padrosnt/ad.txt"  # ilk açılış penceresi testi bekletmesin
    for e in "" .images .pipelines .serial .usn-C; do [ ! -e "$root$e" ] || cp -a --reflink=auto "$root$e" "$kopya-$ad$e" || return; done
    if [ "$ad" = grafik ]; then  # GE-Proton kurulu olmalı
        mkdir -p "$kopya-$ad/t"
        cp build/guest/direct3d.exe "$kopya-$ad/t/" || return
        XDG_CONFIG_HOME="$d/ayar" XDG_RUNTIME_DIR="$d/run" POCKETNT_GUI=0 "$t/p/linux/padrosnt.sh" --grafik ac || return
    fi
    if [ "$ad" = vulkan ]; then  # scripts/build_driver.sh derler; AMD ekran kartı ister
        [ -f build/guest/vk_window.exe ] || { echo "KALDI vulkan: build/guest/vk_window.exe yok"; return; }
        mkdir -p "$kopya-$ad/t"; cp build/guest/vk_window.exe "$kopya-$ad/t/"
    fi
    env -u WAYLAND_DISPLAY -u DISPLAY DENEME="$d" PADROSNT="$t/p/linux/padrosnt.sh" POCKETNT_ROOTFS="$kopya-$ad" POCKETNT_CACHE="$d/onbellek" POCKETNT_GUI=0 \
        POCKETNT_WIDTH=1600 POCKETNT_HEIGHT=1000 XDG_RUNTIME_DIR="$d/run" XDG_CONFIG_HOME="$d/ayar" KWIN_WAYLAND_NO_PERMISSION_CHECKS=1 \
        timeout -k 5 150 dbus-run-session -- kwin_wayland --virtual --width 1600 --height 1000 --no-lockscreen --socket "pnt-$ad" \
        --exit-with-session "python3 $PWD/tests/linux/masaustu.py $ad" 2>&1
    XDG_RUNTIME_DIR="$d/run" POCKETNT_GUI=0 "$t/p/linux/padrosnt.sh" --durdur >/dev/null
}
for ad in $testler; do calistir "$ad" >"$t/$ad.log" & done
wait
kaldi=0
for ad in $testler; do
    echo "== $ad"; grep -aE '^(GEÇTİ|KALDI|Direct3D|  adapter|  device|  read back|  [0-9]+ frames|  pixel)' "$t/$ad.log"
    grep -aqx 'BİTTİ 0' "$t/$ad.log" || { kaldi=1; grep -aq '^KALDI' "$t/$ad.log" || { echo "KALDI $ad: test bitmedi"; tail -15 "$t/$ad.log"; }; }
done
[ $kaldi = 0 ] && echo "Hepsi geçti." || echo "Kalan test var."
exit $kaldi
