#!/usr/bin/env bash
# Tek komut: Windows yoksa Microsoft'tan indirir, doğrular ve kurar; varsa programı başlatır.
#   ./linux/padrosnt.sh                    başlatıcı pencere (Windows yoksa önce kurulum)
#   ./linux/padrosnt.sh --masaustu         Windows masaüstü: Başlat, görev çubuğu, simgeler
#   ./linux/padrosnt.sh --goruntu          çözünürlük, ölçek ve tam ekran
#   ./linux/padrosnt.sh notepad.exe        bir Windows programı
#   ./linux/padrosnt.sh ~/İndirilenler/kur.exe   Linux'taki bir .exe
#   ./linux/padrosnt.sh --kur [--dil tr-tr] [--imaj DOSYA] [--imaji-sakla] [--lisansi-kabul-ediyorum]
#   ./linux/padrosnt.sh --grafik ac|kapat|durum   64 bit oyunlar için DXVK ve VKD3D-Proton
#   ./linux/padrosnt.sh --proton OYUN.exe  programı Proton ile açar (ilk seferde Proton'u indirir)
#   ./linux/padrosnt.sh --proton-kur       yalnız Proton'u indirir    --profil   kullanıcı adı ve resmi
#   ./linux/padrosnt.sh --guncelle         yeni sürüm varsa indirir ve kurar; kurulu Windows'a dokunmaz
#   ./linux/padrosnt.sh --menu             uygulama menüsüne ekler        --durdur   Windows'u kapatır
# Windows ~/.local/share/padrosnt/rootfs içinde durur (POCKETNT_ROOTFS ile değişir). Root gerekmez.
set -euo pipefail

here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
bin=$here/../build/linux-x64
list=$here/windows-images-x64.txt
data=${XDG_DATA_HOME:-$HOME/.local/share}/padrosnt
eski=${XDG_DATA_HOME:-$HOME/.local/share}/pocketnt  # ad değişmeden önce kurulan Windows yerinde kalır
[ -d "$data/rootfs" ] || [ ! -d "$eski/rootfs" ] || data=$eski
root=${POCKETNT_ROOTFS:-$data/rootfs}
cache=${POCKETNT_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/padrosnt}
state=${XDG_RUNTIME_DIR:-/tmp}/pocketnt-$UID.oturum  # adı değişmez: eski sürümün açtığı Windows da tanınsın
proton=${XDG_DATA_HOME:-$HOME/.local/share}/padrosnt/proton
ayar=${XDG_CONFIG_HOME:-$HOME/.config}/padrosnt
id=io.github.padrosum.PadrosNT
goruntu=$ayar/goruntu  # "genişlik yükseklik ölçek tamekran", ayar penceresi yazar
gui=0
[ -t 0 ] || { command -v zenity >/dev/null && [ -n "${WAYLAND_DISPLAY:-}${DISPLAY:-}" ] && gui=1; }
[ -z "${POCKETNT_GUI:-}" ] || gui=$POCKETNT_GUI

hata() {
    echo "padrosnt: $*" >&2
    [ $gui = 0 ] || zenity --error --title=PadrosNT --width=420 --no-markup --text="$*" 2>/dev/null || true
    exit 1
}

# ilerleme TOPLAM BAŞLIK: girdiden "bayt" satırları okur, yüzde gösterir.
ilerleme() {
    local total=$1 title=$2 n p last=-1
    while read -r n; do
        p=$((n * 100 / total)); [ $p -le 99 ] || p=99
        [ $p != $last ] || continue
        last=$p
        if [ $gui = 1 ]; then printf '%s\n# %s: %%%s (%s / %s MB)\n' $p "$title" $p $((n / 1000000)) $((total / 1000000))
        else printf '\r%s: %%%s (%s / %s MB)   ' "$title" $p $((n / 1000000)) $((total / 1000000)) >&2; fi
    done | if [ $gui = 1 ]; then zenity --progress --title=PadrosNT --width=460 --auto-close --no-markup --text="$title" 2>/dev/null
    else cat >/dev/null; fi
    [ $gui = 1 ] || echo >&2
}
bos() { df -Pm "$1" | awk 'NR == 2 { print $4 }'; }
boyut() { stat -c %s "$1" 2>/dev/null || echo 0; }

