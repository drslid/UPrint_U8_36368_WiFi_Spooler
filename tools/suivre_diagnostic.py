"""Archive le journal du C6 par Wi-Fi. Ctrl+C pour terminer."""

import argparse
from datetime import datetime
import json
from pathlib import Path
import sys
import time
from urllib.error import URLError
from urllib.parse import urlencode
from urllib.request import urlopen


def collect(url, duration, output):
    boot = None
    after = 0
    offline = False
    started = time.monotonic()

    def write(message):
        stamp = datetime.now().astimezone().isoformat(timespec="seconds")
        line = f"{stamp} {message}"
        print(line, flush=True)
        if output:
            print(line, file=output, flush=True)

    write(f"Lecture de {url}/api/debug/events")
    while duration is None or time.monotonic() - started < duration:
        params = {"after": after}
        if boot:
            params["boot"] = boot
        try:
            with urlopen(f"{url}/api/debug/events?{urlencode(params)}", timeout=5) as response:
                page = json.load(response)
            if offline:
                write("Communication avec le C6 rétablie.")
                offline = False
            if page["bootId"] != boot:
                boot = page["bootId"]
                after = 0
                write(f"Démarrage {boot} · firmware {page['firmwareId']} · reset {page['reset']} "
                      f"({page['resetCode']}) · mémoire libre {page['freeHeap']} octets")
            if page["lost"]:
                write(f"{page['lost']} événement(s) antérieur(s) déjà sorti(s) du journal du C6.")
            for event in page["events"]:
                write(f"{boot} #{event['seq']} {event['line']}")
                after = event["seq"]
            if after < page["latest"] and page["events"]:
                continue
        except (OSError, URLError, ValueError, KeyError) as error:
            if not offline:
                write(f"Lecture interrompue ({error}). Nouvelle tentative dans 2 s.")
                offline = True
        time.sleep(2)
    return 0 if boot else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("url", help="Adresse de la carte, par exemple http://192.168.1.76")
    parser.add_argument("--output", type=Path, help="Fichier texte UTF-8 à compléter")
    parser.add_argument("--duration", type=int, help="Durée en secondes, sinon jusqu’à Ctrl+C")
    args = parser.parse_args()
    if args.duration is not None and args.duration < 1:
        parser.error("--duration doit être positif")
    # Keep console output usable on Windows even when its legacy encoding is active.
    sys.stdout.reconfigure(errors="replace")
    archive = args.output.open("a", encoding="utf-8") if args.output else None
    try:
        return collect(args.url.rstrip("/"), args.duration, archive)
    except KeyboardInterrupt:
        return 0
    finally:
        if archive:
            archive.close()


if __name__ == "__main__":
    raise SystemExit(main())
