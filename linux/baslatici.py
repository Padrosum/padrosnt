#!/usr/bin/env python3
"""Windows programları için başlatıcı pencere. Kurma, çalıştırma ve durdurma işini padrosnt.sh yapar."""
import json
import mmap
import os
import pwd
import re
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
SCRIPT = HERE / "padrosnt.sh"
IMAGES = HERE / "windows-images-x64.txt"
HOME = Path.home()
SHARE = Path(os.environ.get("XDG_DATA_HOME") or HOME / ".local/share")
# Ad değişmeden önce kurulan Windows eski klasöründe kalır.
ROOT = Path(os.environ.get("POCKETNT_ROOTFS") or next((p for p in (SHARE / "padrosnt/rootfs", SHARE / "pocketnt/rootfs") if p.is_dir()), SHARE / "padrosnt/rootfs"))
CACHE = Path(os.environ.get("POCKETNT_CACHE") or Path(os.environ.get("XDG_CACHE_HOME") or HOME / ".cache") / "padrosnt")
CONFIG = Path(os.environ.get("XDG_CONFIG_HOME") or HOME / ".config") / "padrosnt/baslatici.json"
NAME = CONFIG.with_name("ad.txt")  # kullanıcının adı ve resmi; padrosnt.sh ikisini de Windows'un içine kopyalar
PICTURE = CONFIG.with_name("profil.png")
VERSION = HERE.parent / "SURUM"  # yalnız kur.sh ile kurulan kopyada vardır
NO_UPDATES = CONFIG.with_name("guncelleme-yok")  # bu dosya varsa kendiliğinden bakılmaz
PROTON = SHARE / "padrosnt/proton"
PREFIX = PROTON / "pfx/drive_c"
GRAPHICS = CONFIG.with_name("d3d-vulkan")
DISPLAY = CONFIG.with_name("goruntu")  # genişlik yükseklik (0 0: pencereninki), yüzde ölçek, tam ekran; pntwayland izler
STATE = Path(os.environ.get("XDG_RUNTIME_DIR") or "/tmp") / f"pocketnt-{os.getuid()}.oturum"

TOOLS = [
    ("Not Defteri", r"C:\Windows\System32\notepad.exe"),
    ("Komut İstemi", r"C:\Windows\System32\cmd.exe"),
    ("PowerShell", r"C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe"),
    ("Görev Yöneticisi", r"C:\Windows\System32\Taskmgr.exe"),
    ("Kayıt Defteri", r"C:\Windows\regedit.exe"),
    ("Denetim Masası", r"C:\Windows\System32\control.exe"),
    ("Karakter Eşlem", r"C:\Windows\System32\charmap.exe"),
]


# --- Windows dosyaları ---------------------------------------------------------------------------

def host_path(win, root=ROOT):
    """C:\\... ya da Z:\\... yolunun Linux'taki yeri; büyük/küçük harf ayrımı yapmaz. Yoksa None. Linux yolu (Proton programı) olduğu gibidir."""
    if win.startswith("/"):
        return Path(win) if os.path.exists(win) else None
    drive, rest = win[:2].upper(), win[2:].replace("\\", "/").strip("/")
    if drive not in ("C:", "Z:"):
        return None
    at = root if drive == "C:" else Path("/")
    for part in filter(None, rest.split("/")):
        if part == "..":
            return None
        if not (at / part).exists():
            try:
                part = next(n for n in os.listdir(at) if n.lower() == part.lower())
            except (StopIteration, OSError):
                return None
        at /= part
    return at


def win_path(path):
    path = Path(path).resolve()
    root = ROOT.resolve()
    if path.is_relative_to(root):
        return "C:\\" + str(path.relative_to(root)).replace("/", "\\")
    return "Z:" + str(path).replace("/", "\\")


def read_lnk(data):
    """Bir .lnk kısayolunun (hedef, parametreler) bilgisi. Hedef yoksa ""."""
    if len(data) < 76 or data[:4] != b"L\0\0\0":
        return "", ""
    flags = struct.unpack_from("<I", data, 20)[0]
    at, target, args = 76, "", ""
    if flags & 1:
        at += 2 + struct.unpack_from("<H", data, at)[0]
    if flags & 2:
        size, head, kind, _, base = struct.unpack_from("<5I", data, at)
        if kind & 1:
            if head >= 0x24:
                start = at + struct.unpack_from("<I", data, at + 28)[0]
                target = data[start:at + size].decode("utf-16-le", "replace").split("\0")[0]
            else:
                target = data[at + base:at + size].split(b"\0")[0].decode("cp1254", "replace")
        at += size
    wide = 2 if flags & 0x80 else 1
    for bit in (4, 8, 0x10, 0x20, 0x40):
        if flags & bit:
            n = struct.unpack_from("<H", data, at)[0] * wide
            if bit == 0x20:
                args = data[at + 2:at + 2 + n].decode("utf-16-le" if wide == 2 else "cp1254", "replace")
            at += 2 + n
    while at + 8 <= len(data):
        size, sign = struct.unpack_from("<2I", data, at)
        if size < 4:
            break
        if sign == 0xA0000001 and not target:
            target = data[at + 268:at + 788].decode("utf-16-le", "replace").split("\0")[0]
        at += size
    for name, value in (("%windir%", r"C:\Windows"), ("%systemroot%", r"C:\Windows"), ("%programfiles%", r"C:\Program Files"),
                        ("%programfiles(x86)%", r"C:\Program Files (x86)"), ("%systemdrive%", "C:")):
        target = re.sub(re.escape(name), lambda _: value, target, flags=re.I)
    return target, args


