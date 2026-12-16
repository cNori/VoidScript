#pragma once

// Standalone builds need no host headers. Flax supplies its module visibility
// definition to the core and its consumers through the module dependency.
#ifndef VOID_SCRIPT_CORE_API
#ifdef VOIDSCRIPT_API
#define VOID_SCRIPT_CORE_API VOIDSCRIPT_API
#else
#define VOID_SCRIPT_CORE_API
#endif
#endif
