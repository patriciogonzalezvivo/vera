// vera-mcp: MCP broker to every VERA app (glslViewer, Astros, ...) listening on this machine.
// Register it once in the agent harness, ex:  copilot mcp add vera -- /path/to/vera-mcp
#include <string>
#include <iostream>

#include "vera/ui/mcpBroker.h"

int main(int argc, char** argv) {
    std::string app;
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--app" && i + 1 < argc)
            app = argv[++i];
        else {
            std::cerr << "Usage: vera-mcp [--app <name>]\n"
                         "MCP server (stdin/stdout) that discovers, launches and drives the VERA apps\n"
                         "started with --mcp-listen. --app restricts it to one app." << std::endl;
            return arg == "--help" || arg == "-h" ? 0 : 1;
        }
    }
    return vera::runMcpBroker(app, "1.0.0");
}
