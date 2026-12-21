#include "Core/Graph/Lowering.h"
#include "Core/Runtime/ModuleInstance.h"
#include "Core/Runtime/NativeBindings.h"
#include "Core/Runtime/ChipRuntime.h"
#include "Core/Text/SourceImports.h"
#include "Diagnostic.h"
#include <assert.h>
#include <fstream>
#include <string>
#include <stdio.h>
#include <stdlib.h>
using namespace VoidScriptRuntime;
using Text = AssemblyProgram::Text;
extern "C" const VE_Reflect::Module* VE_Reflect_Get_ChipRuntime();
extern "C" const char* VE_VoidScript_Source_ChipRuntime();
Text Read(const char* path)
{
    std::ifstream file(path);
    assert(file.is_open());
    std::string value((std::istreambuf_iterator<char>(file)), {});
    return Text(value.c_str());
}
void Need(bool okay, const char* error)
{
    if (!okay)
    {
        fprintf(stderr, "HANDOFF_FAIL: %s\n", error);
        abort();
    }
}
const VE_Reflect::Function* Resolve(void* context, const AssemblyProgram::Callee& callee, Text& error)
{
    auto& bindings = *static_cast<NativeBindings*>(context);
    NativeBindingDiagnostic diagnostic;
    auto* result = bindings.Resolve(callee, diagnostic);
    if (!result)
        error = bindings.Describe(diagnostic);
    return result;
}
int main()
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    NativeBindings bindings;
    bindings.AddModule(*VE_Reflect_Get_ChipRuntime());
    SourceImports::Host host;
    host.Context = &bindings;
    host.Resolve = [](void*, const Text& from, const Text& requested, Text& result)
    {
        std::string path = from.CStr();
        const auto slash = path.find_last_of("/\\");
        path = path.substr(0, slash + 1) + requested.CStr();
        char absolute[4096];
        if (!_fullpath(absolute, path.c_str(), sizeof(absolute)))
            return false;
        std::ifstream file(absolute);
        if (!file.is_open())
            return false;
        result = Text(absolute);
        return true;
    };
    host.Read = [](void*, const Text& file, Text& value)
    {
        value = Read(file.CStr());
        return true;
    };
    host.ImportCpp = [](void* context, const Text&, Source& source, Text& error)
    {
        source.Parshe(Text(VE_VoidScript_Source_ChipRuntime()));
        return !source.HasErrors() && static_cast<NativeBindings*>(context)->Project(source, error);
    };
    Text error;
    Source source;
    SourceImports::Array<Text> loaded;
    const Text path("D:/FlaxProjects/FDOS/Content/Gameplay/Automation/ChipManager.VoidScript");
    Need(SourceImports::Load(Read(path.CStr()), path, host, source, loaded, error), error.CStr());
    Need(bindings.Project(source, error), error.CStr());
    for (bool optimize : {false, true})
    {
        auto module = NodeLowerer::LowerModule(source, optimize, nullptr, false);
        Need(module.Success, module.Error.CStr());
        ModuleInstance manager;
        Need(manager.Bind(module, source, Resolve, &bindings), manager.Error().CStr());
        Need(manager.CreateRoot("FDOS.Automation.ChipManager"), manager.Error().CStr());
        auto invoke = [&](const char* name, void* const* args = nullptr, size_t count = 0)
        {
            Need(manager.InvokeObject(*manager.Root(), name, args, count) == ExecutionState::Completed,
                 manager.Error().CStr());
        };
        auto value = [&](const char* name)
        {
            auto field = manager.Member(manager.Root()->Identity(), name);
            Need(field.Address != nullptr, name);
            return field;
        };
        invoke("Make");
        Need(*static_cast<void**>(value("Program").Address) != nullptr, ChipRuntime::LastError(nullptr));
        float dt = .016f;
        void* tick[] = {&dt};
        for (float sample : {.25f, 2.0f, -.5f, .875f})
        {
            void* input[] = {&sample};
            invoke("Sample", input, 1);
            invoke("Tick", tick, 1);
            const float expected = sample < 0 ? 0 : sample > 1 ? 1 : sample;
            Need(*static_cast<float*>(value("Output").Address) == expected, "live scalar handoff result");
            Need(*static_cast<bool*>(value("InputAccepted").Address), "input write status");
            Need(*static_cast<bool*>(value("OutputValid").Address), "output boundary status");
            Need(*static_cast<uint32_t*>(value("State").Address) == uint32_t(ChipExecution::Yielded),
                 "chip yield state");
        }
        invoke("Disable");
        invoke("Tick", tick, 1);
        Need(*static_cast<float*>(value("Output").Address) == 0.0f, "disabled output");
        invoke("Enable");
        invoke("Tick", tick, 1);
        Need(*static_cast<float*>(value("Output").Address) == .875f, "resume with retained live inputs");
        void* chip = *static_cast<void**>(value("Program").Address);
        Need(chip != nullptr, "real restricted runtime handle");
        Need(!ChipRuntime::SetFloat(chip, 0, .5f), "typed pin mismatch rejection");
        Need(!ChipRuntime::SetFloat(chip, 2, .5f), "writing an output pin rejected");
        invoke("Tick", tick, 1);
        Need(*static_cast<float*>(value("Output").Address) == .875f, "rejection leaves runtime intact");
        invoke("Destroy");
        Need(ChipRuntime::Step(chip, 1) == ChipExecution::Failed, "destroy releases restricted runtime");
        printf(
            "HANDOFF_VM_PASS optimized=%d: unrestricted manager -> reflected C++ boundary -> restricted VASM -> output; typed IO, yield and destruction\n",
            int(optimize));
    }
    const char* bad = "asm x(){call FlaxEngine.Input.GetKey;ret;}";
    Need(ChipRuntime::Create(bad, strlen(bad), 8192) == nullptr, "restricted program cannot call Flax");
    puts("CHIP_HANDOFF_PASS");
}
