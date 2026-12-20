"""Optional MCP stdio server for a trusted editor client."""
from typing import Any, Literal

from mcp.server.fastmcp import FastMCP


def server(client):
    api = FastMCP("mikumikudesu")

    @api.tool()
    def renderer_capabilities() -> dict:
        """Inspect available graphics features and active renderer."""
        return client.renderer.capabilities()

    @api.tool()
    def scene_load(path: str) -> dict:
        """Replace the current scene with a trusted .dayo project."""
        return client.scene.load(path)

    @api.tool()
    def render_frame(output: str, frame: int, width: int = 1920, height: int = 1080) -> dict:
        """Start a PNG export without overwriting an existing file."""
        return client.call("render.frame", output=output, frame=frame, width=width, height=height)

    @api.tool()
    def job_status(job_id: str) -> dict:
        """Check the progress of an asynchronous export."""
        return client.job.status(jobId=job_id)

    @api.tool()
    def renderer_command(
        method: Literal[
            "scene.save", "scene.clear", "model.load", "model.list", "model.remove",
            "motion.load", "effect.load", "timeline.get", "timeline.play", "timeline.pause",
            "timeline.seek", "camera.get", "camera.set", "light.set", "bone.setTransform",
            "morph.setWeight", "renderer.list", "renderer.select", "renderer.configure",
            "render.frame", "render.sequence", "render.video", "job.cancel",
        ],
        params: dict[str, Any],
    ) -> Any:
        """Send named parameters to the local renderer. Use only trusted assets and output paths."""
        return client.call(method, **params)

    return api
