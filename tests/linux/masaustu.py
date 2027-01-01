#!/usr/bin/env python3
"""Sanal ekranın içinde çalışır (scripts/test_linux.sh açar): PadrosNT'yi başlatır, kullanır, sonucu ölçer.
  masaustu.py boyut | programlar | pencere | vulkan | grafik"""
import os
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

OUT = Path(os.environ["DENEME"])
SCRIPT = os.environ["PADROSNT"]
STATE = Path(os.environ["XDG_RUNTIME_DIR"]) / f"pocketnt-{os.getuid()}.oturum"
W, H = 1600, 1000
SHAPES = {32512: "ok", 32513: "yazı", 32642: "\\", 32643: "/", 32644: "↔", 32645: "↕"}
failed = False


def check(name, got, want):
    global failed
    failed |= got != want
    print(f"GEÇTİ {name}" if got == want else f"KALDI {name}: beklenen {want!r}, gelen {got!r}", flush=True)


def wait(what, seconds=20):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if value := what():
            return value
        time.sleep(0.1)
    return None


class Screen:
    """Masaüstünün görüntü protokolüne ikinci bir izleyici olarak bağlanır (kernel/src/win32k/host.cpp)."""
    def __init__(self):
        self.shape = 32512
        self.windows = {}  # hwnd: (genişlik, yükseklik, program, başlık)
        self.shell = False
        self.s = socket.socket(socket.AF_UNIX)
        self.s.connect("\0" + STATE.read_text().split()[0])
        self.send(f"z {W} {H} 96")
        threading.Thread(target=self.read, daemon=True).start()

    def send(self, line):
        self.s.sendall((line + "\n").encode())

    def read(self):
        rest = b""
        try:
            while data := self.s.recv(1 << 16):
                *lines, rest = (rest + data).split(b"\n")
                for line in lines:
                    self.line(line.decode("utf-8", "replace"))
        except OSError:
            pass

    def line(self, line):
        if line.startswith("q "):
            self.shape = int(line[2:])
        elif line.startswith("h 1"):
            self.shell = True
        elif line.startswith("- "):
            self.windows.pop(int(line[2:]), None)
        elif line.startswith("l "):
            head, program, title = line.split("\t", 2)
            n = head.split()
            self.windows[int(n[1])] = (int(n[3]), int(n[4]), program.rsplit("\\", 1)[-1].lower(), title)

    def close(self):
        self.s.close()


def connect():
    def attempt():
        try:
            return Screen()
        except (OSError, IndexError):
            return None
    return wait(attempt, 30)


def size(program):
    """Yeni bağlantıya bütün pencereler o anki boyutlarıyla bildirilir."""
    s = Screen()
    w = wait(lambda: next((v for v in list(s.windows.values()) if v[2] == program), None), 5)
    s.close()
    return w[:2] if w else None