# izle PID KOMUT... : iş sürerken KOMUT'un yazdığı baytları ilerlemeye verir.
izle() {
    local pid=$1; shift
    while kill -0 "$pid" 2>/dev/null; do "$@"; sleep 0.5; done
    return 0
}

indir() {  # URL BOYUT DOSYA AD
    local url=$1 size=$2 file=$3 ad=${4:-Windows} have
    have=$(boyut "$file")
    [ "$have" -le "$size" ] || { rm -f "$file"; have=0; }
    [ "$have" != "$size" ] || return 0
    curl -fsSL --retry 8 --retry-delay 3 --retry-all-errors -C - -o "$file" "$url" 2>"$file.hata" &
    is=$!
    # Pencerede İptal: ilerleme biter, indirme durur; dosya kalır ve sonra kaldığı yerden sürer.
    izle $is boyut "$file" | ilerleme "$size" "$ad indiriliyor" || { kill $is 2>/dev/null || true; wait $is 2>/dev/null || true; is=; hata "İndirme durduruldu. Yeniden başlatırsan kaldığı yerden sürer."; }
    wait $is || { is=; hata "İndirme yarım kaldı: $(tail -1 "$file.hata"). Yeniden başlatırsan kaldığı yerden sürer."; }
    is=; rm -f "$file.hata"
}

bekle() {  # BAŞLIK: $is bitene kadar
    if [ $gui = 1 ]; then izle $is true | zenity --progress --pulsate --auto-close --no-cancel --title=PadrosNT --width=460 --text="$1" 2>/dev/null || true
    else echo "$1..." >&2; fi
}

dogrula() {  # DOSYA -> sha256
    local out; out=$(mktemp)
    sha256sum <"$1" >"$out" & is=$!
    bekle "Dosya doğrulanıyor"
    wait $is; is=
    cut -d' ' -f1 "$out"; rm -f "$out"
}

# Ses, yardımcı DLL'ler, masaüstü kabuğu ve Padros yazı tipi; derlenen sürüm değiştiyse kurulu Windows'taki de değişir.
yardimcilar() {
    local f to
    for f in "$bin"/windows/System32/* "$bin"/windows/SysWOW64/*; do
        to=$1/Windows/${f#"$bin/windows/"}
        [ ! -f "$f" ] || [ ! -d "$(dirname "$to")" ] || cmp -s "$f" "$to" || cp "$f" "$to"
    done
    for f in "$here"/fonts/*.ttf; do
        to=$1/Windows/Fonts/${f##*/}
        [ ! -f "$f" ] || [ ! -d "$1/Windows/Fonts" ] || cmp -s "$f" "$to" || cp "$f" "$to"
    done
    f=$here/wallpaper/padros.jpg to=$1/Windows/Web/Wallpaper/PadrosNT/padros.jpg
    [ ! -f "$f" ] || [ ! -d "$1/Windows/Web" ] || cmp -s "$f" "$to" || { mkdir -p "${to%/*}" && cp "$f" "$to"; }
}

# Kullanıcı adı ve resmi: başlatıcı ayar klasörüne yazar, kabuk (shell/start.cpp) Windows'un içinden okur.
profil() {
    local to=$1/ProgramData/PadrosNT f
    [ -f "$ayar/ad.txt" ] && [ -d "$1/ProgramData" ] || return 0
    mkdir -p "$to"
    for f in ad.txt profil.png; do
        [ ! -f "$ayar/$f" ] || cmp -s "$ayar/$f" "$to/$f" || cp "$ayar/$f" "$to/$f"
    done
}

