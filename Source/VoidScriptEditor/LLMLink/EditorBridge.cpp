#include "EditorBridge.h"
#include "GeneratorHost.h"
#include "../VoidScriptTextEditor/Intelisence/VECodeTools.h"
#include "../../VoidScript/Host/ProjectConfiguration.h"
#include "Engine/Core/Types/StringView.h"
#include "Engine/Utilities/StringConverter.h"
#include "Engine/Platform/CriticalSection.h"
#include "Engine/Threading/Threading.h"
namespace
{
    using namespace LLMLink;
    class EditorHost : public Host
    {
    public:
        GeneratorHost Generator;
        bool Invoke(const Text& method, const Text& params, Text& result) override
        {
            if (method.Equals(Text("compiler.compile")))
            {
                Json json(params);
                Json::Range root, field;
                Text source, path;
                if (!json.Parse(root) || !json.Find(root, "source", field) || !json.GetString(field, source))
                    throw RpcError(-32602, "compiler.compile requires source after file resolution.");
                if (json.Find(root, "path", field) && !json.GetString(field, path))
                    throw RpcError(-32602, "path must be a string.");
                const auto compiled =
                    VECodeTools::CompileBuffer(::String(StringAnsi(source.CStr())), ::String(StringAnsi(path.CStr())));
                result = Text("{\"ok\":");
                result.Append(compiled.Success ? "true" : "false");
                result.Append(",\"error\":");
                StringAsUTF8<> error(compiled.Error.Get(), compiled.Error.Length());
                LLMLink::String(result, Text(error.Get()));
                result.Append(",\"assembly\":");
                StringAsUTF8<> assembly(compiled.Assembly.Get(), compiled.Assembly.Length());
                LLMLink::String(result, Text(assembly.Get()));
                // JSON numbers must not use the editor's locale decimal separator.
                const auto microseconds = static_cast<unsigned long long>(compiled.Milliseconds * 1000.0 + 0.5);
                result.Append(",\"milliseconds\":");
                Number(result, microseconds / 1000);
                char fraction[5];
                snprintf(fraction, sizeof(fraction), ".%03u", static_cast<unsigned int>(microseconds % 1000));
                result.Append(fraction);
                result.Append("}");
                return true;
            }
            return Generator.Invoke(method, params, result);
        }
    };
    CriticalSection gate;
    EditorHost* host = nullptr;
} // namespace
::String VELLMLinkBridge::Process(const ::String& request)
{
    ScopeLock lock(gate);
    if (!host)
        host = new EditorHost();
    LLMLink::Session session(*host);
    StringAsUTF8<> input(request.Get(), request.Length());
    LLMLink::Text response;
    if (!session.Process(LLMLink::Text(input.Get()), response))
        return ::String::Empty;
    return ::String(StringAnsi(response.CStr()));
}
void VELLMLinkBridge::Reset()
{
    ScopeLock lock(gate);
    delete host;
    host = nullptr;
}
