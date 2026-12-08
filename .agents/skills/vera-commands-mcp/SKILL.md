---
name: vera-commands-mcp
description: Add console commands and MCP (Model Context Protocol) agent support to a C++ app built with the VERA framework (vera/ui/command.h, commandQueue.h, mcpServer.h, mcpBroker.h). Use when creating or extending commands, MCP tools/resources, the --mcp/--mcp-listen/--mcp-broker flags, the WASM command export, or shader-error reporting for agents in glslViewer, Astros or any other VERA app.
---

# Commands and MCP in a VERA app

The model: **every capability is a text command** (`trigger,arg1,arg2`). One `vera::CommandList` feeds:
- the console, startup `-e` flags and OSC;
- WASM (`Module.command`);
- AI agents, through `McpServer::addCommandTools` (tools `run_command`, `list_commands`, `help`).

Add MCP tools only where agents need structured arguments or results, images, or waiting. Reference implementations:
- glslViewer `src/main.cpp` (`mcpInit`, `commandsExecute`; commands run under a mutex);
- Astros `src/main.cpp` and `src/commands.cpp` (a `vera::App`: uses `App::commands`/`commandQueue`, drained in `update()` under its sound lock).

Read `deps/vera/AGENTS.md` (section "Commands and agent (MCP) support") for the full API.

## 1. Define commands

```cpp
#include "vera/ui/command.h"

vera::CommandList commands;
commands.push_back(vera::Command("speed", [&](const std::string& _line) {
    std::vector<std::string> v = vera::split(_line, ',');     // vera/ops/string.h
    if (v[0] != "speed") return false;                       // triggers match by prefix: check the exact one
    if (v.size() == 1) { std::cout << speed << std::endl; return true; }   // getter
    if (v.size() == 2 && vera::isFloat(v[1])) { speed = vera::toFloat(v[1]); return true; } // setter
    std::cerr << "usage: speed[,<value>]" << std::endl;
    return false;
}, "speed[,<value>]", "get or set the animation speed", false /* mutex */, vera::COMMAND_NONE));
vera::addHelpCommand(commands, "MyApp commands: one per line, comma separated arguments.");
```

Rules:
- Print results to `std::cout` and problems to `std::cerr`.
- Return `false` when the line isn't yours or the arguments are wrong.
- Flags: `COMMAND_READ_ONLY` (queries), `COMMAND_WRITES_FILES`, `COMMAND_BLOCKING`, `COMMAND_EXIT`.
- Always provide `exit`/`quit` (`COMMAND_EXIT`). Brokers use `exit` to close instances.
- Parse arguments with the strict helpers in `vera/ops/string.h` and `vera/ops/time.h`: `parseBool` (on/off, true/false, yes/no, 1/0), `parseNumber`, `parseLatLng`, `parseDateTime`. Don't write local parsers.
- Plain settings (bool / enum / number) don't need hand-written commands: describe them as `vera::CommandOption`s and call `vera::addOptionCommands(commands, options)` (`vera/ui/commandOption.h`). That also adds an `options` command listing them all.

```cpp
#include "vera/ui/commandOption.h"
vera::CommandOptionList options = {
    vera::CommandOption::boolean("grid", "show the grid", [&]{ return grid ? 1.0 : 0.0; }, [&](double v){ grid = v != 0.0; return true; }),
    vera::CommandOption::enumeration("mode", {"circular", "linear"}, "layout", [&]{ return (double)mode; }, [&](double v){ mode = (int)v; return true; }),
    vera::CommandOption::number("fps", "<fps>", "frame cap (0: none)", [&]{ return fps; }, [&](double v){ if (v < 0) return false; fps = v; return true; }),
};
vera::addOptionCommands(commands, options);   // grid[,on|off]  mode[,circular|linear]  fps[,<fps>]  options
```

## 2. Execute them with captured output

