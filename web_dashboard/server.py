# AI-assisted: Antigravity, 2026-12-21; đã kiểm chứng: kiểm tra cú pháp py_compile & chạy thử SSE/SQLite/MQTT
"""
Smart Home Web App Server (HTTP + SSE + SQLite + MQTT)
- Đọc dữ liệu từ topic: nhom_iot/smarthome/telemetry
- Gửi lệnh điều khiển tới: nhom_iot/smarthome/cmd
- Tự động lưu lịch sử vào SQLite (web_dashboard/smarthome.db) -> Rubric 5.2
- Mở trình duyệt: http://localhost:8080
"""

import csv
import hmac
import io
import json
import os
import queue
import socket
import sqlite3
import threading
import time
import urllib.parse
import urllib.request
import zipfile
from html import escape as xml_escape
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import paho.mqtt.client as mqtt

BASE_DIR = Path(__file__).resolve().parent
INDEX_PATH = BASE_DIR / "index.html"
DB_PATH = BASE_DIR / "smarthome.db"
TG_CFG_PATH = BASE_DIR / "telegram_config.json"

HTTP_PORT = int(os.environ.get("HTTP_PORT", "8080"))
MQTT_BROKER = os.environ.get("MQTT_BROKER", "127.0.0.1")
MQTT_PORT = int(os.environ.get("MQTT_PORT", "1883"))
MQTT_USER = os.environ.get("MQTT_USER")  # Đặt biến môi trường nếu bật xác thực Mosquitto
MQTT_PASS = os.environ.get("MQTT_PASS")
WEB_PIN = os.environ.get("WEB_PIN", "").strip()  # Tùy chọn: đặt PIN bảo vệ POST /api/*
TOPIC_TELEMETRY = "nhom_iot/smarthome/telemetry"
TOPIC_CMD = "nhom_iot/smarthome/cmd"

rate_lock = threading.Lock()
rate_buckets: dict[str, list[float]] = {}
RATE_LIMIT_MAX = 15
RATE_LIMIT_WINDOW_S = 5.0

state_lock = threading.Lock()
db_lock = threading.Lock()
sse_clients: list[queue.Queue] = []

state = {
    "esp_online": False,
    "mode": "auto",
    "armed": True,
    "temp_c": 0.0,
    "hum_pct": 0.0,
    "dht_ok": False,
    "ldr_raw": 0,
    "ldr_pct": 0,
    "is_dark": False,
    "pir_motion": False,
    "pir_state": "warmup",
    "pir_stuck": False,
    "light_on": False,
    "relay_on": False,
    "led3_on": False,
    "hotel_mode": False,
    "room_state": "vacant",
    "rfid_ok": False,
    "rfid_learn": False,
    "card_present": False,
    "grace_s": 0,
    "rfid_uid": "",
    "uid1": "",
    "uid2": "",
    "rfid_room_code": "",
    "rfid_card_name": "",
    "rfid_event": "",
    "r": 255,
    "g": 220,
    "b": 180,
    "buzzer": False,
    "alarm_heat": False,
    "alarm_pir": False,
    "time_str": "--:--",
    "night_sched": False,
    "auto_reason": "OFF",
    "sched_enabled": True,
    "on_h": 18,
    "on_m": 0,
    "off_h": 6,
    "off_m": 0,
    "ldr_dark": 35,
    "ldr_bright": 50,
    "ldr_dk_raw": 4095,
    "ldr_br_raw": 0,
    "auto_need_pir": True,
    "auto_led1": True,
    "auto_led2": False,
    "auto_led3": False,
    "tg_enabled": False,
    "rssi": 0,
    "uptime_s": 0,
    "last_seen": 0.0,
}

last_db_save = 0.0
last_sse_emit = 0.0
last_tg_alert: dict[str, float] = {}
TG_COOLDOWN_S = 60.0
tg_prev_flags = {
    "heat": False,
    "dht_err": False,
    "pir_stuck": False,
    "offline": False,
    "rfid_event": "",
}
tg_update_offset = 0


def get_lan_ip() -> str:
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        ip = s.getsockname()[0]
        s.close()
        return ip
    except Exception:
        return "127.0.0.1"


LAN_IP = get_lan_ip()
PHONE_URL = f"http://{LAN_IP}:{HTTP_PORT}"

APP_MANIFEST = json.dumps({
    "name": "SmartHotel IoT — ESP32-S3",
    "short_name": "SmartHotel",
    "description": "Hệ thống Quản lý & Điều khiển Phòng Khách sạn Thông minh bằng Thẻ từ RFID (076275)",
    "start_url": "/",
    "display": "standalone",
    "background_color": "#ffffff",
    "theme_color": "#ffffff",
    "icons": [{"src": "/icon.svg", "sizes": "any", "type": "image/svg+xml"}],
}, ensure_ascii=False).encode("utf-8")

APP_ICON_SVG = (
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 128 128">'
    '<rect width="128" height="128" rx="28" fill="#0f172a"/>'
    '<path d="M64 26L22 58h12v40h22V74h16v24h22V58h12L64 26z" fill="#06b6d4"/>'
    '<circle cx="64" cy="54" r="9" fill="#fde047"/></svg>'
).encode("utf-8")


def load_tg_config() -> dict:
    cfg = {
        "bot_token": os.environ.get("TELEGRAM_BOT_TOKEN", ""),
        "chat_id": os.environ.get("TELEGRAM_CHAT_ID", ""),
        "enabled": False,
    }
    if TG_CFG_PATH.exists():
        try:
            data = json.loads(TG_CFG_PATH.read_text(encoding="utf-8"))
            cfg["bot_token"] = str(data.get("bot_token", cfg["bot_token"])).strip()
            cfg["chat_id"] = str(data.get("chat_id", cfg["chat_id"])).strip()
            cfg["enabled"] = bool(data.get("enabled", False))
        except Exception:
            pass
    with state_lock:
        state["tg_enabled"] = bool(cfg["enabled"] and cfg["bot_token"] and cfg["chat_id"])
    return cfg


