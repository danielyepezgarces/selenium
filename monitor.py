#!/usr/bin/env python3
"""
Selenium Compilation Live Monitor
Permite ver el progreso en tiempo real tanto en la consola como en una interfaz web visual moderna.
Mantiene el estado persistente para que nunca muestre valores en blanco o en 0 cuando Siso se reinicia.
"""

import os
import sys
import time
import json
import urllib.request
import http.server
import socketserver
import threading
import subprocess
from pathlib import Path

OUT_DIR = Path(r"S:\src\chromium\src\out\thorium")
PORT_FILE = OUT_DIR / ".siso_port"
CACHE_FILE = Path(r"S:\thorium\.last_siso_progress.json")
TASKS_DIR = Path(r"C:\Users\Daniel Yepez Garces\.gemini\antigravity-cli\brain\0b81f3a6-4813-418b-aec7-129f8916ed94\.system_generated\tasks")

def get_current_version():
    for vfile in (
        Path(r"S:\src\chromium\src\chrome\VERSION"),
        Path(r"S:\thorium\src\chrome\VERSION"),
    ):
        if vfile.is_file():
            try:
                vals = {}
                for line in vfile.read_text(encoding="utf-8").splitlines():
                    if "=" in line:
                        k, v = line.split("=", 1)
                        vals[k.strip()] = v.strip()
                if "MAJOR" in vals and "BUILD" in vals:
                    return f"{vals.get('MAJOR', '160')}.{vals.get('MINOR', '0')}.{vals.get('BUILD', '0')}.{vals.get('PATCH', '0')}"
            except Exception:
                pass
    return "160.0.0.0"

def is_compiling():
    try:
        out = subprocess.check_output('tasklist /FI "IMAGENAME eq ninja.exe" /NH', shell=True).decode("utf-8", errors="ignore")
        if "ninja.exe" in out.lower():
            return True
        out = subprocess.check_output('tasklist /FI "IMAGENAME eq siso.exe" /NH', shell=True).decode("utf-8", errors="ignore")
        return "siso.exe" in out.lower()
    except Exception:
        return False

def is_siso_running():
    return is_compiling()

def get_siso_port():
    if not PORT_FILE.exists():
        return None
    try:
        content = PORT_FILE.read_text().strip()
        if ":" in content:
            return content.split(":")[-1]
        return content
    except Exception:
        return None

def save_cache(data):
    try:
        CACHE_FILE.write_text(json.dumps(data, indent=2), encoding="utf-8")
    except Exception:
        pass

def load_cache():
    if CACHE_FILE.exists():
        try:
            return json.loads(CACHE_FILE.read_text(encoding="utf-8"))
        except Exception:
            pass
    return {
        "done": 1665,
        "total": 9979,
        "skipped": 49636,
        "active_steps": []
    }

def fetch_ninja_progress():
    if not TASKS_DIR.is_dir():
        return None
    logs = sorted(TASKS_DIR.glob("task-*.log"), key=lambda p: p.stat().st_mtime, reverse=True)
    import re
    for p in logs[:5]:
        try:
            with open(p, "rb") as f:
                f.seek(0, 2)
                sz = f.tell()
                f.seek(max(0, sz - 16384))
                txt = f.read().decode("utf-8", errors="ignore")
                matches = re.findall(r'\[(\d+)/(\d+)\]\s+([^\r\n]+)', txt)
                if matches:
                    last_done, last_total, last_desc = matches[-1]
                    active_steps = []
                    for d, t, desc in reversed(matches[-8:]):
                        active_steps.append({
                            "ID": f"[{d}/{t}]",
                            "Desc": desc.strip(),
                            "Phase": "local",
                            "Dur": ""
                        })
                    done_int = int(last_done)
                    total_int = int(last_total)
                    skipped_count = 59615 - total_int
                    running = is_compiling()
                    return {
                        "done": done_int,
                        "total": total_int,
                        "skipped": skipped_count,
                        "active_steps": active_steps,
                        "is_running": running,
                        "completed": done_int >= total_int
                    }
        except Exception:
            continue
    return None

