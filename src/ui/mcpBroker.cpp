#include "vera/ui/mcpBroker.h"
#include "vera/ui/mcpRegistry.h"
#include "vera/ui/mcpServer.h"

#include <chrono>
#include <thread>
#include <iostream>
#include <algorithm>

#if !defined(_WIN32)
#include <unistd.h>
#include <signal.h>
#endif

namespace vera {

namespace {

typedef McpServer::Json         Json;
typedef McpServer::ToolResult   ToolResult;

std::string lowerCase(std::string _s) {
    std::transform(_s.begin(), _s.end(), _s.begin(), [](unsigned char c){ return (char)std::tolower(c); });
    return _s;
}

std::string argString(const Json& _args, const std::string& _key) {
    if (_args.contains(_key) && _args[_key].is_string())
        return _args[_key].get<std::string>();
    return "";
}

// Find the instance an agent refers to: its exact id, or an app name / nothing when there is
// only one candidate.
bool resolveInstance(const std::string& _filter, const std::string& _ref, McpInstance& _out, std::string& _error) {
    std::vector<McpInstance> all = listMcpInstances(_filter);
    std::vector<McpInstance> candidates;
    if (_ref.empty())
        candidates = all;
    else {
        for (const McpInstance& i : all)
            if (i.id == _ref) {
                _out = i;
                return true;
            }
        for (const McpInstance& i : all)
            if (lowerCase(i.app) == lowerCase(_ref))
                candidates.push_back(i);
    }

    if (candidates.size() == 1) {
        _out = candidates[0];
        return true;
    }

    std::string what = _filter.empty() ? "VERA app" : _filter;
    if (candidates.empty()) {
        _error = _ref.empty() ? "no running " + what + " instance. Start one with the launch tool"
                              : "no running instance '" + _ref + "'. Use list_instances to see the running ones";
        return false;
    }
    _error = "there are " + std::to_string(candidates.size()) + " instances, say which one with 'instance':";
    for (const McpInstance& i : candidates)
        _error += " " + i.id;
    return false;
}

ToolResult toToolResult(const Json& _response, const std::string& _instance) {
    if (!_response.is_object())
        return ToolResult("no response from " + _instance, true);
    if (_response.contains("error")) {
        const Json& e = _response["error"];
        return ToolResult(_instance + ": " + (e.contains("message") ? e["message"].get<std::string>() : e.dump()), true);
    }
    const Json& r = _response.contains("result") ? _response["result"] : Json::object();

    ToolResult rta;
    rta.isError = r.value("isError", false);
    if (r.contains("content") && r["content"].is_array())
        for (const Json& c : r["content"]) {
            std::string type = c.value("type", "");
            if (type == "text") {
                if (!rta.text.empty())
                    rta.text += "\n";
                rta.text += c.value("text", "");
            }
            else if (type == "image")
                rta.images.push_back({ c.value("data", ""), c.value("mimeType", "image/png") });
            else {
                if (!rta.text.empty())
                    rta.text += "\n";
                rta.text += c.dump();
            }
        }
    if (r.contains("structuredContent") && r["structuredContent"].is_object())
        rta.structured = r["structuredContent"];
    return rta;
}

Json instanceSummary(const McpInstance& _inst, bool _live) {
    Json rta = _inst.descriptor;
    rta.erase("socket");
    if (_live) {
        McpClient client;
        if (client.connect(_inst.socket, 1500)) {
            Json r = client.request("tools/call", {{"name", "instance_info"}, {"arguments", Json::object()}}, 1500);
            if (r.is_object() && r.contains("result") && r["result"].contains("structuredContent"))
                rta = r["result"]["structuredContent"];
            rta["responding"] = true;
        }
        else
            rta["responding"] = false;
    }
    rta.erase("socket");
    return rta;
}

}

int runMcpBroker(const std::string& _app, const std::string& _version) {
    std::string filter = _app;
    std::string name = filter.empty() ? "vera" : filter;

    if (!mcpSocketsSupported()) {
        std::cerr << "MCP broker: not supported on this platform" << std::endl;
        return 1;
    }

    // Make this app launchable right away
    if (!filter.empty()) {
        std::string folder = mcpRegistryFolder(true);
        std::string exe = executablePath();
        if (!folder.empty() && !exe.empty()) {
            Json apps = listMcpApps();
            Json entry = apps.contains(filter) ? apps[filter] : Json::object();
            entry["app"] = filter;
            entry["exe"] = exe;
#if !defined(_WIN32)
            char cwd[4096];
            if (!entry.contains("cwd") && getcwd(cwd, sizeof(cwd)))
                entry["cwd"] = std::string(cwd);
#endif
            writeJsonFile(folder + "/apps/" + filter + ".json", entry);
        }
    }

    McpServer server(name + "-broker", _version);
    server.removeTool("instance_info");

    std::string what = filter.empty() ? "VERA app (glslViewer, Astros, ...)" : filter;
    server.setInstructions(
        "Broker to every running " + what + " instance on this machine. Each instance is an interactive window "
        "the user is also looking at, identified by a unique instance id. Workflow: list_instances to see what is "
        "running (and which apps can be launched); launch to open new instances (as many as needed, pass files as "
        "absolute paths in 'args'); list_tools to discover what an instance can do; call_tool to inspect or "
        "control it; close_instance when you no longer need one you launched. The 'instance' argument can be "
        "omitted when only one instance is running.");

    server.addTool("list_instances",
        "Running " + what + " instances (instance_id, app, pid, cwd, loaded files and other app state) and the apps that can be launched.",
        Json{ {"type", "object"}, {"properties", {
            {"app", { {"type", "string"}, {"description", "Only instances of this app"} }}
        }} },
        [filter](const Json& _args) {
            std::string app = filter.empty() ? argString(_args, "app") : filter;
            Json instances = Json::array();
            std::string text;
            for (const McpInstance& i : listMcpInstances(app)) {
                Json s = instanceSummary(i, true);
                instances.push_back(s);
                text += i.id + "  (" + i.app + ", pid " + std::to_string(i.pid) + ", cwd " + s.value("cwd", "?") + ")" +
                        (s.value("responding", true) ? "" : "  NOT RESPONDING") + "\n";
            }
            Json apps = Json::array();
            Json known = listMcpApps();
            for (Json::iterator it = known.begin(); it != known.end(); ++it)
                if (filter.empty() || lowerCase(it.key()) == lowerCase(filter))
                    apps.push_back({ {"app", it.key()}, {"exe", it.value().value("exe", "")}, {"cwd", it.value().value("cwd", "")} });

            if (text.empty())
                text = "no running instances\n";
            text += "launchable apps:";
            for (const Json& a : apps)
                text += " " + a["app"].get<std::string>();

            ToolResult rta(text);
            rta.structured = { {"instances", instances}, {"apps", apps} };
            return rta;
        }, true);

    server.addTool("launch",
        "Open a new instance of an app in its own window and return its instance id. Call it as many times as needed for "
        "several instances. 'args' are the app's command line arguments (ex: for glslViewer [\"/abs/path/shader.frag\", "
        "\"/abs/path/model.obj\"]); prefer absolute paths, or set 'cwd'.",
        Json{ {"type", "object"}, {"properties", {
            {"app",  { {"type", "string"}, {"description", filter.empty() ? "App name, see list_instances" : "Defaults to " + filter} }},
            {"args", { {"type", "array"}, {"items", {{"type", "string"}}}, {"description", "Command line arguments"} }},
            {"cwd",  { {"type", "string"}, {"description", "Working folder (defaults to the app's last one)"} }}
        }} },
        [filter](const Json& _args) {
            std::string app = argString(_args, "app");
            if (app.empty())
                app = filter;
            if (app.empty())
                return ToolResult("say which 'app' to launch (see list_instances)", true);
            if (!filter.empty() && lowerCase(app) != lowerCase(filter))
                return ToolResult("this broker only launches " + filter, true);

            std::vector<std::string> args;
            if (_args.contains("args") && _args["args"].is_array())
                for (const Json& a : _args["args"])
                    if (a.is_string())
                        args.push_back(a.get<std::string>());

            std::string error;
            std::string id = launchMcpApp(app, args, argString(_args, "cwd"), 30000, &error);
            if (id.empty())
                return ToolResult(error, true);

            for (const McpInstance& i : listMcpInstances())
                if (i.id == id) {
                    Json info = instanceSummary(i, true);
                    ToolResult rta("launched " + id + "\n" + info.dump(2, ' ', false, Json::error_handler_t::replace));
                    rta.structured = info;
                    return rta;
                }
            return ToolResult("launched " + id);
        });

    server.addTool("list_tools",
        "Tools of an instance (name, description and input schema).",
        Json{ {"type", "object"}, {"properties", {
            {"instance", { {"type", "string"}, {"description", "Instance id (optional when only one is running)"} }}
        }} },
        [filter](const Json& _args) {
            McpInstance inst;
            std::string error;
            if (!resolveInstance(filter, argString(_args, "instance"), inst, error))
                return ToolResult(error, true);
            McpClient client;
            if (!client.connect(inst.socket, 5000, &error))
                return ToolResult(inst.id + ": " + error, true);
            Json r = client.request("tools/list", Json::object(), 10000, &error);
            if (!r.is_object() || !r.contains("result"))
                return ToolResult(inst.id + ": " + (error.empty() ? r.dump() : error), true);

            Json tools = r["result"].value("tools", Json::array());
            std::string text = inst.id + " tools:\n";
            for (const Json& t : tools)
                text += "- " + t.value("name", "") + ": " + t.value("description", "") + "\n";
            ToolResult rta(text);
            rta.structured = { {"instance", inst.id}, {"tools", tools} };
            return rta;
        }, true);

    server.addTool("call_tool",
        "Call a tool of an instance (see list_tools) and return its result as is (text, images, structured content).",
        Json{ {"type", "object"}, {"properties", {
            {"instance",   { {"type", "string"}, {"description", "Instance id (optional when only one is running)"} }},
            {"tool",       { {"type", "string"}, {"description", "Tool name"} }},
            {"arguments",  { {"type", "object"}, {"description", "Tool arguments"} }},
            {"timeout_ms", { {"type", "integer"}, {"description", "Default 120000"} }}
        }}, {"required", {"tool"}} },
        [filter](const Json& _args) {
            std::string tool = argString(_args, "tool");
            if (tool.empty())
                return ToolResult("missing 'tool'", true);
            McpInstance inst;
            std::string error;
            if (!resolveInstance(filter, argString(_args, "instance"), inst, error))
                return ToolResult(error, true);
            McpClient client;
            if (!client.connect(inst.socket, 5000, &error))
                return ToolResult(inst.id + ": " + error, true);

            Json arguments = (_args.contains("arguments") && _args["arguments"].is_object()) ? _args["arguments"] : Json::object();
            int timeout = (_args.contains("timeout_ms") && _args["timeout_ms"].is_number_integer()) ? _args["timeout_ms"].get<int>() : 120000;
            Json r = client.request("tools/call", { {"name", tool}, {"arguments", arguments} }, timeout, &error);
            if (r.is_null())
                return ToolResult(inst.id + ": " + error, true);
            return toToolResult(r, inst.id);
        });

    server.addTool("read_resource",
        "Read a resource of an instance. Without 'uri' lists its resources.",
        Json{ {"type", "object"}, {"properties", {
            {"instance", { {"type", "string"}, {"description", "Instance id (optional when only one is running)"} }},
            {"uri",      { {"type", "string"} }}
        }} },
        [filter](const Json& _args) {
            McpInstance inst;
            std::string error;
            if (!resolveInstance(filter, argString(_args, "instance"), inst, error))
                return ToolResult(error, true);
            McpClient client;
            if (!client.connect(inst.socket, 5000, &error))
                return ToolResult(inst.id + ": " + error, true);

            std::string uri = argString(_args, "uri");
            Json r = uri.empty() ? client.request("resources/list", Json::object(), 10000, &error)
                                 : client.request("resources/read", { {"uri", uri} }, 30000, &error);
            if (!r.is_object())
                return ToolResult(inst.id + ": " + error, true);
            if (r.contains("error"))
                return ToolResult(inst.id + ": " + r["error"].value("message", r["error"].dump()), true);

            const Json& res = r["result"];
            std::string text;
            if (uri.empty()) {
                for (const Json& x : res.value("resources", Json::array()))
                    text += x.value("uri", "") + "  " + x.value("description", "") + "\n";
                if (text.empty())
                    text = "no resources";
            }
            else
                for (const Json& c : res.value("contents", Json::array()))
                    text += c.value("text", "");
            ToolResult rta(text);
            rta.structured = res;
            return rta;
        }, true);

    server.addTool("close_instance",
        "Quit an instance (ex: one you launched and no longer need).",
        Json{ {"type", "object"}, {"properties", {
            {"instance", { {"type", "string"}, {"description", "Instance id"} }}
        }}, {"required", {"instance"}} },
        [filter](const Json& _args) {
            std::string ref = argString(_args, "instance");
            if (ref.empty())
                return ToolResult("missing 'instance'", true);
            McpInstance inst;
            std::string error;
            if (!resolveInstance(filter, ref, inst, error))
                return ToolResult(error, true);

            // ask nicely first, every VERA app has an exit command
            McpClient client;
            if (client.connect(inst.socket, 3000))
                client.request("tools/call", { {"name", "run_command"}, {"arguments", {{"command", "exit"}}} }, 3000);
            client.close();

            for (int i = 0; i < 50 && isProcessAlive(inst.pid); i++)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
            if (isProcessAlive(inst.pid)) {
                kill((pid_t)inst.pid, SIGTERM);
                for (int i = 0; i < 30 && isProcessAlive(inst.pid); i++)
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
#endif
            if (isProcessAlive(inst.pid))
                return ToolResult(inst.id + " is still running (pid " + std::to_string(inst.pid) + ")", true);
            listMcpInstances();     // cleans its registry entry if it couldn't
            return ToolResult("closed " + inst.id);
        }, false);

    server.run(std::cin, std::cout);
    return 0;
}

}
