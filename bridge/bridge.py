#!/usr/bin/env python3
"""CLI Proxy API quota bridge for the ZWIOO display.

Polls a CLIProxyAPI v8 management API for Codex account quotas and serves a
small normalized JSON document to the ESP8266 over plain HTTP. The management
key stays on the NAS and is only editable from this service's own page.
"""

import json
import os
import ssl
import threading
import time
import urllib.error
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

CONFIG_PATH = "/root/cliproxy-quota/config.json"
PORT = 8790
CACHE_SEC = 120
AUTH_BACKOFF_SEC = 1800
ERROR_BACKOFF_SEC = 60
MAX_ACCOUNTS = 3
CODEX_USAGE_URL = "https://chatgpt.com/backend-api/wham/usage"
CODEX_UA = "codex-tui/0.149.1 (Mac OS 26.5.2; arm64) iTerm.app/3.6.11 (codex-tui; 0.149.1)"

config = {"baseUrl": "https://your-cliproxy.example.com", "managementKey": ""}
state = {"ok": False, "error": "not configured", "updated": 0, "accounts": []}
state_lock = threading.Lock()
next_attempt = 0.0
ssl_ctx = ssl.create_default_context()


def load_config():
    global config
    try:
        with open(CONFIG_PATH, "r", encoding="utf-8") as f:
            data = json.load(f)
        if isinstance(data, dict):
            config["baseUrl"] = str(data.get("baseUrl") or config["baseUrl"]).strip()
            config["managementKey"] = str(data.get("managementKey") or "")
    except FileNotFoundError:
        pass
    except Exception as exc:
        print("config load error:", exc, flush=True)


def save_config():
    os.makedirs(os.path.dirname(CONFIG_PATH), exist_ok=True)
    tmp = CONFIG_PATH + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(config, f, ensure_ascii=False, indent=2)
    os.chmod(tmp, 0o600)
    os.replace(tmp, CONFIG_PATH)


class ApiError(Exception):
    def __init__(self, message, status=0):
        super().__init__(message)
        self.status = status


def api_request(base, key, method, path, payload=None, timeout=25):
    url = base.rstrip("/") + path
    data = None
    headers = {"Authorization": "Bearer " + key}
    if payload is not None:
        data = json.dumps(payload).encode("utf-8")
        headers["Content-Type"] = "application/json"
    req = urllib.request.Request(url, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=timeout, context=ssl_ctx) as resp:
            raw = resp.read()
            return json.loads(raw.decode("utf-8", "replace"))
    except urllib.error.HTTPError as exc:
        body = exc.read(300).decode("utf-8", "replace")
        raise ApiError(f"HTTP {exc.code}: {body}", exc.code) from exc
    except Exception as exc:
        raise ApiError(f"network error: {exc}") from exc


def window_label(seconds, default):
    try:
        seconds = int(seconds or 0)
    except Exception:
        seconds = 0
    if 15000 <= seconds <= 20000:
        return "5h"
    if 500000 <= seconds < 2500000:
        return "7d"
    if seconds >= 2500000:
        return "30d"
    return default


def parse_usage(payload, fallback_plan=""):
    windows = []
    rate = payload.get("rate_limit") or payload.get("rateLimit") or {}
    for key, default in (("primary_window", "5h"), ("secondary_window", "7d")):
        w = rate.get(key) or rate.get(key.replace("_window", "Window"))
        if not isinstance(w, dict):
            continue
        used_raw = w.get("used_percent", w.get("usedPercent"))
        if used_raw is None:
            continue
        try:
            used = int(round(float(used_raw)))
        except Exception:
            continue
        used = max(0, min(100, used))
        secs = w.get("limit_window_seconds", w.get("limitWindowSeconds"))
        windows.append(
            {
                "label": window_label(secs, default),
                "used": used,
                "remaining": 100 - used,
            }
        )
    plan = str(payload.get("plan_type") or payload.get("planType") or fallback_plan or "")
    return plan, windows


