"""Exercise the native gateway without a display, GPU, or installed Python SDK."""
import contextlib
from http.client import HTTPConnection
import json
import os
from pathlib import Path
import secrets
import socket
import socketserver
import subprocess
import sys
import tempfile
import threading
import time
import unittest


@contextlib.contextmanager
def gateway(binary, path):
    token = secrets.token_hex(32)
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    env = dict(os.environ, DAYO_API_TOKEN=token)
    with subprocess.Popen([binary, "--socket", path, "--port", str(port)], env=env) as process:
        try:
            for _ in range(200):
                if process.poll() is not None:
                    raise RuntimeError("Gateway exited during startup")
                try:
                    with socket.create_connection(("127.0.0.1", port), timeout=1):
                        break
                except OSError:
                    time.sleep(0.025)
            else:
                raise TimeoutError("Gateway did not listen")
            yield port, {"Authorization": "Bearer " + token}
        finally:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()


def http(port, method, path, headers, body=None):
    conn = HTTPConnection("127.0.0.1", port, timeout=10)
    try:
        conn.request(method, path, None if body is None else json.dumps(body),
                     {**headers, "Content-Type": "application/json"})
        response = conn.getresponse()
        data = response.read()
        if response.getheader("Content-Type", "").startswith("application/json"):
            data = json.loads(data)
        return response.status, data
    finally:
        conn.close()


class FakeRenderer(socketserver.StreamRequestHandler):
    def handle(self):
        request = json.loads(self.rfile.readline())
        method = request["method"]
        response = dict(jsonrpc="2.0", id=request["id"])
        if method == "render.frame":
            if request["params"].get("width", 1) > 8192:
                response["error"] = {"code": -32602, "message": "Invalid dimensions"}
            else:
                response["result"] = {"jobId": "17", "status": "queued"}
        elif method == "scene.clear":
            response["error"] = {"code": -32000, "message": "Renderer is busy"}
        else:
            response["result"] = {"method": method, "params": request["params"]}
        self.wfile.write(json.dumps(response).encode() + b"\n")


class GatewayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.binary = Path(sys.argv[1]).resolve()
        stack = contextlib.ExitStack()
        cls.addClassCleanup(stack.close)
        cls.path = str(Path(stack.enter_context(tempfile.TemporaryDirectory())) / "test.sock")
        server = stack.enter_context(socketserver.UnixStreamServer(cls.path, FakeRenderer))
        threading.Thread(target=server.serve_forever, daemon=True).start()
        stack.callback(server.shutdown)
        cls.port, cls.auth = stack.enter_context(gateway(cls.binary, cls.path))

    def test_docs(self):
        spec = json.loads(subprocess.check_output([self.binary, "--openapi"]))
        stored = Path(__file__).resolve().parents[1] / "docs/generated/openapi.json"
        self.assertEqual(spec, json.loads(stored.read_bytes()))
        self.assertEqual(http(self.port, "GET", "/openapi.json", {}), (200, spec))
        self.assertNotIn("/v1/server/shutdown", spec["paths"])
        self.assertEqual(spec["security"], [{"bearerAuth": []}])
        frame = spec["components"]["schemas"]["FrameDto"]
        self.assertEqual(frame["required"], ["output"])
        self.assertEqual(frame["properties"]["width"]["maximum"], 8192)
        self.assertEqual(frame["properties"]["height"]["default"], 1080)
        status, html = http(self.port, "GET", "/docs", {})
        self.assertEqual(status, 200)
        for asset in ["/swagger/swagger-ui.css", "/swagger/swagger-ui-bundle.js"]:
            self.assertIn(asset.encode(), html)
            self.assertEqual(http(self.port, "GET", asset, {})[0], 200)
        for path, operations in spec["paths"].items():
            for verb in operations:
                with self.subTest(path=path, verb=verb):
                    route = path.replace("{jobId}", "17")
                    self.assertEqual(http(self.port, verb.upper(), route, {})[0], 401)

    def test_auth(self):
        for path in ["/v1/ws", "/rpc", "/v1/renderer/capabilities"]:
            self.assertEqual(http(self.port, "GET" if path != "/rpc" else "POST", path,
                                  {"Authorization": "Bearer wrong"})[0], 401)
        request = dict(id=1, jsonrpc="2.0", method="server.shutdown")
        self.assertEqual(http(self.port, "POST", "/rpc", self.auth, request)[1]["error"]["code"], -32601)

    def test_rest(self):
        path = "/v1/render/frame"
        for invalid in [{}, {"output": "x.png", "width": 8193}, {"output": "x.png", "unknown": 1}]:
            self.assertEqual(http(self.port, "POST", path, self.auth, invalid)[0], 400)
        self.assertEqual(http(self.port, "POST", path, self.auth, {"output": "x.png"})[0], 202)
        self.assertEqual(http(self.port, "POST", "/v1/scene/clear", self.auth)[0], 409)
        for verb, method in [("GET", "job.status"), ("DELETE", "job.cancel")]:
            self.assertEqual(http(self.port, verb, "/v1/jobs/17", self.auth),
                             (200, {"method": method, "params": {"jobId": "17"}}))
        request = dict(id="test", jsonrpc="2.0", method="timeline.get", params={})
        self.assertEqual(http(self.port, "POST", "/rpc", self.auth, request)[1]["id"], "test")

    def test_websocket(self):
        try:
            from websockets.sync.client import connect
        except ImportError:
            self.skipTest("Install websockets to run the upgrade test")
        with connect(f"ws://127.0.0.1:{self.port}/v1/ws", additional_headers=self.auth, close_timeout=2) as ws:
            for method in ["timeline.get", "server.shutdown"]:
                ws.send(json.dumps(dict(id=5, jsonrpc="2.0", method=method, params={})))
                response = json.loads(ws.recv(timeout=5))
                self.assertEqual(response["id"], 5)
                if method == "server.shutdown":
                    self.assertEqual(response["error"]["code"], -32601)
                else:
                    self.assertEqual(response["result"]["method"], method)


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