def format_status_html(title: str, snap: dict, note: str = "") -> str:
    temp_txt = f"{snap.get('temp_c', 0.0):.1f}°C" if snap.get("dht_ok") else "LỖI DHT11"
    hum_txt = f"{snap.get('hum_pct', 0.0):.0f}%" if snap.get("dht_ok") else "--"
    ldr_pct = snap.get("ldr_pct", 0)
    ldr_lvl = "TỐI" if snap.get("is_dark") else ("SÁNG" if ldr_pct >= 65 else "VỪA")
    light_txt = f"BẬT ({snap.get('auto_reason', 'ON')})" if snap.get("light_on") else "TẮT"
    pir_txt = "PHÁT HIỆN" if snap.get("pir_motion") else ("KẸT!" if snap.get("pir_stuck") else "Yên tĩnh")
    mode_txt = "AUTO" if snap.get("mode") == "auto" else "MANUAL"
    arm_txt = "BẬT" if snap.get("armed") else "TẮT"
    uptime_s = int(snap.get("uptime_s", 0))
    up_txt = f"{uptime_s // 60}p{uptime_s % 60:02d}s"
    lines = [
        f"<b>{title}</b>",
        "━━━━━━━━━━━━━━━━━━",
        f"🌡 Nhiệt độ: <b>{temp_txt}</b> | 💧 Độ ẩm: <b>{hum_txt}</b>",
        f"☀️ Ánh sáng: <b>{ldr_pct}%</b> ({ldr_lvl}, raw <code>{snap.get('ldr_raw', 0)}</code>)",
        f"💡 Đèn RGB: <b>{light_txt}</b> | Chế độ: <b>{mode_txt}</b>",
        f"🚶 PIR: <b>{pir_txt}</b> | Chống trộm: <b>{arm_txt}</b>",
        f"🕒 {snap.get('time_str', '--:--')} | 📶 {snap.get('rssi', 0)} dBm | ⏱ {up_txt}",
    ]
    if note:
        lines.append(f"\n<i>{note}</i>")
    return "\n".join(lines)


def send_telegram_async(text: str, alert_key: str | None = None, force: bool = False):
    cfg = load_tg_config()
    if not force and not cfg["enabled"]:
        return
    token, chat_id = cfg["bot_token"], cfg["chat_id"]
    if not token or not chat_id or "DIEN_" in token:
        return
    now = time.time()
    if alert_key and not force:
        if now - last_tg_alert.get(alert_key, 0.0) < TG_COOLDOWN_S:
            return
        last_tg_alert[alert_key] = now

    def _worker():
        try:
            url = f"https://api.telegram.org/bot{token}/sendMessage"
            data = urllib.parse.urlencode({
                "chat_id": chat_id,
                "text": text,
                "parse_mode": "HTML",
                "disable_web_page_preview": "true",
            }).encode("utf-8")
            req = urllib.request.Request(url, data=data, method="POST")
            with urllib.request.urlopen(req, timeout=8) as resp:
                resp.read()
            broadcast_sse(f"Telegram sent: {text.splitlines()[0][:48]}")
        except Exception as exc:
            broadcast_sse(f"Telegram FAIL: {exc}")

    threading.Thread(target=_worker, daemon=True).start()


def publish_cmd(cmd: dict):
    try:
        mqtt_client.publish(TOPIC_CMD, json.dumps(cmd))
        broadcast_sse(f"CMD -> {json.dumps(cmd)}")
    except Exception:
        pass


def telegram_bot_loop():
    global tg_update_offset
    while True:
        cfg = load_tg_config()
        token, chat_id = cfg["bot_token"], cfg["chat_id"]
        if not cfg["enabled"] or not token or not chat_id or "DIEN_" in token:
            time.sleep(5)
            continue
        try:
            url = f"https://api.telegram.org/bot{token}/getUpdates?timeout=20&offset={tg_update_offset}"
            with urllib.request.urlopen(url, timeout=25) as resp:
                data = json.loads(resp.read().decode("utf-8"))
            if not data.get("ok"):
                time.sleep(3)
                continue
            for upd in data.get("result", []):
                tg_update_offset = upd["update_id"] + 1
                msg = upd.get("message") or {}
                sender_chat = str(msg.get("chat", {}).get("id", ""))
                if sender_chat != str(chat_id):
                    log_security_event("tg_unauthorized", f"chat_id={sender_chat}", "ignored")
                    continue  # Chi chap nhan lenh tu dung chu so huu
                txt = str(msg.get("text", "")).strip().lower().split()[0] if msg.get("text") else ""
                with state_lock:
                    rc, cn = get_rfid_card_info(state.get("rfid_uid", ""))
                    state["rfid_room_code"] = rc
                    state["rfid_card_name"] = cn
                    snap = dict(state)
                if txt == "/status":
                    send_telegram_async(format_status_html("🏠 TRẠNG THÁI SMART HOME", snap), force=True)
                elif txt == "/lighton":
                    publish_cmd({"mode": "manual", "light_on": True})
                    send_telegram_async("💡 Đã gửi lệnh <b>BẬT đèn RGB</b> (chế độ MANUAL).", force=True)
                elif txt == "/lightoff":
                    publish_cmd({"mode": "manual", "light_on": False})
                    send_telegram_async("🌙 Đã gửi lệnh <b>TẮT đèn RGB</b> (chế độ MANUAL).", force=True)
                elif txt == "/auto":
                    publish_cmd({"mode": "auto", "armed": True})
                    send_telegram_async("🤖 Đã chuyển về <b>chế độ TỰ ĐỘNG (AUTO)</b>.", force=True)
                elif txt == "/arm":
                    publish_cmd({"armed": True})
                    send_telegram_async("🛡 Đã <b>BẬT chống trộm</b>.", force=True)
                elif txt == "/disarm":
                    publish_cmd({"armed": False})
                    send_telegram_async("🔓 Đã <b>TẮT chống trộm</b>.", force=True)
                elif txt == "/relayon":
                    publish_cmd({"relay_on": True})
                    send_telegram_async("🔌 Đã gửi lệnh <b>BẬT Relay (quạt/tải)</b>.", force=True)
                elif txt == "/relayoff":
                    publish_cmd({"relay_on": False})
                    send_telegram_async("⛔ Đã gửi lệnh <b>TẮT Relay (quạt/tải)</b>.", force=True)
                elif txt == "/caldark":
                    publish_cmd({"ldr_cal": "dark"})
                    send_telegram_async(f"🌑 Đã lưu <b>mốc TỐI (0%)</b> tại raw <code>{snap.get('ldr_raw', 0)}</code>.", force=True)
                elif txt == "/calbright":
                    publish_cmd({"ldr_cal": "bright"})
                    send_telegram_async(f"☀️ Đã lưu <b>mốc SÁNG (100%)</b> tại raw <code>{snap.get('ldr_raw', 0)}</code>.", force=True)
                elif txt in ("/help", "/start"):
                    send_telegram_async(
                        "<b>🤖 SmartHome ESP32-S3 — Lệnh hỗ trợ</b>\n"
                        "/status — Xem trạng thái đầy đủ\n"
                        "/lighton — Bật đèn RGB\n"
                        "/lightoff — Tắt đèn RGB\n"
                        "/auto — Chuyển về AUTO\n"
                        "/arm | /disarm — Bật/tắt chống trộm\n"
                        "/relayon | /relayoff — Bật/tắt Relay (quạt/tải)\n"
                        "/caldark — Lưu mốc TỐI (0%)\n"
                        "/calbright — Lưu mốc SÁNG (100%)",
                        force=True,
                    )
        except Exception:
            time.sleep(5)


