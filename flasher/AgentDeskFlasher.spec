# -*- mode: python ; coding: utf-8 -*-
# Build both distributions from the same analysis, resource files and source tree.
from importlib import metadata
from pathlib import Path
import sys

root = Path(SPECPATH).parent
sys.path.insert(0, str(root))
from flasher import engine
from flasher.gui import PIXEL
from PIL import Image, ImageDraw
from PyInstaller.utils.hooks import collect_data_files, copy_metadata
from PyInstaller.utils.win32.versioninfo import (
    VSVersionInfo, FixedFileInfo, StringFileInfo, StringTable, StringStruct,
    VarFileInfo, VarStruct,
)

engine.load_firmware()
icon = Path(workpath, "flasher.ico")
icon.parent.mkdir(parents=True, exist_ok=True)
size = 256
mark = Image.new("RGBA", (size, size))
art = ImageDraw.Draw(mark)
art.rounded_rectangle((0, 0, 255, 255), 54, "#285bd9")
for y, row in enumerate(PIXEL):
    for x, cell in enumerate(row):
        if cell != " ":
            left, top = 32 + x * 16, 40 + y * 16
            art.rectangle((left, top, left + 15, top + 15), "#ffffff" if cell == "#" else "#173f9f")
mark.save(icon, sizes=[(n, n) for n in (16, 24, 32, 48, 64, 128, 256)])

version = tuple(map(int, engine.VERSION.split("."))) + (0,)
version_info = VSVersionInfo(
    ffi=FixedFileInfo(filevers=version, prodvers=version, OS=0x40004, fileType=1),
    kids=[
        StringFileInfo([StringTable('040904B0', [
            StringStruct('FileDescription', 'Agent Desk USB Flasher for JC4827W543C'),
            StringStruct('ProductName', 'Agent Desk Flasher'),
            StringStruct('OriginalFilename', 'AgentDeskFlasher.exe'),
            StringStruct('FileVersion', engine.VERSION),
            StringStruct('ProductVersion', engine.VERSION),
        ])]),
        VarFileInfo([VarStruct("Translation", [1033, 1200])]),
    ],
)

resources = [(str(icon), ".")]
for name in (engine.APP, engine.FULL):
    resources.append((str(engine.firmware_root() / name), "images"))
notices = {
    "project.txt": "LICENSE",
    "LVGL.txt": "simulator/build/_deps/lvgl-src/LICENCE.txt",
    "cJSON.txt": "simulator/build/_deps/cjson-src/LICENSE",
    "OFL.txt": "simulator/fonts/OFL.txt",
    "NOTICE.txt": "simulator/fonts/NOTICE.txt",
    "Arduino-GFX.txt": ".tools/arduino/user/libraries/GFX_Library_for_Arduino-1.6.9/license.txt",
}
for name, source in notices.items():
    notice = engine.firmware_root() / "licenses" / name
    resources.append((str(notice if notice.exists() else root / source), "licenses/firmware/" + name[:-4]))
resources += collect_data_files("esptool", includes=["targets/stub_flasher/*/esp32s3.json"])
for name in ("esptool", "esp-pylib", "rich-click", "rich"):
    resources += copy_metadata(name)
for filename in ("LICENSE", "flasher/COPYING", "flasher/NOTICE.txt", "bridge/licenses/pyserial.txt",
                 "bridge/licenses/openssl.txt", "bridge/licenses/python-native.txt"):
    resources.append((str(root / filename), "licenses"))
resources += [
    (str(Path(sys.base_prefix) / "LICENSE.txt"), "licenses/python"),
    (str(Path(sys.base_prefix) / "tcl/tk8.6/license.terms"), "licenses/tk"),
]
for line in Path(SPECPATH, "requirements-build.txt").read_text("utf-8").splitlines():
    if "==" not in line:
        continue
    name = line.split("==")[0]
    dist = metadata.distribution(name)
    for f in dist.files:
        if f.name.lower().startswith(("license", "copying")) and ".py" not in f.name:
            if "setuptools/_vendor" not in str(f):
                resources.append((str(dist.locate_file(f)), "licenses/" + name))

a = Analysis([str(Path(SPECPATH, "main.py"))], pathex=[str(root)], datas=resources,
             excludes=["PIL", "numpy", "serial.tools.list_ports_osx", "serial.tools.list_ports_linux",
                       "unittest", "pytest", "flasher.tests"])
pyz = PYZ(a.pure)
settings = dict(console=False, upx=False, strip=False, icon=str(icon), version=version_info)
portable = EXE(pyz, a.scripts, [], exclude_binaries=True, name="AgentDeskFlasher", **settings)
bundle = COLLECT(portable, a.binaries, a.datas, upx=False, name="portable")
single = EXE(pyz, a.scripts, a.binaries, a.datas, [], name="AgentDeskFlasher", **settings)
