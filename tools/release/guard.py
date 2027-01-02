import io
import os
import re
import struct
import sys
import zipfile

BAD_NAME = [
    (re.compile(r"\.(dol|rel|iso|wbfs|rvz|wia|gcz|ciso|nfs|wad|wua|wud|wux|gci)$", re.I), "game executable or disc image"),
    (re.compile(r"\.(tpl|bfn|brsar|brstm|arc)$", re.I), "game picture, font or sound"),
    (re.compile(r"\.key$", re.I), "key file"),
    (re.compile(r"(^|/)(title\.(tik|tmd|cert)|(ticket|tmd|cert)\.bin)$", re.I), "disc ticket/metadata"),
    (re.compile(r"(^|/)(wiimario0\d|data\.bin)$|\.(sav|state)$", re.I), "save file or save state"),
    (re.compile(r"(^|/)(spirv\d*|gx-shaders|gx-pipelines|vk-[0-9a-f]{12}|compiling|compile_failed)\.bin$|\.spv$", re.I), "shader cache"),
    (re.compile(r"(^|/)(game|code)/"), "game file tree"),
    (re.compile(r"(^|/)(m_\w+\.o|set_[0-9a-f]+|made_for)$"), "compiled game code"),
]
TEXT_EXT = {".py", ".txt", ".md", ".json", ".sh", ".command", ".bat", ".ps1", ".h", ".hpp", ".c", ".cpp", ".inl",
            ".cfg", ".ini", ".xml", ".plist", ".toml", ".yml", ".yaml", ".rsp", ""}
KEYLIKE = re.compile(rb"(?<![0-9A-Fa-f])[0-9A-Fa-f]{32}(?![0-9A-Fa-f])")
GAME_SYMBOL = re.compile(rb"\b_?f_[0-9A-F]{8}\b")
BUILD_PATH = re.compile(rb"/(home(?!/runner/work/llvm-mingw/)|Users|root|__w|(?<!/home/runner/)work|tmp/tmp\.\w+)/(?=[\w.-])|[A-Za-z]:[/\\]+a[/\\]")
LINUX = ("superpaperflip",)
MAC = ("SuperPaperFlip.app/Contents/MacOS/superpaperflip", "SuperPaperFlip.app/Contents/Frameworks/libMoltenVK.")
DESKTOP = {"linux-x86_64": LINUX, "linux-aarch64": LINUX, "windows-x86_64": ("SuperPaperFlip.exe",), "windows-aarch64": ("SuperPaperFlip.exe",),
           "macos-arm64": MAC, "macos-x86_64": MAC}
MACHINE = {"windows-x86_64": 0x8664, "windows-aarch64": 0xAA64}
PROGRAM = (b"\x7fELF", b"MZ", b"\xcf\xfa\xed\xfe")
LIBRARIES = ("lib/arm64-v8a/libsuperpaperflip.so", "lib/x86_64/libsuperpaperflip.so")
CACHE_MAGIC = (b"PSVKSC", b"PSVKPC", b"SPFGXP", b"\x03\x02\x23\x07")
GAME_MAGIC = (b"SPFS", b"SPLK")  # save states, redrawn pictures, the cast of the pages


def machine(data):
    at = struct.unpack_from("<I", data, 60)[0] if data.startswith(b"MZ") and len(data) > 64 else len(data)
    return struct.unpack_from("<H", data, at + 4)[0] if data[at:at + 4] == b"PE\0\0" else 0


def check(name, data, problems, abi=None):
    n = name.replace("\\", "/")
    if n.endswith(".zip"):
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            for inner in z.namelist():
                check(name + "/" + inner, z.read(inner), problems, abi)
        return
    if abi in MACHINE and data.startswith(b"MZ") and machine(data) != MACHINE[abi]:
        problems.append(name + ": made for another processor than " + abi)
    for pat, why in BAD_NAME:
        if pat.search(n):
            problems.append(name + ": " + why)
            return
    if data.startswith(CACHE_MAGIC):
        problems.append(name + ": Vulkan cache or SPIR-V content")
    if data.startswith(GAME_MAGIC):
        problems.append(name + ": made from the game")
    if (n.endswith(".so") or data.startswith(PROGRAM)) and GAME_SYMBOL.search(data):
        problems.append(name + ": compiled game code (f_XXXXXXXX symbols)")
    if data.startswith(PROGRAM) and ("/" not in n or ".app/" in n or n.endswith(".so")) and BUILD_PATH.search(data):
        problems.append(name + ": path of the build machine")
    if os.path.splitext(n)[1].lower() in TEXT_EXT and b"\0" not in data[:8192] and KEYLIKE.search(data):
        problems.append(name + ": key-like string")


def check_library(path, names, abi, problems):
    if abi in DESKTOP:
        for start in DESKTOP[abi]:
            if len([n for n in names if n.startswith(start)]) != 1:
                problems.append(path + ": needs exactly one " + start)
        return
    wanted = ["lib/%s/libsuperpaperflip.so" % abi] if abi else LIBRARIES
    found = [lib for lib in LIBRARIES if lib in names]
    if len(found) != 1 or found[0] not in wanted:
        problems.append(path + ": needs exactly one of " + ", ".join(wanted) + ", has " + (", ".join(found) or "none"))
    abis = sorted({n.split("/")[1] for n in names if n.startswith("lib/") and n.endswith(".so")})
    if len(abis) > 1:
        problems.append(path + ": libraries for more than one processor: " + ", ".join(abis))


def main(paths):
    abi = None
    if paths[:1] == ["--abi"]:
        abi, paths = paths[1] if len(paths) > 1 else "", paths[2:]
    if not paths or abi == "":
        print("usage: guard.py [--abi arm64-v8a|x86_64|linux-x86_64|linux-aarch64|windows-x86_64|windows-aarch64|macos-arm64|macos-x86_64] ARTIFACT...")
        return 2
    problems = []
    for path in paths:
        if zipfile.is_zipfile(path):
            with zipfile.ZipFile(path) as z:
                names = z.namelist()
                check_library(path, names, abi, problems)
                for name in names:
                    check(name, z.read(name), problems, abi)
        elif os.path.isdir(path):
            rels = []
            for root, dirs, files in os.walk(path):
                for f in files:
                    full = os.path.join(root, f)
                    rel = os.path.relpath(full, path)
                    rels.append(rel)
                    with open(full, "rb") as fh:
                        check(rel, fh.read(), problems, abi)
            check_library(path, rels, abi, problems)
        else:
            problems.append(path + ": not a zip or directory")
    for p in problems:
        print(p)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