def watchdog_offline_loop():
    while True:
        time.sleep(5)
        with state_lock:
            seen = state["last_seen"]
            rc, cn = get_rfid_card_info(state.get("rfid_uid", ""))
            state["rfid_room_code"] = rc
            state["rfid_card_name"] = cn
            snap = dict(state)
        if seen <= 0:
            continue
        is_offline = (time.time() - seen) > 15.0
        if is_offline and not tg_prev_flags["offline"]:
            tg_prev_flags["offline"] = True
            send_telegram_async(
                format_status_html("📴 MẤT KẾT NỐI ESP32-S3", snap, "Không nhận được telemetry > 15 giây."),
                alert_key="offline",
                force=True,
            )
        elif not is_offline and tg_prev_flags["offline"]:
            tg_prev_flags["offline"] = False
            send_telegram_async(
                format_status_html("🟢 ESP32-S3 ĐÃ ONLINE TRỞ LẠI", snap),
                force=True,
            )


def init_db():
    with db_lock:
        conn = sqlite3.connect(DB_PATH)
        conn.execute(
            """
            CREATE TABLE IF NOT EXISTS telemetry (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                ts INTEGER NOT NULL,
                time_label TEXT NOT NULL,
                temp_c REAL,
                hum_pct REAL,
                ldr_pct INTEGER,
                pir_motion INTEGER,
                light_on INTEGER,
                alarm INTEGER
            )
            """
        )
        conn.execute(
            """
            CREATE TABLE IF NOT EXISTS security_events (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                ts INTEGER NOT NULL,
                time_label TEXT NOT NULL,
                event_type TEXT NOT NULL,
                source TEXT,
                detail TEXT
            )
            """
        )
        conn.execute(
            """
            CREATE TABLE IF NOT EXISTS rfid_logs (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                ts INTEGER NOT NULL,
                date_str TEXT NOT NULL,
                time_str TEXT NOT NULL,
                event_type TEXT NOT NULL,
                event_label TEXT NOT NULL,
                uid TEXT,
                room_state TEXT,
                mode TEXT,
                temp_c REAL,
                hum_pct REAL,
                ldr_pct INTEGER,
                led1 INTEGER,
                led2 INTEGER,
                led3 INTEGER,
                duration_s INTEGER,
                rssi INTEGER,
                note TEXT,
                room_code TEXT,
                card_name TEXT
            )
            """
        )
        conn.execute(
            """
            CREATE TABLE IF NOT EXISTS rfid_cards (
                uid TEXT PRIMARY KEY,
                room_code TEXT NOT NULL,
                card_name TEXT NOT NULL,
                updated_at TEXT NOT NULL
            )
            """
        )
        for col in ("room_code", "card_name"):
            try:
                conn.execute(f"ALTER TABLE rfid_logs ADD COLUMN {col} TEXT")
            except sqlite3.OperationalError:
                pass
        conn.commit()
        conn.close()


def get_rfid_card_info(uid: str) -> tuple[str, str]:
    u = str(uid or "").strip().upper()
    if not u:
        return "", ""
    with db_lock:
        try:
            conn = sqlite3.connect(DB_PATH)
            row = conn.execute("SELECT room_code, card_name FROM rfid_cards WHERE uid = ?", (u,)).fetchone()
            conn.close()
            if row:
                return str(row[0] or ""), str(row[1] or "")
        except Exception:
            pass
    return "", ""


def list_rfid_cards() -> list[dict]:
    with db_lock:
        try:
            conn = sqlite3.connect(DB_PATH)
            rows = conn.execute(
                "SELECT uid, room_code, card_name, updated_at FROM rfid_cards ORDER BY room_code ASC, uid ASC"
            ).fetchall()
            conn.close()
            return [{"uid": r[0], "room_code": r[1], "card_name": r[2], "updated_at": r[3]} for r in rows]
        except Exception:
            return []


def save_rfid_card(uid: str, room_code: str, card_name: str):
    u = str(uid or "").strip().upper()[:32]
    rc = str(room_code or "").strip()[:32]
    cn = str(card_name or "").strip()[:64]
    if not u:
        return
    with db_lock:
        conn = sqlite3.connect(DB_PATH)
        conn.execute(
            """
            INSERT INTO rfid_cards (uid, room_code, card_name, updated_at)
            VALUES (?, ?, ?, ?)
            ON CONFLICT(uid) DO UPDATE SET room_code=excluded.room_code, card_name=excluded.card_name, updated_at=excluded.updated_at
            """,
            (u, rc, cn, time.strftime("%Y-%m-%d %H:%M:%S")),
        )
        conn.commit()
        conn.close()


def delete_rfid_card(uid: str):
    u = str(uid or "").strip().upper()[:32]
    if not u:
        return
    with db_lock:
        conn = sqlite3.connect(DB_PATH)
        conn.execute("DELETE FROM rfid_cards WHERE uid = ?", (u,))
        conn.commit()
        conn.close()


RFID_EVENT_LABELS = {
    "checkin": "VÀO PHÒNG (Check-in)",
    "checkout": "RA PHÒNG (Check-out)",
    "denied": "THẺ LẠ BỊ TỪ CHỐI",
    "learned": "HỌC THẺ MỚI",
    "locked": "BẤM KHI CHƯA CÓ THẺ",
}


def log_rfid_event(ev: str, snap: dict, note: str = ""):
    ts = int(time.time())
    date_str = time.strftime("%Y-%m-%d", time.localtime(ts))
    time_str = time.strftime("%H:%M:%S", time.localtime(ts))
    uid = str(snap.get("rfid_uid") or "").strip().upper()
    room_code, card_name = get_rfid_card_info(uid)
    label = RFID_EVENT_LABELS.get(ev, ev.upper())
    duration_s = None
    with db_lock:
        try:
            conn = sqlite3.connect(DB_PATH)
            if ev == "checkout":
                row = conn.execute(
                    "SELECT ts FROM rfid_logs WHERE event_type = 'checkin' ORDER BY id DESC LIMIT 1"
                ).fetchone()
                if row and row[0]:
                    duration_s = max(0, ts - int(row[0]))
            conn.execute(
                """
                INSERT INTO rfid_logs (
                    ts, date_str, time_str, event_type, event_label, uid,
                    room_state, mode, temp_c, hum_pct, ldr_pct,
                    led1, led2, led3, duration_s, rssi, note, room_code, card_name
                ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
                """,
                (
                    ts, date_str, time_str, ev[:24], label, uid[:32],
                    str(snap.get("room_state") or ""),
                    str(snap.get("mode") or ""),
                    float(snap.get("temp_c") or 0.0) if snap.get("dht_ok") else None,
                    float(snap.get("hum_pct") or 0.0) if snap.get("dht_ok") else None,
                    int(snap.get("ldr_pct") or 0),
                    1 if snap.get("light_on") else 0,
                    1 if snap.get("relay_on") else 0,
                    1 if snap.get("led3_on") else 0,
                    duration_s,
                    int(snap.get("rssi") or 0),
                    note[:180],
                    room_code[:32],
                    card_name[:64],
                ),
            )
            conn.execute("DELETE FROM rfid_logs WHERE id NOT IN (SELECT id FROM rfid_logs ORDER BY id DESC LIMIT 1000)")
            conn.commit()
            conn.close()
        except Exception:
            pass