# Proton: umu-launcher (Steam'siz çalıştırıcı) ve GE-Proton. İkisi de denenmiş sürümde sabit, özetleriyle doğrulanır.
umu_url=https://github.com/Open-Wine-Components/umu-launcher/releases/download/1.4.4/umu-launcher-1.4.4-zipapp.tar
umu_ozet=eb590691841f7fad3fc3ad8fd5db4ccb87849fe7948e62b28ece7a4ee48cc851
ge=GE-Proton11-20-x86_64
ge_url=https://github.com/GloriousEggroll/proton-ge-custom/releases/download/GE-Proton11-20/$ge.tar.gz
ge_ozet=7a5212a5ef8329daebd726afa45db6281f8e9d7d7b1f9da17db3020f8c22bff1
proton_var() { [ -f "$proton/umu-run" ] && [ -f "$proton/$ge/proton" ] && [ -f "$proton/hazir" ]; }
# Bu ayar bütün Windows oturumu için geçerli. GE'nin kendi dosyalarını Windows'a açma.
wine_lib=$proton/$ge/files/lib/wine
grafik_kaynak=("$wine_lib/dxvk/x86_64-windows/"{d3d9,dxgi,d3d11,d3d10core}.dll "$wine_lib/vkd3d-proton/x86_64-windows/"{d3d12,d3d12core}.dll)
grafik_hedef=(pntdxvk9.dll pntdxgi.dll pntdxvk11.dll pntdxvk10core.dll pntvkd3d.dll pntvkd3dcore.dll)
grafik_var() {
    local f
    for f in "${grafik_kaynak[@]}" "$bin/windows/System32/pntvk.dll" "$bin/windows/System32/pntvk.json"; do
        [ -s "$f" ] || return 1
    done
}
grafik() {
    case ${1:-durum} in
        ac|kapat)
            exec 8>"$state.kilit"; flock 8
            calisiyor && hata "Önce Windows'u kapat, sonra grafik ayarını değiştir."
            if [ "$1" = ac ]; then
                grafik_var || hata "Grafik kitaplıkları eksik. Önce padrosnt --proton-kur çalıştır."
                mkdir -p "$ayar"; touch "$ayar/d3d-vulkan"
            else
                rm -f "$ayar/d3d-vulkan"
            fi ;;
        durum) ;;
        *) hata "Kullanım: padrosnt --grafik ac|kapat|durum" ;;
    esac
    if [ ! -f "$ayar/d3d-vulkan" ]; then echo "DXVK ve VKD3D-Proton kapalı."
    elif grafik_var; then echo "64 bit oyunlar için DXVK (D3D9/10/11) ve VKD3D-Proton (D3D12) açık."
    else echo "Grafik kitaplıkları eksik. Windows sürücüleri kullanılacak."; fi
}
grafik_hazirla() {
    local i src dst tmp
    export POCKETNT_D3D_VULKAN=0
    [ -f "$ayar/d3d-vulkan" ] || return 0
    grafik_var || { echo "DXVK veya VKD3D-Proton eksik, Windows sürücüleri kullanılacak." >&2; return 0; }
    for i in "${!grafik_kaynak[@]}"; do
        src=${grafik_kaynak[i]}
        dst=$root/Windows/System32/${grafik_hedef[i]}
        cmp -s "$src" "$dst" && continue
        tmp=$(mktemp "$dst.XXXXXX")
        cp "$src" "$tmp" && mv -fT "$tmp" "$dst" || { rm -f "$tmp"; hata "Kopyalanamadı: $dst"; }
    done
    export POCKETNT_D3D_VULKAN=1
}

umu() {  # run: açık olan başka bir Proton programının kapanmasını beklemez
    env UMU_FOLDERS_PATH="$proton" WINEPREFIX="$proton/pfx" PROTONPATH="$proton/$ge" GAMEID="${GAMEID:-umu-default}" PROTON_VERB=run python3 "$proton/umu-run" "$@"
}

