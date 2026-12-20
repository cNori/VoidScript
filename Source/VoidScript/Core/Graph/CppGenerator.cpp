// Public C++ generation entry point; emission state is private to the backend units.
#include "Internal/CppBackend.h"

CppGenerator::Result CppGenerator::Generate(const NodeLowerer::Module& module,
                                            const Source& symbols,
                                            const Options& options)
{
    const auto& resolvedSymbols = module.ExpandedSource ? *module.ExpandedSource : symbols;
    FunctionLookup::CompilationScope lookupScope(resolvedSymbols);
    Backend backend(module, resolvedSymbols, options);
    Result result;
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
