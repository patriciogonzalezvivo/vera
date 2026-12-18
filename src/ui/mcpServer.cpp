#include "vera/ui/mcpServer.h"
#include "vera/ui/mcpRegistry.h"

#include <cstdio>
#include <sstream>
#include <algorithm>
#include <random>
#include <chrono>
#include <cstdlib>

#if defined(_WIN32)
#include <io.h>
#include <direct.h>
#define VERA_GETCWD _getcwd
#include <process.h>
#define VERA_GETPID _getpid
#define VERA_DUP _dup
#define VERA_DUP2 _dup2
#define VERA_FILENO _fileno
#define VERA_FDOPEN _fdopen
#else
#include <unistd.h>
#if !defined(__EMSCRIPTEN__)
#define VERA_MCP_SOCKETS
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#endif
#define VERA_GETCWD getcwd
#define VERA_GETPID getpid
#define VERA_DUP dup
#define VERA_DUP2 dup2
#define VERA_FILENO fileno
#define VERA_FDOPEN fdopen
#endif

namespace vera {

namespace {

const char* META_INSTANCE_ID = "xyz.vera/instanceId";
const char* META_PROTOCOL_VERSION = "io.modelcontextprotocol/protocolVersion";
const char* MODERN_VERSION = "2026-07-28";

class FileBuf : public std::streambuf {
public:
    FileBuf(FILE* _file) : m_file(_file) {}
protected:
    int_type overflow(int_type _c) override {
        if (traits_type::eq_int_type(_c, traits_type::eof()))
            return traits_type::not_eof(_c);
        return (fputc(_c, m_file) == EOF) ? traits_type::eof() : _c;
    }
    std::streamsize xsputn(const char* _s, std::streamsize _n) override {
        return (std::streamsize)fwrite(_s, 1, (size_t)_n, m_file);
    }
    int sync() override { return fflush(m_file); }
private:
    FILE* m_file;
};

std::string generateInstanceId(const std::string& _name) {
    std::random_device rd;
    std::mt19937_64 gen(((uint64_t)rd() << 32) ^ (uint64_t)rd() ^
                        (uint64_t)std::chrono::high_resolution_clock::now().time_since_epoch().count() ^
                        ((uint64_t)VERA_GETPID() << 16));
    static const char* hex = "0123456789abcdef";
    std::string id = _name + "-";
    for (int i = 0; i < 6; i++)
        id += hex[gen() & 0xF];
    return id;
}

bool isModern(const std::string& _version) {
    return _version >= MODERN_VERSION;
}

std::string requestedVersion(const McpServer::Json& _request) {
    if (_request.contains("params") && _request["params"].is_object()) {
        const McpServer::Json& params = _request["params"];
        if (params.contains("_meta") && params["_meta"].is_object() &&
            params["_meta"].contains(META_PROTOCOL_VERSION) &&
            params["_meta"][META_PROTOCOL_VERSION].is_string())
            return params["_meta"][META_PROTOCOL_VERSION].get<std::string>();
    }
    return "";
}

std::string commandFlagsString(int _flags) {
    std::string rta;
    if (_flags & COMMAND_READ_ONLY)     rta += "read_only ";
    if (_flags & COMMAND_WRITES_FILES)  rta += "writes_files ";
    if (_flags & COMMAND_BLOCKING)      rta += "blocking ";
    if (_flags & COMMAND_EXIT)          rta += "exit ";
    if (!rta.empty()) rta.pop_back();
    return rta;
}

}

const std::vector<std::string>& McpServer::supportedVersions() {
    static std::vector<std::string> versions = { "2026-07-28", "2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05" };
    return versions;
}

McpServer::McpServer(const std::string& _name, const std::string& _version) :
    m_name(_name), m_version(_version), m_protocolVersion("2025-06-18"),
    m_out(nullptr), m_running(false), m_stdoutBuf(nullptr), m_stdoutFile(nullptr),
    m_listenFd(-1), m_listening(false) {
    const char* env = std::getenv("VERA_MCP_ID");
    m_instanceId = (env && env[0] != '\0') ? std::string(env) : generateInstanceId(_name);
    m_startTime = (long long)std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();

    Tool info;
    info.name = "instance_info";
    info.title = "Instance info";
    info.description = "Identify this " + _name + " session: unique instance id, app name/version, process id, working directory and app specific state. "
                       "Use the instance id to tell apart several sessions running at the same time.";
    info.readOnly = true;
    info.inputSchema = {{"type", "object"}, {"properties", Json::object()}};
    info.handler = [this](const Json&) {
        Json data = instanceInfo();
        ToolResult rta(data.dump(2, ' ', false, Json::error_handler_t::replace));
        rta.structured = data;
        return rta;
    };
    addTool(info);
}

McpServer::Json McpServer::baseInfo() const {
    Json data = {
        {"instance_id", m_instanceId},
        {"app", m_name},
        {"version", m_version},
        {"pid", (long long)VERA_GETPID()},
        {"started_at", m_startTime}
    };
    char cwd[4096];
    if (VERA_GETCWD(cwd, sizeof(cwd)))
        data["cwd"] = std::string(cwd);
    if (!m_socketPath.empty())
        data["socket"] = m_socketPath;
    return data;
}

McpServer::Json McpServer::instanceInfo() const {
    Json data = baseInfo();
    if (m_instanceInfo) {
        Json extra = m_instanceInfo();
        if (extra.is_object())
            for (Json::iterator it = extra.begin(); it != extra.end(); ++it)
                data[it.key()] = it.value();
    }
    return data;
}

McpServer::~McpServer() {
    stop();
    // The stdio stream is intentionally leaked: a detached reader thread may still reference it
    if (m_out)
        m_out->flush();
}

void McpServer::removeTool(const std::string& _name) {
    m_tools.erase(_name);
    m_toolOrder.erase(std::remove(m_toolOrder.begin(), m_toolOrder.end(), _name), m_toolOrder.end());
}

void McpServer::addTool(const Tool& _tool) {
    if (m_tools.find(_tool.name) == m_tools.end())
        m_toolOrder.push_back(_tool.name);
    m_tools[_tool.name] = _tool;
}

void McpServer::addTool(const std::string& _name, const std::string& _description, const Json& _inputSchema, ToolHandler _handler, bool _readOnly) {
    Tool tool;
    tool.name = _name;
    tool.description = _description;
    tool.inputSchema = _inputSchema;
    tool.handler = _handler;
    tool.readOnly = _readOnly;
    addTool(tool);
}

void McpServer::addResource(const Resource& _resource) {
    if (m_resources.find(_resource.uri) == m_resources.end())
        m_resourceOrder.push_back(_resource.uri);
    m_resources[_resource.uri] = _resource;
}

void McpServer::addResource(const std::string& _uri, const std::string& _name, const std::string& _description, const std::string& _mimeType, ResourceReader _read) {
    Resource res;
    res.uri = _uri;
    res.name = _name;
    res.description = _description;
    res.mimeType = _mimeType;
    res.read = _read;
    addResource(res);
}

void McpServer::addCommandTools(const CommandList& _commands, CommandExecutor _executor, const std::string& _prefix) {
    const CommandList* commands = &_commands;

    Tool run;
    run.name = _prefix + "run_command";
    run.title = "Run command";
    run.description =   "Run one or more " + m_name + " console commands (the same ones available on the interactive console, OSC, etc). "
                        "Commands are comma separated lines like 'trigger,arg1,arg2'. Use list_commands/help to discover them. "
                        "Returns what the command printed; isError is set when the command is unknown or rejected its arguments.";
    run.inputSchema = {
        {"type", "object"},
        {"properties", {
            {"command", {{"type", "string"}, {"description", "a command line, ex: 'camera_position,0,0,5' (several lines separated by new lines run in order)"}}},
            {"commands", {{"type", "array"}, {"items", {{"type", "string"}}}, {"description", "several command lines executed in order"}}},
            {"stop_on_error", {{"type", "boolean"}, {"description", "stop executing 'commands' at the first failing one (default true)"}}}
        }}
    };
    run.handler = [_executor](const Json& _args) {
        std::vector<std::string> lines;
        // several lines in one string (separated by new lines) run in order too
        auto addLines = [&lines](const std::string& _text) {
            std::stringstream ss(_text);
            std::string line;
            while (std::getline(ss, line)) {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (line.find_first_not_of(" \t") != std::string::npos)
                    lines.push_back(line);
            }
        };
        if (_args.contains("command") && _args["command"].is_string())
            addLines(_args["command"].get<std::string>());
        if (_args.contains("commands") && _args["commands"].is_array())
            for (const Json& c : _args["commands"])
                if (c.is_string())
                    addLines(c.get<std::string>());

        if (lines.empty())
            return ToolResult("missing 'command' or 'commands' argument", true);

        bool stopOnError = true;
        if (_args.contains("stop_on_error") && _args["stop_on_error"].is_boolean())
            stopOnError = _args["stop_on_error"].get<bool>();

        ToolResult rta;
        Json results = Json::array();
        std::stringstream text;
        for (const std::string& line : lines) {
            CommandResult r = _executor(line);
            results.push_back({
                {"command", r.line},
                {"status", r.statusString()},
                {"handled_by", r.handledBy},
                {"output", r.output},
                {"error", r.error}
            });

            if (lines.size() > 1)
                text << "> " << r.line << std::endl;
            if (!r.output.empty())
                text << r.output << (r.output.back() == '\n' ? "" : "\n");
            if (!r.error.empty())
                text << (r.ok() ? "" : "ERROR: ") << r.error << (r.error.back() == '\n' ? "" : "\n");
            if (r.ok() && r.output.empty() && r.error.empty())
                text << "ok" << std::endl;

            if (!r.ok()) {
                rta.isError = true;
                if (stopOnError)
                    break;
            }
        }
        rta.text = text.str();
        rta.structured = {{"results", results}};
        return rta;
    };
    addTool(run);

    Tool list;
    list.name = _prefix + "list_commands";
    list.title = "List commands";
    list.description = "List the available " + m_name + " commands with their syntax (formula) and description. Optionally filter by a substring.";
    list.readOnly = true;
    list.inputSchema = {
        {"type", "object"},
        {"properties", {
            {"filter", {{"type", "string"}, {"description", "only commands whose trigger, formula or description contains this text"}}}
        }}
    };
    list.handler = [commands](const Json& _args) {
        std::string filter;
        if (_args.contains("filter") && _args["filter"].is_string())
            filter = _args["filter"].get<std::string>();

        Json items = Json::array();
        std::stringstream text;
        for (const Command& cmd : *commands) {
            if (!filter.empty() &&
                cmd.trigger.find(filter) == std::string::npos &&
                cmd.formula.find(filter) == std::string::npos &&
                cmd.description.find(filter) == std::string::npos)
                continue;

            Json item = {
                {"trigger", cmd.trigger},
                {"formula", cmd.formula},
                {"description", cmd.description}
            };
            std::string flags = commandFlagsString(cmd.flags);
            if (!flags.empty())
                item["flags"] = flags;
            items.push_back(item);
            text << cmd.formula << "\t" << cmd.description << (flags.empty() ? "" : "  [" + flags + "]") << std::endl;
        }
        ToolResult rta(text.str());
        rta.structured = {{"commands", items}};
        return rta;
    };
    addTool(list);

    Tool help;
    help.name = _prefix + "help";
    help.title = "Command help";
    help.description = "Show the syntax and description of a " + m_name + " command.";
    help.readOnly = true;
    help.inputSchema = {
        {"type", "object"},
        {"properties", {
            {"command", {{"type", "string"}, {"description", "trigger of the command, ex: 'camera_position'"}}}
        }},
        {"required", {"command"}}
    };
    help.handler = [commands](const Json& _args) {
        std::string trigger;
        if (_args.contains("command") && _args["command"].is_string())
            trigger = _args["command"].get<std::string>();
        size_t comma = trigger.find(',');
        if (comma != std::string::npos)
            trigger = trigger.substr(0, comma);

        std::string text = commandsHelp(*commands, trigger);
        if (text.empty())
            return ToolResult("unknown command '" + trigger + "'", true);
        return ToolResult(text);
    };
    addTool(help);
}

McpServer::Json McpServer::result(const Json& _id, const Json& _result) {
    return {{"jsonrpc", "2.0"}, {"id", _id}, {"result", _result}};
}

McpServer::Json McpServer::error(const Json& _id, int _code, const std::string& _message, const Json& _data) {
    Json err = {{"code", _code}, {"message", _message}};
    if (!_data.is_null())
        err["data"] = _data;
    return {{"jsonrpc", "2.0"}, {"id", _id}, {"error", err}};
}

std::string McpServer::instructions() const {
    std::string rta = "This is the " + m_name + " session with instance id '" + m_instanceId + "'.";
    if (!m_instructions.empty())
        rta += "\n\n" + m_instructions;
    return rta;
}

McpServer::Json McpServer::capabilities() const {
    Json caps = Json::object();
    caps["tools"] = {{"listChanged", false}};
    if (!m_resources.empty())
        caps["resources"] = {{"listChanged", false}, {"subscribe", false}};
    return caps;
}

McpServer::Json McpServer::serverInfo() const {
    return {{"name", m_name}, {"title", m_name + " (" + m_instanceId + ")"}, {"version", m_version}};
}

std::string McpServer::handle(const std::string& _message) {
    Json msg = Json::parse(_message, nullptr, false);
    Json rta;
    if (msg.is_discarded())
        rta = error(nullptr, -32700, "Parse error");
    else
        rta = handle(msg);

    if (rta.is_null())
        return "";
    return rta.dump(-1, ' ', false, Json::error_handler_t::replace);
}

McpServer::Json McpServer::handle(const Json& _message) {
    if (_message.is_array()) {
        if (_message.empty())
            return error(nullptr, -32600, "Invalid Request");
        Json batch = Json::array();
        for (const Json& m : _message) {
            Json r = handle(m);
            if (!r.is_null())
                batch.push_back(r);
        }
        return batch.empty() ? Json() : batch;
    }

    if (!_message.is_object() || !_message.contains("method") || !_message["method"].is_string()) {
        // Responses from the client (we never send requests) or garbage
        if (_message.is_object() && (_message.contains("result") || _message.contains("error")))
            return Json();
        return error(_message.is_object() && _message.contains("id") ? _message["id"] : Json(), -32600, "Invalid Request");
    }

    bool isNotification = !_message.contains("id");
    Json response;
    try {
        response = handleRequest(_message);
    }
    catch (const std::exception& e) {
        response = error(isNotification ? Json() : _message["id"], -32603, std::string("Internal error: ") + e.what());
    }

    if (isNotification)
        return Json();
    return response;
}

McpServer::Json McpServer::handleRequest(const Json& _request) {
    Json id = _request.contains("id") ? _request["id"] : Json();
    std::string method = _request["method"].get<std::string>();
    Json params = (_request.contains("params") && _request["params"].is_object()) ? _request["params"] : Json::object();

    const std::vector<std::string>& versions = supportedVersions();

    // Stateless protocol revisions declare their version on every request
    std::string requested = requestedVersion(_request);
    bool modern = false;
    if (!requested.empty() && method != "initialize") {
        if (std::find(versions.begin(), versions.end(), requested) == versions.end())
            return error(id, -32022, "Unsupported protocol version", {{"supported", versions}, {"requested", requested}});
        modern = isModern(requested);
    }

    Json rta;
    if (method == "initialize") {
        std::string version = versions[1];  // latest handshake based revision
        if (params.contains("protocolVersion") && params["protocolVersion"].is_string()) {
            std::string v = params["protocolVersion"].get<std::string>();
            if (std::find(versions.begin(), versions.end(), v) != versions.end() && !isModern(v))
                version = v;
        }
        m_protocolVersion = version;
        rta = {
            {"protocolVersion", version},
            {"capabilities", capabilities()},
            {"serverInfo", serverInfo()},
            {"instructions", instructions()},
            {"_meta", {{META_INSTANCE_ID, m_instanceId}}}
        };
        return result(id, rta);
    }
    else if (method == "server/discover") {
        rta = {
            {"supportedVersions", versions},
            {"capabilities", capabilities()},
            {"_meta", {{"io.modelcontextprotocol/serverInfo", serverInfo()}, {META_INSTANCE_ID, m_instanceId}}},
            {"instructions", instructions()}
        };
        modern = true;
    }
    else if (method.rfind("notifications/", 0) == 0) {
        return Json();
    }
    else if (method == "ping") {
        rta = Json::object();
    }
    else if (method == "tools/list") {
        Json tools = Json::array();
        for (const std::string& name : m_toolOrder) {
            const Tool& t = m_tools[name];
            Json tool = {
                {"name", t.name},
                {"description", t.description},
                {"inputSchema", t.inputSchema.is_object() ? t.inputSchema : Json({{"type", "object"}})}
            };
            if (!t.title.empty())
                tool["title"] = t.title;
            tool["annotations"] = {
                {"readOnlyHint", t.readOnly},
                {"destructiveHint", t.destructive},
                {"openWorldHint", false}
            };
            if (!t.title.empty())
                tool["annotations"]["title"] = t.title;
            tools.push_back(tool);
        }
        rta = {{"tools", tools}};
    }
    else if (method == "tools/call") {
        if (!params.contains("name") || !params["name"].is_string())
            return error(id, -32602, "Missing tool name");
        if (m_tools.find(params["name"].get<std::string>()) == m_tools.end())
            return error(id, -32602, "Unknown tool: " + params["name"].get<std::string>());
        rta = callTool(params);
    }
    else if (method == "resources/list") {
        Json resources = Json::array();
        for (const std::string& uri : m_resourceOrder) {
            const Resource& r = m_resources[uri];
            resources.push_back({
                {"uri", r.uri},
                {"name", r.name},
                {"description", r.description},
                {"mimeType", r.mimeType}
            });
        }
        rta = {{"resources", resources}};
    }
    else if (method == "resources/templates/list") {
        rta = {{"resourceTemplates", Json::array()}};
    }
    else if (method == "resources/read") {
        if (!params.contains("uri") || !params["uri"].is_string())
            return error(id, -32602, "Missing resource uri");
        if (m_resources.find(params["uri"].get<std::string>()) == m_resources.end())
            return error(id, -32002, "Resource not found", {{"uri", params["uri"]}});
        rta = readResource(params);
    }
    else if (method == "prompts/list") {
        rta = {{"prompts", Json::array()}};
    }
    else {
        return error(id, -32601, "Method not found: " + method);
    }

    if (modern)
        rta["resultType"] = "complete";
    return result(id, rta);
}

McpServer::Json McpServer::callTool(const Json& _params) {
    const Tool& tool = m_tools[_params["name"].get<std::string>()];
    Json args = (_params.contains("arguments") && _params["arguments"].is_object()) ? _params["arguments"] : Json::object();

    ToolResult r;
    try {
        r = tool.handler(args);
    }
    catch (const std::exception& e) {
        r = ToolResult(std::string("exception: ") + e.what(), true);
    }

    Json content = Json::array();
    if (!r.text.empty() || r.images.empty())
        content.push_back({{"type", "text"}, {"text", r.text}});
    for (const Image& img : r.images)
        content.push_back({{"type", "image"}, {"data", img.data}, {"mimeType", img.mimeType}});

    Json rta = {{"content", content}, {"isError", r.isError}, {"_meta", {{META_INSTANCE_ID, m_instanceId}}}};
    if (r.structured.is_object())
        rta["structuredContent"] = r.structured;
    return rta;
}

McpServer::ToolResult McpServer::runTool(const std::string& _name, const Json& _args) {
    std::map<std::string, Tool>::const_iterator it = m_tools.find(_name);
    if (it == m_tools.end())
        return ToolResult("unknown tool '" + _name + "'", true);
    try {
        return it->second.handler(_args);
    }
    catch (const std::exception& e) {
        return ToolResult(std::string("exception: ") + e.what(), true);
    }
}

McpServer::Json McpServer::readResource(const Json& _params) {
    const Resource& res = m_resources[_params["uri"].get<std::string>()];
    std::string text = res.read ? res.read() : "";
    return {{"contents", Json::array({ {{"uri", res.uri}, {"mimeType", res.mimeType}, {"text", text}} })}};
}

void McpServer::write(const std::string& _line) {
    if (!m_out)
        return;
    std::lock_guard<std::mutex> lock(m_writeMutex);
    (*m_out) << _line << '\n';
    m_out->flush();
}

void McpServer::notify(const std::string& _method, const Json& _params) {
    Json msg = {{"jsonrpc", "2.0"}, {"method", _method}, {"params", _params}};
    write(msg.dump(-1, ' ', false, Json::error_handler_t::replace));
}

void McpServer::run(std::istream& _in, std::ostream& _out) {
    if (!m_out)
        m_out = &_out;
    m_running = true;

    std::string line;
    while (m_running && std::getline(_in, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.find_first_not_of(" \t") == std::string::npos)
            continue;

        std::string response = handle(line);
        if (!response.empty())
            write(response);
    }

    bool closedByClient = m_running;
    m_running = false;
    if (closedByClient && m_onClose)
        m_onClose();
}

bool McpServer::startStdio() {
    if (m_running)
        return false;

#if defined(__EMSCRIPTEN__)
    return false;
#else
    // Keep a private handle to the real stdout for the protocol, and send
    // everything else written to stdout to stderr instead
    std::cout.flush();
    fflush(stdout);
    int protocolFd = VERA_DUP(VERA_FILENO(stdout));
    if (protocolFd < 0)
        return false;
    VERA_DUP2(VERA_FILENO(stderr), VERA_FILENO(stdout));

    FILE* file = VERA_FDOPEN(protocolFd, "w");
    if (!file)
        return false;

    m_stdoutFile = file;
    m_stdoutBuf = new FileBuf(file);
    m_out = new std::ostream(m_stdoutBuf);

    m_running = true;
    m_thread = std::thread([this]() {
        run(std::cin, *m_out);
    });
    return true;
#endif
}

void McpServer::stop() {
    stopListening();
    m_running = false;
    // A blocking read on stdin can't be interrupted, so the reader is left to finish on its own
    if (m_thread.joinable())
        m_thread.detach();
}


bool McpServer::startListening() {
#if !defined(VERA_MCP_SOCKETS)
    return false;
#else
    if (m_listening)
        return true;

    std::string folder = mcpRegistryFolder(true);
    if (folder.empty()) {
        std::cerr << "MCP: can't create the registry folder" << std::endl;
        return false;
    }

    // An instance id can only be used by one live process
    for (const McpInstance& inst : listMcpInstances())
        if (inst.id == m_instanceId && inst.pid != (long long)getpid()) {
            std::cerr << "MCP: instance id '" << m_instanceId << "' is already used by pid " << inst.pid << std::endl;
            return false;
        }

    std::string socketPath = folder + "/" + m_instanceId + ".sock";
    sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (socketPath.size() >= sizeof(addr.sun_path)) {
        std::cerr << "MCP: socket path too long: " << socketPath << std::endl;
        return false;
    }
    strncpy(addr.sun_path, socketPath.c_str(), sizeof(addr.sun_path) - 1);

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return false;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    unlink(socketPath.c_str());
    if (bind(fd, (sockaddr*)&addr, sizeof(addr)) != 0 || listen(fd, 8) != 0) {
        std::cerr << "MCP: can't listen on " << socketPath << ": " << strerror(errno) << std::endl;
        close(fd);
        return false;
    }
    chmod(socketPath.c_str(), 0600);

    m_listenFd = fd;
    m_socketPath = socketPath;
    m_descriptorPath = folder + "/" + m_instanceId + ".json";

    Json desc = baseInfo();
    std::string exe = executablePath();
    desc["exe"] = exe;
    desc["title"] = m_name + " (" + m_instanceId + ")";
    writeJsonFile(m_descriptorPath, desc);

    // remember how to start this app again
    if (!exe.empty()) {
        Json app = {{"app", m_name}, {"exe", exe}, {"last_seen", m_startTime}};
        if (desc.contains("cwd"))
            app["cwd"] = desc["cwd"];
        writeJsonFile(folder + "/apps/" + m_name + ".json", app);
    }

    m_listening = true;
    m_listenThread = std::thread([this]() { acceptLoop(); });
    return true;
#endif
}

void McpServer::acceptLoop() {
#if defined(VERA_MCP_SOCKETS)
    while (m_listening) {
        pollfd p = { m_listenFd, POLLIN, 0 };
        int r = poll(&p, 1, 250);
        if (r <= 0)
            continue;
        int c = accept(m_listenFd, nullptr, nullptr);
        if (c < 0)
            continue;
        fcntl(c, F_SETFD, FD_CLOEXEC);
#if defined(SO_NOSIGPIPE)
        int one = 1;
        setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
        {
            std::lock_guard<std::mutex> lock(m_clientsMutex);
            m_clients.push_back(c);
        }
        std::thread([this, c]() { serveClient(c); }).detach();
    }
#endif
}

void McpServer::serveClient(int _fd) {
#if defined(VERA_MCP_SOCKETS)
    auto sendAll = [_fd](const std::string& _data) {
        size_t sent = 0;
        while (sent < _data.size()) {
#if defined(MSG_NOSIGNAL)
            ssize_t n = send(_fd, _data.data() + sent, _data.size() - sent, MSG_NOSIGNAL);
#else
            ssize_t n = send(_fd, _data.data() + sent, _data.size() - sent, 0);
#endif
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                return false;
            sent += (size_t)n;
        }
        return true;
    };

    std::string buffer;
    char chunk[65536];
    bool open = true;
    while (open && m_listening) {
        pollfd p = { _fd, POLLIN, 0 };
        int r = poll(&p, 1, 250);
        if (r < 0 && errno != EINTR)
            break;
        if (r <= 0)
            continue;
        ssize_t n = recv(_fd, chunk, sizeof(chunk), 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        buffer.append(chunk, (size_t)n);

        size_t eol;
        while (open && (eol = buffer.find('\n')) != std::string::npos) {
            std::string line = buffer.substr(0, eol);
            buffer.erase(0, eol + 1);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (line.find_first_not_of(" \t") == std::string::npos)
                continue;
            std::string response = handle(line);
            if (!response.empty())
                open = sendAll(response + "\n");
        }
    }

    std::lock_guard<std::mutex> lock(m_clientsMutex);
    m_clients.erase(std::remove(m_clients.begin(), m_clients.end(), _fd), m_clients.end());
    close(_fd);
    m_clientsDone.notify_all();
#else
    (void)_fd;
#endif
}

void McpServer::stopListening() {
#if defined(VERA_MCP_SOCKETS)
    if (!m_listening && m_listenFd < 0)
        return;
    m_listening = false;
    if (m_listenThread.joinable())
        m_listenThread.join();
    if (m_listenFd >= 0)
        close(m_listenFd);
    m_listenFd = -1;

    {
        // wake up the sessions and give them a moment to finish what they are doing
        std::unique_lock<std::mutex> lock(m_clientsMutex);
        for (int c : m_clients)
            shutdown(c, SHUT_RDWR);
        m_clientsDone.wait_for(lock, std::chrono::seconds(2), [this]() { return m_clients.empty(); });
    }

    if (!m_socketPath.empty())
        unlink(m_socketPath.c_str());
    if (!m_descriptorPath.empty())
        unlink(m_descriptorPath.c_str());
    m_socketPath.clear();
    m_descriptorPath.clear();
#endif
}

bool McpServer::start(bool _stdio, bool _listen, std::function<void()> _onStdioClose) {
    bool ok = true;
    if (_stdio) {
        if (_onStdioClose)
            setOnClose(_onStdioClose);
        if (!startStdio()) {
            std::cerr << "// MCP: couldn't start the stdio server" << std::endl;
            ok = false;
        }
    }
    if (_listen && !startListening()) {
        std::cerr << "// MCP: couldn't listen for brokers" << std::endl;
        ok = false;
    }
    return ok;
}

}
