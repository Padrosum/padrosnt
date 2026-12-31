#!/usr/bin/env python3
"""vk.xml'den driver/radeon/vk_table.inc dosyasını üretir: her Vulkan işlevinin adı ve bağımsız değişkenlerinin türü.
  python3 scripts/gen_vk_table.py [/usr/share/vulkan/registry/vk.xml]
i: tamsayı, işaretçi ya da tutamaç   f: float   a: VkAllocationCallbacks (Windows'un işlevleri Linux'tan çağrılamaz, yerine NULL gider)"""
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

root = ET.parse(sys.argv[1] if len(sys.argv) > 1 else "/usr/share/vulkan/registry/vk.xml").getroot()
kinds = {t.get("name") or t.findtext("name"): t.get("category") for t in root.findall("types/type")}
# Linux'un çağıracağı işlev alanlar ve başka işletim sistemlerinin pencereleri. Windows'unkini pntvk.dll kendisi yapar.
skip = {"vkCreateDebugUtilsMessengerEXT", "vkCreateDebugReportCallbackEXT"}
platforms = {n.get("name") for e in root.findall("extensions/extension") if e.get("platform") for n in e.findall("require/command")}


def vulkan(e):
    return "vulkan" in (e.get("api") or "vulkan").split(",")


table, alias = {}, {}
for c in root.findall("commands/command"):
    if not vulkan(c):
        continue
    if c.get("alias"):
        alias[c.get("name")] = c.get("alias")
        continue
    name, sig = c.findtext("proto/name"), ""
    for p in filter(vulkan, c.findall("param")):
        text, kind = "".join(p.itertext()), p.findtext("type")
        if "*" in text or "[" in text:
            sig += "a" if kind == "VkAllocationCallbacks" else "i"
        elif kind == "float":
            sig += "f"
        elif kind == "double" or kinds.get(kind) in ("struct", "union"):
            sys.exit(f"{name}: {kind} değer olarak geçiyor, geçit bunu bilmiyor")
        else:
            sig += "i"
    table[name] = sig
table.update({a: table[t] for a, t in alias.items() if t in table})
lines = [f'F("{n}", "{s}")' for n, s in sorted(table.items()) if n not in skip | platforms]
if max(map(len, table.values())) > 16:
    sys.exit("16'dan çok bağımsız değişken")
out = Path(__file__).parent.parent / "driver/radeon/vk_table.inc"
out.write_text("// scripts/gen_vk_table.py üretir; elle değiştirme.\n" + "\n".join(lines) + "\n")
print(len(lines), "işlev:", out)
