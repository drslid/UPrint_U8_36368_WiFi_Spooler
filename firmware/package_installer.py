"""Vérifie les quatre segments Arduino et prépare l’installateur Web Serial."""

import argparse
import hashlib
import json
import struct
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]

def partition_table(c6):
    rows = [(1, 2, 0x9000, 0x5000, b"nvs"), (1, 0, 0xe000, 0x2000, b"otadata"),
            (0, 0x10, 0x10000, 0x200000, b"app0"), (1, 0x82, 0x210000, 0x1e0000, b"spiffs"),
            (1, 3, 0x3f0000, 0x10000, b"coredump")]
    if c6:
        rows.append((1, 0x83, 0x400000, 0xc00000, b"ippstore"))
    entries = b"".join(struct.pack("<HBBII16sI", 0x50aa, *row, 0) for row in rows)
    return entries + b"\xeb\xeb" + b"\xff" * 14 + hashlib.md5(entries).digest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", choices=("c6", "wroom32"), default="c6")
    parser.add_argument("--build-dir", type=Path, default=ROOT / ".build")
    parser.add_argument("--destination", type=Path)
    parser.add_argument("--esptool-dir", type=Path, help="Copie des segments avec le plan de flash esptool")
    args = parser.parse_args()
    c6 = args.target == "c6"
    chip, chip_id, mb, size_code, frequency, boot = (
        ("ESP32-C6", 13, 16, 4, "80m", 0) if c6 else ("ESP32", 0, 4, 2, "40m", 0x1000))
    relative = "firmware" if c6 else "firmware/wroom32"
    destination = args.destination or ROOT / "installer" / relative
    if args.esptool_dir and args.esptool_dir.resolve() == destination.resolve():
        parser.error("Les deux manifestes utilisent des dossiers distincts.")
    binaries = args.build_dir / "bin"
    flash_args = (args.build_dir / "objects" / "flash_args").read_text().splitlines()
    if flash_args[0].split() != ["--flash-mode", "dio", "--flash-freq", frequency, "--flash-size", f"{mb}MB"]:
        parser.error(f"Le plan de flash ne correspond pas au profil {args.target}.")
    layout = [(int(offset, 0), name) for offset, name in (line.split() for line in flash_args[1:] if line.strip())]
    required = [(boot, "U8Spooler.ino.bootloader.bin"), (0x8000, "U8Spooler.ino.partitions.bin"),
                (0xe000, "boot_app0.bin"), (0x10000, "U8Spooler.ino.bin")]
    if layout != required:
        parser.error("Les offsets Arduino diffèrent du plan de flash de cet installateur.")
    merged = (binaries / "U8Spooler.ino.merged.bin").read_bytes()
    if len(merged) != mb * 1024 * 1024:
        parser.error("La taille de l’image fusionnée ne correspond pas à la carte.")
    parts = []
    for offset, name in layout:
        # Arduino place boot_app0 dans l’image fusionnée mais omet ce fichier de --output-dir.
        data = merged[offset:0x10000] if name == "boot_app0.bin" else (binaries / name).read_bytes()
        if not data or data != merged[offset:offset+len(data)]:
            parser.error(f"Image fusionnée et segment incompatibles à {offset:#x}.")
        if offset in (boot, 0x10000) and (len(data) < 24 or data[0] != 0xe9 or data[12:14] != bytes([chip_id, 0])):
            parser.error(f"{name} ne cible pas le {chip}.")
        if offset == boot and (data[3] >> 4 != size_code or len(data) > 0x8000 - boot):
            parser.error(f"Bootloader incompatible avec la carte {mb} Mo.")
        if offset == 0x8000 and not data.startswith(partition_table(c6)):
            parser.error("La table et sa somme MD5 doivent correspondre aux partitions de ce profil.")
        if offset == 0x10000 and len(data) > 0x200000:
            parser.error("L’application dépasse sa partition de 2 Mio.")
        parts.append((offset, name, data))

    elf_hash = hashlib.sha256((binaries / "U8Spooler.ino.elf").read_bytes()).digest()
    if parts[-1][2][176:208] != elf_hash:
        parser.error("L’empreinte ELF contenue dans le programme diffère du fichier de compilation.")
    destination.mkdir(parents=True, exist_ok=True)
    manifest = {"chip": chip, "parts": []}
    offline = {"chip": chip, "flashBytes": len(merged), "flashMode": "dio", "flashFrequency": frequency,
               "firmwareId": elf_hash.hex()[:12], "elfSha256": elf_hash.hex(), "parts": []}
    if args.esptool_dir:
        args.esptool_dir.mkdir(parents=True, exist_ok=True)
    for offset, name, data in parts:
        digest = hashlib.sha256(data).hexdigest()
        (destination / name).write_bytes(data)
        manifest["parts"].append({"offset": offset, "path": relative + "/" + name, "sha256": digest})
        if args.esptool_dir:
            (args.esptool_dir / name).write_bytes(data)
            offline["parts"].append({"offset": hex(offset), "file": name, "bytes": len(data), "sha256": digest})
    (destination / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    if args.esptool_dir:
        (args.esptool_dir / "manifest.json").write_text(json.dumps(offline, indent=2) + "\n", encoding="utf-8")
    print(f"{chip} {elf_hash.hex()[:12]} : 4 segments vérifiés et empaquetés dans {destination}")


if __name__ == "__main__":
    main()
