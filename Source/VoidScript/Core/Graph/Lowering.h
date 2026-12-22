#pragma once
#include "Containers.h"
#include "../ASM/Optimizer.h"
#include "../ASM/Preprocessor.h"
#include "../ASM/Validator.h"

class VOID_SCRIPT_CORE_API NodeLowerer
{
public:
    struct ArrayCount
    {
        AssemblyProgram::Text Pin;
        size_t Count = 0;
    };
    struct Specialization
    {
        VEUtils::Array<ArrayCount> ArrayCounts;
    };
    // Compiler provenance only; frontends render this as a conventional file(line,column) diagnostic.
    struct RelatedPosition
    {
        const IContainer* Declaration = nullptr;
        size_t Line = 0, Column = 0;
        AssemblyProgram::Text Message;
        const IContainer* SourceDeclaration = nullptr;
    };
    struct ErrorPosition
    {
        const IContainer* Declaration = nullptr;
        size_t Line = 0, Column = 0; // One-based positions in Declaration.Generate().
        // Expanded macro/array declarations must outlive the builder on failure.
        VEUtils::Array<Source::Anchor> GeneratedOwners;
        const IContainer* SourceDeclaration = nullptr;
        VEUtils::Array<RelatedPosition> Related;
    };
    struct Result
    {
        bool Success = false;
        AssemblyProgram Raw, Optimized;
        AssemblyOptimizer::Stats Optimization;
        AssemblyProgram::Text Error;
        ErrorPosition Position;
    };
    // Lower bound instances or source-backed calls, including typed pure expressions.
    // Source overloads provide the declaration context for expansion and flow binding.
    // Missing bindings are reported as errors rather than discarded.
    static Result Lower(const NodeDeclaration& declaration, bool optimize = true);
    static Result Lower(const NodeDeclaration& declaration, const IContainer& owner, bool optimize = true);
    static Result Lower(const NodeDeclaration&, const Specialization&, bool optimize = true);
    static Result Lower(const NodeDeclaration&, const IContainer&, const Specialization&, bool optimize = true);
    static Result Lower(const Source&, const NodeDeclaration&, bool optimize = true);
    static Result Lower(const Source&, const NodeDeclaration&, const Specialization&, bool optimize = true);
    static Result LowerInstance(const NodeInstance&, bool optimize = true);
    // Find the actual declaring container, including property accessors. Does
    // not infer ownership by splitting names or by guessing field spelling.
    static const IContainer* FindOwner(const Source&, const NodeDeclaration&);
    struct Data
    {
        const IContainer* Declaration = nullptr;
        AssemblyProgram::Text Name, Header;
        IContainer::ContainerKind Kind = IContainer::ContainerKind::Struct;
        bool IsExported = false;
        VEUtils::Array<AssemblyProgram::Field> Fields;
        VEUtils::Array<TypeInfo> Bases; // Retained type references; no guessed byte offsets.
    };
    struct CompilationIssue
    {
        AssemblyProgram::Text Message;
        ErrorPosition Position;
    };
    struct Module
    {
        bool Success = false;
        bool HasDeferredBodies = false, IsOptimized = false;
        VEUtils::Array<CompilationIssue> Issues; // Independent semantic/function failures, in source order.
        AssemblyProgram::Text Error;
        ErrorPosition Position;
        VEUtils::SharedObject<Source> ExpandedSource;
        const Source& Symbols(const Source& original) const
        {
            return ExpandedSource ? *ExpandedSource : original;
        }
        AssemblyProgram::Text ProgramEntryOwner; // [ProgramEnttry] global library, if supplied.
        VEUtils::Array<Source::Anchor> SourceOwners;
        VEUtils::Array<Data> Containers;
        struct Event
        {
            Source::Anchor Declaration;
            AssemblyProgram::Text Owner, Name;
        };
        VEUtils::Array<Event> Events; // Function-pointer declarations only, never executable bodies.
        VEUtils::Array<AssemblyProgram> Functions;
        VEUtils::Array<Source::Anchor> Templates; // Uninstantiated compile-time array-count definitions.
        VOID_SCRIPT_CORE_API AssemblyProgram::Text Generate() const;
    };
    // Bound node bodies become typed ASM functions. Unbound/macro bodies fail
    // explicitly; containers, fields and signatures are never silently dropped.
    struct CompilationScheduler
    {
        using Job = void (*)(void*, size_t);
        void* Context = nullptr;
        // One independent function pipeline per job: node expansion, type
        // resolution, optimization and final typed validation. Source is immutable.
        // Must join all jobs before returning; the caller owns source publication.
        void (*Run)(void*, size_t, Job, void*) = nullptr;
    };
    using ValidationScheduler = CompilationScheduler; // Existing host adapters remain source-compatible.
    static Module LowerModule(const Source&,
                              bool optimize = true,
                              const CompilationScheduler* scheduler = nullptr,
                              bool executable = true,
                              bool deferBodies = false);
    static Module LowerModule(const Source&, bool optimize, const CompilationScheduler*, bool executable,
                              bool deferBodies, AssemblyValidator::Storage storage);
    // Preparation parses/resolves module structure; bodies compile independently.
    static Result PrepareFunction(const Source&, const NodeDeclaration&, const NodeDeclaration* original = nullptr);
    static Result CompileFunction(const Source&, const AssemblyProgram& signature, bool optimize);
    static Module CompileReachable(const Module&, const Source&, const AssemblyProgram& root);
    struct FunctionVersion
    {
        struct Dependency { AssemblyProgram::Text Name, Tokens; };
        AssemblyProgram::Text Schema;
        VEUtils::Array<Dependency> Dependencies;
        static AssemblyProgram::Text CallableKey(const AssemblyProgram&);
        static FunctionVersion Capture(const Module&, const Source&);
        static FunctionVersion Describe(const Module&, const Source&);
        bool Matches(const FunctionVersion& source) const;
        bool Matches(const Module&, const Source&) const;
    };
    // Rebuild instruction-to-declaration indices after editing/optimizing Code.
    static void BindOperands(AssemblyProgram&);
    // Scalar temporaries become registers. Compiler-projected native records
    // retain aligned memory slots. Other aggregates/pressure need explicit memory
    // lowering; no invented ISA instructions or registers beyond r99.
    static bool AssignRegisters(AssemblyProgram&, AssemblyProgram::Text& error, bool eliminateDeadStores = false);

private:
    class Builder;
    static Result LowerOwned(const NodeDeclaration&,
                             const IContainer*,
                             bool,
                             const Specialization* = nullptr,
                             const Source* = nullptr,
                             bool retainRaw = true,
                             bool deferValidation = false,
                             const NodeDeclaration* sourceRoot = nullptr,
                             AssemblyValidator::Storage storage = AssemblyValidator::Storage::Vasm);
};
