import datetime
import email
from email.header import decode_header
import imaplib
import json
import os
import re
import shutil
import sqlite3
import subprocess
import time
from pathlib import Path
from flask import Flask, jsonify, request
import requests


def load_env_file(env_path: Path) -> None:
    if not env_path.exists():
        return
    for raw_line in env_path.read_text(encoding="utf-8").splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, val = line.split("=", 1)
        key = key.strip()
        val = val.strip().strip('"').strip("'")
        if key and key not in os.environ:
            os.environ[key] = val


CONFIG_DIR = Path.home() / ".config" / "esp-dashboard"
load_env_file(Path(".env"))
load_env_file(CONFIG_DIR / ".env")

app = Flask(__name__)

# --- RUTAS Y CONFIGURACION ---
PROJECTS_DIR = Path(os.path.expanduser(os.getenv("PROJECTS_DIR", "~/proyectos")))
OPENCODE_DIR = Path(os.path.expanduser(os.getenv("OPENCODE_DIR", "~/.local/share/opencode")))
SERVER_HOST = os.getenv("SERVER_HOST", "0.0.0.0")
SERVER_PORT = int(os.getenv("SERVER_PORT", "5000"))

# --- GMAIL IMAP ---
IMAP_HOST = os.getenv("IMAP_HOST", "imap.gmail.com")
IMAP_USER = os.getenv("IMAP_USER", "")
IMAP_PASS = os.getenv("IMAP_PASS", "")

# --- GOOGLE CALENDAR (.ics) ---
GOOGLE_CAL_ICS_URL = os.getenv("GOOGLE_CAL_ICS_URL", "")
CAL_CACHE_TTL = int(os.getenv("CAL_CACHE_TTL", "45"))
_cal_cache = {"ts": 0.0, "data": {"today_count": "0", "next": "Sin eventos", "time": "--:--", "alert": False}}

# --- CLIMA (Playas, Guayas) ---
WEATHER_LAT = float(os.getenv("WEATHER_LAT", "-2.6319"))
WEATHER_LON = float(os.getenv("WEATHER_LON", "-80.3881"))
WEATHER_CACHE_TTL = int(os.getenv("WEATHER_CACHE_TTL", "600"))
_weather_cache = {
    "ts": 0.0,
    "data": {"temp": "--C", "desc": "Sin datos", "sub": "--", "icon": "clear"},
}

# --- CORREO ---
MAIL_CACHE_TTL = int(os.getenv("MAIL_CACHE_TTL", "45"))
_mail_cache = {
    "ts": 0.0,
    "data": {"unread": "0", "today": "0", "sender": "Nadie", "top": "Sin correos"},
}


def decode_mime_words(raw_val: str) -> str:
    if not raw_val:
        return ""
    parts = decode_header(raw_val)
    out = []
    for text, enc in parts:
        if isinstance(text, bytes):
            out.append(text.decode(enc or "utf-8", errors="ignore"))
        else:
            out.append(str(text))
    return "".join(out).strip()


def format_compact_tokens(n: int) -> str:
    if n >= 1_000_000:
        return f"{n / 1_000_000:.1f}M"
    if n >= 1_000:
        return f"{round(n / 1_000)}k"
    return str(max(0, n))


def get_projects() -> list[str]:
    if not PROJECTS_DIR.exists():
        return []
    return [
        p.name for p in sorted(PROJECTS_DIR.iterdir())
        if p.is_dir() and not p.name.startswith(".")
    ][:6]


