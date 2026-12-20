"""Client for a trusted local mikumikudesu render process."""
from __future__ import annotations

import json
import os
import socket
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path


class RpcError(RuntimeError):
    def __init__(self, error):
        self.code = error["code"]
        super().__init__(error["message"])


@dataclass(frozen=True)
class Job:
    client: Client
    id: str

    def status(self):
        return self.client.call("job.status", jobId=self.id)

    def cancel(self):
        return self.client.call("job.cancel", jobId=self.id)

    def wait(self, timeout=None, interval=0.1):
        deadline = None if timeout is None else time.monotonic() + timeout
        while True:
            state = self.status()
            if state["status"] == "completed":
                return state
            if state["status"] in ("failed", "cancelled"):
                raise RuntimeError(state.get("error", state["status"]))
            if deadline is not None and time.monotonic() >= deadline:
                raise TimeoutError(self.id)
            time.sleep(interval)


@dataclass(frozen=True)
class Model:
    client: Client
    id: int

    def load_motion(self, path, **params):
        return self.client.call("motion.load", path=path, modelId=self.id, **params)

    def remove(self):
        return self.client.call("model.remove", modelId=self.id)


class _Group:
    def __init__(self, client, group):
        self.client, self.group = client, group

    def __getattr__(self, operation):
        method = f"{self.group}.{operation}"

        def invoke(*args, **params):
            if args:
                key = {"load": "path", "save": "path", "select": "renderer", "seek": "frame"}.get(operation)
                if not key or len(args) != 1 or key in params:
                    raise TypeError("Use named parameters for " + method)
                params[key] = args[0]
            result = self.client.call(method, **params)
            if method == "model.load":
                return Model(self.client, result["id"])
            if self.group == "render":
                return Job(self.client, result["jobId"])
            return result

        return invoke


class Client:
    def __init__(self, path, timeout=120):
        self.path = os.fspath(path)
        self.timeout = timeout
        for group in ("scene", "model", "motion", "effect", "timeline", "camera", "light",
                      "bone", "morph", "renderer", "render", "job", "server"):
            setattr(self, group, _Group(self, group))

    @classmethod
    def connect(cls, path=None, **kwargs):
        client = cls(path or os.environ["DAYO_SOCKET"], **kwargs)
        client.renderer.capabilities()
        return client

    def request(self, request):
        wire = json.dumps(request, default=os.fspath, allow_nan=False).encode() + b"\n"
        if len(wire) > 1024 * 1024:
            raise ValueError("Request exceeds 1 MiB")
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as stream:
            stream.settimeout(self.timeout)
            stream.connect(self.path)
            stream.sendall(wire)
            with stream.makefile("rb") as source:
                line = source.readline()
            if not line:
                raise ConnectionError("Renderer closed connection")
            return json.loads(line)

    def call(self, method, **params):
        response = self.request(dict(jsonrpc="2.0", method=method, params=params, id=1))
        if "error" in response:
            raise RpcError(response["error"])
        return response["result"]

    def pixels(self, width, height, **params):
        """Read packed RGBA8 via a private tmpfs file on the local host."""
        with tempfile.TemporaryDirectory(dir="/dev/shm") as directory:
            path = Path(directory) / "frame.rgba"
            self.render.frame(output=path, width=width, height=height, format="rgba", **params).wait()
            data = path.read_bytes()
            if len(data) != width * height * 4:
                raise ValueError("Unexpected RGBA buffer size")
            return data


def distribute(sockets, project, output, first, last, **params):
    """Render non-overlapping, inclusive ranges on dedicated workers with shared paths."""
    if not sockets or len(set(map(os.fspath, sockets))) != len(sockets) or first < 0 or last < first:
        raise ValueError("Expected unique worker sockets and an ordered frame range")
    count = last - first + 1
    workers = min(count, len(sockets))

    def run(index):
        client = Client.connect(sockets[index])
        client.scene.load(Path(project).resolve())
        return client.render.sequence(
            output=Path(output).resolve(),
            first=first + count * index // workers,
            last=first + count * (index + 1) // workers - 1,
            **params,
        ).wait()

    with ThreadPoolExecutor(max_workers=workers) as pool:
        return list(pool.map(run, range(workers)))
