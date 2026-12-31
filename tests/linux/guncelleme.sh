#!/usr/bin/env bash
# Güncellemeyi sahte bir GitHub ile sınar: ağ, Windows ve kullanıcının kurulumu kullanılmaz.
#   tests/linux/guncelleme.sh PAKET.tar.gz
set -uo pipefail
paket=$(readlink -f "${1:?Paket gerekiyor}"); depo=$(cd "$(dirname "$0")/../.." && pwd)
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
mkdir -p "$t/bin" "$t/yayin" "$t/ev"; kaldi=0
esit() { if [ "$2" = "$3" ]; then echo "GEÇTİ $1"; else echo "KALDI $1: beklenen '$3', gelen '$2'"; kaldi=1; fi; }
# curl yerine: "latest" sorusuna $t/son içindeki sürümü, indirmelere $t/yayin içindeki dosyayı verir.
cat >"$t/bin/curl" <<C
#!/usr/bin/env bash
[ ! -e "$t/kopuk" ] || exit 6
while [ \$# -gt 0 ]; do case \$1 in -o) o=\$2; shift ;; -w | --retry | --max-time) shift ;; http*) u=\$1 ;; esac; shift; done
case \$u in
    */releases/latest) printf 'https://github.com/Padrosum/padrosnt/releases/tag/v%s' "\$(cat "$t/son")" ;;
    *) cp "$t/yayin/\${u##*/}" "\$o" ;;
esac
C
chmod +x "$t/bin/curl"
yap() { env -i HOME="$t/ev" PATH="$t/bin:/usr/bin:/bin" LANG=C.UTF-8 POCKETNT_GUI=0 "$@"; }
p=$t/ev/.local/lib/padrosnt/linux/padrosnt.sh; surum() { cat "$t/ev/.local/lib/padrosnt/SURUM"; }
yayinla() {  # SÜRÜM: aynı paket, başka numara
    rm -rf "$t/ic"; mkdir "$t/ic"; tar -xzf "$paket" -C "$t/ic"; echo "$1" >"$t/ic/SURUM"; echo "$1" >"$t/son"
    tar -C "$t/ic" -czf "$t/yayin/padrosnt-linux-x64.tar.gz" .
    (cd "$t/yayin" && sha256sum padrosnt-linux-x64.tar.gz >padrosnt-linux-x64.tar.gz.sha256)
}
yayinla 1.9.0; yap bash "$depo/kur.sh" >"$t/log" 2>&1; esit "ilk kurulum" "$(surum)" 1.9.0
esit "aynı sürüm önerilmez" "$(yap "$p" --yeni-surum)" ""
echo 1.8.9 >"$t/son"; esit "eski sürüm önerilmez" "$(yap "$p" --yeni-surum)" ""
echo '1.9.1;rm' >"$t/son"; yap "$p" --yeni-surum >/dev/null; esit "bozuk sürüm adı reddedilir" $? 1
yayinla 1.10.0; esit "yeni sürüm bulunur (1.10 > 1.9)" "$(yap "$p" --yeni-surum)" 1.10.0
echo bozuk >>"$t/yayin/padrosnt-linux-x64.tar.gz"; yap "$p" --guncelle >"$t/log" 2>&1
esit "bozuk paket kurulmaz: kod" $? 1; esit "bozuk paket kurulmaz: eski sürüm durur" "$(surum)" 1.9.0
touch "$t/kopuk"; yap "$p" --guncelle >"$t/log" 2>&1; esit "bağlantı yokken hata verir" $? 1; rm "$t/kopuk"
yayinla 1.10.0; yap "$p" --guncelle >"$t/log" 2>&1; esit "güncelleme biter" $? 0; esit "yeni sürüm kurulu" "$(surum)" 1.10.0
esit "yeniden bakınca güncel" "$(yap "$p" --guncelle)" "PadrosNT güncel: 1.10.0"
yap "$t/ic/linux/padrosnt.sh" --guncelle >/dev/null 2>&1; esit "kurulu olmayan kopya kendini güncellemez" $? 1
exit $kaldi
