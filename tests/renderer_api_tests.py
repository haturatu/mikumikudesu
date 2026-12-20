"""Run against a real display-free Vulkan device, including Lavapipe."""
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile
import time
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "python"))
from mikumikudesu import Client, RpcError

BINARY = Path(sys.argv[1]).resolve()


def triangle(path):
    """PMX triangle with one bone and a vertex morph."""
    data = bytearray()

    def add(fmt, *values):
        data.extend(struct.pack("<" + fmt, *values))

    def text(value):
        add("i", len(value))
        data.extend(value.encode("ascii"))

    add("4sf9B", b"PMX ", 2.0, 8, 1, 0, 4, 4, 4, 4, 4, 4)
    for value in ("triangle", "triangle", "", ""):
        text(value)
    add("i", 3)
    for x, y in ((-1, -1), (0, 1), (1, -1)):
        add("8fBif", x, y, 0, 0, 0, -1, 0, 0, 0, 0, 1)
    add("6i", 3, 0, 1, 2, 0, 1)
    text("mat")
    text("mat")
    add("11fB5fiiBBi", 1, 1, 1, 1, *([0]*7), 1, *([0]*5), -1, -1, 0, 0, -1)
    text("")
    add("ii", 3, 1)
    text("root")
    text("root")
    add("3fiiH3f", 0, 0, 0, -1, 0, 30, 0, 1, 0)
    add("i", 1)
    text("smile")
    text("smile")
    add("BBii3f", 1, 1, 1, 0, 0, 0.5, 0)
    add("3i", 0, 0, 0)
    path.write_bytes(data)


class RendererTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        cls.root = Path(temp.name)
        address = cls.root / "api.sock"
        env = dict(os.environ)
        for key in ("DISPLAY", "WAYLAND_DISPLAY"):
            env.pop(key, None)
        cls.process = subprocess.Popen(
            [BINARY, "--headless", "--no-validation", "--rpc-socket", address],
            cwd=cls.root, env=env,
        )
        cls.addClassCleanup(cls.stop)
        for _ in range(600):
            if cls.process.poll() is not None:
                raise RuntimeError("Renderer failed to start")
            if address.exists():
                break
            time.sleep(0.05)
        cls.client = Client.connect(address, timeout=30)

    @classmethod
    def stop(cls):
        if cls.process.poll() is None:
            try:
                cls.client.server.shutdown()
                if cls.process.wait(15) != 0:
                    raise RuntimeError("Unclean shutdown")
            finally:
                if cls.process.poll() is None:
                    cls.process.kill()
                    cls.process.wait()

    def test_protocol(self):
        c = self.client
        self.assertEqual(Path(c.path).stat().st_mode & 0o777, 0o600)
        self.assertTrue(c.renderer.capabilities()["headless"])
        with socket.socket(socket.AF_UNIX) as peer:
            peer.settimeout(5)
            peer.connect(c.path)
            peer.sendall(b'{bad json}\n')
            self.assertIn(b'-32700', peer.recv(4096))
            peer.sendall(b'{"jsonrpc":')
            self.assertEqual(c.renderer.select("preview")["active"], "preview")
        with self.assertRaises(RpcError) as error:
            c.call("not.a.method")
        self.assertEqual(error.exception.code, -32601)
        with self.assertRaises(RpcError):
            c.render.frame(output="invalid.png", width=-1)
        replies = c.request([dict(jsonrpc="2.0", method="timeline.pause"),
                             dict(jsonrpc="2.0", method="timeline.get", id="x")])
        self.assertEqual(len(replies), 1)
        self.assertFalse(replies[0]["result"]["playing"])

    def test_edit(self):
        c = self.client
        c.scene.clear()
        triangle(self.root / "model.pmx")
        model = c.model.load(self.root / "model.pmx")
        self.assertEqual(c.model.list()[0]["id"], model.id)
        c.bone.setTransform(modelId=model.id, name="root", frame=10,
                            translation=[0, 1, 0], rotation=[0, 0, 0, 1])
        c.morph.setWeight(modelId=model.id, name="smile", weight=0.5, frame=5)
        c.light.set(color=[1, 1, 1], direction=[0, -1, 0])
        self.assertEqual(c.timeline.seek(5)["frame"], 5)
        c.camera.set(target=[1, 2, 3], fov=55, position=[1, 2, -4])
        self.assertAlmostEqual(c.camera.get()["fov"], 55, places=4)
        self.assertEqual(c.camera.get()["distance"], 7)
        project = self.root / "test.dayo"
        c.scene.save(project)
        model.remove()
        self.assertEqual(c.model.list(), [])
        c.scene.load(project)
        self.assertEqual(len(c.model.list()), 1)
        c.scene.clear()

    def test_output(self):
        c = self.client
        c.scene.clear()
        size = dict(width=64, height=64)
        out = self.root / "test.png"
        c.renderer.configure(samples=2, exposure=0.5, quality="balanced")
        job = c.render.frame(output=out, frame=1, **size)
        self.assertEqual(job.wait(30)["completed"], 1)
        self.assertEqual(out.read_bytes()[:8], b"\x89PNG\r\n\x1a\n")
        with self.assertRaises(RpcError):
            c.render.frame(output=out, **size)
        self.assertEqual(len(c.pixels(**size)), 64 * 64 * 4)
        job = c.render.sequence(output=self.root, first=1, last=3, **size)
        self.assertEqual(job.wait(30)["completed"], 3)
        self.assertEqual(len(list(self.root.glob("frame_*.png"))), 3)
        job = c.render.sequence(output=self.root / "cancel", first=0, last=10000, **size)
        with self.assertRaises(RpcError):
            c.scene.clear()
        self.assertEqual(job.cancel()["status"], "cancelled")
        self.assertFalse(c.renderer.capabilities()["busy"])


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
