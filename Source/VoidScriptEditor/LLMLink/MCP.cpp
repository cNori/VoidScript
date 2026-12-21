#include "MCP.h"
#include <string.h>
#include <stdint.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
namespace LLMLink
{
    namespace
    {
        struct Tool
        {
            const char* Name;
            const char* Method;
            const char* Description;
            const char* Schema;
            bool ReadOnly;
        };
        const Tool tools[] = {
            {"voidscript_status",
             "project.info",
             "Read the active Flax project, play mode and compile-job status. Start VoidScript: Start MCP Link in Flax first.",
             R"({"type":"object","properties":{},"additionalProperties":false})",
             true},
            {"voidscript_compile",
             "compiler.compile",
             "Compile an unsaved VoidScript source snapshot or a project file with the same pipeline as the editor. Returns VoidAssembly and located diagnostics; does not execute VoidScript.",
             R"({"type":"object","properties":{"source":{"type":"string"},"path":{"type":"string"}},"anyOf":[{"required":["source"]},{"required":["path"]}],"additionalProperties":false})",
             false},
            {"voidscript_read_file",
             "file.read",
             "Read a UTF-8 project text file before editing it. Paths are relative to the project root or absolute within it.",
             R"({"type":"object","properties":{"path":{"type":"string"}},"required":["path"],"additionalProperties":false})",
             true},
            {"voidscript_write_file",
             "file.write",
             "Save project text. For an existing file supply expectedSource from file.read to prevent overwriting a concurrent edit. Use source/graph RPCs to preserve layout.",
             R"({"type":"object","properties":{"path":{"type":"string"},"source":{"type":"string"},"expectedSource":{"type":"string"}},"required":["path","source"],"additionalProperties":false})",
             false},
            {"voidscript_methods",
             "server.methods",
             "List the current source, node, graph, assembly and compiler JSON-RPC commands and their usage.",
             R"({"type":"object","properties":{},"additionalProperties":false})",
             true},
            {"voidscript_rpc",
             nullptr,
             "Call an LLMLink source/graph/node/assembly command. Edits are in memory until file.write. First source.open/graph.open, inspect or edit, then generate. assembly.execute runs the limited assembly debug interpreter.",
             R"({"type":"object","properties":{"method":{"type":"string"},"params":{"type":"object"}},"required":["method"],"additionalProperties":false})",
             false}};
        bool Allowed(const Text& method)
        {
            const char* names[] = {"editor.status",
                                   "project.info",
                                   "source.open",
                                   "source.inspect",
                                   "source.addDeclaration",
                                   "source.addMember",
                                   "source.setField",
                                   "source.readField",
                                   "source.generate",
                                   "source.lower",
                                   "standard.source",
                                   "node.generate",
                                   "node.build",
                                   "node.resolve",
                                   "node.specialize",
                                   "node.assembly",
                                   "graph.open",
                                   "graph.declare",
                                   "graph.addNode",
                                   "graph.inspect",
                                   "graph.generate",
                                   "graph.setInput",
                                   "graph.setAttributes",
                                   "graph.removeNode",
                                   "graph.members",
                                   "graph.assembly",
                                   "assembly.validate",
                                   "assembly.preprocess",
                                   "assembly.inlineAccessors",
                                   "assembly.registers",
                                   "assembly.execute",
                                   "assembly.resume"};
            for (const auto* name : names)
                if (method.Equals(Text(name)))
                    return true;
            return false;
        }
        void ToolResult(const Text& value, bool error, Text& out)
        {
            out = Text("{\"content\":[{\"type\":\"text\",\"text\":");
            String(out, value);
            out.Append("}],\"isError\":");
            out.Append(error ? "true" : "false");
            Json json(value);
            Json::Range root;
            if (json.Parse(root) && root.Type == Json::Kind::Object)
            {
                out.Append(",\"structuredContent\":");
                out.Append(value);
            }
            out.Append("}");
        }
    } // namespace
    bool McpHost::Invoke(const Text& method, const Text& params, Text& result)
    {
        Json json(params);
        Json::Range root, field;
        if (!json.Parse(root) || root.Type != Json::Kind::Object)
            throw RpcError(-32602, "Expected an object for MCP parameters.");
        if (method.Equals(Text("initialize")))
        {
            Text version;
            if (!json.Find(root, "protocolVersion", field) || !json.GetString(field, version))
                throw RpcError(-32602, "Missing protocolVersion.");
            if (!version.Equals(Text("2024-11-05")) && !version.Equals(Text("2025-03-26")) &&
                !version.Equals(Text("2025-06-18")))
                version = Text("2025-06-18");
            result = Text("{\"protocolVersion\":");
            String(result, version);
            result.Append(
                ",\"capabilities\":{\"tools\":{\"listChanged\":false}},\"serverInfo\":{\"name\":\"VoidScript\",\"version\":\"0.2.0\"},\"instructions\":\"Use voidscript_status and voidscript_methods first. The live Flax editor link supplies project compilation and persistent source/graph editing.\"}");
            _initialized = true;
            return true;
        }
        if (method.Equals(Text("notifications/initialized")) || method.Equals(Text("notifications/cancelled")))
        {
            result = Text("{}");
            return true;
        }
        if (!_initialized)
            throw RpcError(-32002, "Initialize the MCP session first.");
        if (method.Equals(Text("tools/list")))
        {
            result = Text("{\"tools\":[");
            bool comma = false;
            for (const auto& tool : tools)
            {
                if (comma)
                    result.Append(",");
                comma = true;
                result.Append("{\"name\":");
                String(result, tool.Name);
                result.Append(",\"description\":");
                String(result, tool.Description);
                result.Append(",\"inputSchema\":");
                result.Append(tool.Schema);
                result.Append(",\"annotations\":{\"readOnlyHint\":");
                result.Append(tool.ReadOnly ? "true" : "false");
                result.Append(",\"destructiveHint\":false,\"openWorldHint\":false}}");
            }
            result.Append("]}");
            return true;
        }
        if (!method.Equals(Text("tools/call")))
            return false;
        Text name;
        if (!json.Find(root, "name", field) || !json.GetString(field, name))
            throw RpcError(-32602, "Missing tool name.");
        const Tool* selected = nullptr;
        for (const auto& tool : tools)
            if (name.Equals(Text(tool.Name)))
                selected = &tool;
        if (!selected)
            throw RpcError(-32602, "Unknown VoidScript tool.");
        Text arguments("{}");
        if (json.Find(root, "arguments", field))
        {
            if (field.Type != Json::Kind::Object)
                throw RpcError(-32602, "Tool arguments must be an object.");
            arguments = json.Raw(field);
        }
        Text rpc = selected->Method ? Text(selected->Method) : Text(), payload = arguments;
        if (!selected->Method)
        {
            Json args(arguments);
            Json::Range object, value;
            args.Parse(object);
            if (!args.Find(object, "method", value) || !args.GetString(value, rpc) || !Allowed(rpc))
                throw RpcError(-32602, "Unknown or unavailable LLMLink method; use voidscript_methods.");
            payload = Text("{}");
            if (args.Find(object, "params", value))
            {
                if (value.Type != Json::Kind::Object)
                    throw RpcError(-32602, "RPC params must be an object.");
                payload = args.Raw(value);
            }
        }
        Text answer;
        try
        {
            if (!_backend.Invoke(rpc, payload, answer))
                throw RpcError(-32601, "Editor backend does not implement this command.");
            Json reply(answer);
            Json::Range object, value;
            bool failed = false;
            if (!reply.Parse(object))
                throw RpcError(-32603, "Editor returned invalid JSON.");
            if (reply.Find(object, "ok", value) || reply.Find(object, "success", value))
                failed = reply.Raw(value).Equals(Text("false"));
            ToolResult(answer, failed, result);
        }
        catch (const RpcError& error)
        {
            ToolResult(error.Message, true, result);
        }
        return true;
    }
    void PipeHost::Close()
    {
#ifdef _WIN32
        if (_handle)
            CloseHandle(static_cast<HANDLE>(_handle));
#endif
        _handle = nullptr;
    }
    bool PipeHost::Invoke(const Text& method, const Text& params, Text& result)
    {
#ifdef _WIN32
        if (!_handle)
        {
            if (!_endpoint.IsEmpty())
            {
                FILE* file = fopen(_endpoint.CStr(), "rb");
                if (!file)
                    throw RpcError(-32001, "No Flax editor link is active. Click Tools > VoidScript: Start MCP Link.");
                Text info;
                char bytes[1024];
                size_t count;
                while ((count = fread(bytes, 1, sizeof(bytes), file)))
                {
                    info.Append(bytes, count);
                    if (info.Length() > 65536)
                    {
                        fclose(file);
                        throw RpcError(-32001, "Invalid editor endpoint file.");
                    }
                }
                fclose(file);
                Json json(info);
                Json::Range object, field;
                if (!json.Parse(object) || !json.Find(object, "pipe", field) || !json.GetString(field, _pipe) ||
                    _pipe.Length() > 128 || _pipe.Length() < 19 ||
                    !_pipe.Substring(0, 19).Equals(Text("VoidScript.LLMLink.")))
                    throw RpcError(-32001, "Invalid editor endpoint. Restart the Flax MCP link.");
            }
            Text path("\\\\.\\pipe\\");
            path.Append(_pipe);
            if (!WaitNamedPipeA(path.CStr(), 2000))
                throw RpcError(
                    -32001,
                    "Flax link is not running or is busy. Click Tools > VoidScript: Start MCP Link in the correct project.");
            HANDLE handle =
                CreateFileA(path.CStr(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (handle == INVALID_HANDLE_VALUE)
                throw RpcError(-32001, "Cannot connect to the Flax editor link.");
            _handle = handle;
        }
        Text request("{\"jsonrpc\":\"2.0\",\"id\":");
        Number(request, ++_id);
        request.Append(",\"method\":");
        String(request, method);
        request.Append(",\"params\":");
        request.Append(params);
        request.Append("}");
        const auto transfer = [&](void* data, size_t count, bool write) -> bool
        {
            auto* bytes = static_cast<unsigned char*>(data);
            while (count)
            {
                DWORD done = 0;
                BOOL okay = write ? WriteFile(static_cast<HANDLE>(_handle), bytes, DWORD(count), &done, nullptr)
                                  : ReadFile(static_cast<HANDLE>(_handle), bytes, DWORD(count), &done, nullptr);
                if (!okay || !done)
                    return false;
                bytes += done;
                count -= done;
            }
            return true;
        };
        uint32_t length = uint32_t(request.Length());
        if (length > 4 * 1024 * 1024)
            throw RpcError(-32602, "Request exceeds 4 MiB.");
        if (!transfer(&length, 4, true) || !transfer(const_cast<char*>(request.CStr()), length, true) ||
            !transfer(&length, 4, false))
        {
            Close();
            throw RpcError(
                -32001,
                "Editor disconnected. The request may already have run; inspect its state before retrying an edit.");
        }
        if (length > 32 * 1024 * 1024)
        {
            Close();
            throw RpcError(-32001, "Editor response exceeds 32 MiB.");
        }
        Text response;
        char buffer[4096];
        while (length)
        {
            size_t count = length < sizeof(buffer) ? length : sizeof(buffer);
            if (!transfer(buffer, count, false))
            {
                Close();
                throw RpcError(-32001, "Editor disconnected while returning a response.");
            }
            response.Append(buffer, count);
            length -= uint32_t(count);
        }
        Json json(response);
        Json::Range object, value;
        if (!json.Parse(object))
            throw RpcError(-32603, "Invalid editor response.");
        if (json.Find(object, "result", value))
        {
            result = json.Raw(value);
            return true;
        }
        if (json.Find(object, "error", value))
        {
            Text message;
            Json::Range text;
            if (json.Find(value, "message", text) && json.GetString(text, message))
            {
                RpcError error(-32001, message.CStr());
                throw error;
            }
        }
        throw RpcError(-32603, "Editor response has no result.");
#else
        (void)method;
        (void)params;
        (void)result;
        throw RpcError(-32001, "Live Flax IPC currently requires Windows.");
#endif
    }
} // namespace LLMLink