def fetch_rfid_logs(limit: int = 100) -> dict:
    with db_lock:
        try:
            conn = sqlite3.connect(DB_PATH)
            rows = conn.execute(
                """
                SELECT id, ts, date_str, time_str, event_type, event_label, uid,
                       room_state, mode, temp_c, hum_pct, ldr_pct,
                       led1, led2, led3, duration_s, rssi, note,
                       COALESCE(room_code, ''), COALESCE(card_name, '')
                FROM rfid_logs ORDER BY id DESC LIMIT ?
                """,
                (limit,),
            ).fetchall()
            stats_row = conn.execute(
                """
                SELECT
                    COUNT(*),
                    SUM(CASE WHEN event_type='checkin' THEN 1 ELSE 0 END),
                    SUM(CASE WHEN event_type='checkout' THEN 1 ELSE 0 END),
                    SUM(CASE WHEN event_type='denied' THEN 1 ELSE 0 END),
                    SUM(CASE WHEN event_type='locked' THEN 1 ELSE 0 END),
                    AVG(CASE WHEN event_type='checkout' AND duration_s IS NOT NULL THEN duration_s END)
                FROM rfid_logs
                """
            ).fetchone()
            conn.close()
            items = [
                {
                    "id": r[0], "ts": r[1], "date": r[2], "time": r[3],
                    "type": r[4], "label": r[5], "uid": r[6] or "--",
                    "room_state": r[7], "mode": (r[8] or "").upper(),
                    "temp_c": r[9], "hum_pct": r[10], "ldr_pct": r[11],
                    "led1": bool(r[12]), "led2": bool(r[13]), "led3": bool(r[14]),
                    "duration_s": r[15], "rssi": r[16], "note": r[17] or "",
                    "room_code": r[18] or "--", "card_name": r[19] or "Chưa gán tên",
                }
                for r in rows
            ]
            return {
                "items": items,
                "stats": {
                    "total": int(stats_row[0] or 0),
                    "checkin": int(stats_row[1] or 0),
                    "checkout": int(stats_row[2] or 0),
                    "denied": int(stats_row[3] or 0),
                    "locked": int(stats_row[4] or 0),
                    "avg_duration_s": round(float(stats_row[5]), 1) if stats_row[5] is not None else 0.0,
                },
            }
        except Exception:
            return {"items": [], "stats": {"total": 0, "checkin": 0, "checkout": 0, "denied": 0, "locked": 0, "avg_duration_s": 0.0}}


def _xlsx_col_name(idx: int) -> str:
    name = ""
    while idx > 0:
        idx, rem = divmod(idx - 1, 26)
        name = chr(65 + rem) + name
    return name


def _xlsx_sheet_xml(rows: list[list], header_style: int = 1) -> str:
    out = [
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>',
        '<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">',
        "<sheetData>",
    ]
    for r_idx, row in enumerate(rows, start=1):
        out.append(f'<row r="{r_idx}">')
        style_attr = f' s="{header_style}"' if r_idx == 1 else ""
        for c_idx, val in enumerate(row, start=1):
            ref = f"{_xlsx_col_name(c_idx)}{r_idx}"
            if val is None or val == "":
                out.append(f'<c r="{ref}"{style_attr}/>')
            elif isinstance(val, (int, float)) and not isinstance(val, bool):
                out.append(f'<c r="{ref}"{style_attr}><v>{val}</v></c>')
            else:
                txt = xml_escape(str(val))
                out.append(f'<c r="{ref}" t="inlineStr"{style_attr}><is><t>{txt}</t></is></c>')
        out.append("</row>")
    out.append("</sheetData></worksheet>")
    return "".join(out)