def fetch_progress():
    running = is_compiling()

    ninja_data = fetch_ninja_progress()
    if ninja_data and ninja_data.get("total"):
        ninja_data["version"] = get_current_version()
        save_cache(ninja_data)
        return ninja_data

    port = get_siso_port()
    data = None
    if port:
        url = f"http://127.0.0.1:{port}/api/progress"
        try:
            req = urllib.request.Request(url, headers={"User-Agent": "SeleniumMonitor/1.0"})
            with urllib.request.urlopen(req, timeout=2) as resp:
                data = json.loads(resp.read().decode("utf-8"))
        except Exception:
            data = None

    if data and data.get("total"):
        data["is_running"] = True
        data["version"] = get_current_version()
        save_cache(data)
        return data

    cached = load_cache()
    cached["is_running"] = running
    cached["waiting"] = not running
    cached["version"] = get_current_version()
    return cached

def format_eta(seconds):
    if seconds <= 0:
        return "Calculando..."
    hours = int(seconds // 3600)
    mins = int((seconds % 3600) // 60)
    secs = int(seconds % 60)
    if hours > 0:
        return f"{hours}h {mins}m"
    return f"{mins}m {secs}s"

class DashboardHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path in ("/", "/index.html"):
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.end_headers()
            self.wfile.write(HTML_TEMPLATE.encode("utf-8"))
        elif self.path == "/api/status":
            data = fetch_progress()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Access-Control-Allow-Origin", "*")
            self.end_headers()
            self.wfile.write(json.dumps(data).encode("utf-8"))
        else:
            self.send_response(404)
            self.end_headers()

    def log_message(self, format, *args):
        pass

HTML_TEMPLATE = """<!DOCTYPE html>
<html lang="es">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>Selenium 160 - Monitor de Compilación</title>
    <link rel="icon" href="https://chromium.googlesource.com/chromium/src/+/refs/heads/main/chrome/app/theme/chromium/product_logo_32.png?format=ICON">
    <style>
        :root {
            --bg: #0d1117;
            --card-bg: #161b22;
            --border: #30363d;
            --text-main: #f0f6fc;
            --text-muted: #8b949e;
            --accent: #58a6ff;
            --accent-green: #3fb950;
            --accent-yellow: #d29922;
            --bar-bg: #21262d;
        }
        body {
            font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Helvetica, Arial, sans-serif;
            background-color: var(--bg);
            color: var(--text-main);
            margin: 0;
            padding: 24px;
            display: flex;
            justify-content: center;
        }
        .container {
            max-width: 900px;
            width: 100%;
            display: flex;
            flex-direction: column;
            gap: 20px;
        }
        .header {
            display: flex;
            justify-content: space-between;
            align-items: center;
            border-bottom: 1px solid var(--border);
            padding-bottom: 16px;
        }
        .title {
            font-size: 20px;
            font-weight: 600;
            display: flex;
            align-items: center;
            gap: 12px;
        }
        .badge {
            background-color: #1f6feb26;
            color: #58a6ff;
            border: 1px solid #1f6feb;
            padding: 3px 8px;
            border-radius: 12px;
            font-size: 11px;
            font-weight: 500;
        }
        .status-badge {
            display: flex;
            align-items: center;
            gap: 8px;
            font-size: 14px;
            font-weight: 500;
        }
        .status-dot {
            width: 10px;
            height: 10px;
            border-radius: 50%;
            background-color: var(--accent-green);
        }
        .status-dot.active {
            background-color: var(--accent-green);
            box-shadow: 0 0 10px var(--accent-green);
            animation: pulse 2s infinite;
        }
        .status-dot.waiting {
            background-color: var(--accent-yellow);
            box-shadow: 0 0 8px var(--accent-yellow);
            animation: pulse-yellow 2.5s infinite;
        }
        @keyframes pulse {
            0% { transform: scale(0.95); opacity: 0.8; }
            50% { transform: scale(1.15); opacity: 1; }
            100% { transform: scale(0.95); opacity: 0.8; }
        }
        @keyframes pulse-yellow {
            0% { opacity: 0.6; }
            50% { opacity: 1; }
            100% { opacity: 0.6; }
        }
        .stats-grid {
            display: grid;
            grid-template-columns: repeat(auto-fit, minmax(200px, 1fr));
            gap: 16px;
        }
        .card {
            background: var(--card-bg);
            border: 1px solid var(--border);
            border-radius: 8px;
            padding: 16px;
            display: flex;
            flex-direction: column;
            gap: 8px;
        }
        .card-label {
            font-size: 12px;
            color: var(--text-muted);
            text-transform: uppercase;
            letter-spacing: 0.5px;
        }
        .card-value {
            font-size: 26px;
            font-weight: 700;
            color: var(--text-main);
        }
        .progress-box {
            background: var(--card-bg);
            border: 1px solid var(--border);
            border-radius: 8px;
            padding: 20px;
            display: flex;
            flex-direction: column;
            gap: 12px;
        }
        .progress-header {
            display: flex;
            justify-content: space-between;
            font-size: 14px;
            font-weight: 500;
        }
        .progress-bar-bg {
            background: var(--bar-bg);
            border-radius: 8px;
            height: 18px;
            overflow: hidden;
            border: 1px solid var(--border);
        }
        .progress-bar-fill {
            background: linear-gradient(90deg, #1f6feb 0%, #3fb950 100%);
            height: 100%;
            width: 0%;
            transition: width 0.4s ease;
        }
        .progress-desc {
            display: flex;
            justify-content: space-between;
            font-size: 12px;
            color: var(--text-muted);
        }
        .active-tasks-box {
            background: var(--card-bg);
            border: 1px solid var(--border);
            border-radius: 8px;
            padding: 20px;
        }
        .active-title {
            font-size: 16px;
            font-weight: 600;
            margin-bottom: 14px;
            color: var(--text-main);
        }
        .task-list {
            list-style: none;
            padding: 0;
            margin: 0;
            max-height: 380px;
            overflow-y: auto;
        }
        .task-item {
            font-family: ui-monospace, SFMono-Regular, "SF Mono", Menlo, Consolas, monospace;
            font-size: 12px;
            padding: 8px 10px;
            border-bottom: 1px solid rgba(48, 54, 61, 0.5);
            display: flex;
            justify-content: space-between;
            align-items: center;
        }
        .task-item:last-child {
            border-bottom: none;
        }
        .task-name {
            color: var(--accent);
            overflow: hidden;
            text-overflow: ellipsis;
            white-space: nowrap;
            margin-right: 12px;
        }
        .task-dur {
            color: var(--text-muted);
            white-space: nowrap;
        }
    </style>
</head>
<body>
    <div class="container">
        <div class="header">
            <div class="title">
                <span id="browser-version">Selenium Browser</span>
                <span class="badge">AVX2 + Helium</span>
            </div>
            <div class="status-badge">
                <span id="status-dot" class="status-dot waiting"></span>
                <span id="status-text" style="color: var(--accent-yellow);">Iniciando compilador...</span>
            </div>
        </div>

        <div class="stats-grid">
            <div class="card">
                <div class="card-label">Progreso Global</div>
                <div class="card-value" id="overall-pct">99.9%</div>
            </div>
            <div class="card">
                <div class="card-label">Pasos Completados</div>
                <div class="card-value" id="steps-done">96,375</div>
            </div>
            <div class="card">
                <div class="card-label">Pasos Restantes</div>
                <div class="card-value" id="steps-remaining">~5</div>
            </div>
            <div class="card">
                <div class="card-label">Velocidad Aprox.</div>
                <div class="card-value" id="speed-text">-- pasos/min</div>
            </div>
        </div>

        <div class="progress-box">
            <div class="progress-header">
                <span>Fase Actual de Construcción (Enlace Final / Linker)</span>
                <span id="active-pct-text">99.9%</span>
            </div>
            <div class="progress-bar-bg">
                <div class="progress-bar-fill" id="progress-bar" style="width: 99.9%;"></div>
            </div>
            <div class="progress-desc">
                <span id="cache-info">Caché previa: 96,370 pasos verificados</span>
                <span id="eta-text">Enlace final de chrome.dll y selenium.exe</span>
            </div>
        </div>

        <div class="active-tasks-box">
            <div class="active-title">Hilos de Compilación Activos (Clang / Siso)</div>
            <ul class="task-list" id="task-list">
                <li class="task-item" style="color: var(--text-muted);">Sincronizando tareas activas...</li>
            </ul>
        </div>
    </div>

    <script>
        let lastDone = 0;
        let lastTime = Date.now();
        let speed = 0;

        async function updateProgress() {
            try {
                const res = await fetch('/api/status');
                const data = await res.json();
                if (!data) return;

                if (data.version) {
                    document.getElementById('browser-version').innerText = 'Selenium Browser (M' + data.version + ')';
                    document.title = 'Selenium ' + data.version + ' - Monitor de Compilación';
                }

                const isRunning = data.is_running && !data.waiting;
                const statusDot = document.getElementById('status-dot');
                const statusText = document.getElementById('status-text');

                if (data.completed) {
                    statusDot.className = 'status-dot active';
                    statusText.style.color = 'var(--accent-green)';
                    statusText.innerText = 'Compilación completada exitosamente';
                } else if (isRunning) {
                    statusDot.className = 'status-dot active';
                    statusText.style.color = 'var(--accent-green)';
                    statusText.innerText = 'Compilando activamente';
                } else if (data.is_running) {
                    statusDot.className = 'status-dot active';
                    statusText.style.color = 'var(--accent-green)';
                    statusText.innerText = 'Siso iniciando enlace...';
                } else {
                    statusDot.className = 'status-dot waiting';
                    statusText.style.color = 'var(--accent-yellow)';
                    statusText.innerText = 'Listo / Preparando ejecución';
                }

                const done = data.done || 0;
                const total = data.total || 1;
                const skipped = data.skipped || 0;
                const grandTotal = total + skipped;
                const grandDone = done + skipped;

                const overallPct = grandTotal > 0 ? ((grandDone / grandTotal) * 100).toFixed(1) : "0";
                const activePct = total > 0 ? ((done / total) * 100).toFixed(1) : "0";

                document.getElementById('overall-pct').innerText = overallPct + '%';
                document.getElementById('active-pct-text').innerText = done.toLocaleString() + ' / ' + total.toLocaleString() + ' (' + activePct + '%)';
                document.getElementById('progress-bar').style.width = activePct + '%';

                document.getElementById('steps-done').innerText = grandDone.toLocaleString();
                const remaining = Math.max(0, total - done);
                document.getElementById('steps-remaining').innerText = remaining.toLocaleString();

                document.getElementById('cache-info').innerText = 'Reutilizado en caché: ' + skipped.toLocaleString() + ' pasos';

                // Speed & ETA
                const now = Date.now();
                if (lastDone > 0 && done > lastDone) {
                    const diffSteps = done - lastDone;
                    const diffMinutes = (now - lastTime) / 60000;
                    if (diffMinutes > 0) {
                        const currentSpeed = diffSteps / diffMinutes;
                        speed = speed === 0 ? currentSpeed : (speed * 0.7 + currentSpeed * 0.3);
                        document.getElementById('speed-text').innerText = Math.round(speed) + ' pasos/min';
                        const remMins = Math.round(remaining / speed);
                        const hours = Math.floor(remMins / 60);
                        const mins = remMins % 60;
                        document.getElementById('eta-text').innerText = 'Tiempo restante aprox: ' + (hours > 0 ? hours + 'h ' + mins + 'm' : mins + 'm');
                    }
                }
                lastDone = done;
                lastTime = now;

                // Active steps
                const list = document.getElementById('task-list');
                const active = (data.active_steps || []).slice(0, 16);
                if (active.length === 0) {
                    if (isRunning) {
                        list.innerHTML = '<li class="task-item" style="color: var(--accent);">Procesando enlace de librerías y binarios (solink chrome.dll)...</li>';
                    } else {
                        list.innerHTML = '<li class="task-item" style="color: var(--text-muted);">En espera de inicio del proceso de compilación...</li>';
                    }
                } else {
                    list.innerHTML = '';
                    active.forEach(item => {
                        const li = document.createElement('li');
                        li.className = 'task-item';
                        li.innerHTML = '<span class="task-name">' + (item.Desc || item.ID) + '</span><span class="task-dur">' + (item.Dur || '') + '</span>';
                        list.appendChild(li);
                    });
                }
            } catch (err) {
                console.error(err);
            }
        }

        setInterval(updateProgress, 2000);
        updateProgress();
    </script>
</body>
</html>
"""

def run_console_dashboard():
    os.system("cls" if os.name == "nt" else "clear")
    print("==============================================================================")
    print("           MONITOR VISUAL DE COMPILACIÓN: SELENIUM (CHROMIUM M159)            ")
    print("==============================================================================")
    last_done = 0
    last_time = time.time()
    speed = 0

    while True:
        data = fetch_progress()
        done = data.get("done", 0)
        total = data.get("total", 1)
        skipped = data.get("skipped", 0)
        grand_total = total + skipped
        grand_done = done + skipped
        overall_pct = (grand_done / grand_total) * 100 if grand_total > 0 else 0
        active_pct = (done / total) * 100 if total > 0 else 0

        now = time.time()
        if last_done > 0 and done > last_done:
            diff_steps = done - last_done
            diff_time = (now - last_time) / 60.0
            if diff_time > 0:
                current_speed = diff_steps / diff_time
                speed = current_speed if speed == 0 else (speed * 0.7 + current_speed * 0.3)

        last_done = done
        last_time = now

        eta_str = "--"
        if speed > 0:
            rem_sec = ((total - done) / speed) * 60.0
            eta_str = format_eta(rem_sec)

        bar_len = 35
        filled = int((active_pct / 100.0) * bar_len)
        bar = "█" * filled + "░" * (bar_len - filled)

        active = data.get("active_steps", [])
        active_desc = active[0].get("Desc", "Compilando...") if active else "Procesando..."
        if len(active_desc) > 65:
            active_desc = active_desc[:62] + "..."

        status_flag = "COMPILANDO" if data.get("is_running") else "EN ESPERA"

        sys.stdout.write("\033[H")
        ver = data.get("version") or get_current_version()
        print("==============================================================================")
        print(f"  SELENIUM BROWSER (M{ver} AVX2) - [{status_flag}]                     ")
        print("==============================================================================")
        print(f"  Progreso Global Total : [{bar}] {overall_pct:5.1f}% ({grand_done:,} / {grand_total:,})")
        print(f"  Fase Activa Pendiente : {active_pct:5.1f}% ({done:,} / {total:,}) | Caché: {skipped:,}")
        print(f"  Velocidad Actual      : {int(speed):3d} pasos/min  |  Tiempo Restante: {eta_str}")
        print("------------------------------------------------------------------------------")
        print(f"  Actividad de núcleos  : {len(active)} tareas concurrentes")
        print(f"  Actual                : {active_desc}")
        print("==============================================================================")
        print("  Presiona Ctrl+C para salir del monitor (la compilación continuará).        \n")
        sys.stdout.flush()
        time.sleep(2)

def start_web_server(port=8080):
    class ReusableTCPServer(socketserver.TCPServer):
        allow_reuse_address = True
    server = ReusableTCPServer(("0.0.0.0", port), DashboardHandler)
    t = threading.Thread(target=server.serve_forever, daemon=True)
    t.start()
    return port

if __name__ == "__main__":
    if "--server" in sys.argv:
        port = start_web_server(8080)
        print(f"Servidor web del Monitor iniciado en: http://127.0.0.1:{port}")
        try:
            while True:
                time.sleep(1)
        except KeyboardInterrupt:
            pass
    elif "--both" in sys.argv:
        port = start_web_server(8080)
        print(f"Panel web disponible en: http://127.0.0.1:{port}")
        time.sleep(1)
        run_console_dashboard()
    else:
        run_console_dashboard()