proton_kur() {
    local soru="Proton, Windows oyunlarını ve programlarını Linux'un ekran kartı sürücüsüyle çalıştırır. Yaklaşık 850 MB indirilir, diskte 3 GB yer tutar. Steam gerekmez.

Programlar senin hesabınla çalışır ve bütün dosyalarına erişebilir. Güvenmediğin programı açma." a t
    ! proton_var || { echo "Proton zaten kurulu: $proton"; return 0; }
    [ "$(uname -m)" = x86_64 ] || hata "Bu sürüm x86-64 bilgisayarlar içindir."
    for t in curl sha256sum tar python3; do command -v $t >/dev/null || hata "$t kurulu değil."; done
    if [ "${1:-}" != --evet ]; then
        if [ $gui = 1 ]; then zenity --question --title=PadrosNT --width=480 --no-markup --ok-label="İndir" --cancel-label="Vazgeç" --text="$soru" 2>/dev/null || exit 0
        elif [ -t 0 ]; then
            printf '%s\n\n' "$soru"; read -rp "İndirilsin mi? (evet/hayır): " a
            [ "$a" = evet ] || hata "Hiçbir şey kurulmadı."
        else hata "Proton kurulu değil. Kurmak için: padrosnt --proton-kur --evet"; fi
    fi
    mkdir -p "$proton" "$cache"
    exec 7>"$cache/proton.kilit"; flock -n 7 || hata "Proton zaten kuruluyor."
    [ "$(bos "$proton")" -ge 4000 ] || hata "Yeterli yer yok: $proton için yaklaşık 4 GB gerekiyor."
    if [ ! -f "$proton/umu-run" ]; then
        indir "$umu_url" 430080 "$cache/umu.tar" Proton
        [ "$(dogrula "$cache/umu.tar")" = $umu_ozet ] || { rm -f "$cache/umu.tar"; hata "İnen dosya bozuk, silindi. Yeniden dene."; }
        tar -xf "$cache/umu.tar" -C "$proton" --no-same-owner --strip-components=1 umu/umu-run
        rm -f "$cache/umu.tar"
    fi
    if [ ! -f "$proton/$ge/proton" ]; then
        indir "$ge_url" 599302131 "$cache/$ge.tar.gz" Proton
        [ "$(dogrula "$cache/$ge.tar.gz")" = $ge_ozet ] || { rm -f "$cache/$ge.tar.gz"; hata "İnen dosya bozuk, silindi. Yeniden dene."; }
        part=$proton/yarim; rm -rf "$part"; mkdir "$part"
        tar -xzf "$cache/$ge.tar.gz" -C "$part" --no-same-owner & is=$!
        bekle "Proton açılıyor"
        wait $is || { is=; hata "Proton açılamadı."; }
        is=; mv "$part/$ge" "$proton/$ge"; rm -rf "$part"; part=
        rm -f "$cache/$ge.tar.gz"
    fi
    # İlk çalıştırma: umu, Steam'in çalışma ortamını indirir (kendi doğrular) ve Proton'un C: sürücüsü oluşur.
    umu wineboot -u </dev/null >"$cache/proton.log" 2>&1 7>&- & is=$!
    bekle "Proton hazırlanıyor"
    wait $is || { is=; hata "Proton hazırlanamadı. Günlük: $cache/proton.log"; }
    is=; touch "$proton/hazir"
    echo "Proton kuruldu: $proton"
}