def build_rfid_xlsx() -> bytes:
    data = fetch_rfid_logs(1000)
    items = data["items"]
    st = data["stats"]

    detail_rows: list[list] = [[
        "STT", "Ngày", "Giờ", "Sự kiện", "Mã thẻ (UID)", "Mã phòng", "Tên thẻ / Khách", "Trạng thái phòng",
        "Thời gian ở (giây)", "Thời gian ở (mm:ss)", "Chế độ",
        "Nhiệt độ (°C)", "Độ ẩm (%)", "Ánh sáng (%)",
        "Đèn 1 (GPIO 7)", "Đèn 2 (GPIO 6)", "Đèn 3 (GPIO 39)",
        "Wi-Fi (dBm)", "Ghi chú chi tiết",
    ]]
    for idx, it in enumerate(items, start=1):
        dur = it["duration_s"]
        dur_fmt = f"{dur // 60:02d}p {dur % 60:02d}s" if dur is not None else ""
        detail_rows.append([
            idx,
            it["date"],
            it["time"],
            it["label"],
            it["uid"],
            it["room_code"],
            it["card_name"],
            it["room_state"],
            dur if dur is not None else "",
            dur_fmt,
            it["mode"],
            round(it["temp_c"], 1) if it["temp_c"] is not None else "ERR",
            round(it["hum_pct"], 0) if it["hum_pct"] is not None else "ERR",
            it["ldr_pct"],
            "BẬT" if it["led1"] else "TẮT",
            "BẬT" if it["led2"] else "TẮT",
            "BẬT" if it["led3"] else "TẮT",
            it["rssi"],
            it["note"],
        ])

    avg_s = int(round(st["avg_duration_s"]))
    summary_rows: list[list] = [
        ["Chỉ số thống kê RFID Hotel Keycard", "Giá trị", "Ghi chú"],
        ["Thời điểm xuất báo cáo", time.strftime("%Y-%m-%d %H:%M:%S"), "Giờ hệ thống"],
        ["Tổng số sự kiện đã ghi", st["total"], "Lưu trữ tối đa 1000 bản ghi gần nhất"],
        ["Số lượt VÀO PHÒNG (Check-in)", st["checkin"], "Đặt thẻ hợp lệ lên RC522"],
        ["Số lượt RA PHÒNG (Check-out)", st["checkout"], "Rút thẻ hết 10s đếm ngược"],
        ["Số lần THẺ LẠ BỊ TỪ CHỐI", st["denied"], "Cảnh báo thẻ không hợp lệ"],
        ["Số lần bấm khi chưa đặt thẻ", st["locked"], "Bảo mật khóa nút/app khi phòng trống"],
        ["Thời gian ở trung bình (giây)", st["avg_duration_s"], f"Tương đương {avg_s // 60:02d}p {avg_s % 60:02d}s"],
    ]

    content_types = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
        '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
        '<Default Extension="xml" ContentType="application/xml"/>'
        '<Override PartName="/xl/workbook.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"/>'
        '<Override PartName="/xl/worksheets/sheet1.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/>'
        '<Override PartName="/xl/worksheets/sheet2.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/>'
        '<Override PartName="/xl/styles.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml"/>'
        '</Types>'
    )
    rels = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
        '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="xl/workbook.xml"/>'
        '</Relationships>'
    )
    wb_rels = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
        '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/sheet1.xml"/>'
        '<Relationship Id="rId2" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/sheet2.xml"/>'
        '<Relationship Id="rId3" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles" Target="styles.xml"/>'
        '</Relationships>'
    )
    workbook = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<workbook xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main" '
        'xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships">'
        '<sheets>'
        '<sheet name="LichSu_RaVao_RFID" sheetId="1" r:id="rId1"/>'
        '<sheet name="TongHop_ThongKe" sheetId="2" r:id="rId2"/>'
        '</sheets></workbook>'
    )
    styles = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<styleSheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">'
        '<fonts count="2">'
        '<font><sz val="11"/><name val="Calibri"/></font>'
        '<font><b/><sz val="11"/><color rgb="FFFFFFFF"/><name val="Calibri"/></font>'
        '</fonts>'
        '<fills count="3">'
        '<fill><patternFill patternType="none"/></fill>'
        '<fill><patternFill patternType="gray125"/></fill>'
        '<fill><patternFill patternType="solid"><fgColor rgb="FF0284C7"/></patternFill></fill>'
        '</fills>'
        '<borders count="1"><border><left/><right/><top/><bottom/><diagonal/></border></borders>'
        '<cellStyleXfs count="1"><xf numFmtId="0" fontId="0" fillId="0" borderId="0"/></cellStyleXfs>'
        '<cellXfs count="2">'
        '<xf numFmtId="0" fontId="0" fillId="0" borderId="0" xfId="0"/>'
        '<xf numFmtId="0" fontId="1" fillId="2" borderId="0" xfId="0" applyFont="1" applyFill="1"/>'
        '</cellXfs></styleSheet>'
    )

    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("[Content_Types].xml", content_types)
        zf.writestr("_rels/.rels", rels)
        zf.writestr("xl/_rels/workbook.xml.rels", wb_rels)
        zf.writestr("xl/workbook.xml", workbook)
        zf.writestr("xl/styles.xml", styles)
        zf.writestr("xl/worksheets/sheet1.xml", _xlsx_sheet_xml(detail_rows, header_style=1))
        zf.writestr("xl/worksheets/sheet2.xml", _xlsx_sheet_xml(summary_rows, header_style=1))
    return buf.getvalue()


def log_security_event(event_type: str, source: str, detail: str):
    with db_lock:
        try:
            conn = sqlite3.connect(DB_PATH)
            conn.execute(
                "INSERT INTO security_events (ts, time_label, event_type, source, detail) VALUES (?, ?, ?, ?, ?)",
                (int(time.time()), time.strftime("%H:%M:%S"), event_type[:32], source[:64], detail[:160]),
            )
            conn.execute("DELETE FROM security_events WHERE id NOT IN (SELECT id FROM security_events ORDER BY id DESC LIMIT 200)")
            conn.commit()
            conn.close()
        except Exception:
            pass


def fetch_security_events(limit: int = 15) -> list[dict]:
    with db_lock:
        try:
            conn = sqlite3.connect(DB_PATH)
            rows = conn.execute(
                "SELECT time_label, event_type, source, detail FROM security_events ORDER BY id DESC LIMIT ?",
                (limit,),
            ).fetchall()
            conn.close()
            return [{"t": r[0], "type": r[1], "source": r[2], "detail": r[3]} for r in rows]
        except Exception:
            return []


def check_rate_limit(client_ip: str) -> bool:
    now = time.time()
    with rate_lock:
        hits = [t for t in rate_buckets.get(client_ip, []) if now - t < RATE_LIMIT_WINDOW_S]
        if len(hits) >= RATE_LIMIT_MAX:
            rate_buckets[client_ip] = hits
            return False
        hits.append(now)
        rate_buckets[client_ip] = hits
        return True


def validate_cmd(cmd: object) -> tuple[dict | None, str]:
    if not isinstance(cmd, dict):
        return None, "payload must be JSON object"
    clean: dict = {}
    for k, v in cmd.items():
        if k == "mode":
            if v not in ("auto", "manual"):
                return None, "invalid mode"
            clean[k] = v
        elif k in ("armed", "light_on", "relay_on", "led3_on", "hotel_mode", "rfid_learn", "rfid_clear", "buzzer", "sched_enabled", "auto_need_pir", "auto_led1", "auto_led2", "auto_led3"):
            if not isinstance(v, bool):
                return None, f"{k} must be bool"
            clean[k] = v
        elif k in ("r", "g", "b"):
            if not isinstance(v, int) or isinstance(v, bool) or not (0 <= v <= 255):
                return None, f"{k} out of range 0..255"
            clean[k] = v
        elif k in ("on_h", "off_h"):
            if not isinstance(v, int) or isinstance(v, bool) or not (0 <= v <= 23):
                return None, f"{k} out of range 0..23"
            clean[k] = v
        elif k in ("on_m", "off_m"):
            if not isinstance(v, int) or isinstance(v, bool) or not (0 <= v <= 59):
                return None, f"{k} out of range 0..59"
            clean[k] = v
        elif k == "ldr_dark":
            if not isinstance(v, int) or isinstance(v, bool) or not (5 <= v <= 90):
                return None, "ldr_dark out of range 5..90"
            clean[k] = v
        elif k == "ldr_bright":
            if not isinstance(v, int) or isinstance(v, bool) or not (10 <= v <= 98):
                return None, "ldr_bright out of range 10..98"
            clean[k] = v
        elif k in ("rfid_add", "rfid_remove"):
            if not isinstance(v, str):
                return None, f"{k} must be hex string"
            u = v.strip().upper()
            if not (4 <= len(u) <= 16) or any(ch not in "0123456789ABCDEF" for ch in u):
                return None, f"{k} invalid hex UID"
            clean[k] = u
        elif k == "ldr_cal":
            if v not in ("dark", "bright", "reset"):
                return None, "invalid ldr_cal"
            clean[k] = v
        elif k == "sim_hour":
            if not isinstance(v, int) or isinstance(v, bool) or not (-1 <= v <= 23):
                return None, "sim_hour out of range -1..23"
            clean[k] = v
        else:
            return None, f"disallowed key: {k}"
    if not clean:
        return None, "empty command"
    return clean, ""


