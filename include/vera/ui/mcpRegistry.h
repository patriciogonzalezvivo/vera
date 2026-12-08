#pragma once

#if defined(__EMSCRIPTEN__)
#error "VERA's MCP support is native only: it isn't compiled for WASM. Guard its use with #if !defined(__EMSCRIPTEN__) and expose commands through exported functions instead"
#endif

#include <string>
#include <vector>

#include "json.hpp"

namespace vera {

// Running VERA apps started with McpServer::startListening() advertise themselves in a
// registry folder ($VERA_MCP_DIR or ~/.vera/mcp, user only access):
//
//      <instance_id>.sock      private Unix socket, each connection is a MCP session
//      <instance_id>.json      descriptor: instance_id, app, version, pid, cwd, exe, socket, started_at
//      apps/<app>.json         last known executable and working folder of each app (to launch it again)
//
// A broker (see mcpBroker.h) registered once in the agent harness uses them to find and
// talk to any running instance. Sockets are not available on Windows or Emscripten.

bool                    mcpSocketsSupported();

// Registry folder, created (0700) when _create is true. Empty if it can't be resolved.
std::string             mcpRegistryFolder(bool _create = false);

std::string             executablePath();
bool                    isProcessAlive(long long _pid);

struct McpInstance {
    std::string     id;
    std::string     app;
    std::string     socket;
    long long       pid = 0;
    nlohmann::json  descriptor;
};

// Instances of live processes (of one app when _app is not empty, case insensitive), most
// recent first. Descriptors of dead processes are removed.
std::vector<McpInstance> listMcpInstances(const std::string& _app = "");

// apps/<app>.json entries: { "<app>": { "app", "exe", "cwd", "last_seen" }, ... }
nlohmann::json          listMcpApps();

bool                    writeJsonFile(const std::string& _path, const nlohmann::json& _data);

// Start an app seen before (see listMcpApps()) detached, listening with a new instance id.
// Waits until it's reachable and returns its id, or an empty string (and _error).
std::string             launchMcpApp(   const std::string& _app, const std::vector<std::string>& _args,
                                        const std::string& _cwd = "", int _timeoutMs = 20000, std::string* _error = nullptr);

// Client side of a MCP session over a Unix socket
class McpClient {
public:
    McpClient();
    virtual ~McpClient();

    // Connects and does the initialize handshake
    bool    connect(const std::string& _socketPath, int _timeoutMs = 5000, std::string* _error = nullptr);
    void    close();
    bool    isConnected() const { return m_fd >= 0; }

    // Sends a request and waits for its response message ({"result": ...} or {"error": ...}).
    // Returns null on timeout or disconnection.
    nlohmann::json  request(const std::string& _method, const nlohmann::json& _params = nlohmann::json::object(),
                            int _timeoutMs = 60000, std::string* _error = nullptr);
    bool            notify(const std::string& _method, const nlohmann::json& _params = nlohmann::json::object());

    // initialize result (serverInfo, instructions, ...)
    const nlohmann::json& initializeResult() const { return m_init; }

private:
    bool    sendLine(const std::string& _line);

    int             m_fd;
    long long       m_nextId;
    std::string     m_buffer;
    nlohmann::json  m_init;
};

}