def get_opencode_stats() -> dict:
    """Busca tablas con datos reales en opencode.db; devuelve 0 si aun no hay mensajes."""
    db_path = OPENCODE_DIR / "opencode.db"
    model_name = "Sin datos"
    tokens_total = 0

    if db_path.exists():
        try:
            uri = f"file:{db_path}?mode=ro"
            with sqlite3.connect(uri, uri=True, timeout=2.0) as conn:
                cur = conn.cursor()
                for (tbl,) in cur.execute("SELECT name FROM sqlite_master WHERE type='table'"):
                    cnt = cur.execute(f"SELECT COUNT(*) FROM {tbl}").fetchone()[0]
                    if cnt == 0:
                        continue
                    if any(k in tbl.lower() for k in ("msg", "message", "session", "part")):
                        sample = cur.execute(f"SELECT * FROM {tbl} ORDER BY rowid DESC LIMIT 1").fetchone()
                        if sample:
                            for val in sample:
                                if isinstance(val, str) and "token" in val.lower() and val.strip().startswith("{"):
                                    try:
                                        obj = json.loads(val)
                                        t = obj.get("tokens")
                                        if isinstance(t, dict):
                                            tokens_total += int(t.get("input", 0) or 0) + int(t.get("output", 0) or 0)
                                        if obj.get("modelID"):
                                            model_name = str(obj["modelID"])
                                    except Exception:
                                        pass
        except Exception:
            pass

    ctx_pct = f"{min(100, round((tokens_total / 200_000) * 100))}%" if tokens_total > 0 else "0%"
    return {
        "tokens": format_compact_tokens(tokens_total),
        "context": ctx_pct,
        "model": model_name,
        "projects": get_projects(),
    }


def get_mail_status() -> dict:
    now = time.time()
    if now - _mail_cache["ts"] < MAIL_CACHE_TTL:
        return _mail_cache["data"]

    if not IMAP_USER or not IMAP_PASS or IMAP_PASS == "PON_AQUI_TU_APP_PASSWORD":
        return {"unread": "0", "today": "0", "sender": "Configura", "top": "Falta AppPass"}

    try:
        with imaplib.IMAP4_SSL(IMAP_HOST, 993, timeout=6) as mail:
            mail.login(IMAP_USER, IMAP_PASS)
            mail.select("INBOX", readonly=True)

            st_unseen, data_unseen = mail.search(None, "UNSEEN")
            unseen_ids = data_unseen[0].split() if st_unseen == "OK" and data_unseen[0] else []

            months = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"]
            dt_now = datetime.datetime.now()
            imap_today = f"{dt_now.day:02d}-{months[dt_now.month - 1]}-{dt_now.year}"
            st_today, data_today = mail.search(None, f'(SINCE "{imap_today}")')
            today_ids = data_today[0].split() if st_today == "OK" and data_today[0] else []

            target_id = unseen_ids[-1] if unseen_ids else (today_ids[-1] if today_ids else None)
            top_subject = "Buzon al dia"
            top_sender = "Sin nuevos"

            if target_id:
                _, msg_data = mail.fetch(target_id, "(BODY.PEEK[HEADER.FIELDS (SUBJECT FROM)])")
                if msg_data and msg_data[0] and isinstance(msg_data[0], tuple):
                    raw_hdr = msg_data[0][1].decode("utf-8", errors="ignore")
                    parsed = email.message_from_string(raw_hdr)
                    subj = decode_mime_words(parsed.get("Subject", ""))
                    frm = decode_mime_words(parsed.get("From", ""))
                    sender_clean = re.sub(r"<[^>]+>", "", frm).replace('"', "").strip() or frm
                    if subj:
                        top_subject = subj[:21]
                    if sender_clean:
                        top_sender = sender_clean[:21]

            result = {
                "unread": str(len(unseen_ids)),
                "today": str(len(today_ids)),
                "sender": top_sender,
                "top": top_subject,
            }
            _mail_cache["ts"] = now
            _mail_cache["data"] = result
            return result
    except Exception as exc:
        return {"unread": "!", "today": "0", "sender": "Error IMAP", "top": str(exc)[:21]}


