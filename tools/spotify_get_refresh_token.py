"""Ambil Spotify refresh token untuk Trackify (Fase 5).

Cukup dijalankan SEKALI di laptop. Hasilnya (refresh token) dimasukkan ke include/secrets.h.

Prasyarat:
  - Sudah membuat app di https://developer.spotify.com/dashboard
  - Redirect URI app tersebut diisi PERSIS: http://127.0.0.1:8888/callback

Cara pakai:
  python tools/spotify_get_refresh_token.py

Hanya memakai Python standard library (tidak perlu pip install).
"""

import base64
import getpass
import http.server
import json
import secrets
import sys
import urllib.error
import urllib.parse
import urllib.request
import webbrowser

REDIRECT_HOST = "127.0.0.1"
REDIRECT_PORT = 8888
REDIRECT_URI = f"http://{REDIRECT_HOST}:{REDIRECT_PORT}/callback"
SCOPES = "user-read-playback-state user-modify-playback-state user-read-currently-playing"


def wait_for_callback(expected_state):
    """Jalankan server lokal sebentar untuk menangkap ?code=... dari Spotify."""
    result = {}

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            parsed = urllib.parse.urlparse(self.path)
            if parsed.path != "/callback":
                self.send_response(404)
                self.end_headers()
                return
            params = urllib.parse.parse_qs(parsed.query)
            result.update({key: values[0] for key, values in params.items()})

            ok = "code" in result and result.get("state") == expected_state
            message = ("Berhasil! Kembali ke terminal untuk melihat refresh token."
                       if ok else "Gagal. Lihat pesan di terminal.")
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.end_headers()
            self.wfile.write(f"<h2>Trackify</h2><p>{message}</p>".encode("utf-8"))

        def log_message(self, *args):
            pass  # jangan cetak log request (berisi authorization code)

    server = http.server.HTTPServer((REDIRECT_HOST, REDIRECT_PORT), Handler)
    try:
        while "code" not in result and "error" not in result:
            server.handle_request()
    finally:
        server.server_close()
    return result


def exchange_code(client_id, client_secret, code):
    basic = base64.b64encode(f"{client_id}:{client_secret}".encode()).decode()
    body = urllib.parse.urlencode({
        "grant_type": "authorization_code",
        "code": code,
        "redirect_uri": REDIRECT_URI,
    }).encode()
    request = urllib.request.Request(
        "https://accounts.spotify.com/api/token",
        data=body,
        headers={
            "Authorization": f"Basic {basic}",
            "Content-Type": "application/x-www-form-urlencoded",
        },
    )
    with urllib.request.urlopen(request, timeout=15) as response:
        return json.load(response)


def main():
    print("=== Trackify: ambil Spotify refresh token ===")
    print(f"Pastikan Redirect URI di Spotify Dashboard = {REDIRECT_URI}\n")

    client_id = input("Client ID     : ").strip()
    client_secret = getpass.getpass("Client Secret : ").strip()  # tidak ditampilkan di layar
    if not client_id or not client_secret:
        sys.exit("Client ID dan Client Secret wajib diisi.")

    state = secrets.token_urlsafe(16)
    auth_url = "https://accounts.spotify.com/authorize?" + urllib.parse.urlencode({
        "client_id": client_id,
        "response_type": "code",
        "redirect_uri": REDIRECT_URI,
        "scope": SCOPES,
        "state": state,
    })

    print("\nMembuka browser untuk login Spotify...")
    print("Kalau browser tidak terbuka, buka link ini secara manual:\n")
    print(auth_url + "\n")
    webbrowser.open(auth_url)

    result = wait_for_callback(state)
    if "error" in result:
        sys.exit(f"Spotify menolak otorisasi: {result['error']}")
    if result.get("state") != state:
        sys.exit("Parameter state tidak cocok, proses dibatalkan.")

    try:
        tokens = exchange_code(client_id, client_secret, result["code"])
    except urllib.error.HTTPError as err:
        sys.exit(f"Gagal menukar code (HTTP {err.code}): {err.read().decode(errors='replace')}")

    refresh_token = tokens.get("refresh_token")
    if not refresh_token:
        sys.exit(f"Respons tidak berisi refresh_token: {tokens}")

    print("\nBerhasil! Salin baris berikut ke include/secrets.h:\n")
    print(f'#define SPOTIFY_REFRESH_TOKEN "{refresh_token}"\n')
    print("JANGAN commit / bagikan token ini.")


if __name__ == "__main__":
    main()
