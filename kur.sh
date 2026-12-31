#!/usr/bin/env bash
# PadrosNT kolay kurulum. Root gerekmez; aynı komut günceller, kurulu Windows'a dokunmaz.
#   curl -fsSL https://raw.githubusercontent.com/Padrosum/padrosnt/main/kur.sh | bash
#   ./kur.sh [--paket DOSYA]     DOSYA: scripts/paketle.sh çıktısı (yanında .sha256 olmalı)
#   ./kur.sh --kaldir            programı kaldırır; Windows ve içindeki dosyalar kalır
set -euo pipefail

main() {
    local repo=Padrosum/padrosnt ad=padrosnt-linux-x64.tar.gz paket='' t eksik
    local share=${XDG_DATA_HOME:-$HOME/.local/share}
    local app=$HOME/.local/lib/padrosnt komut=$HOME/.local/bin/padrosnt id=io.github.padrosum.PadrosNT
    hata() { echo "kur.sh: $*" >&2; exit 1; }

    case ${1:-} in
        '') ;;
        --paket) paket=$(readlink -f "${2:?Paket dosyası gerekiyor}") ;;
        --kaldir)
            [ ! -x "$app/linux/padrosnt.sh" ] || "$app/linux/padrosnt.sh" --durdur
            rm -rf "$app"
            [ ! -L "$komut" ] || rm -f "$komut"
            rm -f "$share/applications/$id"{,.Masaustu}.desktop "$share/icons/hicolor/scalable/apps/$id"{,.Masaustu}.svg
            echo "PadrosNT kaldırıldı. Windows ve dosyaların duruyor: $share/padrosnt ya da $share/pocketnt"
            return ;;
        *) hata "Bilinmeyen seçenek: $1" ;;
    esac

    [ "$(uname -m)" = x86_64 ] || hata "PadrosNT x86-64 bilgisayarlar içindir."
    [ ! -e "$komut" ] || [ -L "$komut" ] || hata "$komut var ve PadrosNT'nin değil."
    tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
    if [ -z "$paket" ]; then
        echo "PadrosNT indiriliyor..."
        for t in "$ad" "$ad.sha256"; do
            curl -fL --retry 3 --progress-bar -o "$tmp/$t" "https://github.com/$repo/releases/latest/download/$t" || hata "İndirilemedi: $t"
        done
        paket=$tmp/$ad
    fi
    [ "$(sha256sum <"$paket" | cut -d' ' -f1)" = "$(cut -d' ' -f1 "$paket.sha256")" ] || hata "Paket bozuk: SHA-256 tutmuyor."

    # Yeni sürüm yanına açılır ve yer değiştirir: açık olan Windows eski dosyalarıyla sürer.
    mkdir -p "$(dirname "$app")" "$(dirname "$komut")"
    rm -rf "$app.yeni" "$app.eski"; mkdir "$app.yeni"
    tar -xzf "$paket" -C "$app.yeni" --no-same-owner
    [ -x "$app.yeni/linux/padrosnt.sh" ] && [ -x "$app.yeni/build/linux-x64/pocketnt" ] || { rm -rf "$app.yeni"; hata "Paket eksik."; }
    [ ! -e "$app" ] || mv "$app" "$app.eski"
    mv "$app.yeni" "$app"; rm -rf "$app.eski"
    ln -sfn "$app/linux/padrosnt.sh" "$komut"
    "$app/linux/padrosnt.sh" --menu
    echo "PadrosNT $(cat "$app/SURUM") kuruldu: $app"

    eksik=$(ldd "$app"/build/linux-x64/pnt{wayland,sound,setup} "$app/build/linux-x64/pocketnt" | awk '/not found/ { print $1 }' | sort -u | xargs)
    [ -z "$eksik" ] || echo "Eksik kitaplıklar: $eksik"
    [ ! -e "$app/build/linux-x64/pntgpu" ] || ! ldd "$app/build/linux-x64/pntgpu" | grep -q 'not found' ||
        echo "Ekran kartı desteği için Vulkan gerekiyor (Arch: vulkan-icd-loader ve kartının sürücüsü, Ubuntu: libvulkan1 mesa-vulkan-drivers). O gelene kadar işlemci çizer."
    for t in curl python3; do command -v $t >/dev/null || eksik+=" $t"; done
    python3 -Ic 'import gi; gi.require_version("Adw", "1"); from gi.repository import Adw' 2>/dev/null || { eksik+=" gtk"; echo "Başlatıcı pencere için GTK 4, libadwaita ve PyGObject gerekiyor."; }
    if [ -n "$eksik" ]; then
        echo "Gerekenler:"
        echo "  Arch:   sudo pacman -S --needed curl python python-gobject gtk4 libadwaita zenity wayland libxkbcommon alsa-lib"
        echo "  Ubuntu: sudo apt install curl python3-gi gir1.2-adw-1 zenity libwayland-client0 libxkbcommon0 libasound2t64"
        echo "  Fedora: sudo dnf install curl python3-gobject libadwaita zenity libwayland-client libxkbcommon alsa-lib"
    fi
    case ":$PATH:" in *":$(dirname "$komut"):"*) ;; *) echo "'padrosnt' komutu için $(dirname "$komut") klasörünü PATH'e ekle." ;; esac
    echo "Aç: uygulama menüsünden PadrosNT, ya da: padrosnt --masaustu"
}
main "$@"