def fetch_quota():
    global next_attempt
    with state_lock:
        base = config["baseUrl"]
        key = config["managementKey"]

    if not key:
        with state_lock:
            state.update({"ok": False, "error": "not configured", "accounts": []})
        next_attempt = time.time() + 60
        return

    try:
        listing = api_request(base, key, "GET", "/v8/management/credentials")
    except ApiError as exc:
        auth = exc.status in (401, 403)
        print("credentials error:", exc, flush=True)
        with state_lock:
            state.update(
                {
                    "ok": False,
                    "error": "auth failed / IP banned" if auth else "network error",
                    "accounts": [],
                }
            )
        next_attempt = time.time() + (AUTH_BACKOFF_SEC if auth else ERROR_BACKOFF_SEC)
        return

    files = listing.get("files") or []
    codex = []
    for f in files:
        prov = (f.get("provider") or f.get("type") or "").lower()
        if prov != "codex" or f.get("disabled"):
            continue
        codex.append(f)
        if len(codex) >= MAX_ACCOUNTS:
            break

    if not codex:
        with state_lock:
            state.update({"ok": False, "error": "no codex quota", "accounts": []})
        next_attempt = time.time() + ERROR_BACKOFF_SEC
        return

    accounts = []
    auth_failed = False
    for f in codex:
        auth_index = f.get("auth_index") or ""
        id_claims = f.get("id_token") if isinstance(f.get("id_token"), dict) else {}
        account_id = id_claims.get("chatgpt_account_id") or f.get("chatgpt_account_id") or ""
        email = f.get("email") or f.get("name") or "codex"
        name = email.split("@")[0][:18] if isinstance(email, str) else "codex"
        plan = id_claims.get("plan_type") or f.get("plan_type") or ""

        headers = {
            "Authorization": "Bearer $TOKEN$",
            "Content-Type": "application/json",
            "User-Agent": CODEX_UA,
        }
        if account_id:
            headers["Chatgpt-Account-Id"] = account_id
        req = {
            "auth_index": auth_index,
            "method": "GET",
            "url": CODEX_USAGE_URL,
            "header": headers,
        }
        entry = {"name": name, "plan": plan, "failed": False, "windows": []}
        try:
            res = api_request(base, key, "POST", "/v8/management/requests/api-call", req)
            if int(res.get("status_code") or 0) != 200:
                entry["failed"] = True
                accounts.append(entry)
                continue
            raw_body = res.get("body") or "{}"
            try:
                payload = json.loads(raw_body) if isinstance(raw_body, str) else raw_body
            except Exception:
                entry["failed"] = True
                accounts.append(entry)
                continue
            plan_from_body, windows = parse_usage(payload, plan)
            entry["plan"] = plan_from_body or entry["plan"]
            entry["windows"] = windows
            if not windows:
                entry["failed"] = True
        except ApiError as exc:
            if exc.status in (401, 403):
                auth_failed = True
            entry["failed"] = True
        accounts.append(entry)
        if auth_failed:
            break

    accounts.sort(key=lambda a: 1000 if a.get("failed") or not a.get("windows") else min(w["remaining"] for w in a["windows"]))
    ok = any(not a.get("failed") and a.get("windows") for a in accounts)
    err = ""
    if auth_failed:
        err = "auth failed / IP banned"
    elif not ok:
        err = "no codex quota"
    with state_lock:
        state.update(
            {
                "ok": ok,
                "error": err,
                "updated": int(time.time()),
                "accounts": accounts if ok else [],
            }
        )
    print("quota updated:", [(a["name"], a.get("windows")) for a in accounts], flush=True)
    next_attempt = time.time() + (AUTH_BACKOFF_SEC if auth_failed else CACHE_SEC)


def worker():
    while True:
        try:
            if time.time() >= next_attempt:
                fetch_quota()
        except Exception as exc:
            print("worker error:", exc, flush=True)
        time.sleep(2)


