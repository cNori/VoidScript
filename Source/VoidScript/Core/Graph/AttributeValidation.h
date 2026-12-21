#pragma once
#include "Lookup.h"
#include "../ASM/Validator.h"
#include "../Text/SourceModel.h"
#include "../Text/TypeFormatParser.h"
#include "../Runtime/CompositeInitializer.h"

// One semantic check for all backends. Attribute spelling/arguments are still
// parsed by Source; matching uses the same parameter rules as ordinary nodes.
class AttributeValidation
{
    using Text = FunctionLookup::Text;
    using Token = Tokenizer::Token;
    using Tokens = VEUtils::Array<Token>;
    using Strings = DeclarationNames::Strings;
    template <class T> using Array = VEUtils::Array<T>;
    struct Definition
    {
        const TagDeclaration* Tag = nullptr;
        Text Name;
    };
    struct Seen
    {
        const IContainer* Owner = nullptr;
        size_t Line = 0, Column = 0;
    };
    const Source& _source;
    Array<Definition> _definitions;
    Array<Seen> _seen;
    Array<Seen> _typeBrackets;

public:
    struct Issue
    {
        Text Message;
        const IContainer* Declaration = nullptr;
        size_t Line = 0, Column = 0;
    };

private:
    Issue& _issue;
    Array<Issue>* _issues = nullptr;
    bool Recover()
    {
        if (!_issues)
            return false;
        _issues->Add(_issue);
        return true;
    }
    AttributeValidation(const Source& source, Issue& issue) : _source(source), _issue(issue) {}
    static bool Is(const Token& token, const char* text)
    {
        return token.text.Equals(Text(text));
    }
    static Tokens Significant(const Tokens& input)
    {
        Tokens result;
        for (const auto& token : input)
            if (!token.IsTrivia() && token.kind != Token::EndOfFile)
                result.Add(token);
        return result;
    }
    static Text Join(const Tokens& tokens, size_t first = 0, size_t end = SIZE_MAX)
    {
        Text result;
        for (size_t n = first; n < tokens.Count() && n < end; ++n)
        {
            result.Append(tokens[n].text);
            result.Append(" ");
        }
        return result;
    }
    static Text Compact(const Tokens& tokens, size_t first = 0, size_t end = SIZE_MAX)
    {
        Text result;
        for (size_t n = first; n < tokens.Count() && n < end; ++n)
            result.Append(tokens[n].text);
        return result;
    }
    static size_t Close(const Tokens& tokens, size_t first)
    {
        if (first >= tokens.Count())
            return SIZE_MAX;
        const char* end = Is(tokens[first], "(")   ? ")"
                          : Is(tokens[first], "[") ? "]"
                          : Is(tokens[first], "{") ? "}"
                                                   : nullptr;
        if (!end)
            return SIZE_MAX;
        size_t depth = 0;
        for (size_t n = first; n < tokens.Count(); ++n)
        {
            if (tokens[n].text.Equals(tokens[first].text))
                ++depth;
            else if (Is(tokens[n], end) && !--depth)
                return n;
        }
        return SIZE_MAX;
    }
    static bool Split(const Tokens& input, Array<Tokens>& parts)
    {
        if (!input.Count())
            return true;
        Tokens current;
        size_t round = 0, square = 0, brace = 0, angle = 0;
        for (const auto& token : input)
        {
            if (Is(token, ",") && !round && !square && !brace && !angle)
            {
                if (!current.Count())
                    return false;
                parts.Add(current);
                current.Clear();
                continue;
            }
            if (Is(token, "("))
                ++round;
            else if (Is(token, ")"))
            {
                if (!round)
                    return false;
                --round;
            }
            else if (Is(token, "["))
                ++square;
            else if (Is(token, "]"))
            {
                if (!square)
                    return false;
                --square;
            }
            else if (Is(token, "{"))
                ++brace;
            else if (Is(token, "}"))
            {
                if (!brace)
                    return false;
                --brace;
            }
            else if (Is(token, "<"))
                ++angle;
            else if (Is(token, ">") && angle)
                --angle;
            current.Add(token);
        }
        if (!current.Count() || round || square || brace || angle)
            return false;
        parts.Add(current);
        return true;
    }
    bool Fail(const IContainer* owner,
              const Source::AttributeSection& section,
              const Text& message,
              size_t line = 0,
              size_t column = 0)
    {
        _issue.Message = message;
        _issue.Declaration = owner;
        if (line)
        {
            _issue.Line = line;
            _issue.Column = column;
        }
        else if (section.Tokens.Count())
        {
            _issue.Line = size_t(section.Tokens[0].line) + 1;
            _issue.Column = size_t(section.Tokens[0].col) + 1;
        }
        return false;
    }
    const IContainer* Container(const Text& name) const
    {
        const IContainer* found = nullptr;
        const auto visit = [&](auto&& self, const Source::Anchor& anchor, const Text& prefix) -> void
        {
            const auto* c = dynamic_cast<const IContainer*>(anchor.Get());
            if (!c)
                return;
            const auto qualified = DeclarationNames::Qualify(*c, prefix);
            if (qualified.Equals(name))
                found = c;
            for (const auto& child : c->Declarations)
                self(self, child, qualified);
        };
        for (const auto& anchor : _source.Anchors)
            visit(visit, anchor, Text());
        return found;
    }
    const TagDeclaration* Exact(const Text& name, size_t& count) const
    {
        const TagDeclaration* result = nullptr;
        count = 0;
        for (const auto& definition : _definitions)
            if (definition.Name.Equals(name))
            {
                ++count;
                result = definition.Tag;
            }
        return result;
    }
    const TagDeclaration* Resolve(const Text& name, const IContainer* context, size_t& count) const
    {
        size_t directCount = 0;
        const auto* direct = Exact(name, directCount);
        if (strchr(name.CStr(), '.') && directCount)
        {
            count = directCount;
            return direct;
        }
        if (context)
            for (const auto& scope : DeclarationNames::Scopes(_source, context))
            {
                const auto* tag = Exact(DeclarationNames::Join(scope, name), count);
                if (count)
                    return tag;
            }
        if (directCount)
        {
            count = directCount;
            return direct;
        }
        const TagDeclaration* result = nullptr;
        count = 0;
        if (context)
            for (const auto& scope : DeclarationNames::Imports(_source, context))
            {
                size_t n = 0;
                const auto* tag = Exact(DeclarationNames::Join(scope, name), n);
                if (n && tag != result)
                {
                    count += n;
                    result = tag;
                }
            }
        return result;
    }
    bool Index(const Source::Anchor& anchor, const Text& prefix)
    {
        const auto* c = dynamic_cast<const IContainer*>(anchor.Get());
        if (!c)
            return true;
        const auto name = DeclarationNames::Qualify(*c, prefix);
        if (const auto* tag = dynamic_cast<const TagDeclaration*>(c))
        {
            for (const auto& old : _definitions)
                if (old.Name.Equals(name) && old.Tag->Fields.Count() == tag->Fields.Count())
                {
                    Source::AttributeSection empty;
                    Text message("Duplicate #tag declaration: ");
                    message.Append(name);
                    return Fail(c, empty, message);
                }
            _definitions.Add({tag, name});
        }
        for (const auto& child : c->Declarations)
            if (!Index(child, name))
                return false;
        return true;
    }
    static Strings Targets(const char* names)
    {
        Strings result;
        Text name;
        for (const char* p = names;; ++p)
        {
            if (!*p || *p == ',')
            {
                if (!name.IsEmpty())
                    result.Add(name);
                name.Clear();
                if (!*p)
                    break;
            }
            else
                name.Append(p, 1);
        }
        return result;
    }
    static bool Contains(const Strings& names, const Text& name)
    {
        for (const auto& item : names)
            if (item.Equals(name))
                return true;
        return false;
    }
    static Text Spelling(const TypeInfo& type)
    {
        if (type.Format)
            return type.Format->Spelling(type.Format->Root);
        Text result = type.Name;
        result.Append(type.ArrayShape);
        return result;
    }
    bool Dependent(const TypeInfo& type, const IContainer* context) const
    {
        if (type.Type != TypeInfo::Kind::Unresolved)
            return false;
        DeclarationNames::Chain chain;
        if (context)
            DeclarationNames::Find(_source, context, chain);
        for (const auto* c : chain)
            for (const auto& parameter : c->TemplateParameters)
                if (parameter.Name.Equals(type.Name) || parameter.Type.Name.Equals(type.Name))
                    return true;
        return false;
    }
    TypeInfo FieldType(const IContainer* owner, const VariableDeclaration& field) const
    {
        // Enum members have the enum's identity; their storage declaration uses
        // the underlying scalar only to define bits/layout.
        if (field.Type == VariableDeclaration::Kind::EnumValue && owner &&
            owner->GetKind() == IContainer::ContainerKind::Enum)
            return FunctionLookup(_source, owner).ResolveType(
                TypeInfo::FromName(DeclarationNames::Qualified(&_source, *owner).CStr()));
        return FunctionLookup(_source, owner).ResolveType(field.DeclaredType);
    }
    bool DataPath(const Tokens& tokens, const IContainer* context, TypeInfo& result) const
    {
        if (!tokens.Count() || tokens[0].kind != Token::Identifier)
            return false;
        size_t at = 1;
        bool found = false;
        DeclarationNames::Chain chain;
        if (context)
            DeclarationNames::Find(_source, context, chain);
        if (Is(tokens[0], "this"))
        {
            for (size_t n = chain.Count(); n > 0; --n)
                if (chain[n - 1]->GetKind() == IContainer::ContainerKind::Graph)
                {
                    result =
                        FunctionLookup(_source, chain[n - 1])
                            .ResolveType(TypeInfo::FromName(DeclarationNames::Qualify(*chain[n - 1], Text()).CStr()));
                    found = true;
                    break;
                }
        }
        for (size_t n = chain.Count(); !found && n > 0; --n)
            for (const auto& anchor : chain[n - 1]->Fields)
            {
                const auto* field = static_cast<const VariableDeclaration*>(anchor.Get());
                if (field->Name.Equals(tokens[0].text))
                {
                    result = FieldType(chain[n - 1], *field);
                    if (result.Type == TypeInfo::Kind::Unresolved)
                        result = field->DeclaredType;
                    found = true;
                    break;
                }
            }
        if (!found)
        {
            Text full = tokens[0].text;
            for (size_t n = 1; n + 1 < tokens.Count() && Is(tokens[n], ".") && tokens[n + 1].kind == Token::Identifier;
                 n += 2)
            {
                const IContainer* c = Container(full);
                if (!c && context)
                    for (const auto& scope : DeclarationNames::Scopes(_source, context))
                    {
                        c = Container(DeclarationNames::Join(scope, full));
                        if (c)
                            break;
                    }
                if (!c && context)
                    for (const auto& scope : DeclarationNames::Imports(_source, context))
                    {
                        c = Container(DeclarationNames::Join(scope, full));
                        if (c)
                            break;
                    }
                if (c)
                    for (const auto& anchor : c->Fields)
                    {
                        const auto* field = static_cast<const VariableDeclaration*>(anchor.Get());
                        if (field->Name.Equals(tokens[n + 1].text))
                        {
                            result = FieldType(c, *field);
                            at = n + 2;
                            found = true;
                            break;
                        }
                    }
                if (found)
                    break;
                full.Append(".");
                full.Append(tokens[n + 1].text);
            }
        }
        while (found && at < tokens.Count())
        {
            if (Is(tokens[at], "["))
            {
                const size_t end = Close(tokens, at);
                if (end == SIZE_MAX)
                    return false;
                if (result.Format && result.Format->Nodes[result.Format->Root].Form == TypeFormat::Kind::Array)
                    result = result.Format->SubType(result.Format->Nodes[result.Format->Root].Element);
                else if (result.IsArray())
                    result.ArrayShape.Clear();
                else
                    return false;
                at = end + 1;
                continue;
            }
            if (!Is(tokens[at], ".") || at + 1 >= tokens.Count())
                return false;
            const auto* c = Container(result.Name);
            if (!c)
                return false;
            found = false;
            for (const auto& anchor : c->Fields)
            {
                const auto* field = static_cast<const VariableDeclaration*>(anchor.Get());
                if (field->Name.Equals(tokens[at + 1].text))
                {
                    result = FieldType(c, *field);
                    found = true;
                    break;
                }
            }
            at += 2;
        }
        return found;
    }
    bool Same(const TypeInfo& expected,
              const TypeInfo& actual,
              const IContainer* definition,
              const IContainer* context) const
    {
        if (Dependent(actual, context))
            return true;
        NodeDeclaration signature;
        signature.HasLexicalNamespace = definition && definition->HasLexicalNamespace;
        if (definition)
        {
            signature.LexicalNamespace = definition->LexicalNamespace;
            signature.LexicalUsings = definition->LexicalUsings;
        }
        auto pin = Source::MakeAnchor<VariableDeclaration>();
        auto* field = static_cast<VariableDeclaration*>(pin.Get());
        field->Type = VariableDeclaration::Kind::Parameter;
        field->Flow = VariableDeclaration::Direction::In;
        field->IsConst = true;
        field->DeclaredType = expected;
        signature.Fields.Add(pin);
        signature.RefreshPins();
        FunctionLookup::Arguments args;
        auto metadata = actual;
        // Metadata arrays are values: an unsized tag parameter accepts a literal
        // of any extent without changing executable-node storage/ABI rules.
        if (expected.ArrayShape.Equals(Text("[]")) && actual.IsArray())
        {
            metadata.ArrayShape = Text("[]");
            if (metadata.Format && metadata.Format->Nodes[metadata.Format->Root].Form == TypeFormat::Kind::Array)
            {
                metadata.Format = decltype(metadata.Format)(new TypeFormat(*metadata.Format));
                metadata.Format->Nodes[metadata.Format->Root].Dimensions.Clear();
                metadata.Format->Rebuild();
            }
        }
        args.Add({metadata, false, true});
        return FunctionLookup(_source, context).MatchesParameters(signature, args);
    }
    bool Infer(const Tokens& tokens,
               const IContainer* context,
               const TypeInfo* expected,
               TypeInfo& result,
               Text& error,
               size_t depth = 0)
    {
        if (depth > 64)
        {
            error = Text("Attribute expression nesting exceeds 64 levels.");
            return false;
        }
        if (!tokens.Count())
        {
            error = Text("Missing attribute argument.");
            return false;
        }
        if (Is(tokens[0], "(") && Close(tokens, 0) == tokens.Count() - 1)
        {
            Tokens inner;
            for (size_t n = 1; n + 1 < tokens.Count(); ++n)
                inner.Add(tokens[n]);
            return Infer(inner, context, expected, result, error, depth + 1);
        }
        const auto raw = Compact(tokens);
        if (AssemblyValidator::TryLiteralType(raw, result))
            return true;
        if (tokens.Count() == 1 && tokens[0].kind == Token::Character)
        {
            result = TypeInfo::FromName("char");
            return true;
        }
        if (tokens.Count() == 2 && tokens[1].kind == Token::Character && (Is(tokens[0], "u") || Is(tokens[0], "u8")))
        {
            result = TypeInfo::FromName(Is(tokens[0], "u") ? "char16" : "char");
            return true;
        }
        size_t textIndex = tokens.Count() == 2 && tokens[0].kind == Token::Identifier ? 1 : 0;
        if (textIndex < tokens.Count() && tokens[textIndex].kind == Token::String && tokens.Count() == textIndex + 1)
        {
            const bool wide = textIndex && Is(tokens[0], "u");
            if (textIndex && !wide && !Is(tokens[0], "u8"))
            {
                error = Text("Unknown text literal prefix.");
                return false;
            }
            result = TypeInfo::FromName(wide ? "char16" : "char");
            result.ArrayShape = Text("[]");
            VariableDeclaration::Value value, normalized;
            value.Tokens = tokens;
            const VariableDeclaration::Value* output = nullptr;
            if (!CompositeInitializer::NormalizeText(result, &value, normalized, output, error))
                return false;
            result.ArrayShape = Text("[");
            result.ArrayShape.Append(TypeFormat::Index(output->Elements.Count()));
            result.ArrayShape.Append("]");
            return true;
        }
        if (tokens.Count() >= 4 && Is(tokens[0], "typeof") && Is(tokens[1], "(") &&
            Close(tokens, 1) == tokens.Count() - 1)
        {
            Tokens inner;
            for (size_t n = 2; n + 1 < tokens.Count(); ++n)
                inner.Add(tokens[n]);
            TypeInfo type, resolved;
            if (!TypeFormatParser::Parse(inner, type, error, true) ||
                !FunctionLookup(_source, context).TryResolveType(type, resolved, error))
                return false;
            if (!expected || expected->IsWildcard())
            {
                result = TypeInfo::FromName("Wildcard");
                return true;
            }
            error = Text("typeof produces type metadata, not ");
            error.Append(Spelling(*expected));
            return false;
        }
        if ((Is(tokens[0], "[") || Is(tokens[0], "{")) && Close(tokens, 0) == tokens.Count() - 1)
        {
            const bool array = Is(tokens[0], "[");
            Tokens inner;
            for (size_t n = 1; n + 1 < tokens.Count(); ++n)
                inner.Add(tokens[n]);
            Array<Tokens> elements;
            if (!Split(inner, elements))
            {
                error = Text("Malformed attribute aggregate.");
                return false;
            }
            TypeInfo resolved;
            if (expected)
                resolved = FunctionLookup(_source, context).ResolveType(*expected);
            const TypeFormat::Node* format = resolved.Format ? &resolved.Format->Nodes[resolved.Format->Root] : nullptr;
            const auto* nominal = !array && !format && expected ? Container(resolved.Name) : nullptr;
            if (expected && !resolved.IsWildcard() &&
                ((array && !resolved.IsArray() && (!format || format->Form != TypeFormat::Kind::Array)) ||
                 (!array && !nominal && (!format || format->Form != TypeFormat::Kind::Group))))
            {
                error = Text("Aggregate does not match ");
                error.Append(Spelling(resolved));
                return false;
            }
            if (!array && nominal && elements.Count() > nominal->Fields.Count())
            {
                error = Text("Too many struct attribute values.");
                return false;
            }
            if (!array && format && format->Form == TypeFormat::Kind::Group &&
                elements.Count() > format->Members.Count())
            {
                error = Text("Too many group attribute values.");
                return false;
            }
            if (array)
            {
                size_t fixed = 0;
                bool known = false;
                if (format)
                {
                    known = format->Dimensions.Count() && resolved.Format->FixedCount(resolved.Format->Root, fixed);
                    if (format->Dimensions.Count() > 1)
                        known = false;
                }
                else if (resolved.ArrayShape.Length())
                {
                    const auto shape = Significant(Tokenizer::Tokenize(resolved.ArrayShape));
                    if (shape.Count() == 3 && shape[1].kind == Token::Number)
                    {
                        fixed = size_t(strtoull(shape[1].text.CStr(), nullptr, 10));
                        known = true;
                    }
                }
                if (known && fixed != elements.Count())
                {
                    error = Text("Attribute array extent does not match ");
                    error.Append(Spelling(resolved));
                    return false;
                }
            }
            TypeInfo inferredElement;
            for (size_t n = 0; n < elements.Count(); ++n)
            {
                TypeInfo child;
                const TypeInfo* hint = nullptr;
                if (format && array)
                {
                    child = resolved.Format->SubType(format->Element);
                    hint = &child;
                }
                else if (format)
                {
                    child = resolved.Format->SubType(format->Members[n].Type);
                    hint = &child;
                }
                else if (nominal)
                {
                    child = FunctionLookup(_source, nominal).ResolveType(nominal->GetField(n)->DeclaredType);
                    hint = &child;
                }
                else if (expected && array && !resolved.IsWildcard())
                {
                    child = resolved;
                    child.ArrayShape.Clear();
                    hint = &child;
                }
                TypeInfo actual;
                if (!Infer(elements[n], context, hint, actual, error, depth + 1))
                    return false;
                if (hint && !Same(*hint, actual, context, context))
                {
                    error = Text("Attribute aggregate element has type ");
                    error.Append(Spelling(actual));
                    error.Append("; expected ");
                    error.Append(Spelling(*hint));
                    return false;
                }
                if (!n)
                    inferredElement = actual;
                else if (!hint && array && !Same(inferredElement, actual, context, context))
                {
                    error = Text("Attribute array elements have incompatible types.");
                    return false;
                }
            }
            if (expected && !resolved.IsWildcard())
            {
                result = resolved;
                if (array && !format)
                {
                    result.ArrayShape = Text("[");
                    result.ArrayShape.Append(TypeFormat::Index(elements.Count()));
                    result.ArrayShape.Append("]");
                }
                return true;
            }
            result = TypeInfo::FromName("Wildcard");
            return true;
        }
        if (DataPath(tokens, context, result))
            return true;
        // Pure calls can supply typed metadata expressions; executing the call is
        // a separate generation/evaluation step, not part of this validator.
        size_t open = 0;
        while (open < tokens.Count() && !Is(tokens[open], "("))
            ++open;
        if (open && open < tokens.Count() && Close(tokens, open) == tokens.Count() - 1)
        {
            const Text name = Compact(tokens, 0, open);
            Tokens inside;
            for (size_t n = open + 1; n + 1 < tokens.Count(); ++n)
                inside.Add(tokens[n]);
            Array<Tokens> inputs;
            if (!Split(inside, inputs))
            {
                error = Text("Malformed attribute call arguments.");
                return false;
            }
            FunctionLookup::Arguments args;
            for (const auto& input : inputs)
            {
                TypeInfo type;
                if (!Infer(input, context, nullptr, type, error, depth + 1))
                    return false;
                args.Add({type, false, true});
            }
            const auto call = FunctionLookup(_source, context).Resolve(name.CStr(), args);
            if (call.State == FunctionLookup::Status::Found)
            {
                const auto* node = call.Match.GetNode();
                size_t count = 0;
                for (size_t n = 0; n < node->OutputPins.Count(); ++n)
                {
                    const auto* pin = node->GetOutputPin(n);
                    if (pin->DeclaredType.Name.Equals(Text("exec")))
                        continue;
                    result = FunctionLookup(_source, node).ResolveType(pin->DeclaredType);
                    ++count;
                }
                if (count == 1)
                    return true;
            }
        }
        error = Text("Cannot resolve attribute argument expression: ");
        error.Append(raw);
        return false;
    }
    bool Section(const Source::AttributeSection& section,
                 const Strings& sites,
                 const IContainer* owner,
                 size_t line = 0,
                 size_t column = 0)
    {
        if (!line && section.Tokens.Count())
        {
            line = size_t(section.Tokens[0].line) + 1;
            column = size_t(section.Tokens[0].col) + 1;
        }
        _seen.Add({owner, line, column});
        for (const auto& attribute : section.Attributes)
        {
            size_t count = 0;
            const auto* tag = Resolve(attribute.Name, owner, count);
            if (!count)
            {
                Text message("Unknown attribute [");
                message.Append(attribute.Name);
                message.Append("]. Declare it with #tag or import its namespace.");
                return Fail(owner, section, message, line, column);
            }
            Text prefix("Attribute [");
            prefix.Append(attribute.Name);
            prefix.Append("]: ");
            if (count != 1)
            {
                Text group;
                for (const auto& definition : _definitions)
                    if (definition.Tag == tag)
                        group = definition.Name;
                size_t members = 0;
                for (const auto& definition : _definitions)
                    if (definition.Name.Equals(group))
                        ++members;
                if (members != count)
                {
                    Text message = prefix;
                    message.Append("ambiguous #tag declaration.");
                    return Fail(owner, section, message, line, column);
                }
                Array<Tokens> supplied;
                if (!Split(Significant(attribute.Arguments), supplied))
                {
                    Text message = prefix;
                    message.Append("invalid or empty argument.");
                    return Fail(owner, section, message, line, column);
                }
                const TagDeclaration* selected = nullptr;
                for (const auto& definition : _definitions)
                    if (definition.Name.Equals(group) && definition.Tag->Fields.Count() == supplied.Count())
                        selected = definition.Tag;
                if (!selected)
                {
                    Text message = prefix;
                    message.Append("no declared argument-count overload accepts ");
                    message.Append(TypeFormat::Index(supplied.Count()));
                    message.Append(" argument(s).");
                    return Fail(owner, section, message, line, column);
                }
                tag = selected;
            }
            Strings actual = sites;
            if (!section.TargetName.IsEmpty())
            {
                Text target = section.TargetName;
                if (target.Equals(Text("param")))
                    target = Text("parameter");
                if (target.Equals(Text("method")))
                    target = Text("node");
                if (!Contains(actual, target))
                {
                    Text message = prefix;
                    message.Append("explicit target '");
                    message.Append(section.TargetName);
                    message.Append("' does not exist at this placement.");
                    return Fail(owner, section, message, line, column);
                }
                actual.Clear();
                actual.Add(section.TargetName);
                if (!target.Equals(section.TargetName))
                    actual.Add(target);
            }
            bool allowed = false;
            for (const auto& target : actual)
                if (tag->Allows(target.CStr()))
                    allowed = true;
            if (!allowed)
            {
                Text message = prefix;
                message.Append("target '");
                if (sites.Count())
                    message.Append(sites[0]);
                message.Append("' is not allowed. Allowed targets: ");
                for (size_t n = 0; n < tag->AllowedTargets.Count(); ++n)
                {
                    if (n)
                        message.Append(", ");
                    message.Append(tag->AllowedTargets[n]);
                }
                return Fail(owner, section, message, line, column);
            }
            Array<Tokens> arguments;
            const auto raw = Significant(attribute.Arguments);
            if (!Split(raw, arguments))
            {
                Text message = prefix;
                message.Append("invalid or empty argument.");
                return Fail(owner, section, message, line, column);
            }
            if (arguments.Count() != tag->Fields.Count())
            {
                Text message = prefix;
                message.Append("expected ");
                message.Append(TypeFormat::Index(tag->Fields.Count()));
                message.Append(" argument(s), got ");
                message.Append(TypeFormat::Index(arguments.Count()));
                message.Append(".");
                return Fail(owner, section, message, line, column);
            }
            for (size_t n = 0; n < arguments.Count(); ++n)
            {
                const auto* pin = tag->GetField(n);
                const auto expected = FunctionLookup(_source, tag).ResolveType(pin->DeclaredType);
                TypeInfo actualType;
                Text reason;
                if (!Infer(arguments[n], owner, &expected, actualType, reason) ||
                    !Same(expected, actualType, tag, owner))
                {
                    Text message = prefix;
                    message.Append("argument ");
                    message.Append(TypeFormat::Index(n + 1));
                    message.Append(" ('");
                    message.Append(pin->Name);
                    message.Append("') expects ");
                    message.Append(Spelling(expected));
                    if (!reason.IsEmpty())
                    {
                        message.Append(". ");
                        message.Append(reason);
                    }
                    else
                    {
                        message.Append(", got ");
                        message.Append(Spelling(actualType));
                        message.Append(".");
                    }
                    return Fail(owner, section, message, line, column);
                }
            }
        }
        return true;
    }
    template <class Sections> bool SectionsAt(const Sections& sections, const char* sites, const IContainer* owner)
    {
        for (const auto& section : sections)
            if (!Section(section, Targets(sites), owner))
                return false;
        return true;
    }
    bool Format(const TypeInfo& type, const IContainer* owner)
    {
        if (type.Format)
            for (const auto& token : type.Format->SourceTokens)
                if (Is(token, "["))
                    _typeBrackets.Add({owner, size_t(token.line) + 1, size_t(token.col) + 1});
        if (type.Format)
            for (const auto& node : type.Format->Nodes)
            {
                if (!SectionsAt(node.Attributes, "type_usage,type", owner))
                    return false;
                for (const auto& member : node.Members)
                    if (!SectionsAt(member.Attributes, "field,group_field", owner))
                        return false;
            }
        if (type.Template)
            for (const auto& argument : type.Template->Arguments)
                if (argument.IsType && !Format(argument.Type, owner))
                    return false;
        return true;
    }
    bool Value(const VariableDeclaration::Value* value, const IContainer* owner)
    {
        if (!value)
            return true;
        if (!SectionsAt(value->Attributes, "expression,value,initializer", owner))
            return false;
        for (const auto& child : value->Elements)
            if (!Value(child.Get(), owner))
                return false;
        return true;
    }
    bool Variable(const VariableDeclaration& field, const IContainer* owner)
    {
        for (const auto& token : field.TypeTokens)
            if (Is(token, "["))
                _typeBrackets.Add({owner, size_t(token.line) + 1, size_t(token.col) + 1});
        for (const auto& token : field.ArrayShape)
            if (Is(token, "["))
                _typeBrackets.Add({owner, size_t(token.line) + 1, size_t(token.col) + 1});
        const char* targets = field.Type == VariableDeclaration::Kind::Parameter
                                  ? owner && owner->GetKind() == IContainer::ContainerKind::Tag
                                        ? "parameter,param,tag_parameter"
                                    : field.Flow == VariableDeclaration::Direction::Out
                                        ? "parameter,param,node_parameter,pin,return,output"
                                        : "parameter,param,node_parameter,pin,input"
                              : field.Type == VariableDeclaration::Kind::Local     ? "local,node_field"
                              : field.Type == VariableDeclaration::Kind::EnumValue ? "enum_member,enum_value"
                              : field.Type == VariableDeclaration::Kind::Property  ? "property"
                                                                                   : "field";
        if (!SectionsAt(field.Attributes, targets, owner) || !Format(field.DeclaredType, owner) ||
            !Value(field.Default.Get(), owner))
            return false;
        return true;
    }
    static const char* DeclarationTargets(const IContainer& owner)
    {
        using K = IContainer::ContainerKind;
        switch (owner.GetKind())
        {
        case K::Graph:
            return "graph,type,type_declaration";
        case K::Struct:
            return "struct,type,type_declaration";
        case K::Interface:
            return "interface,type,type_declaration";
        case K::Enum:
            return "enum,type,type_declaration";
        case K::Blueprint:
            return "blueprint,type,type_declaration";
        case K::Library:
            return "library";
        case K::Assembly:
            return "asm,node,node_declaration,method,callable";
        case K::Macro:
            return "macro,node,node_declaration,method,callable";
        case K::Event:
            return "event,node,node_declaration,method,callable";
        case K::Tag:
            return "tag";
        default:
            return "node,node_declaration,method,callable";
        }
    }
    bool Scan(const IContainer& owner)
    {
        Text source = owner.Generate();
        if (!strchr(source.CStr(), '['))
            return true;
        // Child declarations are checked in their own lexical/source context.
        const auto mask = [&](const Source::Anchor& child)
        {
            const Text text = child->Generate();
            if (text.IsEmpty())
                return;
            const char* at = strstr(source.CStr(), text.CStr());
            if (!at)
                return;
            const size_t first = size_t(at - source.CStr());
            for (size_t n = first; n < first + text.Length(); ++n)
                if (source[n] != '\n' && source[n] != '\r')
                    source[n] = ' ';
        };
        for (const auto& child : owner.Declarations) mask(child);
        for (const auto& property : owner.Properties) mask(property);
        const auto tokens = Significant(Tokenizer::Tokenize(source));
        size_t body = SIZE_MAX, round = 0, square = 0;
        for (size_t n = 0; n < tokens.Count(); ++n)
        {
            if (Is(tokens[n], "("))
                ++round;
            else if (Is(tokens[n], ")") && round)
                --round;
            else if (Is(tokens[n], "["))
                ++square;
            else if (Is(tokens[n], "]") && square)
                --square;
            else if (!round && !square && Is(tokens[n], "{"))
            {
                body = n;
                break;
            }
        }
        size_t attributeEnd = SIZE_MAX;
        for (size_t n = 0; n < tokens.Count(); ++n)
        {
            if (!Is(tokens[n], "["))
                continue;
            const size_t end = Close(tokens, n);
            if (end == SIZE_MAX)
                continue;
            const size_t line = size_t(tokens[n].line) + 1, column = size_t(tokens[n].col) + 1;
            bool seen = false;
            for (const auto& old : _seen)
                if (old.Owner == &owner && old.Line == line && old.Column == column)
                {
                    seen = true;
                    break;
                }
            if (seen)
            {
                attributeEnd = end;
                n = end;
                continue;
            }
            bool typeBracket = false;
            for (const auto& old : _typeBrackets)
                if (old.Owner == &owner && old.Line == line && old.Column == column)
                {
                    typeBracket = true;
                    break;
                }
            if (typeBracket)
                continue;
            const bool prefix = n == 0 || Is(tokens[n - 1], "(") || Is(tokens[n - 1], ",") || Is(tokens[n - 1], "{") ||
                                Is(tokens[n - 1], ";") || Is(tokens[n - 1], "}") || Is(tokens[n - 1], "=") ||
                                Is(tokens[n - 1], ":") || Is(tokens[n - 1], "<") ||
                                (Is(tokens[n - 1], "]") && attributeEnd == n - 1);
            if (!prefix || n + 1 >= end || tokens[n + 1].kind != Token::Identifier || end + 1 >= tokens.Count())
                continue;
            if (Is(tokens[end + 1], ";") || Is(tokens[end + 1], ",") || Is(tokens[end + 1], ")") ||
                Is(tokens[end + 1], "]") || Is(tokens[end + 1], "}"))
                continue;
            Source::AttributeSection section;
            Text error;
            if (!Source::ParsheAttributeSection(Join(tokens, n, end + 1), section, error))
                continue; // It was an array expression, not an attribute.
            // Parsed fragment coordinates are local; use the original bracket.
            Strings targets;
            if (n < body)
            {
                targets = Targets(n && Is(tokens[n - 1], "<") ? "type_parameter,typevar"
                                                              : "base_type,extension,type_usage,type");
            }
            else
            {
                const bool argument = n && (Is(tokens[n - 1], "(") || Is(tokens[n - 1], ","));
                size_t after = end + 1;
                while (after < tokens.Count() && Is(tokens[after], "["))
                {
                    const auto close = Close(tokens, after);
                    if (close == SIZE_MAX)
                        break;
                    after = close + 1;
                }
                bool call = after < tokens.Count() && Is(tokens[after], "node");
                size_t next = after;
                while (next < tokens.Count() && (tokens[next].kind == Token::Identifier || Is(tokens[next], ".")))
                    ++next;
                if (next < tokens.Count() && Is(tokens[next], "("))
                    call = true;
                targets = Targets(call ? "node_usage,node_instance,call,expression" : "expression,value");
                if (argument)
                {
                    targets.Add(Text("argument"));
                    targets.Add(Text("pin_usage"));
                }
            }
            if (!Section(section, targets, &owner, line, column))
                return false;
            attributeEnd = end;
            n = end;
        }
        return true;
    }
    bool Visit(const Source::Anchor& anchor)
    {
        const auto* owner = dynamic_cast<const IContainer*>(anchor.Get());
        if (!owner)
            return true;
        if (!SectionsAt(owner->Attributes, DeclarationTargets(*owner), owner) && !Recover())
            return false;
        for (const auto& field : owner->Fields)
            if (!Variable(*static_cast<const VariableDeclaration*>(field.Get()), owner) && !Recover())
                return false;
        for (const auto& parameter : owner->TemplateParameters)
            if (!Format(parameter.Type, owner) && !Recover())
                return false;
        for (const auto& property : owner->Properties)
        {
            const auto* p = static_cast<const PropertyDeclaration*>(property.Get());
            if (!Variable(*p, owner) && !Recover())
                return false;
            if (p->Getter && !Visit(p->Getter) && !Recover())
                return false;
            if (p->Setter && !Visit(p->Setter) && !Recover())
                return false;
        }
        if (const auto* node = dynamic_cast<const NodeDeclaration*>(owner))
            for (const auto& instance : node->Instances)
            {
                if (!SectionsAt(instance->Attributes, "node_usage,node_instance,call,expression", owner) && !Recover())
                    return false;
                for (const auto& pin : instance->Pins)
                    if (!SectionsAt(pin.Attributes, "argument,pin_usage,expression,value", owner) && !Recover())
                        return false;
            }
        if (owner->GetKind() != IContainer::ContainerKind::Tag && !Scan(*owner) && !Recover())
            return false;
        for (const auto& child : owner->Declarations)
            if (!Visit(child) && !Recover())
                return false;
        return true;
    }

public:
    // Shared expression typing for declaration initializers. This resolves names
    // and callable outputs without evaluating code or applying attribute rules.
    static bool ExpressionType(const Source& source,
                               const Tokens& tokens,
                               const IContainer* context,
                               const TypeInfo& expected,
                               TypeInfo& actual,
                               Text& error)
    {
        Issue unused;
        AttributeValidation resolver(source, unused);
        if (resolver.Infer(Significant(tokens), context, &expected, actual, error))
            return true;
        const Text prefix("Cannot resolve attribute argument expression: ");
        if (error.Length() >= prefix.Length() && error.Substring(0, prefix.Length()).Equals(prefix))
        {
            Text detail("Cannot resolve initializer expression: ");
            detail.Append(error.Substring(prefix.Length()));
            error = detail;
        }
        return false;
    }
    static bool Validate(const Source& source, Issue& issue, Array<Issue>* issues = nullptr)
    {
        AttributeValidation check(source, issue);
        check._issues = issues;
        for (const auto& anchor : source.Anchors)
            if (!check.Index(anchor, Text()))
                return false;
        // Even a source with no declarations must reject undeclared attribute uses.
        for (const auto& section : source.GlobalAttributes)
            if (!check.Section(section,
                               Targets(section.Target == Source::AttributeTarget::Assembly ? "assembly" : "module"),
                               nullptr))
                return false;
        for (const auto& anchor : source.Anchors)
            if (!check.Visit(anchor) && !check.Recover())
                return false;
        return !issues || issues->Count() == 0;
    }
};
