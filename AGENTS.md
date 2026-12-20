# VERA — notes for coding agents

VERA is a C++14 OpenGL / OpenGL ES / WebGL2 framework (namespace `vera`). It builds natively (macOS, Linux, Windows, headless or KMS/DRM on embedded boards) and as a WASM module with Emscripten. Apps built on it include [glslViewer](https://github.com/patriciogonzalezvivo/glslViewer) and Astros. Both ship VERA as a git submodule in `deps/vera`.

Rules for changes here:
- **C++14 only**: no `std::optional`, `std::filesystem`, structured bindings, `if constexpr`, etc.
- **Every change must compile on all targets**: native, `EMSCRIPTEN`, and `_WIN32`. Guard platform-specific code with `#if` (see `src/ui/mcpRegistry.cpp`).
- **Public headers** live in `include/vera/<module>/`; implementations in `src/<module>/`. Add new `.cpp` files to `VERA_SOURCES` and new headers to the matching `*_HEADER` list in `src/CMakeLists.txt`.
- **Apps include headers as** `#include "vera/<module>/<file>.h"`.
- **Python bindings (SWIG)**: `vera.i`, `glm.i`, `numpy.i`. Keep them in sync when changing public signatures they wrap.

The command and MCP system (`vera/ui/`) is covered in depth in [Commands and agent (MCP) support](#commands-and-agent-mcp-support). A step-by-step skill lives in [`.agents/skills/vera-commands-mcp/SKILL.md`](.agents/skills/vera-commands-mcp/SKILL.md).

---

## Build

VERA is consumed with `add_subdirectory(deps/vera)` and `target_link_libraries(<app> PRIVATE vera)`.

```bash
cmake -B build && cmake --build build -j8                          # native
source <emsdk>/emsdk_env.sh && emcmake cmake -B build_wasm && cmake --build build_wasm -j8   # wasm
```

Build options:
- `ENABLE_LIBAV` (default `ON`): FFmpeg audio/video streams.
- `VERA_BACKEND` (default `auto`; Linux/BSD only): window backend, chosen in `cmake/VeraBackend.cmake`.
  - `auto` prefers Wayland; X11 is also built when its dev headers are installed, so GLFW falls back to it inside an X11 session. With only one of them installed, that one is used. With neither, a Raspberry Pi falls back to the console DRM/Broadcom driver (like `NO_X11`) and any other machine stops with an error listing the packages to install.
  - `wayland`, `x11` or `drm` force one backend and fail if its dev files are missing.
  - Legacy switches still work: `-DWAYLAND=ON` (Wayland only), `-DNO_X11=ON` / `-DFORCE_DRM=ON` (console driver).
  - Dev packages (Debian/Ubuntu): `libwayland-dev libxkbcommon-dev` for Wayland, `xorg-dev` for X11.
- Building VERA on its own also builds `examples/`.

Runtime GPU selection (hybrid graphics), in `src/window.cpp` (`selectGPU`, before `glfwInit`):
- Linux/BSD: with more than one GPU in `/sys/class/drm`, an NVIDIA driver loaded sets the PRIME render-offload variables (`__NV_PRIME_RENDER_OFFLOAD`, `__GLX_VENDOR_LIBRARY_NAME`, `__EGL_VENDOR_LIBRARY_FILENAMES`, `__VK_LAYER_NV_optimus`); AMD + other GPU sets `DRI_PRIME=1`. Variables the user already set are never overridden. Single-GPU machines are untouched.
- `VERA_GPU=integrated` (also `default`, `off`, `0`) disables it; offloading costs battery on laptops. Apps can expose it as a flag by setting `VERA_GPU` before the window is created (glslViewer: `--gpu auto|discrete|integrated`). When the discrete GPU fails, VERA re-executes the app with `VERA_GPU=integrated` and `VERA_GPU_FALLBACK=1`; a flag must not override `VERA_GPU` in that case.
- `VERA_GPU=amd` (also `radeon`) forces the AMD GPU through Mesa (`DRI_PRIME=pci-...`, Mesa GLX/EGL vendor) and unsets NVIDIA offload variables inherited from the environment, so the NVIDIA GPU stays free (e.g. for an LLM). Without an AMD GPU it warns and keeps the default.
- Windows: the executable exports `NvOptimusEnablement` and `AmdPowerXpressRequestHighPerformance`.
- macOS and Emscripten: no-op (the OS picks the GPU).

`vera-mcp` (the standalone MCP broker) is built next to the app binary, in `${CMAKE_BINARY_DIR}`. It isn't built for Emscripten or Windows. With Emscripten the MCP sources aren't compiled at all; see [WASM: commands only, no MCP](#wasm-commands-only-no-mcp).

---

## API map

| Module | Header(s) | What's there |
|---|---|---|
| App | `app.h` | `vera::App`: subclass it and override `setup/update/draw/close`, input callbacks (`onKeyPress`, `onMouseDrag`, `onScroll`, `onDrop`, …), `run(WindowProperties)`, or drive the loop yourself (native only) with `begin()`, `while (step()) {}`, `end()`. It owns a `commands` list and a `commandQueue` that is drained on the main thread before every `update()` (set `autoProcessCommands = false` and call `processCommands(&mutex)` yourself to choose where and under which lock). Also `orbitControl()`, `save()`, `beginExport()`, `exit()`, and date/time helpers. It exposes `width`, `height`, `mouseX`, … like P5/Processing. |
| Window / GL context | `window.h` | `initGL/updateGL/renderGL/closeGL`. `WindowProperties` covers style: `REGULAR`, `HEADLESS`, `FULLSCREEN`, `ALLWAYS_ON_TOP`, `LENTICULAR`, … plus `msaa` and GL version. Window size/title/vsync/fullscreen, time (`getTime`, `getDelta`, `getFps`), mouse/keyboard state, extension queries, and event callback setters. |
| Drawing | `ops/draw.h` | Immediate-mode, P5js-like API: `background`, `fill/stroke/noFill/noStroke`, `strokeWeight`, `push/pop`, `translate/rotate/scale`, 2D primitives (`rect`, `circle`, `line`, `triangle`, `quad`, `arc`, …) and 3D primitives (`box`, `sphere`, `plane`, `model`). Also images, text and fonts (`text`, `textSize`, `loadFont`), labels, shaders (`loadShader`, `createShader`, `shader`, `resetShader`), cameras (`createCamera`, `setCamera`, `perspective`, `ortho`), lights, and `scene`. |
| Shaders | `gl/shader.h` | `vera::Shader`: `load(frag, vert, onError)`, `use`, `setUniform*`, defines (via `HaveDefines`), and hot reload. **Diagnostics:** `getState()`, `getDiagnostics()`, the global `getShaderReports()`, `getShaderCompileCount()` and `waitForShaderCompile()`, and `parseShaderLog()`. See [Shader diagnostics](#shader-diagnostics). |
| GL resources | `gl/*.h` | `Texture`, `TextureCube`, `TextureBump`, `TextureStream*` (video/AV/audio/sequence/MMAL/OMX), `Fbo`, `PingPong`, `Pyramid` (poisson fill), `Flood` (jump flood / SDF), `Vbo`, `VertexLayout`, uniform helpers, `#define` management (`HaveDefines`), and blend/culling modes (`gl.h`). Read-back: `readPixels(fbo, x, y, w, h, format, type, ptr)` restores the FBO binding and pack alignment; `saveFramebuffer(file, fbo, w, h)` writes PNG/JPG/… or float `.hdr` (`gl/textureProps.h`). |
| Scene graph | `types/*.h` | `Node` (transform), `Camera` (projection, orbit, exposure), `Light` (point/directional/spot, shadow maps), `Model` (`Vbo` + `Shader` + `Material`), `Mesh` (CPU geometry), `Material` (PBR), `Scene` (registry of models, textures, cubemaps, lights, cameras, fonts, streams, and sky/sun), `Gsplat` (gaussian splats), `Font`, `Label`, `Image`, and geometry (`BoundingBox`, `BVH`, `Polyline`, `Triangle`, `Line`, `Plane`, `Ray`, `Shape`). |
| Geometry ops | `ops/geom.h`, `ops/meshes.h`, `ops/intersection.h` | Transforms, area, bounding box, simplify; mesh generators (`boxMesh`, `sphereMesh`, `icosphereMesh`, `planeMesh`, `gridMesh`, `floorMesh`, `cylinderMesh`, `coneMesh`, `toTerrain`, …); ray/plane/triangle intersections. |
| Image ops | `ops/image.h`, `ops/pixel.h` | Image processing: levels, gamma, SDF, normal and height maps, channel split/merge, sprites. Pixel IO: `loadPixels*` and `savePixels*` (8/16-bit and float, base64), sRGB↔linear. |
| Environment | `ops/env.h` | Cubemaps from equirectangular images or crosses, procedural sky, dynamic cubemaps. |
| Math | `ops/math.h` | `random*`, `noise*`, `lerp`, `remap`, `saturate`, … (on top of GLM). |
| Strings / files | `ops/string.h`, `ops/fs.h`, `ops/time.h` | `split`, `toFloat/toInt/toString`, … Strict argument parsers for commands: `parseBool` (on/off, true/false, yes/no, 1/0), `parseNumber` (whole string must be a finite number, see `isNumber`), `parseLatLng`, and `parseDateTime` (`YYYY-MM-DD,HH:MM[:SS][,local\|utc]` or ISO 8601) into a `DateTime`. File helpers: `getExt`, `glob`, `urlExists`, base64. GLSL `#include` resolution: `resolveGlsl`, `loadGlslFrom`, and `GlslSourceMap` for mapping compiled lines back to files. |
| Model IO | `io/obj.h`, `io/ply.h`, `io/stl.h`, `io/gltf.h` | Load meshes/scenes into a `Scene` or `Mesh`. |
| XR | `xr/xr.h`, `xr/holoPlay.h` | WebXR, and Looking Glass quilts / lenticular rendering. |
| Built-in shaders | `shaders/*.h` | Default/error/scene/billboard/FXAA/plot/gsplat shader sources. |
| **Commands & MCP** | `ui/command.h`, `ui/commandQueue.h`, `ui/mcpServer.h`, `ui/mcpRegistry.h`, `ui/mcpBroker.h` | Text command system, MCP server, and multi-instance broker (below). |

**Angles are radians** throughout the C++ API, as in P5/GLM/GLSL: `rotate`, `perspective(fovy, …)`, `Camera::setFOV/getFOV` (vertical FOV, default 40° = `glm::radians(40.0f)`), and the `u_cameraFov` uniform. For a CUSTOM perspective camera (e.g. from intrinsics) `getFOV()` is derived from the projection matrix and `setFOV()` rescales the focal lengths. Convert from degrees only at user-facing boundaries such as text commands.

Minimal app:

```cpp
#include "vera/app.h"
class MyApp : public vera::App {
    void setup() override { background(0.1f); }
    void draw()  override { background(0.1f); fill(1.0f, 0.3f, 0.2f); circle(width * 0.5f, height * 0.5f, 100.0f); }
};
int main(int argc, char** argv) { MyApp app; app.run(); return 0; }
```

---

## Commands and agent (MCP) support

The idea is that **every app capability is a text command**. The same `CommandList` then serves:
- the interactive console,
- startup arguments (`-e cmd`),
- OSC,
- WASM (`Module.command("...")`),
- AI agents through the **Model Context Protocol** (MCP).

### Layers

| Layer | Header | Role |
|---|---|---|
| `Command`, `CommandList` | `ui/command.h` | `Command(trigger, exec, formula, description, mutex = true, flags)`. Each `exec(line)` returns `true` when it handles the line. Flags: `COMMAND_READ_ONLY`, `COMMAND_WRITES_FILES`, `COMMAND_BLOCKING`, `COMMAND_EXIT`. |
| Dispatch | `ui/command.h` | `runCommand(list, line, mutex, fallback)` dispatches without capturing output. `executeCommand(...)` does the same but **captures** what the command prints to `std::cout`/`std::cerr` into a `CommandResult {status, output, error, handledBy}`. Also `findCommand`, `suggestCommands`, `commandsHelp`, and `addHelpCommand`. |
| Output router | `ui/command.h` | Call `installCommandOutputRouter()` once at startup (again if ncurses swaps `rdbuf`). Capture is per thread, so other threads' prints aren't mixed in. |
| Options | `ui/commandOption.h` | `CommandOption::boolean/enumeration/number(name, …, get, set)` describes a setting; `addOptionCommands(commands, options, "options")` adds one getter/setter command per option plus an `options` listing. `parseOptionValue`/`formatOptionValue` convert text ↔ value. |
| Thread hop | `ui/commandQueue.h` | Use `CommandQueue` when commands must run on the GL/main thread. Other threads call `push(line, cb)`, `pushAndWait(line, result, timeoutMs)` or `run(line, timeoutMs)` (returns the `CommandResult`, with a clear error on timeout), and the main thread calls `process(commands)` once per frame. `vera::App` already owns one (`commandQueue`) and drains it for you. **Never `pushAndWait` from the thread that calls `process`.** |
| MCP server | `ui/mcpServer.h` | `McpServer(name, version)`: JSON-RPC 2.0 MCP with tools and resources. `addCommandTools(list, executor)` exposes `run_command`, `list_commands` and `help` for free. Add custom tools with `addTool` and resources with `addResource`. Transports: `startStdio()` (one session on stdin/stdout) and `startListening()` (a Unix socket for brokers), or both at once with `start(stdio, listen, onStdioClose)`. `addCaptureFrameTool(screenshotFn)` adds a standard `capture_frame` tool (PNG image, optional `path`, `timeout_ms`); the `CaptureHandler` overload also receives the tool arguments and extra schema properties (ex: a `buffer` option). `addDiffFramesTool(captureFn)` adds `diff_frames` (error metrics + heatmap between two PNGs or a PNG and the live frame). `runTool(name, args)` calls a registered tool from another tool. `run_command` splits a `command` with several lines. |
| Registry | `ui/mcpRegistry.h` | Listening instances advertise themselves in `$VERA_MCP_DIR` or `~/.vera/mcp`: `<id>.sock`, `<id>.json`, and `apps/<app>.json` (exe + cwd, so the app can be relaunched). Also provides `listMcpInstances()`, `launchMcpApp()` and `McpClient`. |
| Broker | `ui/mcpBroker.h`, `src/ui/vera-mcp.cpp` | `runMcpBroker(app, version)` is an MCP server on stdio with the tools `list_instances`, `launch`, `list_tools`, `call_tool`, `read_resource` and `close_instance`. It ships as `vera-mcp` (all apps) and is exposed by apps as `--mcp-broker` (one app). |

### Instance identity

Every `McpServer` has a unique **instance id**, `<app>-<6 hex>` (for example `glslViewer-4f3a9c`). Override it with `setInstanceId()`, `--mcp-id`, or `$VERA_MCP_ID`.

The id is reported in:
- `serverInfo`,
- the instructions,
- the built-in `instance_info` tool (extend it with `setInstanceInfo(fn)`),
- the `_meta` of every tool result.

`startListening()` refuses an id that a live process is already using.

### Standard app flags (follow this convention)

| Flag | Meaning |
|---|---|
| `--mcp` | Serve MCP on stdin/stdout. The agent harness spawns the app and owns its lifetime. Disable interactive console input. |
| `--mcp-listen` | Keep the normal app (console included) and also listen on the registry socket, so brokers can reach it. |
| `--mcp-broker` | No window. Run `vera::runMcpBroker("<app>", version)` and return its exit code. Handle it **before** any window/GL init. |
| `--mcp-id <id>` | Explicit instance id (optional). |

### WASM: commands only, no MCP

MCP support is **native only, and Unix only** (the registry uses Unix sockets; on Windows the server works over stdio but can't listen):
- `mcpServer.cpp`, `mcpTools.cpp`, `mcpRegistry.cpp` and `mcpBroker.cpp` are left out of the library when building with Emscripten;
- `vera-mcp` isn't built for Emscripten;
- including `mcpServer.h`, `mcpRegistry.h` or `mcpBroker.h` in a WASM build is a compile error.

This keeps WASM modules small. Web pages drive the app through plain exported functions instead, the lightest and most atomic interface:
- export a `command(line)` function built on `executeCommand()` (see the skill);
- add it to `EXPORTED_FUNCTIONS`.

So in apps, wrap every MCP include, flag and call in `#if !defined(__EMSCRIPTEN__)`. `command.h` and `commandQueue.h` work on every platform.

### How agents use it

Register **once** in the agent harness, for example `copilot mcp add vera -- /path/to/vera-mcp`, or per app with `<app> --mcp-broker`. The agent then works in this loop:

1. `list_instances` shows what is running and which apps can be launched.
2. `launch {app, args: ["/abs/file"]}` opens as many instances as needed.
3. `list_tools` shows what an instance can do, then `call_tool {instance, tool, arguments}` inspects or controls it (text, images and structured content pass through).
4. `read_resource` reads resources; `close_instance` quits an instance.

The `instance` argument may be an exact id, or an app name when only one instance of that app runs. It may be omitted when only one instance runs at all.

An app can only be launched once it has been seen by the registry, through `--mcp-listen` or `--mcp-broker`. The launcher reuses the app's last working folder, which matters for apps that load assets relative to the cwd.

### Uniforms

`Shader` caches uniform locations per program (reset whenever it relinks) and only uploads a uniform when its value changed. `setUniform*` on the active shader uploads right away; values set while another shader is bound are stored and uploaded by the next `updateUniforms`. Textures are always re-bound. Never call `glUniform*` directly on a `vera::Shader` program: the cache wouldn't know.

### Shader diagnostics

`Shader::load()` records a `ShaderReport` with these fields:
- state: `SHADER_STATE_NOT_COMPILED`, `OK`, `ERROR_SCREEN` (magenta fallback), `REVERTED` (previous good sources), `BROKEN`;
- `ShaderDiagnostic`s: stage, error/warning, line, column, message, source line.

Global helpers:
- `getShaderReports(onlyWithIssues)` and `getShaderReportHistory(afterSerial)`;
- `getShaderCompileCount()` with `waitForShaderCompile(serial, timeoutMs, settleMs)`. This lets a tool edit a shader, then block until it recompiles and return the errors.

To report errors against the user's files instead of the `#include`-expanded source, build a `GlslSourceMap` with `resolveGlsl`/`loadGlslFrom` and call `lookupGlslSourceMap(map, line)`. glslViewer's `get_shader_errors` and `errors` command are the reference.

### Rules of thumb for commands and tools

- **Prefer commands over bespoke tools.** Anything an agent should do needs a command first; `run_command` exposes it to MCP, OSC, WASM and the console at once. Add dedicated tools only when you need structured arguments or results, images, or waiting (for example `capture_frame`, `get_shader_errors`, `set_location`).
- **Commands print their result**: with no arguments they report the current value, with arguments they set it. Errors go to `std::cerr` and `exec` returns `false`; `CommandResult` captures both.
- **Thread safety:** MCP handlers run on server threads, one per socket session and possibly concurrently. Either guard state with the mutex passed to `executeCommand`, or route through a `CommandQueue` drained on the main thread. GL calls must happen on the GL thread.
- **Don't print to stdout in `--mcp` stdio mode.** `startStdio()` already redirects fd 1 to stderr; don't undo it.
- **Mark tools `readOnly`** when they only query state; set `destructive` when they discard work.
- **Keep instructions short** (`setInstructions`): what the app is, plus the inspect/control loop.
