#pragma once
#include "Link.h"

namespace LLMLink
{
    // Reusable host commands, available both in the editor module and the test process.
    class GeneratorHost : public Host
    {
        Source _document;
        decltype(Source().Anchors) _edited;
        bool _opened = false;
        unsigned long long _nextName = 1;
        struct ExecutionSession;
        ExecutionSession* _execution = nullptr;
        bool Execute(const Text& method, const Text& paramsJson, Text& resultJson);
        bool SourceTools(const Text& method, const Text& paramsJson, Text& resultJson);
        bool Construct(const Text& method, const Text& paramsJson, Text& resultJson);

    public:
        GeneratorHost() = default;
        GeneratorHost(const GeneratorHost&) = delete;
        GeneratorHost& operator=(const GeneratorHost&) = delete;
        ~GeneratorHost() override;
        bool Invoke(const Text& method, const Text& paramsJson, Text& resultJson) override;
    };
} // namespace LLMLink