def installed(root=ROOT):
    """Başlat menüsündeki, Windows'un kendisine ait olmayan programlar. Proton'un C: sürücüsündekiler Proton ile açılır."""
    found = {}
    proton = root == PREFIX
    menus = [root / "ProgramData/Microsoft/Windows/Start Menu", *root.glob("[Uu]sers/*/AppData/Roaming/Microsoft/Windows/Start Menu"),
             *root.glob("[Uu]sers/*/Desktop")]
    for menu in menus:
        for link in sorted(menu.rglob("*")):
            if link.suffix.lower() != ".lnk":
                continue
            try:
                target, args = read_lnk(link.read_bytes())
            except (OSError, struct.error):
                continue
            low = target.lower()
            if low.endswith(".exe") and not low.startswith("c:\\windows\\") and (host := host_path(target, root)):
                found.setdefault((low, args), {"ad": link.stem, "yol": str(host) if proton else target, "arg": args, "proton": proton})
    return sorted(found.values(), key=lambda p: p["ad"].lower())


def is_console(path):
    """Komut satırı programı mı (PE alt sistemi 3)?"""
    try:
        with open(path, "rb") as f:
            head = f.read(4096)
        return struct.unpack_from("<H", head, struct.unpack_from("<I", head, 60)[0] + 92)[0] == 3
    except (OSError, struct.error):
        return False


def command(program):
    """padrosnt.sh'a verilecek program ve parametreleri."""
    path, args = program["yol"], program.get("arg", "")
    if program.get("proton"):
        return ["--proton", path, *split(args)]
    if (host := host_path(path)) and is_console(host):
        # Doğrudan başlayan konsol programı penceresiz kalır; pencereli bir programın başlattığına Windows pencere verir.
        return [r"C:\Windows\System32\rundll32.exe", "shell32.dll,ShellExec_RunDLL", path, *split(args)]
    return [path, *split(args)]


def split(args):
    return [quoted or plain for quoted, plain in re.findall(r'"([^"]*)"|(\S+)', args)]