proton_ac() {
    [ $# -gt 0 ] || hata "Program gerekiyor: padrosnt --proton OYUN.exe"
    [ -f "$1" ] || hata "Dosya yok: $1"
    local program code=0 pe a; program=$(readlink -f "$1"); shift
    [ "$(head -c2 "$program" | tr -d '\0')" = MZ ] || hata "Bu bir Windows programı (.exe) değil: $program"
    proton_var || proton_kur
    # 32 bit oyunlar kartı 32 bit Vulkan sürücüsüyle kullanır. Çoğu kurulum programı da 32 bittir ve onsuz çalışır: bir kez söylenir.
    pe=$(od -An -tu4 -j60 -N4 "$program" | tr -d ' ')
    if [ "$(od -An -tx2 -j$((${pe:-0} + 4)) -N2 "$program" | tr -d ' ')" = 014c ] && [ ! -e "$proton/uyari32" ] &&
        ! compgen -G '/usr/lib32/libvulkan_*.so' >/dev/null && ! compgen -G '/usr/lib/i386-linux-gnu/libvulkan_*.so' >/dev/null &&
        ! compgen -G '/usr/lib/libvulkan_*.i686.so' >/dev/null && [ ! -e /usr/lib32/libGLX_nvidia.so.0 ]; then
        touch "$proton/uyari32"
        a="Bu program 32 bit ve sisteminde 32 bit Vulkan sürücüsü yok. Kurulum programları çalışır ama 32 bit oyunlar açılmayabilir.

Arch ve AMD: sudo pacman -S lib32-vulkan-radeon
Arch ve Intel: sudo pacman -S lib32-vulkan-intel
Arch ve NVIDIA: sudo pacman -S lib32-nvidia-utils
Ubuntu: sudo apt install mesa-vulkan-drivers:i386"
        echo "padrosnt: $a" >&2
        [ $gui = 0 ] || zenity --warning --title=PadrosNT --width=480 --no-markup --text="$a" 2>/dev/null || true
    fi
    mkdir -p "$cache"
    cd "$(dirname "$program")"  # oyunlar dosyalarını kendi klasörlerinde arar
    umu "$program" "$@" </dev/null >"$cache/proton.log" 2>&1 || code=$?
    # Programın kendi çıkış kodu hata sayılmaz; yalnız Proton'un hiç başlayamadığı durum bildirilir.
    ! grep -qE '^(FileNotFoundError|RuntimeError|OSError|PermissionError|ValueError):|wine: failed to|Bad EXE format' "$cache/proton.log" || [ $code = 0 ] ||
        hata "Program Proton ile açılamadı. Günlük: $cache/proton.log"
}

kur() {
    local lang= image= keep=0 accepted=0 line size sum url name edition total code yours=0
    while [ $# -gt 0 ]; do
        case $1 in
            --dil) lang=${2:?}; shift ;;
            --imaj) image=${2:?}; yours=1; shift ;;
            --imaji-sakla) keep=1 ;;
            --lisansi-kabul-ediyorum) accepted=1 ;;
            *) hata "Bilinmeyen seçenek: $1" ;;
        esac
        shift
    done
    [ "$(uname -m)" = x86_64 ] || hata "Bu sürüm x86-64 bilgisayarlar içindir."
    [ -x "$bin/pntsetup" ] && [ -x "$bin/pocketnt" ] || hata "Programlar derlenmemiş: $bin"
    [ ! -e "$root" ] || hata "Windows zaten kurulu: $root. Yeniden kurmak için önce o klasörü kaldır; içindeki programlar ve dosyalar da gider."
    [ "$(cat /proc/sys/kernel/yama/ptrace_scope 2>/dev/null || echo 0)" -lt 2 ] || hata "kernel.yama.ptrace_scope 2 ya da 3. Gerekli komut: sudo sysctl kernel.yama.ptrace_scope=1"
    for t in curl awk sha256sum; do command -v $t >/dev/null || hata "$t kurulu değil."; done

    if [ -z "$lang" ]; then
        lang=$(echo "${LANG%%.*}" | tr 'A-Z_' 'a-z-')
        grep -q "^$lang	" "$list" || lang=en-us
        if [ $gui = 1 ] && [ $yours = 0 ]; then
            lang=$(awk -F'\t' -v l="$lang" '{ printf "%s\n%s\n%s\n%.1f GB\n", ($1 == l ? "TRUE" : "FALSE"), $1, $2, $3 / 1e9 }' "$list" |
                zenity --list --radiolist --title="PadrosNT kurulumu" --text="Windows hangi dilde olsun?" --width=520 --height=520 \
                    --column="" --column=Kod --column=Dil --column=İndirme 2>/dev/null) || exit 1
        elif [ -t 0 ] && [ $yours = 0 ]; then
            read -rp "Windows dili [$lang] (liste için ?): " a
            [ "$a" != "?" ] || { cut -f1,2 "$list"; read -rp "Windows dili [$lang]: " a; }
            lang=${a:-$lang}
        fi
    fi
    line=$(awk -F'\t' -v l="$lang" '$1 == l' "$list")
    [ -n "$line" ] || hata "Bu dilde imaj yok: $lang"
    IFS=$'\t' read -r _ name size sum url <<<"$line"

    if [ $accepted = 0 ]; then
        local soru="Windows, Microsoft'undur ve bu programın parçası değildir. Doğrudan Microsoft'un sunucusundan indirilir, Microsoft'un lisans koşulları geçerlidir.

Windows 11 lisansım var ve Microsoft'un lisans koşullarını kabul ediyorum.

