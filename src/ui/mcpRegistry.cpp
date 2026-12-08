#include "vera/ui/mcpRegistry.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <chrono>
#include <random>
#include <thread>
#include <fstream>
#include <sstream>
#include <algorithm>

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#define VERA_MCP_SOCKETS
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#endif

namespace vera {

namespace {

std::string lowerCase(std::string _s) {
    std::transform(_s.begin(), _s.end(), _s.begin(), [](unsigned char c){ return (char)std::tolower(c); });
    return _s;
}

#if defined(VERA_MCP_SOCKETS)
bool makeFolder(const std::string& _path) {
    if (mkdir(_path.c_str(), 0700) == 0)
        return true;
    struct stat st;
    return errno == EEXIST && stat(_path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

void noSigPipe(int _fd) {
#if defined(SO_NOSIGPIPE)
    int one = 1;
    setsockopt(_fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#else
    (void)_fd;
#endif
}

long long nowMs() {
    return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
#endif

}

bool mcpSocketsSupported() {
#if defined(VERA_MCP_SOCKETS)
    return true;
#else
    return false;
#endif
}

std::string mcpRegistryFolder(bool _create) {
#if defined(VERA_MCP_SOCKETS)
    std::string folder;
    const char* env = std::getenv("VERA_MCP_DIR");
    if (env && env[0] != '\0')
        folder = env;
    else {
        const char* home = std::getenv("HOME");
        if (!home || home[0] == '\0')
            return "";
        folder = std::string(home) + "/.vera";
        if (_create && !makeFolder(folder))
            return "";
        folder += "/mcp";
    }
    if (_create) {
        if (!makeFolder(folder) || !makeFolder(folder + "/apps"))
            return "";
        chmod(folder.c_str(), 0700);
    }
    return folder;
#else
    (void)_create;
    return "";
#endif
}

std::string executablePath() {
#if defined(VERA_MCP_SOCKETS)
    char path[PATH_MAX];
#if defined(__APPLE__)
    uint32_t size = sizeof(path);
    if (_NSGetExecutablePath(path, &size) != 0)
        return "";
#else
    ssize_t n = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (n <= 0)
        return "";
    path[n] = '\0';
#endif
    char resolved[PATH_MAX];
    if (realpath(path, resolved))
        return std::string(resolved);
    return std::string(path);
#else
    return "";
#endif
}

bool isProcessAlive(long long _pid) {
#if defined(VERA_MCP_SOCKETS)
    if (_pid <= 0)
        return false;
    return kill((pid_t)_pid, 0) == 0 || errno == EPERM;
#else
    (void)_pid;
    return false;
#endif
}

bool writeJsonFile(const std::string& _path, const nlohmann::json& _data) {
    // write + rename so readers never see half a file
    std::string tmp = _path + ".tmp";
    {
        std::ofstream out(tmp.c_str(), std::ios::out | std::ios::trunc);
        if (!out.is_open())
            return false;
        out << _data.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
        if (!out.good())
            return false;
    }
    return std::rename(tmp.c_str(), _path.c_str()) == 0;
}

namespace {
nlohmann::json readJsonFile(const std::string& _path) {
    std::ifstream in(_path.c_str());
    if (!in.is_open())
        return nlohmann::json();
    std::stringstream ss;
    ss << in.rdbuf();
    nlohmann::json rta = nlohmann::json::parse(ss.str(), nullptr, false);
    return rta.is_discarded() ? nlohmann::json() : rta;
}
}

std::vector<McpInstance> listMcpInstances(const std::string& _app) {
    std::vector<McpInstance> rta;
#if defined(VERA_MCP_SOCKETS)
    std::string folder = mcpRegistryFolder();
    DIR* dir = folder.empty() ? nullptr : opendir(folder.c_str());
    if (!dir)
        return rta;

    std::string app = lowerCase(_app);
    std::vector<std::string> files;
    while (struct dirent* e = readdir(dir)) {
        std::string name = e->d_name;
        if (name.size() > 5 && name.compare(name.size() - 5, 5, ".json") == 0)
            files.push_back(name);
    }
    closedir(dir);

    for (const std::string& name : files) {
        std::string path = folder + "/" + name;
        nlohmann::json desc = readJsonFile(path);
        if (!desc.is_object() || !desc.contains("instance_id") || !desc.contains("socket"))
            continue;

        McpInstance inst;
        inst.id = desc.value("instance_id", "");
        inst.app = desc.value("app", "");
        inst.socket = desc.value("socket", "");
        inst.pid = desc.value("pid", (long long)0);
        inst.descriptor = desc;

        if (!isProcessAlive(inst.pid)) {
            // stale: the process died without cleaning up
            std::remove(path.c_str());
            std::remove(inst.socket.c_str());
            continue;
        }
        if (!app.empty() && lowerCase(inst.app) != app)
            continue;
        rta.push_back(inst);
    }

    std::sort(rta.begin(), rta.end(), [](const McpInstance& a, const McpInstance& b) {
        return a.descriptor.value("started_at", (long long)0) > b.descriptor.value("started_at", (long long)0);
    });
#else
    (void)_app;
#endif
    return rta;
}

nlohmann::json listMcpApps() {
    nlohmann::json rta = nlohmann::json::object();
#if defined(VERA_MCP_SOCKETS)
    std::string folder = mcpRegistryFolder();
    DIR* dir = folder.empty() ? nullptr : opendir((folder + "/apps").c_str());
    if (!dir)
        return rta;
    while (struct dirent* e = readdir(dir)) {
        std::string name = e->d_name;
        if (name.size() <= 5 || name.compare(name.size() - 5, 5, ".json") != 0)
            continue;
        nlohmann::json app = readJsonFile(folder + "/apps/" + name);
        if (app.is_object() && app.contains("app") && app["app"].is_string())
            rta[app["app"].get<std::string>()] = app;
    }
    closedir(dir);
#endif
    return rta;
}

std::string launchMcpApp(const std::string& _app, const std::vector<std::string>& _args, const std::string& _cwd, int _timeoutMs, std::string* _error) {
    auto fail = [&](const std::string& _msg) {
        if (_error) *_error = _msg;
        return std::string();
    };

#if defined(VERA_MCP_SOCKETS)
    nlohmann::json apps = listMcpApps();
    nlohmann::json entry;
    for (nlohmann::json::iterator it = apps.begin(); it != apps.end(); ++it)
        if (lowerCase(it.key()) == lowerCase(_app))
            entry = it.value();
    if (!entry.is_object())
        return fail("unknown app '" + _app + "'. Apps are known once they ran with --mcp-listen (or --mcp-broker)");

    std::string exe = entry.value("exe", "");
    std::string name = entry.value("app", _app);
    std::string cwd = _cwd.empty() ? entry.value("cwd", "") : _cwd;
    if (exe.empty() || access(exe.c_str(), X_OK) != 0)
        return fail("can't execute '" + exe + "'");

    std::string folder = mcpRegistryFolder(true);
    if (folder.empty())
        return fail("can't create the registry folder");

    std::random_device rd;
    std::mt19937 gen(rd() ^ (unsigned)nowMs());
    static const char* hex = "0123456789abcdef";
    std::string id = name + "-";
    for (int i = 0; i < 6; i++)
        id += hex[gen() & 0xF];

    std::vector<std::string> args;
    args.push_back(exe);
    args.insert(args.end(), _args.begin(), _args.end());
    args.push_back("--mcp-listen");
    args.push_back("--mcp-id");
    args.push_back(id);

    std::vector<char*> argv;
    for (std::string& a : args)
        argv.push_back(&a[0]);
    argv.push_back(nullptr);

    std::string logPath = folder + "/" + id + ".log";

    // children are not waited for: let the system reap them
    signal(SIGCHLD, SIG_IGN);

    pid_t pid = fork();
    if (pid < 0)
        return fail("fork failed");
    if (pid == 0) {
        setsid();
        if (!cwd.empty() && chdir(cwd.c_str()) != 0)
            _exit(126);
        int devnull = open("/dev/null", O_RDONLY);
        int log = open(logPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (devnull >= 0) dup2(devnull, STDIN_FILENO);
        if (log >= 0) {
            dup2(log, STDOUT_FILENO);
            dup2(log, STDERR_FILENO);
        }
        execv(exe.c_str(), argv.data());
        _exit(127);
    }

    std::string descPath = folder + "/" + id + ".json";
    long long deadline = nowMs() + _timeoutMs;
    while (nowMs() < deadline) {
        nlohmann::json desc = readJsonFile(descPath);
        if (desc.is_object()) {
            McpClient probe;
            if (probe.connect(desc.value("socket", ""), 2000))
                return id;
        }
        if (!isProcessAlive(pid)) {
            std::ifstream in(logPath.c_str());
            std::stringstream ss;
            ss << in.rdbuf();
            std::string log = ss.str();
            if (log.size() > 2000)
                log = log.substr(log.size() - 2000);
            return fail(name + " exited before listening. Output:\n" + log);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return fail("timeout waiting for " + name + " (" + id + ") to listen. Its output is in " + logPath);
#else
    (void)_args; (void)_cwd; (void)_timeoutMs;
    return fail("launching apps is not supported on this platform");
#endif
}

// ------------------------------------------------------------------- McpClient

McpClient::McpClient() : m_fd(-1), m_nextId(0) {
}

McpClient::~McpClient() {
    close();
}

void McpClient::close() {
#if defined(VERA_MCP_SOCKETS)
    if (m_fd >= 0)
        ::close(m_fd);
#endif
    m_fd = -1;
    m_buffer.clear();
}

bool McpClient::connect(const std::string& _socketPath, int _timeoutMs, std::string* _error) {
    close();
#if defined(VERA_MCP_SOCKETS)
    sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (_socketPath.empty() || _socketPath.size() >= sizeof(addr.sun_path)) {
        if (_error) *_error = "invalid socket path";
        return false;
    }
    strncpy(addr.sun_path, _socketPath.c_str(), sizeof(addr.sun_path) - 1);

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        if (_error) *_error = "can't create socket";
        return false;
    }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    noSigPipe(fd);
    if (::connect(fd, (sockaddr*)&addr, sizeof(addr)) != 0) {
        if (_error) *_error = std::string("can't connect: ") + strerror(errno);
        ::close(fd);
        return false;
    }
    m_fd = fd;

    nlohmann::json init = request("initialize", {
        {"protocolVersion", "2025-06-18"},
        {"capabilities", nlohmann::json::object()},
        {"clientInfo", {{"name", "vera-mcp"}, {"version", "1.0.0"}}}
    }, _timeoutMs, _error);
    if (!init.is_object() || !init.contains("result")) {
        if (_error && _error->empty()) *_error = "initialize failed";
        close();
        return false;
    }
    m_init = init["result"];
    notify("notifications/initialized");
    return true;
#else
    (void)_timeoutMs;
    if (_error) *_error = "sockets are not supported on this platform";
    return false;
#endif
}

bool McpClient::sendLine(const std::string& _line) {
#if defined(VERA_MCP_SOCKETS)
    if (m_fd < 0)
        return false;
    std::string data = _line + "\n";
    size_t sent = 0;
    while (sent < data.size()) {
#if defined(MSG_NOSIGNAL)
        ssize_t n = send(m_fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
#else
        ssize_t n = send(m_fd, data.data() + sent, data.size() - sent, 0);
#endif
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        sent += (size_t)n;
    }
    return true;
#else
    (void)_line;
    return false;
#endif
}

bool McpClient::notify(const std::string& _method, const nlohmann::json& _params) {
    nlohmann::json msg = {{"jsonrpc", "2.0"}, {"method", _method}, {"params", _params}};
    return sendLine(msg.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
}

nlohmann::json McpClient::request(const std::string& _method, const nlohmann::json& _params, int _timeoutMs, std::string* _error) {
#if defined(VERA_MCP_SOCKETS)
    long long id = ++m_nextId;
    nlohmann::json msg = {{"jsonrpc", "2.0"}, {"id", id}, {"method", _method}, {"params", _params}};
    if (!sendLine(msg.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace))) {
        if (_error) *_error = "disconnected";
        close();
        return nlohmann::json();
    }

    long long deadline = nowMs() + _timeoutMs;
    while (m_fd >= 0) {
        // complete lines already buffered
        size_t eol;
        while ((eol = m_buffer.find('\n')) != std::string::npos) {
            std::string line = m_buffer.substr(0, eol);
            m_buffer.erase(0, eol + 1);
            nlohmann::json r = nlohmann::json::parse(line, nullptr, false);
            if (r.is_object() && r.contains("id") && r["id"].is_number_integer() && r["id"].get<long long>() == id)
                return r;
            // anything else (notifications, stale responses) is ignored
        }

        long long left = deadline - nowMs();
        if (left <= 0) {
            if (_error) *_error = "timeout waiting for '" + _method + "'";
            return nlohmann::json();
        }
        pollfd p = { m_fd, POLLIN, 0 };
        int r = poll(&p, 1, (int)std::min(left, (long long)1000));
        if (r < 0 && errno == EINTR)
            continue;
        if (r < 0)
            break;
        if (r == 0)
            continue;

        char buf[65536];
        ssize_t n = recv(m_fd, buf, sizeof(buf), 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        m_buffer.append(buf, (size_t)n);
    }
    if (_error) *_error = "disconnected";
    close();
#else
    (void)_method; (void)_params; (void)_timeoutMs;
    if (_error) *_error = "sockets are not supported on this platform";
#endif
    return nlohmann::json();
}

}