def exe_icon(path):
    """Bir programın 48 piksele en yakın simgesi, .ico dosyası olarak; yoksa None."""
    # Windows'un kendi programlarının simgeleri SystemResources altındaki .mun dosyalarındadır.
    for file in (ROOT / "Windows/SystemResources" / (path.name + ".mun"), path):
        try:
            with open(file, "rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as d:
                icon = _icon(d)
        except (OSError, ValueError, struct.error, StopIteration, KeyError):
            continue
        if icon:
            return icon
    return None


def _icon(d):
    pe = struct.unpack_from("<I", d, 60)[0]
    if d[pe:pe + 4] != b"PE\0\0":
        return None
    count, opt = struct.unpack_from("<H", d, pe + 6)[0], struct.unpack_from("<H", d, pe + 20)[0]
    dirs = pe + 24 + (112 if struct.unpack_from("<H", d, pe + 24)[0] == 0x20B else 96)
    sections = [struct.unpack_from("<4I", d, pe + 24 + opt + 40 * i + 8) for i in range(count)]

    def offset(rva):
        return next(rva - va + raw for size, va, rawsize, raw in sections if va <= rva < va + max(size, rawsize))

    base = struct.unpack_from("<I", d, dirs + 16)[0]
    if not base:
        return None
    base = offset(base)

    def entries(at):
        named, ids = struct.unpack_from("<2H", d, at + 12)
        return [struct.unpack_from("<2I", d, at + 16 + 8 * i) for i in range(named + ids)]

    def data(at):  # ilk dil
        while at & 0x80000000:
            at = entries(base + (at & 0x7FFFFFFF))[0][1]
        rva, size = struct.unpack_from("<2I", d, base + at)
        start = offset(rva)
        return d[start:start + size]

    kinds = dict(entries(base))
    groups = entries(base + (kinds[14] & 0x7FFFFFFF))
    icons = dict(entries(base + (kinds[3] & 0x7FFFFFFF)))
    group = data(groups[0][1])
    items = [struct.unpack_from("<4B2HIH", group, 6 + 14 * i) for i in range(struct.unpack_from("<H", group, 4)[0])]
    best = min(items, key=lambda e: ((e[0] or 256) < 48, abs((e[0] or 256) - 48), -e[5]))
    image = data(icons[best[7]])
    if image[:4] == b"\x89PNG":
        return image
    return struct.pack("<3H", 0, 1, 1) + struct.pack("<4B2H2I", *best[:6], len(image), 22) + image


def running():
    try:
        pid = STATE.read_text().split()[1]
        return os.readlink(f"/proc/{pid}/exe").removesuffix(" (deleted)").endswith("/pocketnt")
    except (OSError, IndexError):
        return False


def is_installed():
    return (ROOT / "Windows/System32/ntdll.dll").exists()


def load_config():
    out = {"programlar": []}
    try:
        out.update(json.loads(CONFIG.read_text(encoding="utf-8")))
    except (OSError, ValueError):
        pass
    return out


def save_config(config):
    CONFIG.parent.mkdir(parents=True, exist_ok=True)
    new = CONFIG.with_suffix(".yeni")
    new.write_text(json.dumps(config, ensure_ascii=False, indent=2), encoding="utf-8")
    new.replace(CONFIG)


def load_display():
    try:
        w, h, scale, full = map(int, DISPLAY.read_text().split())
        return [w, h, scale, full]
    except (OSError, ValueError):
        return [0, 0, 100, 0]


def save_display(values):
    DISPLAY.parent.mkdir(parents=True, exist_ok=True)
    new = DISPLAY.with_suffix(".yeni")
    new.write_text(" ".join(map(str, values)) + "\n")
    new.replace(DISPLAY)


def proton_ready():
    return all((PROTON / p).exists() for p in ("umu-run", "hazir"))


def linux_name():
    """Profil seçilmeden önceki ad: Linux hesabındaki tam ad, yoksa hesap adı."""
    try:
        me = pwd.getpwuid(os.getuid())
        return me.pw_gecos.split(",")[0].strip() or me.pw_name
    except KeyError:
        return "PadrosNT"


def load_name():
    try:
        return NAME.read_text(encoding="utf-8").strip()
    except (OSError, ValueError):
        return ""


def save_profile(name, picture):
    """picture: PNG dosyasının baytları."""
    into = [CONFIG.parent] + ([ROOT / "ProgramData/PadrosNT"] if (ROOT / "ProgramData").is_dir() else [])  # açık Windows da görsün
    for folder in into:
        folder.mkdir(parents=True, exist_ok=True)
        for file, data in ((PICTURE.name, picture), (NAME.name, name.encode())):
            new = folder / (file + ".yeni")
            new.write_bytes(data)
            new.replace(folder / file)


# --- Pencere -------------------------------------------------------------------------------------

import gi  # noqa: E402
gi.require_version("Gtk", "4.0")
gi.require_version("Adw", "1")
from gi.repository import Adw, Gdk, GdkPixbuf, Gio, GLib, Gtk, Pango  # noqa: E402

LICENSE = ("Windows, Microsoft'undur ve bu programın parçası değildir. Doğrudan Microsoft'un sunucusundan indirilir, "
           "Microsoft'un lisans koşulları geçerlidir.")
WARNING = "Windows programları senin hesabınla çalışır ve Z: sürücüsünden bütün dosyalarına erişebilir. Güvenmediğin programı açma."


class Window(Adw.ApplicationWindow):
    def __init__(self, app):
        super().__init__(application=app, title="PadrosNT", default_width=760, default_height=620)
        self.config = load_config()
        self.jobs = []        # (süreç, çıktı dosyası, ad)
        self.setup = None     # süren kurulum
        self.proton_job = None
        self.graphics_busy = False
        self.update = ""      # kurulabilecek yeni sürüm
        self.updating = False
        self.icons = {}
        self.view = None

        for name, call in (("ac", self.choose), ("masaustu", lambda: self.start(["--masaustu"], "Windows masaüstü")), ("ayarlar", self.settings), ("profil", self.profile), ("proton", self.setup_proton), ("guncelle", lambda: self.look_for_update(True)), ("dosyalar", lambda: self.open_dir(ROOT)),
                           ("gunluk", lambda: self.open_dir(CACHE)), ("yenile", self.fill)):
            action = Gio.SimpleAction(name=name)
            action.connect("activate", lambda *_a, c=call: c())
            self.add_action(action)
        app.set_accels_for_action("win.ac", ["<Control>o"])
        app.set_accels_for_action("win.yenile", ["F5"])
        app.set_accels_for_action("window.close", ["<Control>w", "<Control>q"])

        self.toasts = Adw.ToastOverlay()
        self.set_content(self.toasts)
        self.connect("close-request", self.on_close)
        self.show_page()
        GLib.timeout_add(700, self.tick)
        if is_installed() and not load_name():
            GLib.idle_add(self.profile)
        if VERSION.is_file() and not NO_UPDATES.exists() and time.time() - self.config.get("guncelleme", 0) > 86400:
            self.look_for_update(False)

    def show_page(self):
        self.toasts.set_child(self.programs_page() if is_installed() else self.setup_page())

    def message(self, title, body):
        dialog = Adw.AlertDialog(heading=title, body=body)
        dialog.add_response("tamam", "Tamam")
        dialog.present(self)

    def open_dir(self, path):
        Gtk.FileLauncher(file=Gio.File.new_for_path(str(path))).launch(self, None, None)

    # Programlar

    def programs_page(self):
        self.view = Adw.ToolbarView()
        header = Adw.HeaderBar()
        header.pack_start(Gtk.Button(child=Adw.ButtonContent(icon_name="document-open-symbolic", label=".exe aç"), action_name="win.ac"))
        menu = Gio.Menu()
        menu.append("Windows dosyaları (C:)", "win.dosyalar")
        menu.append("Listeyi yenile", "win.yenile")
        menu.append("Günlükler", "win.gunluk")
        menu.append("Görüntü ayarları", "win.ayarlar")
        menu.append("Kullanıcı adı ve resim", "win.profil")
        if not proton_ready():
            menu.append("Proton'u kur", "win.proton")
        if VERSION.is_file():
            menu.append("Güncellemeleri denetle", "win.guncelle")
        header.pack_end(Gtk.MenuButton(icon_name="open-menu-symbolic", menu_model=menu, tooltip_text="Menü", primary=True))
        self.view.add_top_bar(header)

        self.banner = Adw.Banner(title="Windows çalışıyor", button_label="Kapat")
        self.banner.connect("button-clicked", lambda *_: self.ask_stop())
        self.view.add_top_bar(self.banner)
        self.news = Adw.Banner(button_label="Güncelle")
        self.news.connect("button-clicked", lambda *_: self.install_update())
        self.view.add_top_bar(self.news)
        self.show_update()

        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=12, margin_top=12, margin_bottom=24, margin_start=18, margin_end=18)
        self.search = Gtk.SearchEntry(placeholder_text="Program ara")
        self.search.connect("search-changed", lambda *_: self.filter())
        self.search.connect("activate", lambda *_: self.run_first())
        self.search.set_key_capture_widget(self)
        box.append(self.search)
        self.desktop = Gtk.Button(css_classes=["suggested-action"], action_name="win.masaustu", child=Adw.ButtonContent(
            icon_name="user-desktop-symbolic", label="Windows masaüstünü aç", margin_top=8, margin_bottom=8))
        self.desktop.set_tooltip_text("Başlat menüsü, görev çubuğu ve simgeleriyle Windows")
        box.append(self.desktop)
        rows = Gtk.ListBox(css_classes=["boxed-list"], selection_mode=Gtk.SelectionMode.NONE)
        self.graphics = Adw.SwitchRow(title="Oyun hızlandırması")
        self.graphics.add_prefix(Gtk.Image(icon_name="input-gaming-symbolic"))
        self.graphics_handler = self.graphics.connect("notify::active", self.toggle_graphics)
        rows.append(self.graphics)
        box.append(rows)
        self.sync_graphics(running())
        self.groups = []
        for title in ("Programların", "Windows araçları"):
            label = Gtk.Label(label=title, xalign=0, css_classes=["heading"])
            flow = Gtk.FlowBox(selection_mode=Gtk.SelectionMode.NONE, homogeneous=True, min_children_per_line=2, max_children_per_line=8,
                               row_spacing=6, column_spacing=6, valign=Gtk.Align.START)
            flow.set_filter_func(lambda child: self.query() in child.program["ad"].lower())
            box.append(label)
            box.append(flow)
            self.groups.append((label, flow))
        self.empty = Gtk.Label(label="Henüz program yok. Bir .exe dosyasını buraya sürükle ya da “.exe aç” düğmesini kullan.",
                               wrap=True, xalign=0, css_classes=["dim-label"])
        box.insert_child_after(self.empty, self.groups[0][0])
        self.nothing = Gtk.Label(label="Eşleşen program yok.", css_classes=["dim-label"], visible=False)
        box.append(self.nothing)
        self.view.set_content(Gtk.ScrolledWindow(child=Adw.Clamp(child=box, maximum_size=1000), hscrollbar_policy=Gtk.PolicyType.NEVER, vexpand=True))

        drop = Gtk.DropTarget.new(Gdk.FileList, Gdk.DragAction.COPY)
        drop.connect("drop", lambda _t, files, _x, _y: self.offer(files.get_files()[0].get_path()) or True)
        self.view.add_controller(drop)
        self.fill()
        self.banner.set_revealed(running())
        return self.view

    def query(self):
        return self.search.get_text().strip().lower()

    def filter(self):
        shown = 0
        for label, flow in self.groups:
            flow.invalidate_filter()
            n = sum(self.query() in c.program["ad"].lower() for c in self.children(flow))
            label.set_visible(n > 0 or not self.query())
            shown += n
        self.empty.set_visible(not self.query() and not self.groups[0][1].get_first_child())
        self.nothing.set_visible(shown == 0)

    @staticmethod
    def children(flow):
        child = flow.get_first_child()
        while child:
            yield child
            child = child.get_next_sibling()

    def run_first(self):
        for _label, flow in self.groups:
            for child in self.children(flow):
                if self.query() in child.program["ad"].lower():
                    return self.launch(child.program)

    def fill(self):
        if not self.view:
            return
        added = [dict(p, eklenen=True) for p in self.config["programlar"]]
        mine = {p["yol"].lower() for p in added}
        own = added + [p for p in installed() + installed(PREFIX) if p["yol"].lower() not in mine]
        tools = [{"ad": name, "yol": path} for name, path in TOOLS if host_path(path)]
        for (_label, flow), programs in zip(self.groups, (own, tools)):
            flow.remove_all()
            for program in programs:
                flow.append(self.tile(program))
        self.filter()

    def tile(self, program):
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6, margin_top=6, margin_bottom=6)
        box.append(self.picture(program["yol"]))
        box.append(Gtk.Label(label=program["ad"], ellipsize=Pango.EllipsizeMode.END, max_width_chars=14, wrap=True, lines=2,
                             justify=Gtk.Justification.CENTER))
        button = Gtk.Button(child=box, css_classes=["flat"], tooltip_text=program["yol"])
        button.connect("clicked", lambda *_: self.launch(program))
        if program.get("eklenen"):
            click = Gtk.GestureClick(button=Gdk.BUTTON_SECONDARY)
            click.connect("pressed", lambda *_: self.ask_remove(program))
            button.add_controller(click)
            button.set_tooltip_text(program["yol"] + "\nListeden kaldırmak için sağ tıkla")
        if program.get("proton"):
            box.append(Gtk.Label(label="Proton", css_classes=["caption", "dim-label"]))
        child = Gtk.FlowBoxChild(child=button, focusable=False)
        child.program = program
        return child

    def picture(self, win):
        if win not in self.icons:
            path, texture = host_path(win), None
            raw = path and exe_icon(path)
            if raw:
                try:
                    texture = Gdk.Texture.new_from_bytes(GLib.Bytes.new(raw))
                except GLib.Error:
                    pass
            self.icons[win] = texture
        image = Gtk.Image(pixel_size=48)
        if self.icons[win]:
            image.set_from_paintable(self.icons[win])
        else:
            image.set_from_icon_name("application-x-executable")
        return image

    def ask_remove(self, program):
        dialog = Adw.AlertDialog(heading=f"{program['ad']} listeden kaldırılsın mı?", body="Programın dosyaları silinmez.")
        dialog.add_response("hayir", "Vazgeç")
        dialog.add_response("evet", "Kaldır")

        def done(_d, answer):
            if answer == "evet":
                self.config["programlar"] = [p for p in self.config["programlar"] if p["yol"] != program["yol"]]
                save_config(self.config)
                self.fill()
        dialog.connect("response", done)
        dialog.present(self)

    def choose(self):
        if not is_installed():
            return
        exe = Gtk.FileFilter(name="Windows programları (.exe)")
        exe.add_suffix("exe")
        filters = Gio.ListStore.new(Gtk.FileFilter)
        filters.append(exe)
        dialog = Gtk.FileDialog(title="Windows programı seç", filters=filters)

        def done(d, result):
            try:
                self.offer(d.open_finish(result).get_path())
            except GLib.Error:
                pass  # vazgeçildi
        dialog.open(self, None, done)

    def offer(self, path):
        """Seçilen ya da sürüklenen dosya: çalıştır ya da listeye ekle."""
        if not path or not path.lower().endswith(".exe") or not os.path.isfile(path):
            self.message("Bu dosya açılamıyor", "Yalnız bilgisayarındaki .exe dosyaları açılır.")
            return
        program = {"ad": Path(path).stem, "yol": win_path(path)}
        dialog = Adw.AlertDialog(heading=Path(path).name, body=WARNING)
        # Windows: PadrosNT'nin kendi Windows'u. Proton: Linux'un ekran kartı sürücüsüyle, oyunlar için.
        proton = Adw.SwitchRow(title="Proton ile aç", subtitle="Oyunlar için. Program Windows masaüstünde değil, kendi penceresinde açılır.")
        rows = Gtk.ListBox(css_classes=["boxed-list"], selection_mode=Gtk.SelectionMode.NONE)
        rows.append(proton)
        dialog.set_extra_child(rows)
        dialog.add_response("vazgec", "Vazgeç")
        dialog.add_response("ekle", "Listeye ekle")
        dialog.add_response("calistir", "Çalıştır")
        dialog.set_response_appearance("calistir", Adw.ResponseAppearance.SUGGESTED)

        def done(_d, answer):
            if proton.get_active():
                program.update(yol=os.path.realpath(path), proton=True)
            if answer == "calistir":
                self.launch(program)
            elif answer == "ekle" and all(p["yol"] != program["yol"] for p in self.config["programlar"]):
                self.config["programlar"].append(program)
                save_config(self.config)
                self.fill()
        dialog.connect("response", done)
        dialog.present(self)

    # Çalıştırma

    def launch(self, program):
        if program.get("proton") and not proton_ready():
            self.setup_proton(lambda: self.launch(program))
        else:
            self.start(command(program), program["ad"])

    def sync_graphics(self, windows_open):
        row = self.graphics
        row.set_sensitive(not (windows_open or self.graphics_busy or self.proton_job))
        if self.graphics_busy:
            row.set_subtitle("Grafik ayarı kaydediliyor…")
            return
        with row.handler_block(self.graphics_handler):
            row.set_active(GRAPHICS.is_file())
        if windows_open:
            subtitle = "DXVK ve VKD3D-Proton ayarını değiştirmek için önce Windows’u kapat."
        elif self.proton_job:
            subtitle = "Proton kurulumu sürüyor…"
        elif not proton_ready():
            subtitle = "DXVK ve VKD3D-Proton için önce Proton’u kur. Açarken kurulum sorulur."
        else:
            subtitle = "64 bit Windows oyunlarında DXVK ve VKD3D-Proton kullan."
        if row.get_subtitle() != subtitle:
            row.set_subtitle(subtitle)

    def toggle_graphics(self, row, _spec):
        enable = row.get_active()
        if enable and not proton_ready():
            self.sync_graphics(running())
            self.setup_proton(lambda: self.graphics.set_active(True))
            return
        self.graphics_busy = True
        self.sync_graphics(running())

        def done(code, output):
            self.graphics_busy = False
            self.sync_graphics(running())
            if code:
                self.message("Grafik ayarı değiştirilemedi", last_error(output) or "Lütfen tekrar dene.")
            else:
                title = "Oyun hızlandırması açıldı" if enable else "Oyun hızlandırması kapatıldı"
                self.toasts.add_toast(Adw.Toast(title=title, timeout=2))

        self.in_background(["--grafik", "ac" if enable else "kapat"], done)

    def setup_proton(self, then=None):
        """Sorar, indirir (ilerlemeyi padrosnt.sh kendi penceresinde gösterir), sonra then çağrılır."""
        if self.proton_job:
            self.message("Proton hazırlanıyor", "Kurulum sürüyor, bitince haber verilecek.")
            return
        if not shutil.which("zenity"):
            self.message("zenity kurulu değil", "Proton kurulumu için gerekiyor. Uçbirimden de kurabilirsin: padrosnt --proton-kur")
            return
        self.proton_job = subprocess.Popen([SCRIPT, "--proton-kur"], env=dict(os.environ, POCKETNT_GUI="1"), stdin=subprocess.DEVNULL,
                                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)

        def wait():
            if self.proton_job.poll() is None:
                return GLib.SOURCE_CONTINUE
            self.proton_job = None
            if proton_ready():  # vazgeçildiyse ya da hata gösterildiyse sessizce kalır
                self.show_page()
                self.toasts.add_toast(Adw.Toast(title="Proton kuruldu"))
                if then:
                    then()
            return GLib.SOURCE_REMOVE
        GLib.timeout_add(400, wait)

    # Güncelleme

    def in_background(self, args, then):
        """padrosnt.sh'ı arka planda çalıştırır; bitince then(çıkış kodu, çıktı) bu pencerede çağrılır."""
        def work():
            r = subprocess.run([SCRIPT, *args], env=dict(os.environ, POCKETNT_GUI="0"), stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            GLib.idle_add(lambda: then(r.returncode, r.stdout) and False)
        threading.Thread(target=work, daemon=True).start()

    def look_for_update(self, asked):
        def done(code, output):
            if code == 0:
                self.update = output.decode().strip()
                self.config["guncelleme"] = int(time.time()) if not self.update else 0  # bulunduysa sonraki açılışta da gösterilir
                save_config(self.config)
                self.show_update()
            if asked and not self.update:
                self.toasts.add_toast(Adw.Toast(title="PadrosNT güncel" if code == 0 else "Yeni sürüme bakılamadı, internet bağlantını denetle"))
        self.in_background(["--yeni-surum"], done)

    def show_update(self):
        if self.view:
            self.news.set_title(f"PadrosNT {self.update} kuruluyor" if self.updating else f"PadrosNT {self.update} çıktı")
            self.news.set_button_label(None if self.updating else "Güncelle")
            self.news.set_revealed(bool(self.update))

    def install_update(self):
        def done(code, output):
            self.updating = False
            if code:
                self.show_update()
                lines = output.decode("utf-8", "replace").strip().splitlines()
                self.message("Güncellenemedi", (lines[-1] if lines else "Bilinmeyen hata") + "\n\nKurulu sürüm yerinde duruyor.")
                return
            version, self.update = self.update, ""
            self.show_update()
            dialog = Adw.AlertDialog(heading=f"PadrosNT {version} kuruldu",
                                     body="Yeni sürüm bu pencere yeniden açılınca gelir. Açık Windows programların çalışmayı sürdürür; onlar Windows'u kapatıp açınca yenilenir.")
            dialog.add_response("sonra", "Sonra")
            dialog.add_response("simdi", "Yeniden aç")
            dialog.set_response_appearance("simdi", Adw.ResponseAppearance.SUGGESTED)

            def answered(_d, answer):
                if answer == "simdi":  # önce bu uygulama kapanır, yoksa yenisi buna devredilir
                    end, self.alive = os.pipe()  # yazma ucu bu süreç bitince kapanır, okuyan o zaman sürer
                    subprocess.Popen(["sh", "-c", 'read -r _; exec "$1" </dev/null', "sh", str(SCRIPT)], stdin=end, start_new_session=True)
                    os.close(end)
                    self.get_application().quit()
            dialog.connect("response", answered)
            dialog.present(self)
        self.updating = True
        self.show_update()
        self.in_background(["--guncelle"], done)

    def profile(self):
        ProfileWindow(self.get_application(), self).present()

    def start(self, args, name):
        env = dict(os.environ, POCKETNT_GUI="0")
        # Çıktı dosyaya gider ve süreç ayrı oturumdadır: bu pencere kapanınca Windows çalışmayı sürdürür.
        out = tempfile.TemporaryFile()
        job = subprocess.Popen([SCRIPT, *args], env=env, stdin=subprocess.DEVNULL, stdout=out, stderr=out, start_new_session=True)
        self.jobs.append((job, out, name))
        self.toasts.add_toast(Adw.Toast(title=f"{name} açılıyor", timeout=3))

    def ask_stop(self):
        dialog = Adw.AlertDialog(heading="Windows kapatılsın mı?", body="Açık Windows programları hemen kapanır, kaydedilmemiş işler kaybolur.")
        dialog.add_response("hayir", "Vazgeç")
        dialog.add_response("evet", "Kapat")
        dialog.set_response_appearance("evet", Adw.ResponseAppearance.DESTRUCTIVE)

        def done(_d, answer):
            if answer == "evet":
                for _job, out, _name in self.jobs:
                    out.close()
                self.jobs = [(job, None, name) for job, _out, name in self.jobs]  # kapanmaları hata sayılmaz
                subprocess.Popen([SCRIPT, "--durdur"], env=dict(os.environ, POCKETNT_GUI="0"), stdin=subprocess.DEVNULL,
                                 stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        dialog.connect("response", done)
        dialog.present(self)

    def tick(self):
        if self.view:
            now = running()
            if self.banner.get_revealed() and not now:
                self.fill()  # bir kurulum programı yeni kısayollar bırakmış olabilir
            self.banner.set_revealed(now)
            self.sync_graphics(now)
        for item in self.jobs[:]:
            job, out, name = item
            if job.poll() is None:
                continue
            self.jobs.remove(item)
            if out:
                if job.returncode:
                    out.seek(0)
                    self.message(f"{name} açılamadı", last_error(out.read()) or f"Günlükler: {CACHE}")
                out.close()
        return GLib.SOURCE_CONTINUE

    def settings(self):
        DisplayWindow(self.get_application()).present()

    # Kurulum

    def setup_page(self):
        self.view = None
        page = Adw.ToolbarView()
        page.add_top_bar(Adw.HeaderBar())
        self.images = [line.split("\t") for line in IMAGES.read_text(encoding="utf-8").splitlines()]
        codes = [i[0] for i in self.images]
        mine = (os.environ.get("LANG") or "").split(".")[0].replace("_", "-").lower()

        self.language = Adw.ComboRow(title="Windows dili", model=Gtk.StringList.new([i[1] for i in self.images]), enable_search=True,
                                     expression=Gtk.PropertyExpression.new(Gtk.StringObject, None, "string"))
        self.language.set_selected(codes.index(mine if mine in codes else "en-us"))
        self.language.connect("notify::selected", lambda *_: self.show_size())
        self.accept = Adw.SwitchRow(title="Lisans koşullarını kabul ediyorum", subtitle="Windows 11 lisansım var")
        self.accept.connect("notify::active", lambda *_: self.go.set_sensitive(self.accept.get_active()))
        self.form = Adw.PreferencesGroup(description=f"{LICENSE}\n\n{WARNING}")
        self.form.add(self.language)
        self.form.add(self.accept)

        self.go = Gtk.Button(label="İndir ve kur", halign=Gtk.Align.CENTER, sensitive=False, css_classes=["pill", "suggested-action"])
        self.go.connect("clicked", lambda *_: self.stop_setup() if self.setup else self.start_setup())
        self.progress = Gtk.ProgressBar(show_text=True, visible=False)
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=24)
        for w in (self.form, self.progress, self.go):
            box.append(w)
        page.set_content(Adw.StatusPage(title="Windows'u kur", css_classes=["compact"],
                                        description="Windows 11 Pro indirilir, doğrulanır ve ev klasörüne kurulur.",
                                        child=Adw.Clamp(child=box, maximum_size=520)))
        self.show_size()
        return page

    def show_size(self):
        self.language.set_subtitle(f"İndirme {int(self.images[self.language.get_selected()][2]) / 1e9:.1f} GB".replace(".", ","))

    def start_setup(self):
        code = self.images[self.language.get_selected()][0]
        self.setup = subprocess.Popen([SCRIPT, "--kur", "--dil", code, "--lisansi-kabul-ediyorum"], env=dict(os.environ, POCKETNT_GUI="0"),
                                      stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, start_new_session=True)
        self.stopped = False
        self.form.set_sensitive(False)
        self.progress.set_visible(True)
        self.progress.set_fraction(0)
        self.progress.set_text("Hazırlanıyor")
        self.go.set_label("Durdur")
        self.go.remove_css_class("suggested-action")
        threading.Thread(target=self.follow, args=(self.setup,), daemon=True).start()

    def follow(self, job):
        output = b""
        while chunk := os.read(job.stderr.fileno(), 4096):
            output = (output + chunk)[-8192:]
            lines = [s for s in re.split(r"[\r\n]+", output.decode("utf-8", "replace")) if s.strip()]
            if lines:
                GLib.idle_add(self.show_progress, lines[-1].strip())
        job.wait()
        GLib.idle_add(self.setup_done, job.returncode, output)

    def show_progress(self, line):
        if m := re.fullmatch(r"(.+: %(\d+) \(.*\))", line):
            self.progress.set_fraction(int(m[2]) / 100)
            self.progress.set_text(m[1])
        elif line.startswith("Dosya doğrulanıyor"):
            self.progress.set_text("Dosya doğrulanıyor")

    def stop_setup(self):
        self.stopped = True
        try:
            os.killpg(self.setup.pid, signal.SIGTERM)
        except ProcessLookupError:
            pass

    def setup_done(self, code, output):
        self.setup = None
        if code == 0:
            self.show_page()
            self.toasts.add_toast(Adw.Toast(title="Windows kuruldu"))
            if not load_name():
                self.profile()
            return
        self.form.set_sensitive(True)
        self.progress.set_visible(False)
        self.go.set_label("İndir ve kur")
        self.go.add_css_class("suggested-action")
        if not self.stopped:
            self.message("Windows kurulamadı", last_error(output) or f"Günlükler: {CACHE}")

    def on_close(self, *_):
        if not self.setup:
            return False
        dialog = Adw.AlertDialog(heading="Kurulum durdurulsun mu?", body="İndirilen kısım saklanır, sonra kaldığı yerden sürer.")
        dialog.add_response("hayir", "Kuruluma devam et")
        dialog.add_response("evet", "Durdur ve çık")

        def done(_d, answer):
            if answer == "evet":
                if self.setup:
                    self.stop_setup()
                    self.setup.wait()
                    self.setup = None
                self.close()
        dialog.connect("response", done)
        dialog.present(self)
        return True


class DisplayWindow(Adw.ApplicationWindow):
    """Masaüstündeki "Görüntü ayarları". Her değişiklik hemen kaydedilir, açık Windows masaüstü ona uyar."""
    SIZES = [(800, 600), (1024, 768), (1280, 720), (1280, 800), (1366, 768), (1440, 900), (1600, 900), (1920, 1080), (1920, 1200),
             (2560, 1440), (2560, 1600), (3440, 1440), (3840, 2160)]
    SCALES = [100, 125, 150, 175, 200, 250, 300]

    def __init__(self, app):
        super().__init__(application=app, title="Görüntü ayarları", default_width=480, default_height=420)
        self.values = load_display()
        w, h, scale, full = self.values
        monitors = [m.get_geometry() for m in Gdk.Display.get_default().get_monitors()]
        most_w, most_h = max((m.width for m in monitors), default=7680), max((m.height for m in monitors), default=4320)
        sizes = {k for k in self.SIZES if k[0] <= most_w and k[1] <= most_h} | {(m.width, m.height) for m in monitors if m.width >= 640 and m.height >= 480}
        if w and h:
            sizes.add((w, h))
        self.sizes = [(0, 0), *sorted(sizes)]
        self.scales = sorted({*self.SCALES, scale})

        self.size = Adw.ComboRow(title="Çözünürlük", subtitle="Seçilen çözünürlük pencereye sığdırılır",
                                 model=Gtk.StringList.new(["Pencereye uy (önerilen)", *(f"{a} × {b}" for a, b in self.sizes[1:])]))
        self.size.set_selected(self.sizes.index((w, h)))
        self.scale = Adw.ComboRow(title="Ölçek", subtitle="Yazıların, uygulamaların ve öğelerin boyutu", model=Gtk.StringList.new([f"%{k}" for k in self.scales]))
        self.scale.set_selected(self.scales.index(scale))
        self.full = Adw.SwitchRow(title="Tam ekran", subtitle="Klavyeden: Ctrl+Alt+Enter", active=bool(full))
        group = Adw.PreferencesGroup(title="Windows masaüstü", description="Değişiklikler hemen uygulanır. Tek tek açılan pencerelerde yalnız ölçek, "
                                                                          "Windows yeniden açılınca geçerli olur.")
        for row, signal in ((self.size, "notify::selected"), (self.scale, "notify::selected"), (self.full, "notify::active")):
            group.add(row)
            row.connect(signal, self.changed)
        page = Adw.PreferencesPage()
        page.add(group)
        view = Adw.ToolbarView(content=page)
        view.add_top_bar(Adw.HeaderBar())
        self.set_content(view)
        self.connect("notify::is-active", self.look)

    def changed(self, *_):
        new = [*self.sizes[self.size.get_selected()], self.scales[self.scale.get_selected()], int(self.full.get_active())]
        if new != self.values:
            self.values = new
            save_display(new)

    def look(self, *_):  # tam ekran bu arada klavyeden değişmiş olabilir
        if self.is_active():
            self.values[3] = load_display()[3]
            self.full.set_active(bool(self.values[3]))


def square(pixbuf, side=256):
    """Resmin ortasındaki kare."""
    pixbuf = pixbuf.apply_embedded_orientation() or pixbuf
    w, h = pixbuf.get_width(), pixbuf.get_height()
    n = min(w, h)
    return pixbuf.new_subpixbuf((w - n) // 2, (h - n) // 2, n, n).scale_simple(side, side, GdkPixbuf.InterpType.BILINEAR)


class ProfileWindow(Adw.ApplicationWindow):
    """Başlat menüsünde görünen ad ve resim. Windows ilk açılırken bir kez kendiliğinden sorulur."""

    def __init__(self, app, parent=None):
        first = not load_name()
        super().__init__(application=app, title="Kullanıcı adı ve resim", default_width=460, default_height=650, transient_for=parent, modal=bool(parent))
        self.picture = None  # GdkPixbuf; None: adın baş harfleri
        try:
            self.picture = GdkPixbuf.Pixbuf.new_from_file(str(PICTURE)) if PICTURE.exists() else None
        except GLib.Error:
            pass
        self.avatar = Adw.Avatar(size=128, show_initials=True, halign=Gtk.Align.CENTER)
        self.name = Adw.EntryRow(title="Kullanıcı adı", max_length=32, activates_default=True)
        self.name.set_text(load_name() or linux_name())
        self.name.connect("changed", lambda *_: self.show_look())
        names = Gtk.ListBox(css_classes=["boxed-list"], selection_mode=Gtk.SelectionMode.NONE)
        names.append(self.name)

        choices = Gtk.FlowBox(selection_mode=Gtk.SelectionMode.NONE, homogeneous=True, min_children_per_line=4, max_children_per_line=4,
                              row_spacing=6, column_spacing=6, halign=Gtk.Align.CENTER)
        for file in sorted((HERE / "avatars").glob("*.svg")):
            try:
                pixbuf = GdkPixbuf.Pixbuf.new_from_file_at_size(str(file), 256, 256)
            except GLib.Error:  # sistemde SVG okuyucusu yok
                continue
            face = Adw.Avatar(size=56, custom_image=Gdk.Texture.new_for_pixbuf(pixbuf))
            button = Gtk.Button(child=face, css_classes=["flat", "circular"], tooltip_text=file.stem.capitalize())
            button.connect("clicked", lambda _b, p=pixbuf: self.choose(p))
            choices.append(button)
        photo = Gtk.Button(child=Adw.ButtonContent(icon_name="image-x-generic-symbolic", label="Fotoğraf seç"), css_classes=["pill"])
        photo.connect("clicked", lambda *_: self.choose_photo())
        letters = Gtk.Button(label="Baş harfler", css_classes=["pill"])
        letters.connect("clicked", lambda *_: self.choose(None))
        buttons = Gtk.Box(spacing=12, halign=Gtk.Align.CENTER)
        buttons.append(photo)
        buttons.append(letters)
        self.save_button = Gtk.Button(label="Başla" if first else "Kaydet", halign=Gtk.Align.CENTER, css_classes=["pill", "suggested-action"])
        self.save_button.connect("clicked", lambda *_: self.save())

        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=20, margin_top=12, margin_bottom=24, margin_start=18, margin_end=18)
        if first:
            box.append(Gtk.Label(label="PadrosNT'ye hoş geldin", css_classes=["title-1"]))
        for w in (self.avatar, names, choices, buttons, self.save_button):
            box.append(w)
        drop = Gtk.DropTarget.new(Gdk.FileList, Gdk.DragAction.COPY)
        drop.connect("drop", lambda _t, files, _x, _y: self.load_photo(files.get_files()[0]) or True)
        view = Adw.ToolbarView(content=Gtk.ScrolledWindow(child=Adw.Clamp(child=box, maximum_size=420), hscrollbar_policy=Gtk.PolicyType.NEVER))
        view.add_controller(drop)
        view.add_top_bar(Adw.HeaderBar())
        self.set_content(view)
        self.set_default_widget(self.save_button)
        self.show_look()

    def show_look(self):
        name = self.name.get_text().strip()
        self.avatar.set_text(name)
        self.avatar.set_custom_image(Gdk.Texture.new_for_pixbuf(self.picture) if self.picture else None)
        self.save_button.set_sensitive(bool(name))

    def choose(self, pixbuf):
        self.picture = pixbuf
        self.show_look()

    def choose_photo(self):
        images = Gtk.FileFilter(name="Resimler")
        images.add_pixbuf_formats()
        filters = Gio.ListStore.new(Gtk.FileFilter)
        filters.append(images)

        def done(d, result):
            try:
                self.load_photo(d.open_finish(result))
            except GLib.Error:
                pass  # vazgeçildi
        Gtk.FileDialog(title="Profil fotoğrafı seç", filters=filters).open(self, None, done)

    def load_photo(self, file):
        try:
            self.choose(square(GdkPixbuf.Pixbuf.new_from_file(file.get_path() or "")))
        except (GLib.Error, TypeError):
            dialog = Adw.AlertDialog(heading="Bu resim açılamadı", body="Başka bir fotoğraf dene (JPEG ya da PNG).")
            dialog.add_response("tamam", "Tamam")
            dialog.present(self)

    def save(self):
        name = "".join(c for c in self.name.get_text() if c.isprintable()).strip()
        if not name:
            return
        if self.picture:
            png = self.picture.save_to_bufferv("png", [], [])[1]
        else:
            drawn = self.avatar.draw_to_texture(2)
            if not drawn:  # resim daha şimdi değişti, bir sonraki kareyi bekle
                GLib.timeout_add(50, lambda: self.get_mapped() and self.save() and False)
                return
            png = drawn.save_to_png_bytes().get_data()
        try:
            save_profile(name, bytes(png))
        except OSError as e:
            dialog = Adw.AlertDialog(heading="Kaydedilemedi", body=str(e))
            dialog.add_response("tamam", "Tamam")
            dialog.present(self)
            return
        self.close()


def last_error(output):
    lines = [s.strip() for s in re.split(r"[\r\n]+", output.decode("utf-8", "replace")) if s.strip()]
    return next((s.removeprefix("padrosnt: ") for s in reversed(lines) if s.startswith("padrosnt: ")), "")


class App(Adw.Application):
    def __init__(self):
        flags = Gio.ApplicationFlags.HANDLES_COMMAND_LINE
        if "--ilk-profil" in sys.argv:  # padrosnt.sh pencere kapanana kadar bekler, açık olan başlatıcıya devredilmez
            flags |= Gio.ApplicationFlags.NON_UNIQUE
        super().__init__(application_id="io.github.padrosum.PadrosNT", flags=flags)

    def do_command_line(self, line):
        args = line.get_arguments()
        kind = DisplayWindow if "--goruntu" in args else ProfileWindow if {"--profil", "--ilk-profil"} & set(args) else Window
        (next((w for w in self.get_windows() if isinstance(w, kind)), None) or kind(self)).present()
        return 0


if __name__ == "__main__":
    if sys.argv[1:2] == ["--proton"]:  # Windows masaüstündeki sağ tık; sorular ve hatalar zenity pencereleridir
        os.execve(SCRIPT, [str(SCRIPT), *sys.argv[1:]], dict(os.environ, POCKETNT_GUI="1"))
    sys.exit(App().run(sys.argv))
