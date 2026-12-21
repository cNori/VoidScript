#include "Internal/CppBackend.h"

auto CppGenerator::Backend::Closed(const NodeLowerer::Data& d) const -> bool
{
    return d.Declaration && d.Declaration->ClosedTemplate && d.Declaration->TemplateDefinition;
}

auto CppGenerator::Backend::TemplateBase(const NodeLowerer::Data& d) const -> Text
{
    return Closed(d) ? Name(d.Declaration->ClosedTemplate->Name) : Name(d.Name);
}

auto CppGenerator::Backend::RecordName(const Text& name) -> Text
{
    const auto* d = Container(name);
    if (!d || !Closed(*d))
        return Name(name);
    const bool previous = NamingTypes;
    NamingTypes = true;
    Text result = TemplateBase(*d);
    result.Append("<");
    for (size_t n = 0; n < d->Declaration->ClosedTemplate->Arguments.Count(); ++n)
    {
        if (n)
            result.Append(", ");
        const auto& a = d->Declaration->ClosedTemplate->Arguments[n];
        if (a.IsType && !a.Type.IsArray() && Resolve(a.Type).IsWildcard())
        {
            NeedsWildcard = true;
            result.Append("Wildcard");
        }
        else
            result.Append(a.IsType ? Type(a.Type) : a.Value);
    }
    result.Append(">");
    NamingTypes = previous;
    return result;
}

auto CppGenerator::Backend::TemplateHeader(const NodeLowerer::Data& d, bool defaults) -> Text
{
    Text result("template<");
    const auto* origin = d.Declaration->TemplateDefinition;
    for (size_t n = 0; n < origin->TemplateParameters.Count(); ++n)
    {
        if (n)
            result.Append(", ");
        const auto& p = origin->TemplateParameters[n];
        result.Append(p.IsType ? Text("typename") : Type(p.Type));
        result.Append(" ");
        result.Append(Name(p.Name));
        bool trailing = defaults && p.IsType && p.Type.IsWildcard();
        for (size_t j = n + 1; j < origin->TemplateParameters.Count(); ++j)
            if (!origin->TemplateParameters[j].IsType || !origin->TemplateParameters[j].Type.IsWildcard())
                trailing = false;
        if (trailing)
        {
            NeedsWildcard = true;
            result.Append(" = Wildcard");
        }
    }
    result.Append(">\n");
    return result;
}

auto CppGenerator::Backend::ValueName(const AssemblyProgram& f) -> Text
{
    if (f.CompilerValueOperation == unsigned(IContainer::ValueOperation::Reflection))
    {
        Text name("vs_reflection_view_");
        name.Append(Name(f.Owner));
        return name;
    }
    const char* names[] = {"", "Copy", "Destroy", "SizeOf", "Equles", "Make"};
    NeedsValueTemplates = true;
    NeedsMemory = true;
    NeedsGraphReferences = true;
    const bool previous = NamingTypes;
    NamingTypes = true;
    Text result("vs_type_lifecycle<");
    result.Append(Type(f.CompilerValueType));
    NamingTypes = previous;
    result.Append(">::");
    result.Append(f.Name.Equals(Text("Equles")) ? "Equles" : names[f.CompilerValueOperation]);
    return result;
}
