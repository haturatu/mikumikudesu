import argparse
import json
import os
import shutil

from . import Client, distribute


def main():
    parser = argparse.ArgumentParser(prog="dayo-api")
    parser.add_argument("--socket", default=os.environ.get("DAYO_SOCKET"))
    commands = parser.add_subparsers(dest="command", required=True)
    call = commands.add_parser("call")
    call.add_argument("method")
    call.add_argument("params", nargs="?", default="{}", type=json.loads)
    web = commands.add_parser("web")
    web.add_argument("--socket", dest="socket", default=argparse.SUPPRESS)
    web.add_argument("--port", default=8765, type=int)
    commands.add_parser("mcp")
    farm = commands.add_parser("distribute")
    farm.add_argument("--worker", action="append", required=True)
    farm.add_argument("project")
    farm.add_argument("output")
    farm.add_argument("first", type=int)
    farm.add_argument("last", type=int)
    farm.add_argument("--params", type=json.loads, default={})
    args = parser.parse_args()
    if args.command == "distribute":
        print(json.dumps(distribute(args.worker, args.project, args.output, args.first, args.last, **args.params)))
        return
    if not args.socket:
        parser.error("Specify --socket or DAYO_SOCKET")
    client = Client(args.socket)
    if args.command == "web":
        gateway = shutil.which("dayo-gateway")
        if not gateway:
            parser.error("Install dayo-gateway or add its build directory to PATH")
        os.execv(gateway, [gateway, "--socket", args.socket, "--port", str(args.port)])
    elif args.command == "mcp":
        from .mcp import server
        server(client).run(transport="stdio")
    else:
        print(json.dumps(client.call(args.method, **args.params), ensure_ascii=False))


if __name__ == "__main__":
    main()
