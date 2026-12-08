#pragma once

#include <string>

namespace vera {

// MCP broker over stdin/stdout. Register it ONCE in the agent harness and it reaches every
// VERA app instance listening on this machine (see McpServer::startListening()):
//
//      list_instances      running instances (+ their live instance_info) and launchable apps
//      launch              start a new instance of an app (as many as needed), returns its id
//      list_tools          tools of an instance
//      call_tool           call a tool of an instance
//      read_resource       read a resource of an instance
//      close_instance      quit an instance
//
// _app restricts it to one app (ex: "glslViewer" for `glslViewer --mcp-broker`), and registers
// the running executable as that app so it can be launched even if it never ran before.
// Blocks until stdin closes. Returns the process exit code.
int runMcpBroker(const std::string& _app = "", const std::string& _version = "1.0.0");

}