class Mouse:
    def __init__(self):
        self.p = subprocess.Popen([OUT / "fare"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    def do(self, *lines):
        for line in lines:
            self.p.stdin.write(line + "\n")
            self.p.stdin.flush()
            if self.p.stdout.readline() != "ok\n":
                sys.exit("KALDI fare: KWin sahte fareyi kabul etmedi")
            time.sleep(0.04)

    def drag(self, x, y, dx, dy):
        self.do(f"m {x} {y}", "b 1", *(f"m {x + dx * i // 4} {y + dy * i // 4}" for i in range(1, 5)), "b 0")
        time.sleep(0.5)


def desktop():
    subprocess.Popen([SCRIPT, "--masaustu"], stdin=subprocess.DEVNULL, stdout=(OUT / "cikti").open("w"), stderr=subprocess.STDOUT)
    s = connect()
    check("masaüstü açılır", bool(s and wait(lambda: s.shell, 40)), True)
    if failed:
        sys.exit(1)
    return s


def boyut():
    s, m = desktop(), Mouse()
    s.send("r\tC:\\Windows\\System32\\notepad.exe")
    check("Not Defteri açılır", bool(wait(lambda: any(v[2] == "notepad.exe" for v in list(s.windows.values())))), True)
    time.sleep(1.5)
    w, h = size("notepad.exe")

    def shape(x, y):
        m.do(f"m {x} {y}")
        time.sleep(0.08)
        return SHAPES.get(s.shape, s.shape)

    # Windows pencereyi sol üste yakın bir yere koyar: yeri, imlecin kenarda değiştiği noktadan bulunur.
    l = next((x for x in range(0, 300, 2) if shape(x, 200) == "↔"), None)
    t = next((y for y in range(0, 200, 2) if shape((l or 0) + 300, y) == "↕"), None)
    check("kenarlar imleçle bulunur", l is not None and t is not None, True)
    if failed:
        return
    m.drag(l + 300, t + 14, 400 - l, 250 - t)  # başlığından ortaya taşınır
    l = next((x for x in range(380, 420) if shape(x, 400) == "↔"), 0)
    t = next((y for y in range(230, 270) if shape(700, y) == "↕"), 0)
    check("başlığından taşınır", abs(l - 400) <= 2 and abs(t - 250) <= 2, True)
    r, b = l + w, t + h
    cx, cy = l + w // 2, t + h // 2
    check("yazı alanında imleç", shape(cx, cy), "yazı")
    check("başlıkta imleç", shape(cx, t + 16), "ok")
    for name, x, y, want in (("sağ", r - 4, cy, "↔"), ("sol", l + 4, cy, "↔"), ("üst", cx, t + 3, "↕"), ("alt", cx, b - 4, "↕"), ("sol üst", l + 4, t + 4, "\\"),
                             ("sağ üst", r - 4, t + 4, "/"), ("sol alt", l + 4, b - 4, "/"), ("sağ alt", r - 4, b - 4, "\\"), ("sağ alt, kenar boyunca", r - 4, b - 13, "\\")):
        check(f"{name} kenarda imleç", shape(x, y), want)
    check("pencere dışında imleç", shape(r + 40, cy), "ok")
    for name, x, y, dx, dy, grow in (("sağ", r - 4, cy, 80, 0, (80, 0)), ("alt", cx, b - 4, 0, 60, (0, 60)), ("sol", l + 4, cy, -80, 0, (80, 0)), ("üst", cx, t + 3, 0, -60, (0, 60)),
                                     ("sağ alt köşe", r + 76, b + 56, -100, -50, (-100, -50))):
        w, h = w + grow[0], h + grow[1]
        m.drag(x, y, dx, dy)
        check(f"{name} çekilince boyut", size("notepad.exe"), (w, h))


def programlar():
    s = desktop()
    sys32 = "C:\\Windows\\System32\\"
    for name, path in (("Not Defteri", sys32 + "notepad.exe"), ("Dosya Gezgini", "C:\\Windows\\explorer.exe"), ("Komut İstemi", sys32 + "cmd.exe"),
                       ("PowerShell", sys32 + "WindowsPowerShell\\v1.0\\powershell.exe"), ("Görev Yöneticisi", sys32 + "Taskmgr.exe"),
                       ("Kayıt Defteri", "C:\\Windows\\regedit.exe"), ("Denetim Masası", sys32 + "control.exe"), ("Karakter Eşlem", sys32 + "charmap.exe")):
        before = set(s.windows)
        # Konsol programları kabuk üzerinden açılır (başlatıcı da öyle yapar), yoksa pencereleri olmaz.
        s.send("r\t" + (sys32 + "rundll32.exe\tshell32.dll,ShellExec_RunDLL\t" if name in ("Komut İstemi", "PowerShell") else "") + path)
        new = wait(lambda: set(s.windows) - before, 25)
        check(f"{name} açılır", bool(new), True)
        time.sleep(1)
        check(f"{name} açık kalır", bool(new and new & set(s.windows)), True)


def pencere():
    """Masaüstü olmadan: program kendi Linux penceresinde."""
    m = Mouse()
    subprocess.Popen([SCRIPT, "notepad.exe"], stdin=subprocess.DEVNULL, stdout=(OUT / "cikti").open("w"), stderr=subprocess.STDOUT)
    s = connect()
    check("Not Defteri açılır", bool(s and wait(lambda: any(v[2] == "notepad.exe" for v in list(s.windows.values())), 40)), True)
    if failed:
        return
    time.sleep(3)
    w, h = size("notepad.exe")
    m.drag((W + w) // 2 - 2, H // 2, 100, 0)  # KWin tek pencereyi ortalar
    time.sleep(1)
    now = size("notepad.exe")
    check("kenarından genişler", now[0] > w + 40 and now[1] == h, True)


def grafik():
    s = desktop()
    folder = Path(os.environ["POCKETNT_ROOTFS"]) / "t"
    for api, pixels in (("9", "ff8000 0000ff 00ff00"), ("12", "ff0080ff ffff0000 ff00ff00")):
        out = folder / f"d{api}.txt"
        out.unlink(missing_ok=True)
        cmd = folder / f"d{api}.cmd"
        cmd.write_bytes((f"@echo off\r\nC:\\t\\direct3d.exe {api} gpu\r\necho result %errorlevel%\r\n").encode())
        s.send(f"r\tC:\\Windows\\System32\\cmd.exe\t/c\tC:\\t\\{cmd.name}>C:\\t\\{out.name}")
        wait(lambda: out.exists() and "result " in out.read_text(errors="replace"), 45)
        text = out.read_text(errors="replace") if out.exists() else ""
        print(text, flush=True)
        check(f"Direct3D {api} programı", "result 0" in text, True)
        check(f"Direct3D {api} renkleri", "read back " + pixels in text, True)
        check(f"Direct3D {api} pencere", all(p in text for p in (
            "pixel 80,60 is 0080ff", "pixel 240,60 is ff0000", "pixel 80,180 is 00ff00")), True)
        if api == "9":
            check("DXVK donanım bağdaştırıcısı", "adapter: " in text and "(0000)" not in text, True)
    log = (OUT / "onbellek/cikti.log").read_text(errors="replace")
    check("VKD3D-Proton yüklendi", "vkd3d-proton - build:" in log, True)


def vulkan():
    """Üçgeni ekran kartı çizer, vk_window.exe pencereden geri okur (tests/guest/src/vk_window.cpp)."""
    s = desktop()
    out = Path(os.environ["POCKETNT_ROOTFS"]) / "t/vk.txt"
    s.send("r\tC:\\Windows\\System32\\cmd.exe\t/c\tC:\\t\\vk_window.exe>C:\\t\\vk.txt")
    wait(lambda: out.exists() and "the end: ok" in out.read_text(), 40)
    text = out.read_text() if out.exists() else ""
    print(text, flush=True)
    check("Vulkan programı sonuna kadar çalışır", "the end: ok" in text, True)
    check("Vulkan sonuçları doğru", [l for l in text.splitlines() if "WRONG" in l], [])


try:
    {"boyut": boyut, "programlar": programlar, "pencere": pencere, "vulkan": vulkan, "grafik": grafik}[sys.argv[1]]()
finally:
    subprocess.run([SCRIPT, "--durdur"], stdout=subprocess.DEVNULL)
print("BİTTİ", int(failed), flush=True)