def save_telemetry_db(snap: dict):
    global last_db_save
    now = time.time()
    if now - last_db_save < 4.0:
        return
    last_db_save = now
    if not snap.get("dht_ok"):
        return
    with db_lock:
        try:
            conn = sqlite3.connect(DB_PATH)
            conn.execute(
                "INSERT INTO telemetry (ts, time_label, temp_c, hum_pct, ldr_pct, pir_motion, light_on, alarm) "
                "VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
                (
                    int(now),
                    time.strftime("%H:%M:%S"),
                    snap["temp_c"],
                    snap["hum_pct"],
                    snap["ldr_pct"],
                    1 if snap["pir_motion"] else 0,
                    1 if snap["light_on"] else 0,
                    1 if (snap["alarm_heat"] or snap["alarm_pir"]) else 0,
                ),
            )
            conn.execute("DELETE FROM telemetry WHERE id NOT IN (SELECT id FROM telemetry ORDER BY id DESC LIMIT 1000)")
            conn.commit()
            conn.close()
        except Exception:
            pass


def fetch_history(limit: int = 40) -> list[dict]:
    with db_lock:
        try:
            conn = sqlite3.connect(DB_PATH)
            rows = conn.execute(
                "SELECT time_label, temp_c, hum_pct, ldr_pct, pir_motion, light_on, alarm "
                "FROM telemetry ORDER BY id DESC LIMIT ?",
                (limit,),
            ).fetchall()
            conn.close()
            rows.reverse()
            return [
                {
                    "t": r[0], "temp_c": r[1], "hum_pct": r[2], "ldr_pct": r[3],
                    "pir": bool(r[4]), "light": bool(r[5]), "alarm": bool(r[6]),
                }
                for r in rows
            ]
        except Exception:
            return []


def broadcast_sse(log_msg: str | None = None, force: bool = False):
    global last_sse_emit
    now = time.time()
    if not force and log_msg is None and (now - last_sse_emit < 0.08):
        return
    last_sse_emit = now
    with state_lock:
        state["esp_online"] = (now - state["last_seen"]) < 6.0
        snap = dict(state)
    payload = json.dumps({"state": snap, "log": log_msg})
    for q in list(sse_clients):
        try:
            q.put_nowait(payload)
        except Exception:
            pass


def start_mqtt():
    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="smarthome-web-app")
    if MQTT_USER and MQTT_PASS:
        client.username_pw_set(MQTT_USER, MQTT_PASS)

    def on_connect(c, userdata, flags, rc, props=None):
        c.subscribe(TOPIC_TELEMETRY)
        broadcast_sse(f"MQTT connected {MQTT_BROKER}:{MQTT_PORT} -> {TOPIC_TELEMETRY}")

    def on_message(c, userdata, msg):
        raw = msg.payload.decode("utf-8", errors="ignore")
        try:
            obj = json.loads(raw)
        except Exception:
            return
        with state_lock:
            state["last_seen"] = time.time()
            for k in (
                "mode", "armed", "temp_c", "hum_pct", "dht_ok", "ldr_raw", "ldr_pct",
                "is_dark", "pir_motion", "pir_state", "pir_stuck", "light_on",
                "relay_on", "led3_on", "hotel_mode", "room_state", "rfid_ok", "rfid_learn",
                "card_present", "grace_s", "rfid_uid", "uid1", "uid2", "rfid_event",
                "r", "g", "b", "buzzer", "alarm_heat", "alarm_pir",
                "time_str", "night_sched", "auto_reason",
                "sched_enabled", "on_h", "on_m", "off_h", "off_m",
                "ldr_dark", "ldr_bright", "ldr_dk_raw", "ldr_br_raw", "auto_need_pir",
                "auto_led1", "auto_led2", "auto_led3",
                "rssi", "uptime_s",
            ):
                if k in obj:
                    state[k] = obj[k]
            rc, cn = get_rfid_card_info(state.get("rfid_uid", ""))
            state["rfid_room_code"] = rc
            state["rfid_card_name"] = cn
            snap = dict(state)
        save_telemetry_db(snap)
        # Canh bao qua nhiet + bao hoi phuc
        if snap.get("alarm_heat"):
            tg_prev_flags["heat"] = True
            send_telegram_async(
                format_status_html("🔥 CẢNH BÁO QUÁ NHIỆT", snap, "Nhiệt độ vượt ngưỡng an toàn (≥ 35°C)!"),
                alert_key="heat",
            )
        elif tg_prev_flags["heat"]:
            tg_prev_flags["heat"] = False
            send_telegram_async(
                format_status_html("✅ ĐÃ HẾT QUÁ NHIỆT", snap, "Nhiệt độ đã hạ về mức an toàn."),
                force=True,
            )
        # Canh bao xam nhap PIR
        if snap.get("alarm_pir"):
            send_telegram_async(
                format_status_html("🚨 CẢNH BÁO XÂM NHẬP (PIR)", snap, "Gõ /disarm để tắt chống trộm tạm thời."),
                alert_key="pir",
            )
        # Canh bao loi DHT11 + bao khoi phuc
        if not snap.get("dht_ok"):
            tg_prev_flags["dht_err"] = True
            send_telegram_async(
                format_status_html("⚠️ LỖI CẢM BIẾN DHT11", snap, "Kiểm tra dây DATA (GPIO 4) và nguồn 3.3V."),
                alert_key="dht_err",
            )
        elif tg_prev_flags["dht_err"]:
            tg_prev_flags["dht_err"] = False
            send_telegram_async(
                format_status_html("✅ DHT11 ĐÃ KHÔI PHỤC", snap),
                force=True,
            )
        # Canh bao PIR ket HIGH
        if snap.get("pir_stuck"):
            tg_prev_flags["pir_stuck"] = True
            send_telegram_async(
                format_status_html("⚠️ CẢM BIẾN PIR BỊ KẸT HIGH", snap, "Kiểm tra dây OUT (GPIO 14) hoặc biến trở độ nhạy PIR."),
                alert_key="pir_stuck",
            )
        elif tg_prev_flags["pir_stuck"]:
            tg_prev_flags["pir_stuck"] = False
        # Su kien the tu khach san (RC522 Hotel Keycard)
        ev = str(snap.get("rfid_event") or "")
        if ev and ev != tg_prev_flags["rfid_event"]:
            tg_prev_flags["rfid_event"] = ev
            uid = snap.get("rfid_uid", "")
            rc = snap.get("rfid_room_code", "")
            cn = snap.get("rfid_card_name", "")
            room_tag = f" {rc}" + (f" ({cn})" if cn else "") if rc else ""
            if ev == "checkin":
                log_security_event("rfid_checkin", f"UID:{uid}", f"Cap dien phong{room_tag}")
                log_rfid_event("checkin", snap, f"Đặt thẻ {uid}{room_tag} — Cấp điện mở khóa phòng")
                send_telegram_async(format_status_html(f"🏨 CHECK-IN{room_tag} (Thẻ {uid})", snap, "Đã cấp điện và mở khóa điều khiển phòng."), force=True)
            elif ev == "checkout":
                log_security_event("rfid_checkout", f"UID:{uid}", f"Het 10s ngat dien{room_tag}")
                log_rfid_event("checkout", snap, f"Rút thẻ {uid}{room_tag} hết 10s đếm ngược — Ngắt điện phòng")
                send_telegram_async(format_status_html(f"🚪 CHECK-OUT{room_tag} (Đã rút thẻ)", snap, "Đã ngắt điện và tắt đèn tiết kiệm điện."), force=True)
            elif ev == "denied":
                log_security_event("rfid_denied", f"UID:{uid}", "Tu choi cap dien")
                log_rfid_event("denied", snap, f"Từ chối thẻ lạ {uid} — Không cấp điện")
                send_telegram_async(format_status_html(f"🚫 THẺ LẠ BỊ TỪ CHỐI ({uid})", snap, "Hệ thống không cấp điện phòng."), force=True)
            elif ev == "locked":
                log_security_event("rfid_locked", "BTN/APP", "Chua dat the RFID")
                log_rfid_event("locked", snap, "Bấm nút/App khi phòng đang khóa (chưa có thẻ)")
            elif ev == "learned":
                log_security_event("rfid_learned", f"UID:{uid}", "Da luu NVS")
                log_rfid_event("learned", snap, f"Học và lưu thẻ mới {uid} vào NVS")
                send_telegram_async(f"💳 Đã lưu thẻ từ mới <code>{uid}</code> vào bộ nhớ NVS.", force=True)
        elif not ev:
            tg_prev_flags["rfid_event"] = ""
        broadcast_sse(None)

    client.on_connect = on_connect
    client.on_message = on_message
    try:
        client.connect(MQTT_BROKER, MQTT_PORT, keepalive=60)
        client.loop_start()
    except Exception as exc:
        print(f"[MQTT] Chưa kết nối được broker ({exc})")
    return client


