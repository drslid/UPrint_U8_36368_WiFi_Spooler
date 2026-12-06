"""Compare les octets sortants de deux captures USB de la UPrint U8."""

import argparse
import hashlib
import re
import sys
from pathlib import Path


def read_payload(path):
    """Une ligne par transfert de données, sans métadonnées USB."""
    data = bytearray()
    packets = 0
    with path.open(encoding="utf-8-sig") as source:
        for line_num, line in enumerate(source, start=1):
            line = line.strip()
            if not line:
                continue
            if not re.fullmatch(r"[0-9A-Fa-f]{2}(?:[ :\t]?[0-9A-Fa-f]{2})*", line):
                raise ValueError(f"{path}, ligne {line_num} : charge hexadécimale invalide")
            data.extend(bytes.fromhex(line.replace(":", " ")))
            packets += 1
    if not packets:
        raise ValueError(f"{path} : aucun transfert de données")
    return data, packets


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("premier", type=Path, help="Premier export USB hexadécimal")
    parser.add_argument("second", type=Path, help="Second export USB hexadécimal")
    args = parser.parse_args(argv)
    try:
        first, first_count = read_payload(args.premier)
        second, second_count = read_payload(args.second)
    except (OSError, ValueError) as exc:
        print(exc, file=sys.stderr)
        return 2
    for label, data, count in ((args.premier.name, first, first_count), (args.second.name, second, second_count)):
        print(f"{label} : {count} transfert(s), {len(data)} octets, SHA-256 {hashlib.sha256(data).hexdigest()}")
    if first == second:
        print("Les charges utiles sélectionnées sont identiques pour ce motif.")
        return 0
    offset = next((i for i, (a, b) in enumerate(zip(first, second)) if a != b), min(len(first), len(second)))
    print(f"Premier écart à l’octet {offset} (origine 0).")
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
