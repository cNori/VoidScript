// Public C++ generation entry point; emission state is private to the backend units.
#include "Internal/CppBackend.h"

CppGenerator::Result CppGenerator::Generate(const NodeLowerer::Module& module,
                                            const Source& symbols,
                                            const Options& options)
{
    const auto& resolvedSymbols = module.ExpandedSource ? *module.ExpandedSource : symbols;
    FunctionLookup::CompilationScope lookupScope(resolvedSymbols);
    Result result;
    Options effective = options;
    if (effective.FinalCompile)
    {
        if (effective.BorrowedNativeState || effective.EmitNativeModule || module.HasDeferredBodies)
        {
            result.Error = Text("Final C++ compilation requires all bodies lowered and statically owned state; JIT borrowing and the loadable module ABI are not allowed.");
            return result;
        }
        effective.FullyOptimize = true;
        effective.OptimizeStorageAccess = true;
    }
    Backend backend(module, resolvedSymbols, effective);
    if (!backend.Generate(result.Source))
    {
        result.Source.Clear();
        result.Error = backend.Error;
        return result;
    }
    for (size_t i = 0; i < backend.Keep.Count(); ++i)
        if (!module.Functions[i].IsExternal)
        {
            if (backend.Keep[i])
                ++result.Functions;
            else
                ++result.Removed;
        }
    result.StructuredBranches = backend.StructuredBranches;
    result.StructuredLoops = backend.StructuredLoops;
    result.UnstructuredFunctions = backend.UnstructuredFunctions;
    result.Success = true;
    return result;
}