Bilmen gereken: Windows programları senin hesabınla çalışır ve Z: sürücüsünden bütün dosyalarına erişebilir. Güvenmediğin programı açma."
        if [ $gui = 1 ]; then zenity --question --title="PadrosNT kurulumu" --width=520 --no-markup --default-cancel --ok-label="Kabul ediyorum" --cancel-label="Vazgeç" --text="$soru" 2>/dev/null || exit 1
        elif [ -t 0 ]; then
            printf '%s\n\n' "$soru"; read -rp "Kabul ediyor musun? (evet/hayır): " a
            [ "$a" = evet ] || hata "Hiçbir şey kurulmadı."
        else hata "Lisans onayı gerekiyor: --lisansi-kabul-ediyorum"; fi
    fi

    mkdir -p "$cache" "$(dirname "$root")"
    exec 9>"$cache/kurulum.kilit"; flock -n 9 || hata "Başka bir kurulum sürüyor."
    if [ $yours = 0 ]; then
        image=$cache/windows-$lang.esd
        local need=$(((size - $(boyut "$image")) / 1048576)) place
        place=$(dirname "$root")
        [ "$(stat -c %d "$cache")" != "$(stat -c %d "$place")" ] || need=$((need + 7000))
        [ "$(bos "$cache")" -ge $need ] || hata "Yeterli yer yok: $cache için yaklaşık $((need / 1000 + 1)) GB gerekiyor."
        [ "$(bos "$place")" -ge 7000 ] || hata "Yeterli yer yok: $place için yaklaşık 7 GB gerekiyor."
        indir "$url" "$size" "$image"
        # Bağlantı şifresiz; güvence, Microsoft'un kataloğundan alınan bu özettir.
        [ "$(dogrula "$image")" = "$sum" ] || { rm -f "$image"; hata "İnen dosya bozuk, silindi. Yeniden dene."; }
    else
        [ -f "$image" ] || hata "Dosya yok: $image"
        cut -f4 "$list" | grep -qx "$(dogrula "$image")" || hata "Bu dosya desteklenen Windows imajlarından biri değil: $image"
        keep=1
    fi

    part=$root.yarim; rm -rf "$part"
    edition=$("$bin/pntsetup" list "$image" | awk -F'\t' '$2 == "Professional" && $5 == "9" && $7 == "Client" { print $1; exit }')
    [ -n "$edition" ] || hata "İmajda x64 Windows 11 Pro bulunamadı."
    "$bin/pntsetup" install "$image" "$edition" "$part" >"$cache/kurulum.log" 2>&1 & is=$!
    for _ in $(seq 100); do total=$(awk '/^total /{print $2; exit}' "$cache/kurulum.log"); [ -z "$total" ] && kill -0 $is 2>/dev/null || break; sleep 0.1; done
    yazilan() { awk '/^done /{n=$2} END{print n+0}' "$cache/kurulum.log"; }
    izle $is yazilan | ilerleme "${total:-1}" "Windows kuruluyor" || { kill $is 2>/dev/null || true; wait $is 2>/dev/null || true; is=; rm -rf "$part"; hata "Kurulum durduruldu. İndirilen dosya duruyor."; }
    code=0; wait $is || code=$?; is=
    [ $code = 0 ] && [ -f "$part/Windows/System32/ntdll.dll" ] || { rm -rf "$part"; hata "Windows kurulamadı: $(tail -1 "$cache/kurulum.log")"; }
    yardimcilar "$part"
    mv "$part" "$root"; part=
    [ $keep = 1 ] || rm -f "$image"
    menu
    echo "Windows kuruldu: $root"
}

