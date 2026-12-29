#!/usr/bin/env python3
"""Local web UI for exprc. Standard library only.

GET  /              the single-page UI
POST /api/evaluate  {"expression": str, "variables": {name: value}, "optimize": bool}
                    -> the output of `exprc --json`
"""

import argparse
import json
import os
import subprocess
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

WEB_DIR = Path(__file__).resolve().parent
MAX_BODY_BYTES = 64 * 1024
TIMEOUT_SECONDS = 5


class BadRequest(Exception):
    pass


def find_exprc():
    configured = os.environ.get("EXPRC")
    return Path(configured).resolve() if configured else WEB_DIR.parent / "exprc"


def build_command(exprc, request):
    """Turn a decoded request into an argument list (never a shell string)."""
    if not isinstance(request, dict):
        raise BadRequest("the request body must be a JSON object")
    expression = request.get("expression")
    variables = request.get("variables", {})
    optimize = request.get("optimize", True)
    if not isinstance(expression, str):
        raise BadRequest("'expression' must be a string")
    if not isinstance(variables, dict) or not all(isinstance(v, str) for v in variables.values()):
        raise BadRequest("'variables' must map names to strings")
    if not isinstance(optimize, bool):
        raise BadRequest("'optimize' must be true or false")

    command = [str(exprc), "--json"]
    if not optimize:
        command.append("--no-opt")
    for name, value in variables.items():
        command += ["--var", f"{name}={value}"]
    command += ["--", expression]
    if any("\0" in argument for argument in command):
        raise BadRequest("NUL characters are not allowed")
    return command


def evaluate(exprc, request):
    command = build_command(exprc, request)
    try:
        done = subprocess.run(command, capture_output=True, timeout=TIMEOUT_SECONDS, check=False)
    except UnicodeEncodeError as error:
        raise BadRequest("the request contains invalid Unicode") from error
    # 0: evaluated, 1: the expression has errors (reported inside the JSON),
    # 2: a variable was rejected before evaluation (reported on stderr).
    if done.returncode in (0, 1) and done.stdout:
        return done.stdout
    message = done.stderr.decode("utf-8", "replace").strip()
    if done.returncode == 2:
        raise BadRequest(message)
    raise RuntimeError(message or f"exprc exited with status {done.returncode}")


class Handler(BaseHTTPRequestHandler):
    exprc = find_exprc()

    def do_GET(self):
        if self.path.split("?")[0] in ("/", "/index.html"):
            self.reply(200, "text/html; charset=utf-8", (WEB_DIR / "index.html").read_bytes())
        else:
            self.reply_error(404, "not found")

    def do_POST(self):
        if self.path != "/api/evaluate":
            self.reply_error(404, "not found")
            return
        try:
            self.reply(200, "application/json", evaluate(self.exprc, self.read_json()))
        except BadRequest as error:
            self.reply_error(400, str(error))
        except subprocess.TimeoutExpired:
            self.reply_error(504, "evaluation timed out")
        except FileNotFoundError:
            self.reply_error(500, "exprc not found; run `make` first")
        except (OSError, RuntimeError) as error:
            self.reply_error(500, str(error))

    def read_json(self):
        try:
            length = int(self.headers.get("Content-Length", ""))
        except ValueError:
            raise BadRequest("a Content-Length header is required") from None
        if not 0 <= length <= MAX_BODY_BYTES:
            self.close_connection = True
            raise BadRequest(f"the request body is limited to {MAX_BODY_BYTES} bytes")
        try:
            return json.loads(self.rfile.read(length))
        except (ValueError, RecursionError):
            raise BadRequest("the request body is not valid JSON") from None

    def reply_error(self, status, message):
        self.reply(status, "application/json", json.dumps({"error": message}).encode())

    def reply(self, status, content_type, body):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)


def main():
    parser = argparse.ArgumentParser(description="Serve the exprc web UI.")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8000)
    args = parser.parse_args()
    if not Handler.exprc.is_file():
        sys.exit(f"{Handler.exprc} not found; run `make` first")
    with ThreadingHTTPServer((args.host, args.port), Handler) as server:
        print(f"exprc web UI: http://{args.host}:{server.server_port}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            print()


if __name__ == "__main__":
    main()
