![](.github/vera.jpg)

# VERA  [![](https://img.shields.io/static/v1?label=Sponsor&message=%E2%9D%A4&logo=GitHub&color=%23fe8e86)](https://github.com/sponsors/patriciogonzalezvivo)

VERA is a powerful C++14 and OpenGL/WebGL framework designed for creating and displaying real-time visual applications on a wide variety of surfaces and devices. 

## Features
VERA brings low level support for modern CG techniques such as:
- GLSL Shaders affordances for: hot-reloading, libraries (ex: [LYGIA](https://lygia.xyz/)) and define flag injection
- Geometry generation and manipulation (2D/3D)
- Camera controls (orbit, first-person, etc)
- Transform stack (push/pop)
- Basic 2D/3D drawing API (points, lines, shapes, meshes, etc)
- Textures loading and manipulation
- Offscreen Framebuffers
- Double buffering (ping-pong)
- Post-processing effects
- Pyramid algorithms (ex: poisson fill)
- Flood algorithms (ex: jump flood for sdf generation)
- FXAA Anti-aliasing
- 3D Models loading and rendering, including: PLY, OBJ, GLTF/GLB and STL formats.
- GSPLAT loading and rendering
- PBR Materials
- HDRI Environments and Lighting
- Dynamic Atmospheric Lighting
- Shadow Mapping
- TTF Font loading and rendering
- Audio input analysis (FFT, Amplitude)
- Video input/output (ffmpeg based)
- Histogram Equalization
- Centralized asset management (shaders, textures, models, fonts, lights, etc)
- A text command system (console, OSC, WASM) and [AI agent support through MCP](#commands-and-ai-agents-mcp)
- Runtime GPU selection on hybrid-graphics machines

VERA applications can be compiled as:
- native OpenGL/ES app on Linux, Windows and macOS (with support for ARM and x86 architectures). On Linux it uses Wayland by default, with X11 as a fallback (see `VERA_BACKEND` in [AGENTS.md](AGENTS.md#build))
- console OpenGL/ES app for embedded systems (such as Raspberry Pi, Nvidia Jetson Nano, Khadas VIM4, etc) without a window manager. A Raspberry Pi with no Wayland/X11 libraries installed selects this automatically
- browser WASM/WebGL2 app (the command system works there too; MCP is native only)

VERA brings support for more novel displays and surfaces such as:
- [Looking Glass Holographic Displays](https://lookingglassfactory.com/)
- [WebXR](https://www.w3.org/TR/webxr/)

## GPU selection (hybrid graphics)

On Linux/BSD machines with more than one GPU, VERA runs on the discrete one by default (NVIDIA PRIME render offload, or `DRI_PRIME=1` for AMD). Variables you already set are never overridden, and single-GPU machines are untouched. If the discrete GPU can't create a window, VERA restarts the app on the integrated GPU. On Windows the executable asks the driver for the high-performance GPU. On macOS and in the browser the system picks the GPU.

Offloading costs battery on laptops, so set `VERA_GPU` to choose:

| `VERA_GPU` | |
|---|---|
| `auto` (default) | offload to the discrete GPU on hybrid systems |
| `discrete` | same as `auto` |
| `integrated` (also `default`, `off`, `0`) | keep the default GPU |

Apps can expose this as a flag by setting `VERA_GPU` before the window is created (glslViewer: `--gpu auto|discrete|integrated`). See [AGENTS.md](AGENTS.md) for details.

## Commands and AI agents (MCP)

`vera/ui/` turns any VERA app into something AI agents can inspect and control. It provides:
- a text command system (`Command`, `CommandList`): every feature is a command first, and it is reachable from the console, OSC, WASM and MCP at once;
- a [Model Context Protocol](https://modelcontextprotocol.io) server (`McpServer`) that exposes those commands as tools, plus your own tools and resources;
- a broker (`vera-mcp`) that discovers, launches and drives multiple app instances, each with a unique id (for example `glslViewer-4f3a9c`).

Ready-made tools:

| Tool | What it does |
|---|---|
| `run_command`, `list_commands`, `help` | Run commands (several lines in one string, or an array), and discover them. |
| `instance_info` | Id, version, pid, working folder and app-specific details of an instance. |
| `capture_frame` | Returns the next frame as a PNG image. Apps can add options through `addCaptureFrameTool`, for example a `buffer` to capture one render pass. |
| `diff_frames` | Compares two PNGs, or a PNG against the live frame (`addDiffFramesTool`): error metrics (mean error, RMSE, PSNR, percentage of different pixels, bounding box) and a heatmap image. Useful for visual regression tests and "did my change alter the look" checks. |

Apps add their own tools with `addTool`, call other tools with `runTool`, and publish resources with `addResource`.

Connect an agent in one of three ways:
- **Broker (recommended):** register `vera-mcp` once in the agent harness (`copilot mcp add vera -- /path/to/vera-mcp`). Apps started with `--mcp-listen` are discovered, and the broker can also launch new instances.
- **Listen:** `<app> --mcp-listen` keeps the normal app and console, and lets the broker reach it.
- **Direct:** `<app> --mcp` serves one dedicated instance over stdin/stdout.

MCP is native only (Unix sockets for the broker). In WASM, the same commands are driven through exported functions.

See [AGENTS.md](AGENTS.md) and the skill in [.agents/skills/vera-commands-mcp](.agents/skills/vera-commands-mcp/SKILL.md). For a complete app, [glslViewer](https://github.com/patriciogonzalezvivo/glslViewer) builds on it, adding tools to benchmark rendering, capture variations and turntables, and diff frames.

## About VERA
VERA is the merge between [ADA](https://github.com/patriciogonzalezvivo/ada) (a minimal library to create OpenGL ES & WebGL apps) and [HILMA](https://github.com/patriciogonzalezvivo/hilma) (a 2D/3D geometry library). 

VERA have an `App` class and a drawing API similar to [P5js's API](https://p5js.org/reference/) that could be use for more novel artist that are searching to improve the performance of their art works or displaying them in a bigger set of formats, devices or displays. This doesn't mean P5js code, addons and plugins will work out of the box in VERA, but mostly that `app.h` and `ops/draw.h` will provide functionality familiar and (when possible) width identical behavior. At the end of the day C++ is a different programing language with specific and unique sintax. Hopefully VERA can also serve for generative or novel artist already familiar to [Processing](https://p5js.org/reference/) and [P5js](https://p5js.org/reference/) that desire to adventure into C++. It can be provide a nice transition to [OpenFrameworks](https://github.com/openframeworks/openFrameworks) and [Cinder](https://github.com/cinder/Cinder).

Ultimately VERA is designed to let artist code their works once and display them in a bigger range of surfaces. From native apps to custom displays powered by embedded systems such as [Raspberry Pi](https://www.raspberrypi.org/); or from holographic screen like those from [Looking Glass Factory](https://lookingglassfactory.com/), sandboxed web app (like [generative NFT projects](https://objkt.com/asset/hicetnunc/447619) ) to [AR/VR experiences through WebXR protocol](https://www.w3.org/TR/webxr/).

## Examples and projects using VERA

- [empty example](https://patriciogonzalezvivo.github.io/vera_empty/)
- [hello world example](https://patriciogonzalezvivo.github.io/vera_hello_world/).
- [gsplat render example](https://patriciogonzalezvivo.github.io/vera_gsplat/) 

## Support VERA

By sponsoring VERA development or contribute by helping to:
- fix bugs
- improve the documentation
- create more examples
- bring support for more devices and type of displays (specifically embedded systems such as Raspberry Pi, Nvidia Jetson Nano, Khadas VIM4, etc)
- expand the drawing API (`ops/draw.h`) to better match P5js API
- migrate the underlying graphic API to WebGPU
