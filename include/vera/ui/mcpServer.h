#pragma once

#if defined(__EMSCRIPTEN__)
#error "VERA's MCP support is native only: it isn't compiled for WASM. Guard its use with #if !defined(__EMSCRIPTEN__) and expose commands through exported functions instead"
#endif

#include <map>
#include <atomic>
#include <thread>
#include <iostream>
#include <condition_variable>

#include "json.hpp"

#include "command.h"

namespace vera {

// Minimal Model Context Protocol (MCP) server over JSON-RPC 2.0.
// Supports tools and resources, both the legacy handshake (initialize) and the
// stateless discovery (server/discover) protocol revisions.
//
// Typical use:
//      McpServer mcp("myApp", "1.0.0");
//      mcp.addCommandTools(commands, [&](const std::string& line){ return executeCommand(commands, line, &mutex); });
//      mcp.startStdio();       // reads requests from stdin, answers on stdout
//
class McpServer {
public:
    typedef nlohmann::json Json;

    struct Image {
        std::string data;       // base64 encoded
        std::string mimeType;
    };

    struct ToolResult {
        ToolResult() : structured(nullptr), isError(false) {}
        ToolResult(const std::string& _text, bool _isError = false) : text(_text), structured(nullptr), isError(_isError) {}

        std::string         text;
        Json                structured;     // optional, sent as structuredContent when not null
        std::vector<Image>  images;
        bool                isError;
    };

    typedef std::function<ToolResult(const Json&)> ToolHandler;

    struct Tool {
        std::string name;
        std::string title;
        std::string description;
        Json        inputSchema;            // JSON schema of the arguments (type: object)
        ToolHandler handler;
        bool        readOnly    = false;
        bool        destructive = false;
    };

    typedef std::function<std::string()> ResourceReader;

    struct Resource {
        std::string     uri;
        std::string     name;
        std::string     description;
        std::string     mimeType = "text/plain";
        ResourceReader  read;
    };

    typedef std::function<CommandResult(const std::string&)> CommandExecutor;

    McpServer(const std::string& _name = "vera", const std::string& _version = "0.0.0");
    virtual ~McpServer();

    void    setInstructions(const std::string& _instructions) { m_instructions = _instructions; }

    // Every server has a unique instance id (ex: "glslViewer-4f3a9c") so agents talking to several
    // VERA apps/sessions at once can tell them apart. It's auto generated, unless the VERA_MCP_ID
    // environment variable or setInstanceId() provide one. It's reported on serverInfo, the
    // instructions, the "instance_info" tool and the _meta of every tool result.
    void                setInstanceId(const std::string& _id) { if (!_id.empty()) m_instanceId = _id; }
    const std::string&  getInstanceId() const { return m_instanceId; }

    // Extra app specific fields for the "instance_info" tool (ex: loaded files)
    void    setInstanceInfo(std::function<Json()> _info) { m_instanceInfo = _info; }
    Json    instanceInfo() const;

    void    addTool(const Tool& _tool);
    void    addTool(const std::string& _name, const std::string& _description, const Json& _inputSchema, ToolHandler _handler, bool _readOnly = false);
    void    addResource(const Resource& _resource);
    void    addResource(const std::string& _uri, const std::string& _name, const std::string& _description, const std::string& _mimeType, ResourceReader _read);

    // Expose a CommandList through the tools: run_command, list_commands and help.
    // The executor decides where/how commands run (directly, through a CommandQueue, ...)
    // and should capture their output (see executeCommand()).
    void    addCommandTools(const CommandList& _commands, CommandExecutor _executor, const std::string& _prefix = "");

    // Handle one JSON-RPC message (request, notification or batch). Returns the
    // serialized response, or an empty string when there is nothing to answer.
    std::string handle(const std::string& _message);
    Json        handle(const Json& _message);

    // Blocking loop reading newline delimited messages from _in and writing responses to _out
    void    run(std::istream& _in, std::ostream& _out);

    // Run the loop in a background thread over the process stdin/stdout. The process stdout
    // file descriptor is redirected to stderr, so any other print (std::cout, printf, ...)
    // can't corrupt the protocol stream.
    bool    startStdio();