- Call `vera::installCommandOutputRouter()` once at startup (again if ncurses replaces `std::cout`'s buffer).
- `vera::executeCommand(commands, line, &mutex)` returns a `CommandResult {status, output, error, handledBy}`.
- Where state isn't thread safe or needs the GL thread, use a `vera::CommandQueue`:
  - other threads call `queue.run(line, timeoutMs)` (returns the `CommandResult`) or `pushAndWait`;
  - the main loop calls `queue.process(commands)` once per frame.
  - Never call `run`/`pushAndWait` from the thread that calls `process`.
- **`vera::App` subclasses get this for free:** fill `App::commands` and use `app.commandQueue.run(line)`; `App` drains the queue before every `update()`. To drain it elsewhere (ex: inside your own lock), set `autoProcessCommands = false` in `setup()` and call `processCommands(&mutex)` where you want.

## 3. MCP server

```cpp
#include "vera/ui/mcpServer.h"
#include "vera/ui/mcpBroker.h"

void mcpInit(const std::string& _id, bool _stdio, bool _listen) {
    typedef vera::McpServer::Json Json;
    static vera::McpServer server("myapp", "1.0.0");
    server.setInstanceId(_id);                                  // "" = auto: myapp-<6hex>
    server.setInstructions("MyApp does X. Use run_command/list_commands; get_state for a summary.");
    server.addCommandTools(commands, [](const std::string& l){ return app.commandQueue.run(l); }); // or executeCommand(commands, l, &mutex)
    server.setInstanceInfo([](){ return Json{ {"files", loadedFiles()} }; });          // extra instance_info fields

    server.addTool("get_state", "Structured summary of ...", Json{ {"type","object"}, {"properties", Json::object()} },
        [](const Json& _args) {
            vera::McpServer::ToolResult r("text summary");
            r.structured = Json{ /* same data as JSON */ };
            return r;
        }, true /* readOnly */);
    server.addResource("myapp://state", "state", "Current state", "application/json", [](){ return stateJson().dump(2); });

    // capture_frame: PNG image of the next frame. The callback asks the app to save a .png to that path
    server.addCaptureFrameTool([](const std::string& path){ return app.commandQueue.run("screenshot," + path); });

    // stdio: redirects fd 1 to stderr (don't print to stdout); the callback runs when the client leaves.
    // listen: ~/.vera/mcp/<id>.sock + descriptor for brokers. Errors are printed as "// MCP: couldn't …"
    server.start(_stdio, _listen, [](){ app.commandQueue.push("exit"); });
}
```

In a GL app, implement `screenshot` with `vera::saveFramebuffer(path, fbo, w, h)` or `vera::readPixels(...)` (`vera/gl/textureProps.h`); both restore the GL state they touch.

Tool handlers run on server threads, one per socket session and possibly concurrently. Guard state, or hop through the queue.

## 4. Standard flags in `main()` (native only)

```cpp
#if !defined(__EMSCRIPTEN__)
for (int i = 1; i < argc; i++)                                   // before any window/GL init
    if (std::string(argv[i]) == "--mcp-broker") return vera::runMcpBroker("myapp", "1.0.0");
#endif
// parse: --mcp (stdio; disables the interactive console), --mcp-listen (keep console + socket), --mcp-id <id>
vera::installCommandOutputRouter();
if (mcp || mcpListen) mcpInit(mcpId, mcp, mcpListen);
if (!mcp && isatty(STDIN_FILENO)) startConsoleThread();
```

Document the flags in the app's usage text and docs: `--mcp`, `--mcp-listen`, `--mcp-broker`, `--mcp-id`.

## 5. WASM

MCP is **not compiled for WASM**, so modules stay small:
- VERA leaves the `mcp*.cpp` sources (server, tools, registry, broker) out of the library under Emscripten;
- the `mcp*.h` headers raise `#error` if included.

Keep every MCP include, flag and call inside `#if !defined(__EMSCRIPTEN__)`. Export the command runner instead:
- add `_command` to `EXPORTED_FUNCTIONS`;
- add `ccall`/`cwrap` to `EXPORTED_RUNTIME_METHODS`.

```cpp
#ifdef __EMSCRIPTEN__
extern "C" EMSCRIPTEN_KEEPALIVE const char* command(const char* _line) {
    static std::string rta;
    vera::CommandResult r = vera::executeCommand(commands, _line);
    rta = r.output + (r.ok() ? "" : "error: " + r.error);
    return rta.c_str();
}
#endif
```

## 6. Shader errors for agents (GL apps)

- After editing or setting a source, wait for the recompile: take `uint64_t s = vera::getShaderCompileCount();`, then call `vera::waitForShaderCompile(s, timeoutMs, settleMs)`.
- Read the results with `vera::getShaderReports(true)` (state plus `ShaderDiagnostic`s).
- Map lines back to the user's files with the `GlslSourceMap` filled by `vera::resolveGlsl`/`loadGlslFrom` and `vera::lookupGlslSourceMap`.
- Expose this as an `errors` command and a `get_shader_errors` tool (see glslViewer).

## 7. Verify

1. Build native **and** WASM.
2. Smoke-test MCP by piping JSON-RPC into `./app --mcp`:
   - `{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"t","version":"0"}}}`
   - then `tools/list` and `tools/call`.
3. Test the broker: `./app --mcp-broker` → `list_instances`, `launch`, `call_tool`, `close_instance`.
4. Use `VERA_MCP_DIR=/tmp/somedir` to keep tests out of `~/.vera/mcp`.
