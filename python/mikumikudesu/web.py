"""Optional loopback gateway. The token grants the same file access as the renderer."""
import asyncio
import hmac
import json
import os

from aiohttp import WSMsgType, web

from . import RpcError


def application(client, token):
    if not token.isascii() or len(token) < 32 or not token.isprintable():
        raise ValueError("Set DAYO_API_TOKEN to a random ASCII secret of at least 32 characters")

    @web.middleware
    async def authorize(request, handler):
        expected = ("Bearer " + token).encode()
        if not hmac.compare_digest(request.headers.get("Authorization", "").encode(), expected):
            raise web.HTTPUnauthorized()
        try:
            return await handler(request)
        except RpcError as exc:
            status = {-32601: 404, -32602: 400}.get(exc.code, 409)
            return web.json_response({"code": exc.code, "error": str(exc)}, status=status)
        except (ValueError, TypeError) as exc:
            raise web.HTTPBadRequest(text=str(exc)) from exc
        except OSError as exc:
            raise web.HTTPBadGateway(text="Renderer unavailable") from exc

    async def invoke(method, params):
        if not isinstance(params, dict) or "method" in params:
            raise ValueError("Expected named parameters")
        return await asyncio.to_thread(client.call, method, **params)

    async def action(request):
        method = request.match_info["group"] + "." + request.match_info["action"]
        params = await request.json() if request.can_read_body else {}
        result = await invoke(method, params)
        return web.json_response(result, status=202 if method.startswith("render.") else 200)

    async def status(request):
        method = "job.cancel" if request.method == "DELETE" else "job.status"
        return web.json_response(await invoke(method, {"jobId": request.match_info["job"]}))

    async def capabilities(_request):
        return web.json_response(await invoke("renderer.capabilities", {}))

    async def websocket(request):
        ws = web.WebSocketResponse(max_msg_size=1024 * 1024, heartbeat=30)
        await ws.prepare(request)
        async for message in ws:
            if message.type != WSMsgType.TEXT:
                break
            request_id = None
            try:
                data = json.loads(message.data)
                if not isinstance(data, dict) or data.get("jsonrpc") != "2.0" or "id" not in data:
                    raise ValueError("Expected a JSON-RPC request with id")
                request_id = data["id"]
                if data.get("method") == "job.watch":
                    params = data.get("params", {})
                    while True:
                        state = await invoke("job.status", params)
                        if state["status"] not in {"queued", "running"}:
                            break
                        await ws.send_json(dict(jsonrpc="2.0", method="job.progress", params=state))
                        await asyncio.sleep(0.25)
                    response = dict(jsonrpc="2.0", id=request_id, result=state)
                else:
                    response = await asyncio.to_thread(client.request, data)
            except (OSError, ValueError, TypeError, RpcError) as exc:
                response = dict(jsonrpc="2.0", id=request_id,
                                error=dict(code=getattr(exc, "code", -32600), message=str(exc)))
            await ws.send_json(response)
        return ws

    app = web.Application(middlewares=[authorize])
    app.router.add_get("/v1/renderer/capabilities", capabilities)
    app.router.add_get("/v1/jobs/{job}", status)
    app.router.add_delete("/v1/jobs/{job}", status)
    app.router.add_post("/v1/{group}/{action}", action)
    app.router.add_get("/v1/ws", websocket)
    return app


def serve(client, port):
    web.run_app(application(client, os.environ.get("DAYO_API_TOKEN", "")), host="127.0.0.1", port=port)
