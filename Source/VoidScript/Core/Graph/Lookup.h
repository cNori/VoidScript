#pragma once
#include "Containers.h"
#include "Names.h"

// Name/typed-overload lookup over parsed declarations. This does not infer an
// expression's type or bind a high-level body; callers supply resolved arguments.
class FunctionLookup
{
public:
    struct Argument
    {
        TypeInfo Type;
        bool IsLValue = false;
        bool IsReadOnly = false;
    };
    struct Candidate
    {
        Source::Anchor Declaration;
        VEUtils::String QualifiedName;
        NodeDeclaration* GetNode() const noexcept { return static_cast<NodeDeclaration*>(Declaration.Get()); }
    };
    using Text=decltype(TypeInfo().Name);
    struct ArrayBinding { Text Name; size_t Count=0; };
    using ArrayBindings=VEUtils::Array<ArrayBinding>;
    using Arguments = VEUtils::Array<Argument>;
    using Candidates = VEUtils::Array<Candidate>;
    enum class Status { Found, NotFound, NoMatchingOverload, Ambiguous };
    struct Result
    {
        Status State = Status::NotFound;
        Candidate Match;
        Candidates Named;
        Candidates Viable;
        ArrayBindings Arrays; // Shared compile-time extents captured from concrete input arrays.
        VEUtils::Array<WildcardBinding> Wildcards; // Per-input type resolution for this call.
    };

    // One immutable compilation snapshot. Caches are thread-local to this scope
    // and discarded before either editor can mutate/reparse the source.
    class CompilationScope
    {
        struct Index;
        Index* _owned=nullptr;
        Index* _previous=nullptr;
        static thread_local Index* Current;
        friend class FunctionLookup;
    public:
        VOID_SCRIPT_CORE_API explicit CompilationScope(const Source&);
        VOID_SCRIPT_CORE_API ~CompilationScope();
        CompilationScope(const CompilationScope&)=delete;
        CompilationScope& operator=(const CompilationScope&)=delete;
    };

    static bool CachedOwner(const Source&,const NodeDeclaration&,const IContainer*&);
    static bool CachedQualified(const Source&,const IContainer&,Text&);

    FunctionLookup() = default;
    explicit FunctionLookup(const Source& source,const IContainer* context=nullptr) : _context(context) { AddSource(source); }
    // Sources are borrowed and must outlive the lookup. Register the parsed
    // compilation files here; no filesystem scanning or source ownership.
    void AddSource(const Source& source)
    {
        for (const auto* existing : _sources) if (existing == &source) return;
        _sources.Add(&source);
    }
    // Qualified names stay qualified. Bare names collect root functions and
    // direct functions from every :global library, including nested libraries.
    VOID_SCRIPT_CORE_API Candidates Collect(const char* name) const;
    VOID_SCRIPT_CORE_API Result Resolve(const char* name, const Arguments& arguments) const;

    static VOID_SCRIPT_CORE_API Text ApplyArrayBindings(const Text&,const ArrayBindings&);
    static VOID_SCRIPT_CORE_API Source::Anchor SpecializeArrays(const NodeDeclaration&,const ArrayBindings&,Text& error);

    // Resolve a concrete declaration without erasing category or source identity.
    VOID_SCRIPT_CORE_API TypeInfo ResolveType(const TypeInfo&,const IContainer* context=nullptr) const;

    VOID_SCRIPT_CORE_API bool TryResolveType(const TypeInfo&,TypeInfo& output,Text& error,const IContainer* context=nullptr) const;

private:
    TypeInfo ResolveNamedType(const TypeInfo&,const IContainer*) const;
    VEUtils::Array<const Source*> _sources;
    const IContainer* _context=nullptr;
    Candidates Exact(const VEUtils::String&) const;
    void Visit(const Source::Anchor& anchor, const VEUtils::String& prefix,
        const VEUtils::String& target, const VEUtils::String& nameSpace, bool imported, const VEUtils::String& aliasPrefix, Candidates& output) const;
    bool Match(const NodeDeclaration& node, const Arguments& arguments, size_t& wildcardCount,ArrayBindings* captured=nullptr) const;

};
