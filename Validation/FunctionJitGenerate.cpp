#include "Core/Graph/Lowering.h"
#include "Core/Graph/CppGenerator.h"
#include "Core/Runtime/ModuleInstance.h"
#include "FunctionJitFixture.h"
#include <assert.h>
#include <fstream>
#include <stdio.h>
using Text = AssemblyProgram::Text;
int main()
{
    Source source;
    source.Parshe(Text(FunctionJitFixture));
    assert(!source.HasErrors());
    auto prepared = NodeLowerer::LowerModule(source, false, nullptr, false, true);
    if (!prepared.Success)
    {
        puts(prepared.Error.CStr());
        return 1;
    }
    for (const auto& signature : prepared.Functions)
    {
        auto module = NodeLowerer::CompileReachable(prepared, source, signature);
        if (!module.Success)
        {
            puts(module.Error.CStr());
            return 2;
        }
        CppGenerator::Options options;
        options.EmitNativeModule = true;
        options.BorrowedNativeState = true;
        options.FullyOptimize = true;
        options.EmitProgramMain = false;
        options.Graph = signature.ReceiverType.IsEmpty() ? Text() : signature.Owner;
        Text root = signature.Owner;
        root.Append(".");
        root.Append(signature.Name);
        options.Roots.Add(root);
        auto cpp = CppGenerator::Generate(module, source, options);
        if (!cpp.Success)
        {
            puts(cpp.Error.CStr());
            return 3;
        }
        Text path("Cache/Core/");
        path.Append(signature.Name);
        path.Append(".Jit.cpp");
        std::ofstream out(path.CStr());
        out << cpp.Source.CStr();
    }
    puts("Native function units generated with borrowed state.");
}