def get_calendar_status() -> dict:
    now_ts = time.time()
    if now_ts - _cal_cache["ts"] < CAL_CACHE_TTL:
        return _cal_cache["data"]

    if not GOOGLE_CAL_ICS_URL:
        return {"today_count": "0", "next": "Falta URL .ics", "time": "--:--", "alert": False}

    try:
        sep = "&" if "?" in GOOGLE_CAL_ICS_URL else "?"
        url_fresh = f"{GOOGLE_CAL_ICS_URL}{sep}_ts={int(now_ts)}"
        resp = requests.get(
            url_fresh,
            headers={"Cache-Control": "no-cache", "Pragma": "no-cache"},
            timeout=6,
        )
        resp.raise_for_status()
        content = resp.text

        now = datetime.datetime.now().astimezone()
        today_str = now.strftime("%Y%m%d")
        today_events = 0
        upcoming = []

        for block in content.split("BEGIN:VEVENT")[1:]:
            dt_match = re.search(r"DTSTART[^:]*:(\d{8}(?:T\d{6}Z?)?)", block)
            sum_match = re.search(r"SUMMARY[^:]*:([^\r\n]+)", block)
            if dt_match and sum_match:
                raw_dt = dt_match.group(1)
                title = sum_match.group(1).strip()

                if len(raw_dt) == 8:
                    dt = datetime.datetime.strptime(raw_dt, "%Y%m%d").replace(tzinfo=now.tzinfo)
                    time_lbl = "Todo dia"
                    is_timed = False
                elif raw_dt.endswith("Z"):
                    dt = datetime.datetime.strptime(raw_dt, "%Y%m%dT%H%M%SZ").replace(
                        tzinfo=datetime.timezone.utc
                    ).astimezone(now.tzinfo)
                    time_lbl = dt.strftime("%H:%M")
                    is_timed = True
                else:
                    dt = datetime.datetime.strptime(raw_dt, "%Y%m%dT%H%M%S").replace(tzinfo=now.tzinfo)
                    time_lbl = dt.strftime("%H:%M")
                    is_timed = True

                if dt.strftime("%Y%m%d") == today_str:
                    today_events += 1

                if dt >= now - datetime.timedelta(minutes=15):
                    upcoming.append((dt, title, time_lbl, is_timed))

        if upcoming:
            upcoming.sort(key=lambda x: x[0])
            next_dt, next_title, next_time, is_timed = upcoming[0]
            mins_to_event = (next_dt - now).total_seconds() / 60.0
            trigger_alert = bool(is_timed and -5 <= mins_to_event <= 15)
            res = {
                "today_count": str(today_events),
                "next": next_title[:21],
                "time": next_time,
                "alert": trigger_alert,
            }
        else:
            res = {
                "today_count": str(today_events),
                "next": "Agenda libre",
                "time": "--:--",
                "alert": False,
            }

        _cal_cache["ts"] = now_ts
        _cal_cache["data"] = res
        return res
    except Exception:
        return {"today_count": "!", "next": "Error Calendar", "time": "--:--", "alert": False}


def classify_weather_code(code: int) -> tuple[str, str]:
    if code in (95, 96, 99):
        return "Tormenta", "thunder"
    if code in (65, 67, 81, 82):
        return "Lluvia fuerte", "rain_heavy"
    if code in (51, 53, 55, 56, 57, 61, 63, 66, 80):
        return "Lluvia leve", "rain_light"
    if code in (1, 2, 3, 45, 48):
        return "Nublado", "clear"
    return "Despejado", "clear"


def get_weather_status() -> dict:
    now = time.time()
    if now - _weather_cache["ts"] < WEATHER_CACHE_TTL:
        return _weather_cache["data"]

    try:
        resp = requests.get(
            "https://api.open-meteo.com/v1/forecast",
            params={
                "latitude": WEATHER_LAT,
                "longitude": WEATHER_LON,
                "current": "temperature_2m,weather_code",
                "hourly": "precipitation_probability",
                "forecast_days": 1,
                "timezone": "auto",
            },
            timeout=5,
        )
        resp.raise_for_status()
        jdata = resp.json()
        current = jdata.get("current", {})
        temp = current.get("temperature_2m")
        code = int(current.get("weather_code", 0))

        curr_hour = datetime.datetime.now().hour
        probs = jdata.get("hourly", {}).get("precipitation_probability", [])
        next_3h_probs = probs[curr_hour : curr_hour + 3] if len(probs) > curr_hour else []
        max_prob = max(next_3h_probs) if next_3h_probs else 0

        if temp is not None:
            desc, icon = classify_weather_code(code)
            data = {
                "temp": f"{round(float(temp))}C",
                "desc": desc,
                "sub": f"Lluvia 3h: {max_prob}%",
                "icon": icon,
            }
            _weather_cache["ts"] = now
            _weather_cache["data"] = data
            return data
    except Exception:
        pass

    return _weather_cache["data"]


