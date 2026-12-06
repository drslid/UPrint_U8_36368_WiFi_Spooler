"""Ouvre l’installateur sur ce PC. Web Serial fonctionne sur localhost dans Chrome et Edge."""

import argparse
import functools
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import webbrowser


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8736, help="Port TCP local, 0 pour un port libre")
    parser.add_argument("--no-browser", action="store_true")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1] / "installer"
    if not (root / "firmware" / "manifest.json").is_file() or not (root / "index.html").is_file():
        parser.error("Installateur incomplet. Extraire le dépôt complet et ses fichiers de firmware.")
    handler = functools.partial(SimpleHTTPRequestHandler, directory=str(root))
    server = ThreadingHTTPServer(("127.0.0.1", args.port), handler)
    with server:
        url = f"http://127.0.0.1:{server.server_port}/"
        print(f"Installateur UPrint U8 : {url}\nOuvrez cette adresse dans Chrome ou Edge. Ctrl+C pour arrêter.", flush=True)
        if not args.no_browser:
            webbrowser.open(url)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