PAGE = r'''<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>CLI Proxy API Management</title>
<style>
:root{--bg:#0b0f16;--card:#141b26;--line:#223044;--text:#e8eef8;--muted:#8b9bb4;--accent:#40dc82;--amber:#ffbe3c;--red:#ff5c5c}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--text);font:14px/1.55 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,"PingFang SC","Microsoft YaHei",sans-serif}
.wrap{max-width:760px;margin:0 auto;padding:16px 16px 40px}
header{display:flex;justify-content:space-between;align-items:flex-start;gap:12px;margin:6px 0 16px}
h1{font-size:20px;margin:0}
.sub{color:var(--muted);font-size:12px}
.card{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:14px;margin-bottom:12px}
h2{font-size:13px;margin:0 0 12px;color:var(--muted);font-weight:600;letter-spacing:.08em}
label{display:block;color:var(--muted);font-size:12px;margin:12px 0 5px}
input{width:100%;background:#0b1220;border:1px solid var(--line);color:var(--text);border-radius:10px;padding:10px 12px;font:inherit}
button.primary{background:var(--accent);color:#04120a;border:0;border-radius:10px;padding:11px 16px;font-weight:700;cursor:pointer;font:inherit}
button.ghost{background:transparent;color:var(--text);border:1px solid var(--line);border-radius:10px;padding:10px 14px;cursor:pointer;font:inherit}
.row{display:flex;gap:10px;flex-wrap:wrap;align-items:center;margin-top:12px}
.bar{height:8px;background:#0b1220;border-radius:99px;overflow:hidden}
.acct{display:grid;grid-template-columns:92px 1fr 52px;gap:10px;align-items:center;margin:10px 0 4px}
.acct b{font-weight:600;font-size:13px}
.acct em{font-style:normal;text-align:right;font-weight:600}
.wline{color:var(--muted);font-size:12px;margin:0 0 6px 102px}
.kv{display:grid;grid-template-columns:auto 1fr;gap:6px 14px;font-size:13px}
.kv span:nth-child(odd){color:var(--muted)}
#toast{position:fixed;left:50%;bottom:22px;transform:translateX(-50%);background:#1d2a3c;border:1px solid var(--line);padding:9px 16px;border-radius:99px;font-size:13px;opacity:0;transition:.2s;pointer-events:none}
#toast.show{opacity:1}
</style>
</head>
<body>
<div class=wrap>
<header>
  <div><h1>CLI Proxy API Management</h1><div class=sub>NAS 桥接服务 · 端口 8790</div></div>
  <div class=sub><span style="color:var(--accent)">ZWIOO 控制台</span></div>
</header>

<div class=card>
  <h2>运行状态</h2>
  <div class=kv id=status></div>
  <div id=quota style="margin-top:10px"></div>
</div>

<div class=card>
  <h2>CLIProxyAPI 连接</h2>
  <label>API 地址</label>
  <input id=baseUrl placeholder="https://your-cliproxy.example.com">
  <label>Management Key</label>
  <input id=key type=password placeholder="留空不改">
  <div class=row>
    <button class=primary id=save>保存并测试</button>
    <button class=ghost id=refresh>立即刷新额度</button>
  </div>
  <div class=sub style="margin-top:8px">密钥只保存在 NAS 的 /root/cliproxy-quota/config.json（600），不会下发给设备。</div>
</div>
<div class=sub style="text-align:center">Codex 5h / 周额度 · 最多显示 3 个账号</div>
</div>
<div id=toast></div>
<script>
const $=s=>document.querySelector(s);
const esc=s=>String(s==null?'':s).replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const color=p=>p<=20?'var(--red)':p<=50?'var(--amber)':'var(--accent)';
function toast(m){const t=$('#toast');t.textContent=m;t.classList.add('show');clearTimeout(t._t);t._t=setTimeout(()=>t.classList.remove('show'),2000);}
async function get(u){const r=await fetch(u);if(!r.ok)throw new Error('HTTP '+r.status);return r.json();}
async function post(u,b){const r=await fetch(u,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(b||{})});if(!r.ok)throw new Error('HTTP '+r.status);return r.json();}
function render(s){
  $('#baseUrl').value=s.baseUrl||'';
  $('#key').placeholder=s.keySet?'已设置，留空不改':'management key';
  $('#status').innerHTML=`<span>API 地址</span><span>${esc(s.baseUrl)}</span>
    <span>密钥</span><span>${s.keySet?'已设置':'未设置'}</span>
    <span>状态</span><span>${s.ok?'正常':esc(s.error||'等待')}</span>
    <span>更新时间</span><span>${esc(s.last||'—')}</span>`;
  if(!s.ok||!s.accounts||!s.accounts.length){
    $('#quota').innerHTML='<div class="sub">还没有额度数据</div>';return;
  }
  $('#quota').innerHTML=s.accounts.map(a=>{
    if(a.failed) return `<div class=acct><b>${esc(a.name)}</b><div class="sub">读取失败</div><em>—</em></div>`;
    const first=a.windows&&a.windows.length?a.windows[0].remaining:0;
    return `<div class=acct><b>${esc(a.name)}</b><div class="sub">${esc(a.plan||'codex')}</div><em style="color:${color(first)}">${first}%</em></div>`+
      (a.windows||[]).map(w=>`<div class=wline>${esc(w.label)} · 剩 ${w.remaining}%</div>`).join('');
  }).join('');
}
async function load(){try{render(await get('/status'));}catch(e){}}
$('#save').onclick=async()=>{
  const body={baseUrl:$('#baseUrl').value.trim()};
  const k=$('#key').value.trim(); if(k) body.managementKey=k;
  try{await post('/config',body); $('#key').value=''; toast('已保存，正在测试…'); setTimeout(load,1500); setTimeout(load,5000);}
  catch(e){toast(e.message);}
};
$('#refresh').onclick=async()=>{try{await post('/refresh'); toast('已触发刷新'); setTimeout(load,2500);}catch(e){toast(e.message);}};
load(); setInterval(load,3000);
</script>
</body>
</html>'''


