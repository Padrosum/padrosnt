#!/usr/bin/env bash
# build/linux-x64 içindeki derlenmiş sürümü kur.sh'ın kurduğu pakete koyar.
#   ./scripts/paketle.sh SÜRÜM  ->  build/paket/padrosnt-linux-x64.tar.gz ve .sha256
set -euo pipefail
cd "$(dirname "$0")/.."
surum=${1:?Sürüm gerekiyor, ör. 0.1.0}
b=build/linux-x64
mkdir -p build/paket; t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
mkdir -p "$t/$b" "$t/linux"
cp -r $b/{pocketnt,pntsetup,pntwayland,pntsound,pntgpu,windows} "$t/$b/"
[ -f "$t/$b/windows/System32/pntshell.exe" ] || { echo "pntshell.exe yok, önce scripts/build_shell.sh" >&2; exit 1; }
cp linux/{padrosnt.sh,padrosnt.svg,baslatici.py,pnttray.py,windows-images-x64.txt} "$t/linux/"
cp -r linux/{fonts,avatars} "$t/linux/"
mkdir "$t/linux/wallpaper"; cp linux/wallpaper/padros.jpg "$t/linux/wallpaper/"
cp kur.sh LICENSE ADDITIONAL-TERMS.md README.md README_LINUX.md "$t/"
echo "$surum" >"$t/SURUM"
cd build/paket
tar -C "$t" --owner=0 --group=0 -czf padrosnt-linux-x64.tar.gz .
sha256sum padrosnt-linux-x64.tar.gz | tee padrosnt-linux-x64.tar.gz.sha256
