#pragma once
#include "Json.h"

namespace LLMLink
{
    // Request arguments are borrowed for this call only. Return one complete JSON value.
    // The plugin implements this interface; transport and clients do not change.
    class Host
    {
    public:
        virtual ~Host() = default;
        virtual bool Invoke(const Text& method, const Text& paramsJson, Text& resultJson) = 0;
    };

    struct RpcError
    {
        int Code;
        Text Message;
        RpcError(int code, const char* message) : Code(code), Message(message) {}
    };

    class Session
    {
        Host& _host;
        bool _stopped = false;
        bool _mcp = false;

    public:
        explicit Session(Host& host, bool mcp = false) : _host(host), _mcp(mcp) {}
        bool IsStopped() const
        {
            return _stopped;
        }
        // Input excludes VECommand:. False means a notification (no response).
        bool Process(const Text& request, Text& response);
    };

    // Blocking loop on the calling thread. EOF exits cleanly. Use a dedicated host
    // thread and marshal editor operations to its main thread in a live plugin.
    int Run(Host& host, FILE* input, FILE* output, bool mcp = false);
} // namespace LLMLink