init_db()
load_tg_config()
mqtt_client = start_mqtt()
threading.Thread(target=telegram_bot_loop, daemon=True).start()
threading.Thread(target=watchdog_offline_loop, daemon=True).start()


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def _add_security_headers(self):
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("X-Frame-Options", "DENY")
        self.send_header("Referrer-Policy", "no-referrer")
        self.send_header(
            "Content-Security-Policy",
            "default-src 'self'; script-src 'self' 'unsafe-inline'; style-src 'self' 'unsafe-inline'; img-src 'self' data:;",
        )

    def _send_json(self, code: int, obj: dict | list):
        body = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self._add_security_headers()
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _check_pin(self) -> bool:
        if not WEB_PIN:
            return True
        provided = str(self.headers.get("X-SmartHome-Pin", "")).strip()
        return hmac.compare_digest(provided, WEB_PIN)

    def do_GET(self):
        if self.path == "/" or self.path.startswith("/index"):
            body = INDEX_PATH.read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0")
            self.send_header("Pragma", "no-cache")
            self.send_header("Expires", "0")
            self._add_security_headers()
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif self.path == "/manifest.json":
            self.send_response(200)
            self.send_header("Content-Type", "application/manifest+json; charset=utf-8")
            self.send_header("Content-Length", str(len(APP_MANIFEST)))
            self.end_headers()
            self.wfile.write(APP_MANIFEST)
        elif self.path == "/icon.svg":
            self.send_response(200)
            self.send_header("Content-Type", "image/svg+xml")
            self.send_header("Cache-Control", "public, max-age=86400")
            self.send_header("Content-Length", str(len(APP_ICON_SVG)))
            self.end_headers()
            self.wfile.write(APP_ICON_SVG)
        elif self.path == "/api/network":
            body = json.dumps({"lan_ip": LAN_IP, "port": HTTP_PORT, "phone_url": PHONE_URL, "mqtt_broker": MQTT_BROKER}).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)
        elif self.path.startswith("/api/history"):
            self._send_json(200, fetch_history(40))
        elif self.path.startswith("/api/rfid-logs"):
            self._send_json(200, fetch_rfid_logs(100))
        elif self.path.startswith("/api/rfid-cards"):
            self._send_json(200, {"cards": list_rfid_cards()})
        elif self.path.startswith("/api/rfid-export.xlsx"):
            xlsx_bytes = build_rfid_xlsx()
            fname = f"RFID_LichSu_RaVao_{time.strftime('%Y%m%d_%H%M%S')}.xlsx"
            self.send_response(200)
            self.send_header("Content-Type", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet")
            self.send_header("Content-Disposition", f'attachment; filename="{fname}"')
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(xlsx_bytes)))
            self.end_headers()
            self.wfile.write(xlsx_bytes)
        elif self.path.startswith("/api/security"):
            self._send_json(200, {
                "pin_required": bool(WEB_PIN),
                "mqtt_auth": bool(MQTT_USER and MQTT_PASS),
                "rate_limit": f"{RATE_LIMIT_MAX} req / {int(RATE_LIMIT_WINDOW_S)}s",
                "events": fetch_security_events(12),
            })
        elif self.path == "/events":
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-cache")
            self.end_headers()
            q: queue.Queue = queue.Queue(maxsize=20)
            sse_clients.append(q)
            try:
                broadcast_sse("Client connected", force=True)
                while True:
                    data = q.get()
                    self.wfile.write(f"data: {data}\n\n".encode("utf-8"))
                    self.wfile.flush()
            except Exception:
                pass
            finally:
                if q in sse_clients:
                    sse_clients.remove(q)
        else:
            self.send_response(404)
            self.end_headers()

    def do_POST(self):
        client_ip = self.client_address[0] if self.client_address else "unknown"
        if self.path in ("/api/cmd", "/api/telegram", "/api/rfid-cards", "/api/demo"):
            if not check_rate_limit(client_ip):
                log_security_event("rate_limit", client_ip, self.path)
                self._send_json(429, {"ok": False, "error": "Too many requests"})
                return
            if not self._check_pin():
                log_security_event("auth_fail", client_ip, self.path)
                self._send_json(401, {"ok": False, "error": "PIN khong dung"})
                return
        if self.path == "/api/cmd":
            ln = int(self.headers.get("Content-Length", "0"))
            if ln > 1024:
                log_security_event("invalid_cmd", client_ip, f"oversize {ln}B")
                self._send_json(400, {"ok": False, "error": "Payload too large"})
                return
            raw = self.rfile.read(ln) if ln else b"{}"
            try:
                raw_cmd = json.loads(raw.decode("utf-8"))
            except Exception:
                log_security_event("invalid_cmd", client_ip, "bad json")
                self._send_json(400, {"ok": False, "error": "Invalid JSON"})
                return
            cmd, err = validate_cmd(raw_cmd)
            if cmd is None:
                log_security_event("invalid_cmd", client_ip, err)
                self._send_json(400, {"ok": False, "error": err})
                return
            with state_lock:
                for k in ("mode", "armed", "light_on", "r", "g", "b", "buzzer",
                          "sched_enabled", "on_h", "on_m", "off_h", "off_m",
                          "ldr_dark", "ldr_bright", "auto_need_pir", "auto_led1", "auto_led2", "auto_led3"):
                    if k in cmd:
                        state[k] = cmd[k]
            mqtt_client.publish(TOPIC_CMD, json.dumps(cmd))
            broadcast_sse(f"CMD -> {json.dumps(cmd)}", force=True)
            self._send_json(200, {"ok": True})
        elif self.path == "/api/telegram":
            ln = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(ln) if ln else b"{}"
            try:
                body = json.loads(raw.decode("utf-8"))
                action = body.get("action", "save")
                if action == "save":
                    cur = load_tg_config()
                    token = str(body.get("bot_token", "")).strip() or cur["bot_token"]
                    chat_id = str(body.get("chat_id", "")).strip() or cur["chat_id"]
                    enabled = bool(body.get("enabled", True))
                    TG_CFG_PATH.write_text(json.dumps({"bot_token": token, "chat_id": chat_id, "enabled": enabled}, indent=2), encoding="utf-8")
                    load_tg_config()
                    broadcast_sse(f"Telegram config saved (enabled={enabled})")
                elif action == "test":
                    with state_lock:
                        rc, cn = get_rfid_card_info(state.get("rfid_uid", ""))
                        state["rfid_room_code"] = rc
                        state["rfid_card_name"] = cn
                        snap = dict(state)
                    send_telegram_async(
                        format_status_html("✅ KẾT NỐI TELEGRAM THÀNH CÔNG", snap, "Gõ /help để xem danh sách lệnh điều khiển từ xa."),
                        force=True,
                    )
            except Exception:
                pass
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(b'{"ok":true}')
        elif self.path == "/api/rfid-cards":
            ln = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(ln) if ln else b"{}"
            try:
                body = json.loads(raw.decode("utf-8"))
                action = body.get("action", "save")
                uid = str(body.get("uid", "")).strip().upper()
                if action == "delete":
                    delete_rfid_card(uid)
                else:
                    rc = str(body.get("room_code", "")).strip()
                    cn = str(body.get("card_name", "")).strip()
                    if not uid or not rc:
                        self._send_json(400, {"ok": False, "error": "Cần nhập UID và Mã phòng"})
                        return
                    save_rfid_card(uid, rc, cn)
                with state_lock:
                    cur_uid = str(state.get("rfid_uid") or "").strip().upper()
                    if cur_uid == uid:
                        r2, c2 = get_rfid_card_info(cur_uid)
                        state["rfid_room_code"] = r2
                        state["rfid_card_name"] = c2
                broadcast_sse(f"RFID card updated: {uid}", force=True)
                self._send_json(200, {"ok": True, "cards": list_rfid_cards()})
            except Exception as exc:
                self._send_json(400, {"ok": False, "error": str(exc)})
        elif self.path == "/api/demo":
            ln = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(ln) if ln else b"{}"
            try:
                body = json.loads(raw.decode("utf-8"))
                action = str(body.get("action", "")).strip()
                with state_lock:
                    snap = dict(state)
                if action == "checkin":
                    snap["rfid_uid"] = snap.get("rfid_uid") or "1B066063"
                    snap["room_state"] = "occupied"
                    snap["card_present"] = True
                    log_rfid_event("checkin", snap, "[DEMO] Đặt thẻ Check-in mở khóa phòng")
                    msg = f"Đã ghi Demo Check-in ({snap['rfid_uid']})"
                elif action == "checkout":
                    snap["rfid_uid"] = snap.get("rfid_uid") or "1B066063"
                    snap["room_state"] = "vacant"
                    snap["card_present"] = False
                    log_rfid_event("checkout", snap, "[DEMO] Rút thẻ Check-out ngắt điện phòng")
                    msg = f"Đã ghi Demo Check-out ({snap['rfid_uid']})"
                elif action == "denied":
                    snap["rfid_uid"] = "DEAD1234"
                    log_rfid_event("denied", snap, "[DEMO] Thẻ lạ DEAD1234 bị từ chối cấp điện")
                    msg = "Đã ghi Demo Thẻ lạ bị từ chối (DEAD1234)"
                else:
                    self._send_json(400, {"ok": False, "error": "Unknown demo action"})
                    return
                broadcast_sse(msg, force=True)
                self._send_json(200, {"ok": True, "msg": msg})
            except Exception as exc:
                self._send_json(400, {"ok": False, "error": str(exc)})
        else:
            self.send_response(404)
            self.end_headers()


class SingleInstanceHTTPServer(ThreadingHTTPServer):
    # Trên Windows, allow_reuse_address=True cho phép nhiều server.py cũ/mới cùng chiếm cổng 8080!
    allow_reuse_address = False
    daemon_threads = True


if __name__ == "__main__":
    print(f"[SMART HOME WEB] Tren may tinh:  http://localhost:{HTTP_PORT}")
    print(f"[SMART HOME WEB] Tren dien thoai: {PHONE_URL}  (cung Wi-Fi/LAN)")
    try:
        SingleInstanceHTTPServer(("0.0.0.0", HTTP_PORT), Handler).serve_forever()
    except OSError as exc:
        print(f"[ERROR] Cong {HTTP_PORT} dang bi chiem boi tien trinh khac ({exc}). Hay tat tien trinh cu truoc!")
        raise SystemExit(1)
