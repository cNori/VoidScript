#pragma once
#include "Lowering.h"
#include "VE_Reflect.h"

// Native C++ backend over the same resolved, validated module as the VM.
// Lower through NodeLowerer first; emission reads that immutable snapshot directly.
// Failure is transactional: unsupported semantics never become placeholder code.
class VOID_SCRIPT_CORE_API CppGenerator
{
    struct Backend;

public:
    using Text = AssemblyProgram::Text;
    using NativeResolver = const VE_Reflect::Function* (*)(void*, const AssemblyProgram::Callee&, Text&);
    struct Options
    {
        bool FinalCompile = false; // Ahead-of-time linked output: no JIT state, loader ABI or deferred bodies.
        bool FullyOptimize = false;
        bool BorrowedNativeState = false; // JIT function mirrors borrow VM-owned state/lifetimes.
        bool EmitCookedModule = false;    // Statically linked host registry; compatible with FinalCompile.
        bool EmitNativeModule = false;    // Versioned loadable-module ABI; suppresses OS main.
        bool OptimizeStorageAccess = true; // Reuse only proven straight-line receiver payloads; prebind JIT globals.
        bool StructureControlFlow = true; // Shared CFG proofs; conservative fallback preserves raw jumps.
        bool EmitProgramMain = true;      // Disable the OS entry wrapper when embedding an exported program.
        Text Graph;
        Text NativeLifetimePolicy, NativeLifetimeHeader; // Optional host ownership for generated native subclasses.
        VEUtils::Array<Text>
            Roots; // Full mode: explicit node names; empty uses the marked program main, or retains the library API when no program entry exists.
        NativeResolver Native = nullptr;
        void* Context = nullptr;
    };
    struct Result
    {
        bool Success = false;
        Text Source, Error;
        size_t Functions = 0, Removed = 0, StructuredBranches = 0, StructuredLoops = 0, UnstructuredFunctions = 0;
    };
    static Result Generate(const NodeLowerer::Module&, const Source&, const Options&);
};
