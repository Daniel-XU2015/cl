#!/usr/bin/env python3
"""mycl local IDE server.

Serves a small browser editor on http://127.0.0.1:8765 and builds sources
through toolchain/msvc-compat/cl.exe. No data leaves the local machine.
"""
import json
import os
import subprocess
import sys
import tempfile
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOLCHAIN = ROOT / "toolchain" / "msvc-compat"
CL = TOOLCHAIN / "cl.exe"
DUMPBIN = TOOLCHAIN / "dumpbin.exe"
PORT = 8765

HTML = r'''<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<title>mycl IDE</title>
<style>
:root { color-scheme: light; font-family: ui-monospace, Consolas, monospace; }
body { margin: 0; background: #f5f6f8; color: #1b1f23; }
header { display:flex; align-items:center; gap:12px; padding:10px 14px; background:#20252b; color:#fff; }
header h1 { font-size:16px; margin:0; flex:1; }
button { border:0; border-radius:4px; padding:7px 12px; background:#3b7ddd; color:white; cursor:pointer; }
button.secondary { background:#5a6470; }
button:disabled { opacity:.5; cursor:default; }
main { display:grid; grid-template-columns: 1fr 360px; height:calc(100vh - 45px); }
textarea { box-sizing:border-box; width:100%; height:100%; border:0; padding:14px; font:14px/1.5 ui-monospace, Consolas, monospace; resize:none; outline:none; }
aside { border-left:1px solid #ccd2d8; background:white; display:flex; flex-direction:column; }
.toolbar { display:flex; gap:8px; padding:10px; border-bottom:1px solid #e2e6ea; }
select { flex:1; padding:6px; }
pre { flex:1; margin:0; padding:12px; overflow:auto; white-space:pre-wrap; font-size:12px; background:#fbfcfd; }
footer { padding:6px 10px; border-top:1px solid #e2e6ea; font-size:12px; color:#667; }
</style>
</head>
<body>
<header><h1>mycl IDE — local toolchain</h1>
<button id="build">Build</button><button id="buildrun" class="secondary">Build &amp; Run</button>
<button id="check" class="secondary">Check .sys</button></header>
<main>
<textarea id="src" spellcheck="false">#include &lt;ntddk.h&gt;

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath) {
    (void)DriverObject;
    (void)RegistryPath;
    DbgPrint("Hello from mycl IDE");
    return STATUS_SUCCESS;
}
</textarea>
<aside>
<div class="toolbar">
<select id="mode"><option value="sys">Kernel driver (.sys)</option><option value="exe">Console app (.exe)</option></select>
</div>
<pre id="out">Ready.</pre>
<footer id="status">toolchain: toolchain/msvc-compat/cl.exe</footer>
</aside>
</main>
<script>
const src = document.getElementById('src');
const out = document.getElementById('out');
const status = document.getElementById('status');
const mode = document.getElementById('mode');
function show(s) { out.textContent = s; }
function setBusy(b) {
  document.querySelectorAll('button').forEach(x => x.disabled = b);
  status.textContent = b ? 'building...' : 'ready';
}
async function api(path, body) {
  const r = await fetch(path, {method:'POST', headers:{'content-type':'application/json'}, body:JSON.stringify(body)});
  const j = await r.json();
  return (j.stdout || '') + (j.stderr || '') + '\nexit=' + j.code;
}
async function build(run) {
  setBusy(true); show('building...');
  try {
    let text = await api('/api/build', {source: src.value, mode: mode.value});
    if (run && mode.value === 'exe') text += '\n--- run ---\n' + await api('/api/run', {});
    show(text);
  } catch (e) { show(String(e)); }
  setBusy(false);
}
document.getElementById('build').onclick = () => build(false);
document.getElementById('buildrun').onclick = () => build(true);
document.getElementById('check').onclick = async () => {
  setBusy(true); try { show(await api('/api/check', {source:src.value})); } catch(e) { show(String(e)); } setBusy(false);
};
</script>
</body></html>
'''

STATE = {"artifact": ""}


def run_tool(args):
    proc = subprocess.run([str(CL)] + args, cwd=str(ROOT), capture_output=True, text=True, timeout=120)
    return proc.stdout, proc.stderr, proc.returncode


def write_source(source, suffix):
    d = Path(tempfile.mkdtemp(prefix="mycl-ide-", dir=str(ROOT)))
    p = d / ("ide_input" + suffix)
    p.write_text(source, encoding="utf-8")
    return p


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def _json(self, value, code=200):
        data = json.dumps(value).encode("utf-8")
        self.send_response(code)
        self.send_header("content-type", "application/json; charset=utf-8")
        self.send_header("content-length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path not in ("/", "/index.html"):
            self.send_error(404)
            return
        data = HTML.encode("utf-8")
        self.send_response(200)
        self.send_header("content-type", "text/html; charset=utf-8")
        self.send_header("content-length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_POST(self):
        if not CL.exists():
            self._json({"stdout": "", "stderr": "missing " + str(CL), "code": 2})
            return
        size = int(self.headers.get("content-length", "0"))
        try:
            body = json.loads(self.rfile.read(size).decode("utf-8")) if size else {}
        except Exception as e:
            self._json({"stdout": "", "stderr": str(e), "code": 2})
            return
        try:
            if self.path == "/api/build":
                mode = body.get("mode", "exe")
                suffix = ".c" if "printf" in body.get("source", "") else ".cpp"
                src = write_source(body.get("source", ""), suffix)
                out = src.with_suffix(".sys" if mode == "sys" else ".exe")
                args = ["/nologo", "/kernel" if mode == "sys" else "/O2", "/GS", "/EHa"] if mode == "sys" else ["/nologo", "/O2", "/std:c++17", "/EHsc"]
                args += [str(src), "/Fe:" + str(out)]
                stdout, stderr, code = run_tool(args)
                STATE["artifact"] = str(out) if out.exists() and code == 0 else ""
                if mode == "sys" and code == 0 and DUMPBIN.exists():
                    p = subprocess.run([str(DUMPBIN), "-k", str(out)], cwd=str(ROOT), capture_output=True, text=True, timeout=120)
                    stdout += "\n--- dumpbin -k ---\n" + p.stdout
                    stderr += p.stderr
                self._json({"stdout": stdout, "stderr": stderr, "code": code})
            elif self.path == "/api/run":
                artifact = STATE.get("artifact", "")
                if not artifact or not Path(artifact).exists():
                    self._json({"stdout": "", "stderr": "no build artifact", "code": 2})
                    return
                p = subprocess.run([artifact], cwd=str(ROOT), capture_output=True, text=True, timeout=30)
                self._json({"stdout": p.stdout, "stderr": p.stderr, "code": p.returncode})
            elif self.path == "/api/check":
                src = write_source(body.get("source", ""), ".c")
                out = src.with_suffix(".sys")
                args = ["/nologo", "/kernel", "/GS", "/EHa", str(src), "/Fe:" + str(out)]
                stdout, stderr, code = run_tool(args)
                if code == 0 and DUMPBIN.exists():
                    p = subprocess.run([str(DUMPBIN), "-k", str(out)], cwd=str(ROOT), capture_output=True, text=True, timeout=120)
                    stdout += "\n" + p.stdout
                    stderr += p.stderr
                    code = p.returncode
                self._json({"stdout": stdout, "stderr": stderr, "code": code})
            else:
                self.send_error(404)
        except Exception as e:
            self._json({"stdout": "", "stderr": str(e), "code": 2})


def main():
    server = ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
    print("mycl IDE: http://127.0.0.1:%d" % PORT)
    print("Ctrl+C to stop")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