    // Start the stdio server (_onStdioClose runs when the client disconnects, ex: to quit the app) and/or
    // the broker socket. Failures are reported on stderr; returns false if any of them failed.
    bool    start(bool _stdio, bool _listen, std::function<void()> _onStdioClose = nullptr);

    // Add a "capture_frame" tool that returns the next frame as a PNG image. _screenshot asks the app to
    // save its next frame to a .png path (ex: running a "screenshot,<path>" command) and returns an error
    // result if it can't; the tool waits until the file is complete. Without a "path" argument the image
    // goes to a temporary file ($TMPDIR/<name>-<instance>-<n>.png) that is removed afterwards.
    void    addCaptureFrameTool(std::function<CommandResult(const std::string& _path)> _screenshot, int _defaultTimeoutMs = 10000);

    // Same as above, but the callback also receives the tool arguments, and _extraProperties (JSON schema
    // properties, ex: {"buffer": {"type": "string"}}) extend the tool input so apps can offer options such as
    // capturing a specific render pass.
    typedef std::function<CommandResult(const std::string& _path, const Json& _args)> CaptureHandler;
    void    addCaptureFrameTool(CaptureHandler _capture, int _defaultTimeoutMs = 10000, const Json& _extraProperties = Json::object());

    // Add a "diff_frames" tool: compares two PNG files, or a PNG against the live frame (when "b" is omitted,
    // captured with _capture like capture_frame). Returns error metrics (mean error, RMSE, PSNR, percentage of
    // pixels over a threshold, bounding box of the changes) and a heatmap image of the differences.
    void    addDiffFramesTool(CaptureHandler _capture, int _defaultTimeoutMs = 10000, const Json& _extraProperties = Json::object());

    // Listen on a private Unix socket and advertise this instance in the registry folder
    // (see mcpRegistry.h), so a broker registered once in the agent harness (vera-mcp or
    // `app --mcp-broker`) can find and drive any running instance. Each connection is an
    // independent MCP session served on its own thread. Not available on Windows/Emscripten.
    bool    startListening();
    void    stopListening();
    bool    isListening() const { return m_listening; }
    const std::string& getSocketPath() const { return m_socketPath; }

    void    stop();
    bool    isRunning() const { return m_running; }

    void    removeTool(const std::string& _name);

    // Run a registered tool directly (ex: a tool built on top of capture_frame). Unknown tools and
    // exceptions come back as an error result.
    ToolResult  runTool(const std::string& _name, const Json& _args = Json::object());

    // Called when the client closes the stream (stdin EOF)
    void    setOnClose(std::function<void()> _onClose) { m_onClose = _onClose; }

    // Send a notification to the client (ex: notifications/resources/updated)
    void    notify(const std::string& _method, const Json& _params = Json::object());

    static const std::vector<std::string>& supportedVersions();

protected:
    Json    result(const Json& _id, const Json& _result);
    Json    error(const Json& _id, int _code, const std::string& _message, const Json& _data = nullptr);
    Json    handleRequest(const Json& _request);
    Json    callTool(const Json& _params);
    Json    readResource(const Json& _params);
    Json    capabilities() const;
    Json    serverInfo() const;
    std::string instructions() const;
    void    write(const std::string& _line);

    std::map<std::string, Tool>     m_tools;
    std::vector<std::string>        m_toolOrder;
    std::map<std::string, Resource> m_resources;
    std::vector<std::string>        m_resourceOrder;

    std::string                     m_name;
    std::string                     m_version;
    std::string                     m_instructions;
    std::string                     m_protocolVersion;
    std::string                     m_instanceId;
    std::function<Json()>           m_instanceInfo;
    long long                       m_startTime;

    std::ostream*                   m_out;
    std::mutex                      m_writeMutex;
    std::thread                     m_thread;
    std::atomic<bool>               m_running;
    std::function<void()>           m_onClose;

    std::streambuf*                 m_stdoutBuf;
    void*                           m_stdoutFile;

    void    acceptLoop();
    void    serveClient(int _fd);
    Json    baseInfo() const;

    int                             m_listenFd;
    std::atomic<bool>               m_listening;
    std::thread                     m_listenThread;
    std::string                     m_socketPath;
    std::string                     m_descriptorPath;
    std::mutex                      m_clientsMutex;
    std::condition_variable         m_clientsDone;
    std::vector<int>                m_clients;
};

}