# Yayımlanan son sürüm bu kurulumdan yeniyse adını yazar. 0: baktı, 1: bakamadı.
yeni_surum() {
    local url son su
    url=$(curl -fsSL --max-time 15 -o /dev/null -w '%{url_effective}' https://github.com/Padrosum/padrosnt/releases/latest) || return 1
    son=${url##*/tag/v}
    [[ "$son" =~ ^[0-9]+(\.[0-9]+)+$ ]] || return 1
    su=$(cat "$here/../SURUM")
    [ "$son" = "$su" ] || [ "$(printf '%s\n' "$son" "$su" | sort -V | tail -1)" != "$son" ] || echo "$son"
}
guncelle() {
    local son kurulu=$HOME/.local/lib/padrosnt
    [ -f "$here/../SURUM" ] && [ -f "$here/../kur.sh" ] && [ "$(readlink -f "$here/..")" = "$(readlink -f "$kurulu")" ] ||
        hata "Bu kopya kur.sh ile kurulmamış, kendini güncelleyemez."
    son=$(yeni_surum) || hata "Yeni sürüme bakılamadı. İnternet bağlantını denetle."
    [ -n "$son" ] || { echo "PadrosNT güncel: $(cat "$here/../SURUM")"; return 0; }
    echo "PadrosNT $son kuruluyor..."
    bash "$here/../kur.sh"
}

menu() {
    local share=${XDG_DATA_HOME:-$HOME/.local/share} f
    local apps=$share/applications icons=$share/icons/hicolor/scalable/apps
    mkdir -p "$apps" "$icons"
    for f in $id $id.Masaustu; do cp "$here/padrosnt.svg" "$icons/$f.svg"; done
    cat >"$apps/$id.desktop" <<D
[Desktop Entry]
Type=Application
Name=PadrosNT
Comment=Windows programlarını Linux'ta çalıştırır
Exec="$here/padrosnt.sh" %f
Icon=$id
Categories=System;
Keywords=windows;exe;
MimeType=application/x-ms-dos-executable;application/vnd.microsoft.portable-executable;
Terminal=false
D
    cat >"$apps/$id.Masaustu.desktop" <<D
[Desktop Entry]
Type=Application
Name=PadrosNT Masaüstü
Comment=Başlat menüsü ve görev çubuğuyla Windows masaüstü
Exec="$here/padrosnt.sh" --masaustu
Icon=$id.Masaustu
Categories=System;
Keywords=windows;
Terminal=false
D
    for f in pocketnt-linux pocketnt-masaustu; do  # eski adla eklenenler
        ! grep -qs '^Exec=.*/pocketnt\.sh"' "$apps/$f.desktop" || rm -f "$apps/$f.desktop"
    done
}

# Güncelleme sırasında açık kalan Windows'un dosyası silinmiş görünür; o da çalışıyor sayılır.
calisiyor() { [ -f "$state" ] && read -r session pid <"$state" && [[ "$(readlink "/proc/$pid/exe" 2>/dev/null)" =~ /pocketnt(\ \(deleted\))?$ ]]; }
durdur() {
    calisiyor || { echo "Windows çalışmıyor."; rm -f "$state"; return; }
    kill -TERM -- "-$pid" 2>/dev/null || true
    for _ in $(seq 20); do kill -0 -- "-$pid" 2>/dev/null || break; sleep 0.1; done
    kill -KILL -- "-$pid" 2>/dev/null || true
    rm -f "$state"
}

calistir() {
    [ -n "${WAYLAND_DISPLAY:-}" ] || hata "Pencereler için Wayland oturumu gerekiyor."
    if [ -f "$1" ]; then set -- "Z:$(readlink -f "$1" | tr / '\\')" "${@:2}"; fi
    exec 8>"$state.kilit"; flock 8  # aynı anda açılan iki program iki ayrı Windows başlatmasın
    if calisiyor; then  # aynı Windows'ta yeni program
        flock -u 8
        if [ $masaustu = 1 ]; then
            [ "$(cat "$state.tur" 2>/dev/null)" != masaustu ] || hata "Windows masaüstü zaten açık."
            hata "Windows şu an tek tek pencerelerle çalışıyor. Masaüstü için önce Windows'u kapat."
        fi
        python3 -I - "$session" "$@" <<'P' || hata "Çalışan Windows yanıt vermiyor. Kapatmak için: $0 --durdur"
import socket, sys
import time
for left in range(50, -1, -1):  # Windows daha yeni açılıyorsa bekle
    s = socket.socket(socket.AF_UNIX)
    s.settimeout(5)
    try:
        s.connect("\0" + sys.argv[1])
        break
    except OSError:
        if not left: raise
        time.sleep(0.2)
s.sendall(("r\t" + "\t".join(sys.argv[2:]) + "\n").encode())
P
        return
    fi
    ulimit -n 65536 2>/dev/null || ulimit -n "$(ulimit -Hn)" 2>/dev/null || true
    session=pocketnt-$UID-$$
    local gw=0 gh=0 olcek=100 tam=0
    [ ! -f "$goruntu" ] || read -r gw gh olcek tam <"$goruntu" || true
    [[ "$olcek" =~ ^[1-5][0-9][0-9]$ ]] || olcek=100
    export POCKETNT_DPI=$((96 * olcek / 100))
    mkdir -p "$cache"
    yardimcilar "$root"; grafik_hazirla; profil "$root"
    local v=(); [ "${POCKETNT_VERBOSE:-0}" = 0 ] || v=(-v)
    setsid "$bin/pocketnt" "${v[@]}" --log "$cache/pocketnt.log" --root "$root" --session "$session" </dev/null >>"$cache/cikti.log" 2>&1 8>&- &
    pid=$!
    echo "$session $pid" >"$state"
    for _ in $(seq 40); do ! calisiyor || break; sleep 0.05; done
    flock -u 8
    local mine="$session $pid"  # bu arada başka bir Windows açıldıysa ona dokunma
    trap "[ \"\$(cat '$state' 2>/dev/null)\" != '$mine' ] || durdur >/dev/null" EXIT
    local mode=--seamless app=$id code=0
    [ $masaustu = 0 ] || { mode=--desktop; app=$id.Masaustu; }
    [ $masaustu = 1 ] && echo masaustu >"$state.tur" || rm -f "$state.tur"
    "$bin/pntwayland" --session "$session" $mode --app-id $app --display "$goruntu" --width "${POCKETNT_WIDTH:-1280}" --height "${POCKETNT_HEIGHT:-800}" --run "$@" 2>>"$cache/cikti.log" || code=$?
    if [ $code = 75 ]; then  # Başlat menüsünden "Yeniden başlat"
        durdur >/dev/null; trap - EXIT
        calistir "$@"
        return
    fi
    [ $code = 0 ] || hata "Windows başlatılamadı. Günlükler: $cache"
}

sec() {
    local p
    if [ $gui = 1 ]; then
        p=$(zenity --list --title=PadrosNT --text="Hangi program açılsın?" --width=420 --height=380 --hide-column=1 --print-column=1 --column=p --column=Program \
            notepad.exe "Not Defteri" cmd.exe "Komut İstemi" regedit.exe "Kayıt Defteri" taskmgr.exe "Görev Yöneticisi" control.exe "Denetim Masası" DOSYA "Bir .exe dosyası seç..." 2>/dev/null) || exit 0
        [ "$p" != DOSYA ] || p=$(zenity --file-selection --title="Windows programı seç" --file-filter="Windows programları | *.exe *.EXE" 2>/dev/null) || exit 0
    else p=notepad.exe; fi
    [ -n "$p" ] || exit 0
    calistir "$p"
}

is= part= masaustu=0
temizle() { trap - INT TERM; [ -z "$is" ] || kill "$is" 2>/dev/null || true; [ -z "$part" ] || rm -rf "$part"; echo >&2; exit 130; }
trap temizle INT TERM

case ${1:-} in
    -h | --help | --yardim) sed -n '2,14s/^# \{0,1\}//p' "$0"; exit ;;
    --kur) shift; kur "$@"; exit ;;
    --menu) menu; exit ;;
    --guncelle) guncelle; exit ;;
    --yeni-surum) yeni_surum; exit ;;  # başlatıcı sorar
    --durdur) durdur; exit ;;
    --profil) exec python3 -I "$here/baslatici.py" --profil ;;
    --proton) shift; proton_ac "$@"; exit ;;
    --proton-kur) shift; proton_kur "$@"; exit ;;
    --grafik) shift; grafik "$@"; exit ;;
    --goruntu) exec python3 -I "$here/baslatici.py" --goruntu ;;
    --masaustu)
        [ -d "$root" ] || kur
        [ -f "$bin/windows/System32/pntshell.exe" ] || hata "Masaüstü kabuğu derlenmemiş: $bin/windows/System32/pntshell.exe"
        masaustu=1; export POCKETNT_DESKTOP=1 POCKETNT_MENU=$here/baslatici.py
        # İlk açılışta kullanıcı adı ve resmi sorulur; pencere açılamazsa Windows yine açılır.
        [ -f "$ayar/ad.txt" ] || python3 -I "$here/baslatici.py" --ilk-profil 2>/dev/null || true
        calistir 'C:\Windows\System32\pntshell.exe'; exit ;;
    --*) hata "Bilinmeyen seçenek: $1" ;;
esac
# Başlatıcı pencere GTK 4 ve libadwaita ister; yoksa zenity ya da terminal kullanılır.
if [ $# = 0 ] && [ -z "${POCKETNT_GUI:-}" ] && [ -n "${WAYLAND_DISPLAY:-}" ] &&
    python3 -Ic 'import gi; gi.require_version("Adw", "1"); from gi.repository import Adw' 2>/dev/null; then
    exec python3 -I "$here/baslatici.py"
fi
[ -d "$root" ] || kur
if [ $# = 0 ]; then sec; else calistir "$@"; fi
