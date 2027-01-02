<img src="linux/padrosnt.svg" width="96" height="96" alt="PadrosNT simgesi: koyu zeminde turuncu P harfi">

# PadrosNT

**Linux'ta tam bir Windows masaüstü: Başlat menüsü, görev çubuğu, program kurma. Sanal makine yok.**

PadrosNT, Windows programlarını x86-64 Linux'ta (Wayland) sıradan süreçler olarak çalıştırır. Microsoft'un kendi DLL'lerini yükler,
onların sistem çağrılarına kullanıcı alanında çalışan bir NT çekirdeği yanıt verir. Android için yazılan
[PocketNT](https://github.com/everettjf/PocketNT) 0.3.3'ün değiştirilmiş bir sürümüdür; PocketNT'nin yazarlarıyla bağı yoktur.

![PadrosNT masaüstü ve Başlat menüsü](docs/images/padrosnt-masaustu.png)

## Kurulum

```bash
curl -fsSL https://raw.githubusercontent.com/Padrosum/padrosnt/main/kur.sh | bash
```

Root gerekmez. Program `~/.local/lib/padrosnt` içine kurulur, `padrosnt` komutu ve uygulama menüsündeki **PadrosNT** ile **PadrosNT Masaüstü** eklenir.

İlk açılışta dili ve lisans onayını sorar, Windows 11 Pro x64'ü (6-7 GB) doğrudan Microsoft'tan indirir, SHA-256 özetini denetler ve
kurar. Yarım kalan indirme kaldığı yerden sürer. Windows 11 lisansı senin sorumluluğundadır; bu depoda Windows'a ait dosya yoktur.

| Gereken | |
| --- | --- |
| İşlemci | x86-64 |
| Ekran | Wayland oturumu (Hyprland ve KWin'de denendi) |
| Disk | Windows için yaklaşık 5 GB, kurulum sırasında 14 GB'a kadar |
| Ekran kartı | İsteğe bağlı: Vulkan 1.1 ya da üstü (AMD Radeon ve RADV ile denendi) |
| Başlatıcı pencere | GTK 4, libadwaita, PyGObject; yoksa zenity ya da terminal kullanılır |
| Proton | İsteğe bağlı: 3 GB disk, Vulkan 1.3, Xwayland; 32 bit oyunlar için 32 bit Vulkan sürücüsü (Arch ve AMD: `lib32-vulkan-radeon`) |

Aynı komut güncelleme de yapar. Kaldırmak için depodaki `./kur.sh --kaldir`; Windows ve içindeki dosyalar silinmez.

## Kullanım

```bash
padrosnt                      # başlatıcı pencere
padrosnt --masaustu           # Windows masaüstü
padrosnt ~/Downloads/kur.exe  # tek bir program, kendi penceresinde
padrosnt --proton-kur         # GE-Proton ve oyun kitaplıklarını indir
padrosnt --grafik ac          # PadrosNT içinde 64 bit Direct3D oyunlarını hızlandır
padrosnt --grafik durum       # ayarı göster
padrosnt --grafik kapat       # özgün Windows kitaplıklarına dön
padrosnt --proton oyun.exe    # programı Proton ile aç
padrosnt --profil             # kullanıcı adı ve resim
padrosnt --guncelle           # yeni sürüm varsa kur
padrosnt --goruntu            # görüntü ayarları
padrosnt --durdur             # Windows'u kapat
```

- **Program kurmak:** kurulum dosyasına Dosya Gezgini'nde çift tıkla. Linux'taki dosyaların `Z:` sürücüsündedir.
- **Proton:** oyunlar için. Dosya Gezgini'nde `.exe` dosyasına sağ tıkla ve "Proton ile çalıştır"ı seç ya da başlatıcıdaki ".exe aç"
  penceresinde "Proton ile aç"ı işaretle. İlk seferde [GE-Proton](https://github.com/GloriousEggroll/proton-ge-custom) ve
  [umu-launcher](https://github.com/Open-Wine-Components/umu-launcher) indirilir (yaklaşık 850 MB), özetleri denetlenir; Steam gerekmez.
  Proton'un kendi `C:` sürücüsü vardır (`~/.local/share/padrosnt/proton`): orada açılan program PadrosNT'nin Windows'unda değil, kendi
  Linux penceresinde çalışır. Kaldırmak için o klasörü sil; içine kurulan oyunlar da gider.
- **Kullanıcı adı ve resim:** ilk açılışta sorulur, sonra Başlat menüsündeki adına tıklayınca değişir. Hazır resimlerden birini ya da
  kendi fotoğrafını seçebilirsin. Windows'taki hesap klasörü `C:\Users\user` olarak kalır.
- **Görüntü ayarları:** masaüstüne sağ tıkla ve "Görüntü ayarları"nı seç. Çözünürlük, ölçek ve tam ekran Windows açıkken değişir.
  Tam ekrana klavyeden Ctrl+Alt+Enter ile girilir ve çıkılır.
- **Ekran kartı:** Direct3D 10 ve 11 ile OpenGL, Linux'taki Vulkan sürücüsü üzerinden ekran kartında çizilir. Vulkan yoksa ya da
  `POCKETNT_GPU=0` ile açılırsa işlemci çizer. 64 bit Vulkan programları için ayrı bir sürücü vardır: Linux'un kendi sürücüsünü
  (AMD'de RADV) programın sürecinde doğrudan çağırır. Yalnız AMD Radeon ile denendi.
- **64 bit oyunlar:** Windows oturumunu kapatıp başlatıcıdaki **Oyun hızlandırması** anahtarını aç. Bu ayarla DXVK (Direct3D 9/10/11) ve
  VKD3D-Proton (Direct3D 12) seçilebilir. Ardından oyunu normal şekilde aç, örneğin `padrosnt oyun.exe`.
  Ayar sonraki oturumlarda da geçerlidir. GE-Proton kitaplıkları yerel kurulumdan ayrı adlarla kopyalanır.
  Özgün Windows dosyaları korunur. Oyun kendi DLL dosyasını yüklerse bu ayarı kullanmayabilir.
  Vulkan destekli bir kart gerekir. Uyumsuzluk yaşarsan Windows oturumunu kapatıp `padrosnt --grafik kapat` çalıştır.
- **Padros görünümü:** Başlat menüsü ve görev çubuğu [padros-font](https://github.com/Padrosum/padros-font) ile ve PadrosNT'nin
  renkleriyle gelir. Yazı tipi bütün Windows programlarında da seçilebilir. Seçtiğin bir duvar kâğıdı varsa o kalır; PadrosNT'ninki
  `C:\Windows\Web\Wallpaper\PadrosNT\padros.jpg` dosyasıdır.
- **Güncelleme:** başlatıcı açılırken günde en çok bir kez GitHub'a yeni sürüm olup olmadığını sorar, varsa üstte "Güncelle" düğmesi çıkar.
  Yalnız sürüm sorulur, bilgisayarın hakkında bilgi eklenmez. Kendiliğinden bakmasın dersen: `touch ~/.config/padrosnt/guncelleme-yok`
- Masaüstü ile tek tek pencereler aynı anda çalışmaz; birinden ötekine geçmeden önce Windows'u kapat.

> **Güvenlik:** Windows programları senin hesabınla çalışır ve `Z:` üzerinden bütün dosyalarına erişebilir. Bu bir yalıtım değildir,
> güvenmediğin programı açma.

## Ne çalışıyor

| Program | Durum |
| --- | --- |
| Firefox | Kendi kurulum programıyla kuruluyor, siteleri açıyor |
| 7-Zip | `.exe` ile kuruldu ve açıldı; `.msi` sihirbazı açılıyor |
| Notepad++ (32 bit kurulum) | Kuruldu ve açıldı |
| WinMerge | Kurulum sihirbazı açılıyor |
| Dosya Gezgini, Not Defteri, Komut İstemi, PowerShell, Görev Yöneticisi, Kayıt Defteri, Denetim Masası | Açılıyor |

Ses denendi.

**Eksikler:** Firefox sayfaları hâlâ işlemciyle çizer. Grafik ayarı kapalıyken Direct3D 9 ve 12 işlemcide çizilir. 32 bit Vulkan programları çalışmaz; bunlar için Proton'u kullan (Proton'da yalnız Direct3D 11 denendi). Microsoft Store uygulamaları ve 32 bit
Not Defteri açılmıyor. Oyunlar denenmedi.

## Derleme

Gereken paketler ve ayrıntılar [README_LINUX.md](README_LINUX.md) içinde. Kısaca:

```bash
./linux/build_linux.sh                                       # çekirdek, kurucu, Wayland penceresi, ses, ekran kartı
PNT_TARGET=x86_64-windows-gnu ./scripts/build_shell.sh       # masaüstü kabuğu (zig 0.17)
PNT_X64=1 ./scripts/build_driver.sh                          # Windows sürücüleri: Direct3D, OpenGL, ses, arayüz (zig 0.17)
w=build/linux-x64/windows; mkdir -p $w/System32 $w/SysWOW64
cp build/guest/pntshell.exe $w/System32/
for d in d3d gl audio ui sxs; do cp build/guest/pnt$d.dll $w/System32/; cp build/guest/pnt${d}32.dll $w/SysWOW64/pnt$d.dll; done
cp build/guest/pntvk.dll driver/radeon/pntvk.json $w/System32/  # Vulkan sürücüsü, yalnız 64 bit
./scripts/paketle.sh 0.5.0                                   # kurulum paketi
./scripts/test_linux.sh                                      # paketi sanal ekranda, Windows'un geçici kopyasında sınar
./kur.sh --paket build/paket/padrosnt-linux-x64.tar.gz       # paketi kur
```

| Klasör | İçinde ne var |
| --- | --- |
| `kernel/` | Kullanıcı alanında çalışan NT çekirdeği |
| `shell/` | Başlat, görev çubuğu ve masaüstü (`pntshell.exe`) |
| `linux/` | `padrosnt.sh`, başlatıcı, Wayland penceresi, ses, yazı tipi |
| `app/`, `macos/` | PocketNT'nin Android ve Mac uygulamaları; PadrosNT kullanmaz |

## Kaynaklar ve lisans

PadrosNT'deki sorunları [bu depoda](https://github.com/Padrosum/padrosnt/issues) bildir, PocketNT'ye değil.

- [PocketNT](https://github.com/everettjf/PocketNT) 0.3.3, everettjf ve katkıcıları. Kendi tanıtımı: [README_POCKETNT.md](README_POCKETNT.md)
- Linux x86-64 ve Wayland desteği: [andyching168](https://github.com/andyching168/PocketNT)
- PadrosNT'deki değişikliklerin dökümü: [README_LINUX.md](README_LINUX.md#kaynak-ve-değişiklikler)

GNU General Public License v3.0 ([LICENSE](LICENSE)); ad ve simge için ek koşullar: [ADDITIONAL-TERMS.md](ADDITIONAL-TERMS.md).
Kaynak kodda ve Windows'un bazı aygıt adlarında PocketNT adı durur.