def get_media_status() -> dict:
    if not shutil.which("playerctl"):
        return {"playing": False, "state": "Sin playerctl", "title": "Instala playerctl", "artist": ""}

    try:
        st = subprocess.run(["playerctl", "status"], capture_output=True, text=True, timeout=1.5)
        state = st.stdout.strip()
        if state not in ("Playing", "Paused"):
            return {"playing": False, "state": "Detenido", "title": "Sin reproduccion", "artist": ""}

        meta = subprocess.run(
            ["playerctl", "metadata", "--format", "{{title}}|||{{artist}}"],
            capture_output=True,
            text=True,
            timeout=1.5,
        )
        parts = meta.stdout.strip().split("|||")
        title = (parts[0] if len(parts) > 0 and parts[0] else "Reproduciendo")[:21]
        artist = (parts[1] if len(parts) > 1 and parts[1] else "")[:21]
        return {
            "playing": state == "Playing",
            "state": "Reproduciendo" if state == "Playing" else "Pausado",
            "title": title,
            "artist": artist,
        }
    except Exception:
        return {"playing": False, "state": "Detenido", "title": "Sin reproduccion", "artist": ""}


def launch_desktop(cmd_list: list[str]) -> None:
    env = os.environ.copy()
    env.setdefault("DISPLAY", ":0")
    uid = os.getuid()
    env.setdefault("XDG_RUNTIME_DIR", f"/run/user/{uid}")
    subprocess.Popen(cmd_list, env=env)


def open_in_terminal(cwd: Path, command: str) -> None:
    target_dir = cwd if cwd.exists() else Path.home()
    if shutil.which("gnome-terminal"):
        launch_desktop(["gnome-terminal", "--working-directory", str(target_dir), "--", "bash", "-lc", f"{command}; exec bash"])
    elif shutil.which("x-terminal-emulator"):
        launch_desktop(["x-terminal-emulator", "-e", f"cd '{target_dir}' && {command}; exec bash"])
    else:
        launch_desktop(["bash", "-lc", f"cd '{target_dir}' && {command}"])


@app.get("/status")
def status():
    return jsonify({
        "opencode": get_opencode_stats(),
        "mail": get_mail_status(),
        "calendar": get_calendar_status(),
        "weather": get_weather_status(),
        "media": get_media_status(),
    })


@app.get("/action")
def action():
    view = request.args.get("view", "").strip()
    item = request.args.get("item", "").strip()

    if view == "opencode":
        proj_path = PROJECTS_DIR / item if item and item != "default" else PROJECTS_DIR
        open_in_terminal(proj_path, "opencode")
        return jsonify({"ok": True, "opened": str(proj_path)})
    if view == "mail":
        launch_desktop(["xdg-open", "https://mail.google.com"])
        return jsonify({"ok": True, "opened": "mail"})
    if view == "calendar":
        launch_desktop(["xdg-open", "https://calendar.google.com"])
        return jsonify({"ok": True, "opened": "calendar"})
    if view == "weather":
        launch_desktop(["xdg-open", "https://www.google.com/search?q=clima+playas+ecuador"])
        return jsonify({"ok": True, "opened": "weather"})
    if view == "media":
        cmd = item if item in ("play-pause", "next", "previous") else "play-pause"
        if shutil.which("playerctl"):
            subprocess.run(["playerctl", cmd], timeout=1.5)
        return jsonify({"ok": True, "action": cmd})

    return jsonify({"ok": False, "error": "unknown view"}), 400


if __name__ == "__main__":
    app.run(host=SERVER_HOST, port=SERVER_PORT, threaded=True)