class Handler(BaseHTTPRequestHandler):
    def _cors(self):
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Headers", "Content-Type")
        self.send_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS")

    def _send(self, code, content_type, body):
        if isinstance(body, str):
            body = body.encode("utf-8")
        self.send_response(code)
        self._cors()
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _json(self, obj, code=200):
        self._send(code, "application/json; charset=utf-8", json.dumps(obj, ensure_ascii=False))

    def _status(self):
        with state_lock:
            st = dict(state)
            base = config["baseUrl"]
            key_set = bool(config["managementKey"])
        updated = st.get("updated") or 0
        return {
            "baseUrl": base,
            "keySet": key_set,
            "ok": bool(st.get("ok")),
            "error": st.get("error") or "",
            "updated": updated,
            "last": time.strftime("%H:%M", time.localtime(updated)) if updated else "",
            "accounts": st.get("accounts") or [],
        }

    def do_OPTIONS(self):
        self.send_response(204)
        self._cors()
        self.end_headers()

    def do_GET(self):
        if self.path == "/" or self.path.startswith("/?"):
            self._send(200, "text/html; charset=utf-8", PAGE)
        elif self.path == "/status":
            self._json(self._status())
        elif self.path == "/quota.json":
            st = self._status()
            self._json(
                {
                    "ok": st["ok"],
                    "error": st["error"],
                    "updated": st["updated"],
                    "last": st["last"],
                    "accounts": st["accounts"],
                }
            )
        else:
            self._json({"error": "not found"}, 404)

    def do_POST(self):
        global next_attempt
        try:
            length = int(self.headers.get("Content-Length") or 0)
            raw = self.rfile.read(length) if length else b"{}"
            data = json.loads(raw.decode("utf-8") or "{}")
        except Exception:
            self._json({"error": "bad json"}, 400)
            return

        if self.path == "/config":
            changed = False
            base = str(data.get("baseUrl") or "").strip()
            if base and base != config["baseUrl"]:
                config["baseUrl"] = base
                changed = True
            key = str(data.get("managementKey") or "")
            if key:
                config["managementKey"] = key
                changed = True
            if changed:
                save_config()
                with state_lock:
                    state.update({"ok": False, "error": "refresh pending", "accounts": []})
                next_attempt = 0
            self._json({"ok": True})
        elif self.path == "/refresh":
            with state_lock:
                state.update({"ok": False, "error": "refresh pending", "accounts": []})
            next_attempt = 0
            self._json({"ok": True})
        else:
            self._json({"error": "not found"}, 404)

    def log_message(self, fmt, *args):
        pass


def main():
    global next_attempt
    load_config()
    threading.Thread(target=worker, daemon=True).start()
    server = ThreadingHTTPServer(("0.0.0.0", PORT), Handler)
    print(f"cliproxy-quota bridge listening on 0.0.0.0:{PORT}", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
