"""Bilens laddnivå från Hyundai Bluelink, för displayen.

GET /api/bil           inloggning och Hyundais senast sparade värde. Väcker inte bilen.
GET /api/bil?prova=1   provar bara om Hyundais inloggningssida svarar. Skickar inga uppgifter.

Båda kräver rubriken X-Nyckel. Hemligheterna ligger som miljövariabler i Vercel.
Med BIL_TEST=1 behövs ingen nyckel. Använd det bara medan Vercels inloggningsskydd är på för alla adresser.
"""
import datetime as dt
import hmac
import json
import os
import time
from http.server import BaseHTTPRequestHandler
from urllib.parse import parse_qs, urlparse

import requests
from hyundai_kia_connect_api import VehicleManager
from hyundai_kia_connect_api.exceptions import (
    AuthenticationBlockedError,
    AuthenticationError,
    AuthenticationInvalidCredentialsError,
    ConsentRequiredError,
    RateLimitingError,
)

EUROPA, HYUNDAI = 1, 2
INLOGGNING = "https://idpconnect-eu.hyundai.com"

FEL = (  # den första som stämmer används
    (AuthenticationBlockedError, 502, "blockerad"),
    (ConsentRequiredError, 502, "villkor"),        # nya villkor ska godkännas i appen
    (AuthenticationInvalidCredentialsError, 502, "fel-inloggning"),
    (AuthenticationError, 502, "inloggning"),
    (RateLimitingError, 502, "for-manga-anrop"),
    (Exception, 502, "fel"),
)


def iso(t):
    return t.astimezone(dt.UTC).isoformat(timespec="seconds") if t else None


def prova():
    svar = requests.get(f"{INLOGGNING}/auth/api/v1/accounts/certs", timeout=15)
    return 200, {"status": svar.status_code, "nyckel": '"kid"' in svar.text}


def las():
    user, password = os.environ.get("BLUELINK_USER"), os.environ.get("BLUELINK_PASSWORD")
    if not user or not password:
        return 503, {"fel": "uppgifter-saknas"}
    vm = VehicleManager(region=EUROPA, brand=HYUNDAI, username=user, password=password, pin="", language="sv")
    vm.check_and_refresh_token()
    vm.update_all_vehicles_with_cached_state()
    for v in vm.vehicles.values():
        if v.ev_battery_percentage is not None:
            return 200, {
                "niva": v.ev_battery_percentage,
                "avlast": iso(v.last_updated_at),
                "ansluten": v.ev_battery_is_plugged_in,
                "laddar": v.ev_battery_is_charging,
                "modell": v.model,
            }
    return 502, {"fel": "ingen-laddniva", "bilar": len(vm.vehicles)}


def svara(path, nyckel):
    ratt = os.environ.get("BIL_NYCKEL", "")
    ok = bool(ratt) and hmac.compare_digest(nyckel.encode(), ratt.encode())
    if not ok and os.environ.get("BIL_TEST") != "1":
        return 401, {"fel": "nyckel"}
    start = time.monotonic()
    try:
        status, data = prova() if "prova" in parse_qs(urlparse(path).query) else las()
    except Exception as e:
        status, kod = next((s, k) for typ, s, k in FEL if isinstance(e, typ))
        # Bara feltypen: meddelandet kan innehålla kontouppgifter.
        data = {"fel": kod, "typ": type(e).__name__}
        print("bil:", data)
    data["ms"] = round((time.monotonic() - start) * 1000)
    return status, data


class handler(BaseHTTPRequestHandler):
    def do_GET(self):
        status, data = svara(self.path, self.headers.get("X-Nyckel", ""))
        body = json.dumps(data, ensure_ascii=False).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)
