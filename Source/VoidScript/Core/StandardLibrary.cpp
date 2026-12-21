#include "StandardLibrary.h"
#include "Graph/Containers.h"
#include "Graph/Names.h"
#include "Graph/Lookup.h"

namespace
{
    using Text = StandardLibrary::Text;
    void LockCore(const Source::Anchor& anchor)
    {
        if (!anchor)
            return;
        anchor->IsReadOnlySource = true;
        if (auto* container = dynamic_cast<IContainer*>(anchor.Get()))
        {
            for (const auto& member : container->Fields)
                LockCore(member);
            for (const auto& member : container->Declarations)
                LockCore(member);
            for (const auto& member : container->Properties)
                LockCore(member);
        }
    }
    bool SameTopName(const Source& source, const Text& name)
    {
        for (const auto& anchor : source.Anchors)
            if (const auto* c = dynamic_cast<const IContainer*>(anchor.Get()))
                if (DeclarationNames::Qualify(*c, Text()).Equals(name))
                    return true;
        return false;
    }
    bool ExplicitGlobal(const Source& source, const Text& name)
    {
        return FunctionLookup(source).Collect(name.CStr()).Count() != 0;
    }
} // namespace
Source StandardLibrary::Compose(const Source& source, const Text& librarySource, bool compilerDefaults)
{
    Source combined = source;
    if (source.HasErrors())
        return combined;
    if (librarySource.IsEmpty())
    {
        combined._hasErrors = true;
        Text message("Standard library source is empty or missing.");
        Diagnostic::Write(message);
        return combined;
    }
    Source defaults;
    defaults.Parshe(librarySource);
    // A parse error here is an implementation failure, never a partial library.
    if (defaults.HasErrors())
        return defaults;
    return Compose(source, defaults, compilerDefaults);
}
Source StandardLibrary::Compose(const Source& source, const Source& defaults, bool compilerDefaults, bool preserveDeclarations)
{
    Source combined = source;
    if (source.HasErrors())
        return combined;
    if (defaults.HasErrors())
        return defaults;
    for (const auto& resource : defaults.NativeResources)
        combined.NativeResources.Add(resource);
    for (const auto& header : defaults.CppIncludes)
        DeclarationNames::Add(combined.CppIncludes, header);
    for (const auto& anchor : defaults.Anchors)
    {
        auto* container = dynamic_cast<IContainer*>(anchor.Get());
        if (!container)
            continue;
        if (!preserveDeclarations && SameTopName(source, DeclarationNames::Qualify(*container, Text())))
        {
            // Separate native headers can extend the same API library. Preserve
            // overloads while importing repeated declarations only once.
            if (container->NativeCatalogue && container->GetKind() == IContainer::ContainerKind::Library)
                for (const auto& existing : combined.Anchors)
                    if (auto* library = dynamic_cast<LibraryDeclaration*>(existing.Get()))
                        if (library->NativeCatalogue && DeclarationNames::Qualify(*library, Text())
                                                            .Equals(DeclarationNames::Qualify(*container, Text())))
                            for (const auto& child : container->Declarations)
                            {
                                bool known = false;
                                const auto text = child->Generate();
                                for (const auto& old : library->Declarations)
                                    if (old->Generate().Equals(text))
                                        known = true;
                                if (!known)
                                {
                                    library->Declarations.Add(child);
                                    library->Members.Add(child);
                                }
                            }
            continue;
        }
        container->IsCompilerDefault = compilerDefaults;
        LockCore(anchor);
        if (!preserveDeclarations && container->Name.Equals(Text("FlowControl")))
        {
            // Clone only this tiny library before filtering default imports.
            Source flow;
            flow.Parshe(container->Generate());
            auto* library = dynamic_cast<LibraryDeclaration*>(flow.Anchors[0].Get());
            if (!library)
                continue;
            library->HasLexicalNamespace = container->HasLexicalNamespace;
            library->LexicalNamespace = container->LexicalNamespace;
            library->LexicalUsings = container->LexicalUsings;
            library->IsCompilerDefault = compilerDefaults;
            LockCore(flow.Anchors[0]);
            for (size_t n = library->Declarations.Count(); n > 0; --n)
                if (const auto* node = dynamic_cast<const NodeDeclaration*>(library->Declarations[n - 1].Get()))
                    if (ExplicitGlobal(source, node->Name))
                        library->Declarations.RemoveAt(n - 1);
            combined.Anchors.Add(flow.Anchors[0]);
        }
        else
            combined.Anchors.Add(anchor);
    }
    return combined;
}
