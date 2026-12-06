"""Compile le firmware et son interface avec Arduino CLI. Python 3.9+."""

import argparse
import gzip
import json
import os
from pathlib import Path
import shutil
import subprocess

FIRMWARE = Path(__file__).resolve().parent
ROOT = FIRMWARE.parent
INDEX = "https://espressif.github.io/arduino-esp32/package_esp32_index.json"
# The sketch's partitions.csv extends the existing no_ota layout above 4 MiB.
FQBN = "esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=16M,PartitionScheme=no_ota"
WROOM = "esp32:esp32:esp32:FlashSize=4M,FlashMode=dio,FlashFreq=40,PartitionScheme=no_ota,PSRAM=disabled"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cli", default="arduino-cli", help="Chemin de arduino-cli 1.3.1")
    parser.add_argument("--install", action="store_true", help="Installer les dépendances épinglées")
    parser.add_argument("--target", choices=("c6", "wroom32"), default="c6")
    parser.add_argument("--port", help="Téléverser ensuite sur le port indiqué")
    parser.add_argument("--build-dir", type=Path, default=ROOT / ".build")
    args = parser.parse_args()
    build = args.build_dir.resolve()
    stage = build / "U8Spooler"
    stage.mkdir(exist_ok=True, parents=True)

    def cli(*arguments):
        subprocess.run([args.cli, *arguments], check=True)

    if args.install:
        cli("core", "update-index", "--additional-urls", INDEX)
        cli("core", "install", "esp32:esp32@3.3.8", "--additional-urls", INDEX)
        cli("lib", "update-index")
        cli("lib", "install", "ArduinoJson@7.4.2")
        cli("lib", "install", "NimBLE-Arduino@2.3.7")

    for source in (FIRMWARE / "U8Spooler").iterdir():
        if source.is_file():
            shutil.copyfile(source, stage / source.name)
    if args.target == "wroom32":
        shutil.copyfile(FIRMWARE / "wroom32" / "partitions.csv", stage / "partitions.csv")
    shutil.copyfile(FIRMWARE / "driver" / "u8_a4.h", stage / "u8_a4.h")
    web = ROOT / "web"
    # Keep one offline endpoint on the board. The dashboard and installer use
    # the same local catalogues; only the browser parses the selected language.
    installer = ROOT / "installer"
    messages = {code: json.loads((installer / "locales" / (code + ".json")).read_text(encoding="utf-8"))
                for code in ("en", "es", "it", "de", "nl")}
    dashboard = (web / "index.html").read_text(encoding="utf-8")
    payload = json.dumps(messages, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")
    bootstrap = (installer / "assets/language.js").read_text(encoding="utf-8")
    dashboard = dashboard.replace('<script src="assets/language.js"></script>',
                                  '<script>window.U8Messages=' + payload + ';\n' + bootstrap + '</script>')
    resources = {
        "WEB_GZ": gzip.compress(dashboard.encode("utf-8"), mtime=0),
        "INSTRUMENT_SANS": (web / "assets" / "instrument-sans.woff2").read_bytes(),
        "UPRINT_U8_PHOTO": (web / "assets" / "uprint-u8.webp").read_bytes(),
    }
    with (stage / "web_assets.h").open("w", encoding="ascii") as header:
        for name, data in resources.items():
            header.write(f"static const uint8_t {name}[] PROGMEM = {{\n")
            for start in range(0, len(data), 16):
                header.write(", ".join(f"0x{byte:02x}" for byte in data[start:start + 16]) + ",\n")
            header.write("};\n")
    fqbn = WROOM if args.target == "wroom32" else FQBN
    # Assertions in third-party C sources retain __FILE__ in the distributed image.
    # GCC uses the last matching prefix, so place the most specific paths last.
    prefixes = [(Path.home(), "home"), (ROOT, "project"), (build, "build")]
    for env_key, name in (("ARDUINO_DIRECTORIES_DATA", "sdk"), ("ARDUINO_DIRECTORIES_USER", "libraries")):
        if os.environ.get(env_key):
            prefixes.append((Path(os.environ[env_key]), name))
    maps = " ".join(f'"-ffile-prefix-map={p.resolve().as_posix()}={name}"'
                    for p, name in sorted(prefixes, key=lambda pair: len(str(pair[0]))))
    flags = [value for language in ("c", "cpp") for value in
             ("--build-property", f"compiler.{language}.extra_flags={maps}")]
    cli("compile", "--fqbn", fqbn, *flags, "--jobs", str(min(8, os.cpu_count() or 1)),
        "--build-path", str(build / "objects"), "--output-dir", str(build / "bin"), str(stage))
    if args.port:
        cli("upload", "--fqbn", fqbn, "--port", args.port, "--input-dir", str(build / "bin"), str(stage))


if __name__ == "__main__":
    main()
