// McpServer tools that need the rest of VERA (kept out of mcpServer.cpp, which the vera-mcp broker builds alone)
#include "vera/ui/mcpServer.h"
#include "vera/ops/fs.h"
#include "vera/ops/string.h"

#include <cstdio>
#include <chrono>
#include <fstream>
#include <iterator>

namespace vera {

namespace {

// A PNG is complete once its last chunk (IEND) is written
bool readCompletePng(const std::string& _path, std::string& _data) {
    std::ifstream in(_path, std::ios::binary);
    if (!in.is_open())
        return false;
    _data.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return _data.size() > 33 && _data.compare(_data.size() - 8, 4, "IEND") == 0;
}

uint32_t pngUint(const std::string& _data, size_t _offset) {
    return ((uint32_t)(unsigned char)_data[_offset] << 24) | ((uint32_t)(unsigned char)_data[_offset + 1] << 16) |
           ((uint32_t)(unsigned char)_data[_offset + 2] << 8) | (uint32_t)(unsigned char)_data[_offset + 3];
}

}

void McpServer::addCaptureFrameTool(std::function<CommandResult(const std::string& _path)> _screenshot, int _defaultTimeoutMs) {
    std::shared_ptr<std::atomic<int>> counter = std::make_shared<std::atomic<int>>(0);
    addTool("capture_frame",
        "Render and return the current frame as a PNG image. Optionally keep it on disk at 'path'.",
        Json{ {"type", "object"}, {"properties", {
            {"path", { {"type", "string"}, {"description", "where to save the PNG (default: a temporary file that is removed)"} }},
            {"timeout_ms", { {"type", "integer"}, {"description", "max time to wait for the frame (default " + toString(_defaultTimeoutMs) + ")"} }}
        }} },
        [this, _screenshot, _defaultTimeoutMs, counter](const Json& _args) {
            std::string path = _args.value("path", "");
            bool keep = !path.empty();
            if (!keep) {
                const char* tmp = getenv("TMPDIR");
                std::string dir = tmp ? tmp : "/tmp/";
                if (dir.back() != '/')
                    dir += "/";
                path = dir + m_name + "-" + m_instanceId + "-" + toString((int)(*counter)++) + ".png";
            }
            if (!haveExt(path, "png"))
                return ToolResult("path should be a .png file", true);
            remove(path.c_str());

            CommandResult cmd = _screenshot(path);
            if (!cmd.ok())
                return ToolResult(cmd.error.empty() ? "couldn't save the frame" : cmd.error, true);

            std::string data;
            int timeout = _args.value("timeout_ms", _defaultTimeoutMs);
            std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
            while (!readCompletePng(path, data)) {
                if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(timeout)) {
                    if (!keep)
                        remove(path.c_str());
                    return ToolResult("timeout waiting for the frame to be saved", true);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            if (!keep)
                remove(path.c_str());

            // the size, from the IHDR chunk
            ToolResult rta(toString((int)pngUint(data, 16)) + "x" + toString((int)pngUint(data, 20)) + " frame" + (keep ? " saved to " + path : ""));
            rta.images.push_back({ encodeBase64((const unsigned char*)data.data(), data.size()), "image/png" });
            return rta;
        }, false);
}

}
