#pragma once
#include "Text/Source.h"
#include "Export.h"

// Host-independent defaults. Definitions use the existing ISA, not special
// compiler branches for standard node names. Editable source stays untouched.
class StandardLibrary
{
public:
    using Text = decltype(Source().Generate());
    // Shares immutable standard declarations into a compilation view. Explicit
    // top-level names override defaults; user global functions override matching
    // default global function names. The original source is never modified.
    // compilerDefaults=false retains companion application bodies and exports.
    static VOID_SCRIPT_CORE_API Source Compose(const Source& source,
                                               const Text& librarySource,
                                               bool compilerDefaults = true);
    // Reuse already parsed file declarations without flattening their source anchors.
    static VOID_SCRIPT_CORE_API Source Compose(const Source& source,
                                               const Source& librarySource,
                                               bool compilerDefaults = true,
                                               bool preserveDeclarations = false);
};
