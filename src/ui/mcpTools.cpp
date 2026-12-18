// McpServer tools that need the rest of VERA (kept out of mcpServer.cpp, which the vera-mcp broker builds alone)
#include "vera/ui/mcpServer.h"
#include "vera/ops/fs.h"
#include "vera/ops/string.h"

#include "vera/ops/pixel.h"

#include <cmath>
#include <cstdio>
#include <atomic>
#include <algorithm>
#include <vector>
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

std::string tempPngPath(const std::string& _name, const std::string& _id) {
    static std::atomic<int> counter(0);
    const char* tmp = getenv("TMPDIR");
    std::string dir = tmp ? tmp : "/tmp/";
    if (dir.back() != '/')
        dir += "/";
    return dir + _name + "-" + _id + "-" + toString((int)counter++) + ".png";
}

// Ask the app for a frame saved at _path and wait until the PNG is complete
bool captureToPng(const McpServer::CaptureHandler& _capture, const McpServer::Json& _args, const std::string& _path, int _timeoutMs, std::string& _data, std::string& _error) {
    remove(_path.c_str());

    CommandResult cmd = _capture(_path, _args);
    if (!cmd.ok()) {
        _error = cmd.error.empty() ? "couldn't save the frame" : cmd.error;
        return false;
    }

    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    while (!readCompletePng(_path, _data)) {
        if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(_timeoutMs)) {
            remove(_path.c_str());
            _error = "timeout waiting for the frame to be saved";
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return true;
}

}

void McpServer::addCaptureFrameTool(std::function<CommandResult(const std::string& _path)> _screenshot, int _defaultTimeoutMs) {
    addCaptureFrameTool([_screenshot](const std::string& _path, const Json&) { return _screenshot(_path); }, _defaultTimeoutMs);
}

void McpServer::addCaptureFrameTool(CaptureHandler _capture, int _defaultTimeoutMs, const Json& _extraProperties) {
    Json properties = {
        {"path", { {"type", "string"}, {"description", "where to save the PNG (default: a temporary file that is removed)"} }},
        {"timeout_ms", { {"type", "integer"}, {"description", "max time to wait for the frame (default " + toString(_defaultTimeoutMs) + ")"} }}
    };
    for (Json::const_iterator it = _extraProperties.begin(); it != _extraProperties.end(); ++it)
        properties[it.key()] = it.value();

    addTool("capture_frame",
        "Render and return the current frame as a PNG image. Optionally keep it on disk at 'path'.",
        Json{ {"type", "object"}, {"properties", properties} },
        [this, _capture, _defaultTimeoutMs](const Json& _args) {
            std::string path = _args.value("path", "");
            bool keep = !path.empty();
            if (!keep)
                path = tempPngPath(m_name, m_instanceId);
            if (!haveExt(path, "png"))
                return ToolResult("path should be a .png file", true);

            std::string data, error;
            if (!captureToPng(_capture, _args, path, _args.value("timeout_ms", _defaultTimeoutMs), data, error))
                return ToolResult(error, true);
            if (!keep)
                remove(path.c_str());

            // the size, from the IHDR chunk
            ToolResult rta(toString((int)pngUint(data, 16)) + "x" + toString((int)pngUint(data, 20)) + " frame" + (keep ? " saved to " + path : ""));
            rta.images.push_back({ encodeBase64((const unsigned char*)data.data(), data.size()), "image/png" });
            return rta;
        }, false);
}

