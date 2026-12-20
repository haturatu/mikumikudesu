"""Optional end-to-end tests. DAYO_SOCKET and DAYO_WORKER must be disposable servers."""
import asyncio
import os
from pathlib import Path
import sys
import tempfile
import unittest

from aiohttp.test_utils import TestClient, TestServer
from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client

from mikumikudesu import Client, distribute
from mikumikudesu.web import application


class AdapterTests(unittest.IsolatedAsyncioTestCase):
    async def test_gateway(self):
        token = "a" * 32
        headers = {"Authorization": "Bearer " + token}
        with tempfile.TemporaryDirectory() as temp:
            async with TestClient(TestServer(application(Client.connect(), token))) as api:
                self.assertEqual((await api.get("/v1/renderer/capabilities")).status, 401)
                response = await api.get("/v1/renderer/capabilities", headers=headers)
                self.assertEqual((await response.json())["active"], "preview")
                out = Path(temp) / "video.mp4"
                response = await api.post("/v1/render/video", headers=headers, json={
                    "output": str(out), "width": 64, "height": 64, "first": 0, "last": 4,
                })
                self.assertEqual(response.status, 202, await response.text())
                job = (await response.json())["jobId"]
                async with api.ws_connect("/v1/ws", headers=headers) as ws:
                    await ws.send_json(dict(jsonrpc="2.0", method="job.watch", params={"jobId": job}, id=2))
                    while True:
                        reply = await ws.receive_json(timeout=30)
                        if "id" in reply:
                            self.assertEqual(reply["result"]["status"], "completed")
                            break
                        self.assertEqual(reply["method"], "job.progress")
                self.assertGreater(out.stat().st_size, 0)
                response = await api.get("/v1/jobs/" + job, headers=headers)
                self.assertEqual((await response.json())["completed"], 5)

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
