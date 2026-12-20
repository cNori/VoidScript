#pragma once
#include "Containers.h"

// Logical source names are independent of native C++ names and saved spelling.
// Namespace/using directives are lexical; attributes remain host metadata.
class DeclarationNames
{
public:
    using Text = VEUtils::String;
    using Strings = VEUtils::Array<Text>;
    using Chain = VEUtils::Array<const IContainer*>;
    static bool Read(const Source::Attribute& attribute, Text& value)
    {
        bool found = false;
        for (const auto& token : attribute.Arguments)
            if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
            {
                if (found || token.text.Length() < 2 || token.text[0] != '"' ||
                    token.text[token.text.Length() - 1] != '"')
                    return false;
                value = token.text.Substring(1, token.text.Length() - 2);
                found = true;
            }
        return found;
    }
    static bool Valid(const Text& value)
    {
        bool first = true;
        for (size_t i = 0; i < value.Length(); ++i)
        {
            const char ch = value[i];
            if (ch == '.')
            {
                if (first)
                    return false;
                first = true;
                continue;
            }
            if (!(VEUtils::IsLetter(ch) || ch == '_' || (!first && VEUtils::IsDigit(ch))))
                return false;
            first = false;
        }
        return value.IsEmpty() || !first;
    }
    static bool Namespace(const IContainer& container, Text& value)
    {
        if (container.HasLexicalNamespace)
        {
            value = container.LexicalNamespace;
            return true;
        }
        // Transitional reader for existing source; new generators emit directives.
        for (const auto& section : container.Attributes)
            for (const auto& attribute : section.Attributes)
                if (attribute.Name.Equals(Text("Namespace")))
                    return Read(attribute, value);
        return false;
    }
    static void Add(Strings& values, const Text& value)
    {
        for (const auto& existing : values)
            if (existing.Equals(value))
                return;
        values.Add(value);
    }
    static Text Join(const Text& scope, const Text& name)
    {
        Text value = scope;
        if (value.Length() && name.Length())
            value.Append(".");
        value.Append(name.CStr());
        return value;
    }
    static Text Qualify(const IContainer& container, const Text& enclosing)
    {
        Text prefix = enclosing;
        Namespace(container, prefix);
        return Join(prefix, container.Name);
    }
    static bool Find(const Source& source, const IContainer* target, Chain& result)
    {
        const auto visit = [&](auto&& self, const Source::Anchor& anchor) -> bool
        {
            const auto* container = dynamic_cast<const IContainer*>(anchor.Get());
            if (!container)
                return false;
            result.Add(container);
            if (container == target)
                return true;
            for (const auto& child : container->Declarations)
                if (self(self, child))
                    return true;
            for (const auto& child : container->Properties)
            {
                const auto* property = static_cast<const PropertyDeclaration*>(child.Get());
                if (!property)
                    continue;
                if (property->Getter && self(self, property->Getter))
                    return true;
                if (property->Setter && self(self, property->Setter))
                    return true;
            }
            result.RemoveAt(result.Count() - 1);
            return false;
        };
        for (const auto& anchor : source.Anchors)
            if (visit(visit, anchor))
                return true;
        result.Clear();
        return false;
    }
    // Nominal base names only; concrete template arguments remain in the source header.
    static Strings BaseNames(const IContainer& owner)
    {
        Strings result;
        Text name;
        bool bases = false;
        size_t square = 0, angle = 0;
        for (const auto& token : Tokenizer::Tokenize(owner.Generate()))
        {
            if (token.IsTrivia() || token.kind == Tokenizer::Token::EndOfFile)
                continue;
            if (token.text.Equals(Text("[")))
            {
                ++square;
                continue;
            }
            if (token.text.Equals(Text("]")))
            {
                if (square)
                    --square;
                continue;
            }
            if (square)
                continue;
            if (token.text.Equals(Text("<")))
            {
                ++angle;
                continue;
            }
            if (token.text.Equals(Text(">")))
            {
                if (angle)
                    --angle;
                continue;
            }
            if (angle)
                continue;
            if (token.text.Equals(Text("{")))
                break;
            if (token.text.Equals(Text(":")))
            {
                bases = true;
                continue;
            }
            if (!bases)
                continue;
            if (token.text.Equals(Text(",")))
            {
                if (name.Length())
                    result.Add(name);
                name.Clear();
                continue;
            }
            name.Append(token.text);
        }
        if (name.Length())
            result.Add(name);
        return result;
    }
    static Text Qualified(const Source* source, const IContainer& target)
    {
        if (!source)
            return Qualify(target, Text());
        Text result;
        const auto visit = [&](auto&& self, const Source::Anchor& anchor, const Text& prefix) -> bool
        {
            const auto* container = dynamic_cast<const IContainer*>(anchor.Get());
            if (!container)
                return false;
            const auto name = Qualify(*container, prefix);
            if (container == &target)
            {
                result = name;
                return true;
            }
            for (const auto& child : container->Declarations)
                if (self(self, child, name))
                    return true;
            for (const auto& child : container->Properties)
            {
                const auto* p = static_cast<const PropertyDeclaration*>(child.Get());
                if (!p)
                    continue;
                const auto scope = Join(name, p->Name);
                if (p->Getter && self(self, p->Getter, scope))
                    return true;
                if (p->Setter && self(self, p->Setter, scope))
                    return true;
            }
            return false;
        };
        for (const auto& anchor : source->Anchors)
            if (visit(visit, anchor, Text()))
                return result;
        return Qualify(target, Text());
    }
    static Strings Scopes(const Source& source, const IContainer* context)
    {
        Chain chain;
        Strings result;
        if (!context || !Find(source, context, chain))
            return result;
        Text name = Qualified(&source, *context);
        while (name.Length())
        {
            Add(result, name);
            size_t dot = name.Length();
            while (dot && name[dot - 1] != '.')
                --dot;
            if (!dot)
                break;
            name = name.Substring(0, dot - 1);
        }
        return result;
    }
    static Strings Imports(const Source& source, const IContainer* context)
    {
        Chain chain;
        Strings result;
        if (!context || !Find(source, context, chain))
            return result;
        for (const auto* item : chain)
        {
            for (const auto& value : item->LexicalUsings)
                Add(result, value);
            for (const auto& section : item->Attributes)
                for (const auto& attribute : section.Attributes)
                    if (attribute.Name.Equals(Text("Using")))
                    {
                        Text value;
                        if (Read(attribute, value))
                            Add(result, value);
                    }
        }
        return result;
    }
    static bool Validate(const IContainer& container, Text& error)
    {
        bool hasNamespace = false;
        for (const auto& section : container.Attributes)
            for (const auto& attribute : section.Attributes)
            {
                const bool ns = attribute.Name.Equals(Text("Namespace")), use = attribute.Name.Equals(Text("Using"));
                if (!ns && !use)
                    continue;
                Text value;
                if ((ns && hasNamespace) || !Read(attribute, value) || !Valid(value))
                {
                    error = Text(
                        "error VS0310: Namespace/Using requires one valid dotted-name string; Namespace may occur only once.");
                    return false;
                }
                if (ns)
                    hasNamespace = true;
            }
        for (const auto& child : container.Declarations)
            if (const auto* c = dynamic_cast<const IContainer*>(child.Get()))
                if (!Validate(*c, error))
                    return false;
        return true;
    }
};
