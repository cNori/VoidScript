#include "Link.h"

namespace LLMLink
{
    static void Error(Text& reply, const Text& id, int code, const char* message)
    {
        char number[24];
        snprintf(number, sizeof(number), "%d", code);
        reply = Text("{\"jsonrpc\":\"2.0\",\"id\":");
        reply.Append(id.CStr(), id.Length());
        reply.Append(",\"error\":{\"code\":");
        reply.Append(number);
        reply.Append(",\"message\":");
        String(reply, message);
        reply.Append("}}");
    }

    bool Session::Process(const Text& request, Text& response)
    {
        response.Clear();
        Text id("null");
        bool notification = false;
        try
        {
            Json json(request);
            Json::Range root, field;
            if (!json.Parse(root))
            {
                Error(response, id, -32700, "Invalid JSON");
                return true;
            }
            if (root.Type != Json::Kind::Object)
            {
                Error(response, id, -32600, "Expected a request object; batches are not supported");
                return true;
            }
            if (json.Find(root, "id", field))
            {
                if (field.Type != Json::Kind::String && field.Type != Json::Kind::Number &&
                    field.Type != Json::Kind::Null)
                {
                    Error(response, id, -32600, "Invalid request id");
                    return true;
                }
                id = json.Raw(field);
            }
            else
                notification = true;
            Text version, method;
            if (!json.Find(root, "jsonrpc", field) || !json.GetString(field, version) || !version.Equals(Text("2.0")) ||
                !json.Find(root, "method", field) || !json.GetString(field, method))
            {
                Error(response, id, -32600, "Expected jsonrpc 2.0 and a string method");
                return true;
            }
            Text params("{}");
            if (json.Find(root, "params", field))
            {
                if (field.Type != Json::Kind::Object && field.Type != Json::Kind::Array)
                {
                    if (notification)
                        return false;
                    Error(response, id, -32602, "params must be an object or array");
                    return true;
                }
                params = json.Raw(field);
            }
            Text result;
            if (method.Equals(Text("ping")))
                result = _mcp ? Text("{}") : Text("{\"protocol\":\"LLMLink\",\"version\":2}");
            else if (!_mcp && method.Equals(Text("shutdown")))
            {
                _stopped = true;
                result = Text("{\"stopped\":true}");
            }
            else if (!_host.Invoke(method, params, result))
            {
                if (notification)
                    return false;
                Error(response, id, -32601, "Method not supported by this host");
                return true;
            }
            if (notification)
                return false;
            Json validation(result);
            Json::Range value;
            if (!validation.Parse(value))
            {
                Error(response, id, -32603, "Host returned invalid JSON");
                return true;
            }
            response = Text("{\"jsonrpc\":\"2.0\",\"id\":");
            response.Append(id.CStr(), id.Length());
            response.Append(",\"result\":");
            response.Append(result.CStr(), result.Length());
            response.Append("}");
        }
        catch (const RpcError& error)
        {
            if (notification)
                return false;
            Error(response, id, error.Code, error.Message.CStr());
        }
        catch (...)
        {
            if (notification)
                return false;
            Error(response, id, -32603, "Host request failed");
        }
        return true;
    }

    int Run(Host& host, FILE* input, FILE* output, bool mcp)
    {
        if (!input || !output)
            return 1;
        Session session(host, mcp);
        constexpr size_t limit = 4 * 1024 * 1024;
        while (!session.IsStopped())
        {
            Text line;
            bool oversized = false;
            int ch;
            while ((ch = fgetc(input)) != EOF && ch != '\n')
            {
                if (line.Length() < limit)
                {
                    const char byte = static_cast<char>(ch);
                    line.Append(&byte, 1);
                }
                else
                    oversized = true;
            }
            if (ch == EOF && line.Length() == 0)
                return ferror(input) ? 1 : 0;
            if (line.Length() && line[line.Length() - 1] == '\r')
                line = line.Substring(0, line.Length() - 1);
            // Other stdout/log lines are not commands. They must never reach the host.
            if (!mcp && (line.Length() < 10 || memcmp(line.CStr(), "VECommand:", 10)))
                continue;
            Text response;
            if (oversized)
                Error(response, Text("null"), -32600, "Request exceeds 4 MiB line limit");
            else if (!session.Process(mcp ? line : line.Substring(10), response))
                continue;
            if ((!mcp && fwrite("VERresponce:", 1, 12, output) != 12) ||
                fwrite(response.CStr(), 1, response.Length(), output) != response.Length() ||
                fputc('\n', output) == EOF || fflush(output) != 0)
                return 1;
        }
        return 0;
    }
} // namespace LLMLink
