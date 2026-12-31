<img src="linux/padrosnt.svg" width="96" height="96" alt="PadrosNT simgesi: koyu zeminde turuncu P harfi">

# PadrosNT

**Linux'ta tam bir Windows masaüstü: Başlat menüsü, görev çubuğu, program kurma. Sanal makine yok.**

PadrosNT, Windows programlarını x86-64 Linux'ta (Wayland) sıradan süreçler olarak çalıştırır. Microsoft'un kendi DLL'lerini yükler,
onların sistem çağrılarına kullanıcı alanında çalışan bir NT çekirdeği yanıt verir. Android için yazılan
[PocketNT](https://github.com/everettjf/PocketNT) 0.3.3'ün değiştirilmiş bir sürümüdür; PocketNT'nin yazarlarıyla bağı yoktur.

![PadrosNT masaüstü ve Başlat menüsü](docs/images/padrosnt-masaustu.png)

## Kurulum

```bash
gh api repos/Padrosum/padrosnt/contents/kur.sh -H "Accept: application/vnd.github.raw" | bash
```

Depo gizli olduğu için önce GitHub CLI ile giriş yapılmış olmalı (`gh auth login`). Root gerekmez. Program `~/.local/lib/padrosnt`
içine kurulur, `padrosnt` komutu ve uygulama menüsündeki **PadrosNT** ile **PadrosNT Masaüstü** eklenir.

İlk açılışta dili ve lisans onayını sorar, Windows 11 Pro x64'ü (6-7 GB) doğrudan Microsoft'tan indirir, SHA-256 özetini denetler ve
kurar. Yarım kalan indirme kaldığı yerden sürer. Windows 11 lisansı senin sorumluluğundadır; bu depoda Windows'a ait dosya yoktur.

> Görüntü ayarları, Padros yazı tipi ve Firefox kurulumunun düzeltmesi 0.1.2 sürümüyle geliyor; yayımlanan sürüm şu an 0.1.0.

| Gereken | |
| --- | --- |
| İşlemci | x86-64 |
| Ekran | Wayland oturumu (Hyprland ve KWin'de denendi) |
| Disk | Windows için yaklaşık 5 GB, kurulum sırasında 14 GB'a kadar |
| Başlatıcı pencere | GTK 4, libadwaita, PyGObject; yoksa zenity ya da terminal kullanılır |

Aynı komut güncelleme de yapar. Kaldırmak için depodaki `./kur.sh --kaldir`; Windows ve içindeki dosyalar silinmez.

## Kullanım

```bash
padrosnt                      # başlatıcı pencere
padrosnt --masaustu           # Windows masaüstü
padrosnt ~/Downloads/kur.exe  # tek bir program, kendi penceresinde
padrosnt --goruntu            # görüntü ayarları
padrosnt --durdur             # Windows'u kapat
```

- **Program kurmak:** kurulum dosyasına Dosya Gezgini'nde çift tıkla. Linux'taki dosyaların `Z:` sürücüsündedir.
- **Görüntü ayarları:** masaüstüne sağ tıkla ve "Görüntü ayarları"nı seç. Çözünürlük, ölçek ve tam ekran Windows açıkken değişir.
  Tam ekrana klavyeden Ctrl+Alt+Enter ile girilir ve çıkılır.
- **Padros yazı tipi:** [padros-font](https://github.com/Padrosum/padros-font) Regular ve Bold, Windows'a kendiliğinden kurulur.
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

**Eksikler:** ekran kartı desteği yok, çizimi işlemci yapar. Microsoft Store uygulamaları ve 32 bit Not Defteri açılmıyor.
Ses ve oyunlar denenmedi.

## Derleme

Gereken paketler ve ayrıntılar [README_LINUX.md](README_LINUX.md) içinde. Kısaca:

```bash
./linux/build_linux.sh                                       # çekirdek, kurucu, Wayland penceresi, ses
PNT_TARGET=x86_64-windows-gnu ./scripts/build_shell.sh       # masaüstü kabuğu (zig 0.17)
mkdir -p build/linux-x64/windows/System32
cp build/guest/pntshell.exe build/linux-x64/windows/System32/
./scripts/paketle.sh 0.1.2                                   # kurulum paketi
./kur.sh --paket build/paket/padrosnt-linux-x64.tar.gz       # paketi kur
```

`paketle.sh`, `build/linux-x64/windows` altında ses ve arayüz için `pntaudio.dll`, `pntui.dll` ve `pntsxs.dll` dosyalarını da bekler.

| Klasör | İçinde ne var |
| --- | --- |
| `kernel/` | Kullanıcı alanında çalışan NT çekirdeği |
| `shell/` | Başlat, görev çubuğu ve masaüstü (`pntshell.exe`) |
| `linux/` | `padrosnt.sh`, başlatıcı, Wayland penceresi, ses, yazı tipi |
| `app/`, `macos/` | PocketNT'nin Android ve Mac uygulamaları; PadrosNT kullanmaz |

## Kaynaklar ve lisans

- [PocketNT](https://github.com/everettjf/PocketNT) 0.3.3, everettjf ve katkıcıları. Kendi tanıtımı: [README_POCKETNT.md](README_POCKETNT.md)
- Linux x86-64 ve Wayland desteği: [andyching168](https://github.com/andyching168/PocketNT)
- PadrosNT'deki değişikliklerin dökümü: [README_LINUX.md](README_LINUX.md#kaynak-ve-değişiklikler)

GNU General Public License v3.0 ([LICENSE](LICENSE)); ad ve simge için ek koşullar: [ADDITIONAL-TERMS.md](ADDITIONAL-TERMS.md).
Kaynak kodda ve Windows'un bazı aygıt adlarında PocketNT adı durur.
