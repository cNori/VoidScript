#include "Internal/CppBackend.h"

auto CppGenerator::Backend::ReplaceText(const Text& input, const Text& from, const Text& to) -> Text
{
    if (from.IsEmpty())
        return input;
    Text output;
    size_t at = 0;
    while (at < input.Length())
    {
        if (at + from.Length() <= input.Length() && input.Substring(at, from.Length()).Equals(from))
        {
            output.Append(to);
            at += from.Length();
        }
        else
        {
            output.Append(input.CStr() + at, 1);
            ++at;
        }
    }
    return output;
}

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

auto CppGenerator::Backend::GenericArray(const NodeLowerer::Data& d) const -> bool
{
    if (!Closed(d) || d.Kind != IContainer::ContainerKind::Graph || d.Declaration->LiteralArrayField.IsEmpty())
        return false;
    const auto* origin = d.Declaration->TemplateDefinition;
    if (origin->TemplateParameters.Count() != 1 || !origin->TemplateParameters[0].IsType ||
        origin->TemplateParameters[0].Type.IsArray())
        return false;
    for (const auto& field : origin->Fields)
    {
        const auto& t = static_cast<const VariableDeclaration*>(field.Get())->DeclaredType;
        if (t.Format || t.IsArray() || !t.IsBuiltin() || t.IsWildcard())
            return false;
    }
    // Body constants captured from dimensions need symbolic IR before lifting.
    for (const auto& child : origin->Declarations)
        if (const auto* node = dynamic_cast<const NodeDeclaration*>(child.Get()))
            if (node->Name.Equals(Text("Make")) && node->Pins.Count())
            {
                const auto* pin = node->GetPin(0);
                if (node->Pins.Count() != 1 || !pin->DeclaredType.IsArray())
                    return false;
                Text capture;
                for (const auto& t : Tokenizer::Tokenize(pin->DeclaredType.ArrayShape))
                    if (t.kind == Tokenizer::Token::Identifier)
                    {
                        if (!capture.IsEmpty())
                            return false;
                        capture = t.text;
                    }
                if (capture.IsEmpty())
                    return false;
                bool body = false;
                for (const auto& t : Tokenizer::Tokenize(node->Generate()))
                {
                    if (t.text.Equals(Text("{")))
                        body = true;
                    else if (body && t.kind == Tokenizer::Token::Identifier && t.text.Equals(capture))
                        return false;
                }
            }
    return true;
}

auto CppGenerator::Backend::GenericSelf(const NodeLowerer::Data& d) const -> Text
{
    Text name = TemplateBase(d);
    name.Append("<");
    name.Append(Name(d.Declaration->TemplateDefinition->TemplateParameters[0].Name));
    name.Append(">");
    return name;
}

auto CppGenerator::Backend::GenericBuffer(const NodeLowerer::Data& d) const -> Text
{
    Text name("VoidScriptRuntime::FormatArray<");
    name.Append(Name(d.Declaration->TemplateDefinition->TemplateParameters[0].Name));
    name.Append(", Count>");
    return name;
}

auto CppGenerator::Backend::LiftArrayText(const NodeLowerer::Data& d, Text text) -> Text
{
    const auto element = Type(d.Declaration->ClosedTemplate->Arguments[0].Type),
               parameter = Name(d.Declaration->TemplateDefinition->TemplateParameters[0].Name);
    text = ReplaceText(text, RecordName(d.Name), GenericSelf(d));
    Text from("sizeof(");
    from.Append(element);
    from.Append(")");
    Text to("sizeof(");
    to.Append(parameter);
    to.Append(")");
    text = ReplaceText(text, from, to);
    from = Text("alignof(");
    from.Append(element);
    from.Append(")");
    to = Text("alignof(");
    to.Append(parameter);
    to.Append(")");
    text = ReplaceText(text, from, to);
    Text prefix("vs_type_lifecycle<");
    prefix.Append(element);
    prefix.Append(">::");
    to = Text("vs_type_lifecycle<");
    to.Append(parameter);
    to.Append(">::");
    text = ReplaceText(text, prefix, to);
    text = ReplaceText(text, element, parameter);
    return text;
}

auto CppGenerator::Backend::LiftArrayMember(const NodeLowerer::Data& d, size_t index) -> Text
{
    Text member = GraphMemberBodies[index];
    const auto& f = Programs[index];
    if (GraphConstructor(f) && f.Parameters.Count())
    {
        member = ReplaceText(member, Type(f.Parameters[0].Type), GenericBuffer(d));
        member = ReplaceText(member, Text("    void Make("), Text("    template<size_t Count>\n    void Make("));
        member = ReplaceText(
            member, Text("    void __ve_Make_body("), Text("    template<size_t Count>\n    void __ve_Make_body("));
    }
    return LiftArrayText(d, member);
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
