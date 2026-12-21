#pragma once
#include "Program.h"
#include "Validator.h"
class VOID_SCRIPT_CORE_API AssemblyOptimizer
{
public:
    struct Accessor
    {
        AssemblyProgram::Text Symbol, Receiver, Storage;
        AssemblyProgram Body;
        bool Getter = true;
        bool Writable = false; // Required proof for a setter's bound storage.
    };
    using Accessors = VEUtils::Array<Accessor>;
    struct Stats
    {
        size_t Before = 0, After = 0, Threaded = 0, RedundantJumps = 0;
        size_t Unreachable = 0, UnusedLabels = 0, Passes = 0, BlocksInlined = 0;
        size_t MovesRemoved = 0, ConstantsPropagated = 0;
    };
    // Expand local link bodies with private labels and return continuations.
    // Registers remain shared with the parent; recursive links are rejected.
    static bool ExpandLinks(AssemblyProgram&, AssemblyProgram::Text& error);
    // Transactional: malformed labels/metadata leave the input unchanged.
    static bool Optimize(AssemblyProgram& program,
                         Stats& stats,
                         AssemblyProgram::Text& error,
                         const AssemblyValidator::Context* context = nullptr);
    // Linear basic-block value tracking. Calls, control flow and memory writes
    // invalidate facts; register state at function exit remains observable.
    static bool OptimizeMoves(AssemblyProgram&,
                              size_t& removed,
                              size_t& propagated,
                              AssemblyProgram::Text& error,
                              const AssemblyValidator::Context* context = nullptr);
    // Forward register aliases, then discard unused copies. Raw ASM keeps its
    // final register bank observable; high-level nodes expose only their pins.
    // Block boundaries and escaping call arguments remain conservative.
    static bool OptimizeRegisterCopies(AssemblyProgram&, bool privateBank,
                                      size_t& removed, size_t& propagated,
                                      AssemblyProgram::Text& error);
    // Operates on bound bodies, not names guessed from source spelling. Only
    // scalar load/store/ret accessors with the same receiver are eligible.
    static bool InlineAccessors(AssemblyProgram& program,
                                const Accessors& accessors,
                                size_t& inlined,
                                AssemblyProgram::Text& error);
};
