"""Optional end-to-end tests. DAYO_SOCKET and DAYO_WORKER must be disposable servers."""
import asyncio
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest

from websockets.asyncio.client import connect
from gateway_tests import gateway, http
from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client

from mikumikudesu import Client, distribute



class AdapterTests(unittest.IsolatedAsyncioTestCase):
    async def test_gateway(self):
        binary = os.environ.get("DAYO_GATEWAY", "dayo-gateway")
        with tempfile.TemporaryDirectory() as temp, gateway(binary, os.environ["DAYO_SOCKET"]) as (port, auth):
            self.assertEqual(http(port, "GET", "/v1/renderer/capabilities", {})[0], 401)
            self.assertEqual(http(port, "GET", "/v1/renderer/capabilities", auth)[1]["active"], "preview")
            out = Path(temp) / "video.mp4"
            status, response = http(port, "POST", "/v1/render/video", auth, {
                "output": str(out), "width": 64, "height": 64, "first": 0, "last": 4,
            })
            self.assertEqual(status, 202, response)
            job = response["jobId"]
            async with connect(f"ws://127.0.0.1:{port}/v1/ws", additional_headers=auth) as ws:
                await ws.send(json.dumps(dict(jsonrpc="2.0", method="job.watch", params={"jobId": job}, id=2)))
                while True:
                    reply = json.loads(await asyncio.wait_for(ws.recv(), 30))
                    if "id" in reply:
                        self.assertEqual(reply["result"]["status"], "completed")
                        break
                    self.assertEqual(reply["method"], "job.progress")
            self.assertGreater(out.stat().st_size, 0)
            self.assertEqual(http(port, "GET", "/v1/jobs/" + job, auth)[1]["completed"], 5)

    async def test_mcp(self):
        params = StdioServerParameters(command=sys.executable, args=["-m", "mikumikudesu", "mcp"],
                                       env={k: os.environ[k] for k in ("DAYO_SOCKET", "PYTHONPATH") if k in os.environ})
        async with stdio_client(params) as (reader, writer):
            async with ClientSession(reader, writer) as session:
                await session.initialize()
                tools = await session.list_tools()
                self.assertIn("render_frame", [t.name for t in tools.tools])
                result = await session.call_tool("renderer_capabilities", {})
                self.assertFalse(result.isError)

    async def test_workers(self):
        with tempfile.TemporaryDirectory() as temp:
            project = Path(temp) / "scene.dayo"
            client = Client.connect()
            client.scene.save(project)
            jobs = await asyncio.to_thread(
                distribute, [client.path, os.environ["DAYO_WORKER"]], project, temp, 1, 5, width=64, height=64)
            self.assertEqual([j["completed"] for j in jobs], [2, 3])
            self.assertEqual(sorted(p.name for p in Path(temp).glob("*.png")),
                             [f"frame_{i:06}.png" for i in range(1, 6)])


if __name__ == "__main__":
    unittest.main()