void McpServer::addDiffFramesTool(CaptureHandler _capture, int _defaultTimeoutMs, const Json& _extraProperties) {
    Json properties = {
        {"a", { {"type", "string"}, {"description", "path of the reference PNG"} }},
        {"b", { {"type", "string"}, {"description", "path of the PNG to compare against (default: capture the live frame)"} }},
        {"threshold", { {"type", "integer"}, {"description", "per-channel difference (0-255) a pixel must exceed to count as different (default 2)"} }},
        {"heatmap_path", { {"type", "string"}, {"description", "where to keep the heatmap PNG (default: not kept)"} }},
        {"timeout_ms", { {"type", "integer"}, {"description", "max time to wait for the live frame (default " + toString(_defaultTimeoutMs) + ")"} }}
    };
    for (Json::const_iterator it = _extraProperties.begin(); it != _extraProperties.end(); ++it)
        properties[it.key()] = it.value();

    addTool("diff_frames",
        "Compare two PNG images, or a PNG against the live frame when 'b' is omitted. Returns error metrics "
        "(mean error, RMSE, PSNR, percentage of different pixels, bounding box of the changes) and a heatmap image "
        "where unchanged pixels are dimmed and differences go from red to white.",
        Json{ {"type", "object"}, {"properties", properties}, {"required", {"a"}} },
        [this, _capture, _defaultTimeoutMs](const Json& _args) {
            if (!_args.contains("a") || !_args["a"].is_string())
                return ToolResult("missing 'a'", true);

            std::string pathA = _args["a"].get<std::string>();
            std::string pathB = _args.value("b", "");
            int threshold = _args.value("threshold", 2);

            bool liveB = pathB.empty();
            if (liveB) {
                pathB = tempPngPath(m_name, m_instanceId);
                std::string data, error;
                bool ok = captureToPng(_capture, _args, pathB, _args.value("timeout_ms", _defaultTimeoutMs), data, error);
                if (!ok)
                    return ToolResult(error, true);
            }

            // Bottom-up pixels (like GL) so the heatmap can be saved with savePixels
            int widthA = 0, heightA = 0, widthB = 0, heightB = 0;
            unsigned char* pixelsA = loadPixels(pathA, &widthA, &heightA, RGB_ALPHA, true);
            unsigned char* pixelsB = loadPixels(pathB, &widthB, &heightB, RGB_ALPHA, true);
            if (liveB)
                remove(pathB.c_str());

            if (!pixelsA || !pixelsB) {
                if (pixelsA) freePixels(pixelsA);
                if (pixelsB) freePixels(pixelsB);
                return ToolResult(std::string("can't read ") + (pixelsA ? (liveB ? "the live frame" : pathB) : pathA), true);
            }
            if (widthA != widthB || heightA != heightB) {
                freePixels(pixelsA);
                freePixels(pixelsB);
                ToolResult rta(toString(widthA) + "x" + toString(heightA) + " vs " + toString(widthB) + "x" + toString(heightB) + ": the images have different sizes", true);
                rta.structured = Json{ {"same_size", false} };
                return rta;
            }

            const size_t total = (size_t)widthA * heightA;
            std::vector<unsigned char> heatmap(total * 4);
            double sumAbs = 0.0, sumSq = 0.0;
            int maxDiff = 0;
            size_t different = 0;
            int minX = widthA, minY = heightA, maxX = -1, maxY = -1;

            for (size_t i = 0; i < total; i++) {
                int pixelMax = 0;
                for (int c = 0; c < 4; c++) {
                    int d = abs((int)pixelsA[i * 4 + c] - (int)pixelsB[i * 4 + c]);
                    if (c < 3) {
                        sumAbs += d;
                        sumSq += (double)d * d;
                    }
                    pixelMax = std::max(pixelMax, d);
                }
                maxDiff = std::max(maxDiff, pixelMax);

                unsigned char* out = &heatmap[i * 4];
                out[3] = 255;
                if (pixelMax > threshold) {
                    different++;
                    int x = (int)(i % widthA);
                    int y = heightA - 1 - (int)(i / widthA);
                    minX = std::min(minX, x); maxX = std::max(maxX, x);
                    minY = std::min(minY, y); maxY = std::max(maxY, y);

                    // black -> red -> yellow -> white
                    float t = std::min(1.0f, 0.25f + pixelMax / 128.0f) * 3.0f;
                    out[0] = (unsigned char)(255.0f * std::min(1.0f, t));
                    out[1] = (unsigned char)(255.0f * std::max(0.0f, std::min(1.0f, t - 1.0f)));
                    out[2] = (unsigned char)(255.0f * std::max(0.0f, std::min(1.0f, t - 2.0f)));
                }
                else {
                    out[0] = pixelsA[i * 4] / 4;
                    out[1] = pixelsA[i * 4 + 1] / 4;
                    out[2] = pixelsA[i * 4 + 2] / 4;
                }
            }
            freePixels(pixelsA);
            freePixels(pixelsB);

            double samples = (double)total * 3.0;
            double mae = sumAbs / samples / 255.0;
            double mse = sumSq / samples;
            double rmse = std::sqrt(mse) / 255.0;
            double percent = total ? 100.0 * (double)different / (double)total : 0.0;

            Json info = {
                {"same_size", true},
                {"width", widthA},
                {"height", heightA},
                {"identical", maxDiff == 0},
                {"threshold", threshold},
                {"mean_abs_error", mae},
                {"rmse", rmse},
                {"max_diff", maxDiff},
                {"different_pixels", (long long)different},
                {"different_percent", percent}
            };
            if (mse > 0.0)
                info["psnr_db"] = 10.0 * std::log10(255.0 * 255.0 / mse);
            if (different > 0)
                info["bounding_box"] = Json{ {"x", minX}, {"y", minY}, {"width", maxX - minX + 1}, {"height", maxY - minY + 1} };

            std::string text = toString(widthA) + "x" + toString(heightA) + ": ";
            if (maxDiff == 0)
                text += "identical";
            else {
                text += toString(percent, 3) + "% of pixels differ by more than " + toString(threshold) +
                        " (max " + toString(maxDiff) + "/255, RMSE " + toString(rmse, 5) + ")";
                if (different > 0)
                    text += ", changes within x=" + toString(minX) + " y=" + toString(minY) + " w=" + toString(maxX - minX + 1) + " h=" + toString(maxY - minY + 1);
            }

            std::string heatmapPath = _args.value("heatmap_path", "");
            bool keep = !heatmapPath.empty();
            if (!keep)
                heatmapPath = tempPngPath(m_name, m_instanceId);
            else if (!haveExt(heatmapPath, "png"))
                return ToolResult("heatmap_path should be a .png file", true);

            ToolResult rta(text + (keep ? "\nheatmap saved to " + heatmapPath : ""));
            rta.structured = info;
            if (savePixels(heatmapPath, heatmap.data(), widthA, heightA)) {
                std::string data;
                if (readCompletePng(heatmapPath, data))
                    rta.images.push_back({ encodeBase64((const unsigned char*)data.data(), data.size()), "image/png" });
            }
            if (!keep)
                remove(heatmapPath.c_str());
            return rta;
        }, false);
}

}
