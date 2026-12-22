# AI-assisted: Antigravity, 2026-12-21; đã kiểm chứng: kiểm tra cú pháp py_compile & chạy thử SSE/SQLite/MQTT
"""
Smart Home Web App Server (HTTP + SSE + SQLite + MQTT)
- Đọc dữ liệu từ topic: nhom_iot/smarthome/telemetry
- Gửi lệnh điều khiển tới: nhom_iot/smarthome/cmd
- Tự động lưu lịch sử vào SQLite (web_dashboard/smarthome.db) -> Rubric 5.2
- Mở trình duyệt: http://localhost:8080
"""

import json
import os
import queue
import socket
import sqlite3
import threading
import time
import urllib.parse
import urllib.request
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
TOPIC_TELEMETRY = "nhom_iot/smarthome/telemetry"
TOPIC_CMD = "nhom_iot/smarthome/cmd"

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
    "auto_need_pir": True,
    "tg_enabled": False,
    "rssi": 0,
    "uptime_s": 0,
    "last_seen": 0.0,
}

last_db_save = 0.0
last_sse_emit = 0.0
last_tg_alert: dict[str, float] = {}
TG_COOLDOWN_S = 30.0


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
    "name": "Smart Home ESP32-S3",
    "short_name": "SmartHome",
    "description": "Bảng điều khiển nhà thông minh ESP32-S3 (076275)",
    "start_url": "/",
    "display": "standalone",
    "background_color": "#090d16",
    "theme_color": "#090d16",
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
            data = urllib.parse.urlencode({"chat_id": chat_id, "text": text}).encode("utf-8")
            req = urllib.request.Request(url, data=data, method="POST")
            with urllib.request.urlopen(req, timeout=8) as resp:
                resp.read()
            broadcast_sse(f"Telegram sent: {text[:48]}")
        except Exception as exc:
            broadcast_sse(f"Telegram FAIL: {exc}")

    threading.Thread(target=_worker, daemon=True).start()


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
        conn.commit()
        conn.close()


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
    if not force and log_msg is None and (now - last_sse_emit < 0.25):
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
                "r", "g", "b", "buzzer", "alarm_heat", "alarm_pir",
                "time_str", "night_sched", "auto_reason",
                "sched_enabled", "on_h", "on_m", "off_h", "off_m",
                "ldr_dark", "ldr_bright", "auto_need_pir",
                "rssi", "uptime_s",
            ):
                if k in obj:
                    state[k] = obj[k]
            snap = dict(state)
        save_telemetry_db(snap)
        if snap.get("alarm_heat"):
            send_telegram_async(
                f"🔥 [SmartHome] CẢNH BÁO QUÁ NHIỆT! Nhiệt độ: {snap['temp_c']:.1f}°C | Độ ẩm: {snap['hum_pct']:.0f}% | Giờ: {snap['time_str']}",
                alert_key="heat",
            )
        if snap.get("alarm_pir"):
            send_telegram_async(
                f"🚨 [SmartHome] CẢNH BÁO XÂM NHẬP! Phát hiện chuyển động PIR lúc {snap['time_str']} (Độ sáng: {snap['ldr_pct']}%)",
                alert_key="pir",
            )
        if not snap.get("dht_ok"):
            send_telegram_async(
                "⚠️ [SmartHome] Lỗi đọc cảm biến DHT11! Vui lòng kiểm tra dây GPIO 4 / nguồn 3.3V.",
                alert_key="dht_err",
            )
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


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path == "/" or self.path.startswith("/index"):
            body = INDEX_PATH.read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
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
            body = json.dumps(fetch_history(40)).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)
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
        if self.path == "/api/cmd":
            ln = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(ln) if ln else b"{}"
            try:
                cmd = json.loads(raw.decode("utf-8"))
                mqtt_client.publish(TOPIC_CMD, json.dumps(cmd))
                broadcast_sse(f"CMD -> {json.dumps(cmd)}")
            except Exception:
                pass
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(b'{"ok":true}')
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
                    send_telegram_async("✅ [SmartHome ESP32-S3] Kết nối Telegram Bot thành công!", force=True)
            except Exception:
                pass
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(b'{"ok":true}')
        else:
            self.send_response(404)
            self.end_headers()


if __name__ == "__main__":
    print(f"[SMART HOME WEB] Tren may tinh:  http://localhost:{HTTP_PORT}")
    print(f"[SMART HOME WEB] Tren dien thoai: {PHONE_URL}  (cung Wi-Fi/LAN)")
    ThreadingHTTPServer(("0.0.0.0", HTTP_PORT), Handler).serve_forever()
