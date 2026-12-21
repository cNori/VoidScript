#pragma once
#include "Link.h"
namespace LLMLink
{
    // MCP has unprefixed JSON-RPC on stdio. The editor connection is local IPC.
    class McpHost : public Host
    {
        Host& _backend;
        bool _initialized = false;

    public:
        explicit McpHost(Host& backend) : _backend(backend) {}
        bool Invoke(const Text&, const Text&, Text&) override;
    };
    class PipeHost : public Host
    {
        Text _pipe, _endpoint;
        void* _handle = nullptr;
        unsigned long long _id = 0;
        void Close();

    public:
        explicit PipeHost(const Text& pipe, const Text& endpoint = Text()) : _pipe(pipe), _endpoint(endpoint) {}
        ~PipeHost() override
        {
            Close();
        }
        bool Invoke(const Text&, const Text&, Text&) override;
    };
} // namespace LLMLink
