#pragma once
#include "Lookup.h"
#include "SourceMetadata.h"
#include "../ASM/Validator.h"
#include "../ASM/MemoryLayout.h"
#include "../Text/TypeFormatParser.h"
#include "../Runtime/CompositeInitializer.h"

// Source-level specialization precedes ordinary node generation. The original
// editor source is never mutated; all generated anchors belong to the module.
class TemplateExpander
{
public:
    using Text = FunctionLookup::Text;
    struct Result
    {
        bool Success = false, Changed = false;
        Text Error;
        VEUtils::SharedObject<Source> SourceFile;
    };

private:
    Source& _source;
    Text& _error;
    struct Instance
    {
        Text Key, Name;
        Source::Anchor Declaration;
    };
    VEUtils::Array<Instance> _instances;
    size_t _depth = 0;
    bool Fail(const char* message)
    {
        _error = Text(message);
        return false;
    }
    static bool Is(const Tokenizer::Token& token, const char* text)
    {
        return token.text.Equals(Text(text));
    }
    static size_t Skip(const TypeFormat::Tokens& tokens, size_t n)
    {
        while (n < tokens.Count() && tokens[n].IsTrivia())
            ++n;
        return n;
    }
    static size_t AngleEnd(const TypeFormat::Tokens& tokens, size_t at)
    {
        size_t depth = 0;
        for (size_t n = at; n < tokens.Count(); ++n)
        {
            if (Is(tokens[n], "<"))
                ++depth;
            else if (Is(tokens[n], ">") && depth && !--depth)
                return n + 1;
        }
        return SIZE_MAX;
    }
    static Text Join(const TypeFormat::Tokens& tokens, size_t first, size_t end)
    {
        Text text;
        for (size_t n = first; n < end; ++n)
            text.Append(tokens[n].text);
        return text;
    }
    static Text Spelling(const TypeInfo& type)
    {
        if (type.Format)
            return type.Format->Spelling(type.Format->Root);
        Text text(type.IsLiteralType ? "const_" : "");
        text.Append(type.Name);
        text.Append(type.ArrayShape);
        return text;
    }
    static void ContainerMetadata(const IContainer& from, IContainer& to)
    {
        SourceMetadata::Copy(from, to);
    }
    const IContainer* Definition(const Text& name, const IContainer* scope)
    {
        const auto type = FunctionLookup(_source, scope).ResolveType(TypeInfo::FromName(name.CStr()));
        if (!type.SymbolId)
            return nullptr;
        const auto* declaration = reinterpret_cast<const IContainer*>(type.SymbolId);
        return declaration->TemplateParameters.Count() ? declaration : nullptr;
    }
    bool Concrete(TypeInfo& type, const IContainer* scope)
    {
        if (!type.Format && (type.Template || (!type.IsBuiltin() && Definition(type.Name, scope))))
        {
            TemplateUse use;
            if (type.Template)
                use = *type.Template;
            else
                use.Name = type.Name;
            Text name;
            if (!Instantiate(use, scope, name))
                return false;
            type = TypeInfo::FromName(name.CStr());
            return true;
        }
        if (type.Format)
        {
            auto tree = VEUtils::SharedObject<TypeFormat>(new TypeFormat(*type.Format));
            for (auto& node : tree->Nodes)
                if (node.Form == TypeFormat::Kind::Named &&
                    (node.Type.Template || (!node.Type.IsBuiltin() && Definition(node.Type.Name, scope))))
                {
                    if (!Concrete(node.Type, scope))
                        return false;
                    node.SourceName = node.Type.Name;
                }
            tree->Rebuild();
            type = tree->Nodes[tree->Root].Type;
            type.Format = tree;
        }
        return true;
    }
#include "BlueprintBaseExpander.inc"
#include "NamedBlueprintExpander.inc"
#include "MacroBlueprintPrepass.inc"
    bool MaterializeFormat(const TypeInfo& input, const IContainer* scope, Text& name)
    {
        TypeInfo type = input;
        if (!type.Format)
        {
            Text error;
            if (!TypeFormatParser::Parse(Tokenizer::Tokenize(Spelling(type)), type, error, true))
            {
                _error = error;
                return false;
            }
        }
        if (!type.Format)
        {
            name = Spelling(type);
            return true;
        }
        const auto& tree = *type.Format;
        const auto& root = tree.Nodes[tree.Root];
        name = TypeFormat::SyntheticName(root.Key);
        for (const auto& anchor : _source.Anchors)
            if (const auto* old = dynamic_cast<const IContainer*>(anchor.Get()))
                if (old->IsSyntheticFormat && old->Name.Equals(name))
                    return true;
        Text text("struct ");
        text.Append(name);
        text.Append(" {\n");
        if (root.Form == TypeFormat::Kind::Group)
            for (const auto& member : root.Members)
            {
                text.Append(tree.Spelling(member.Type));
                text.Append(" ");
                text.Append(member.Name);
                text.Append(";\n");
            }
        else
            text.Append("pointer Data;ulong Count;\n");
        text.Append("}\n");
        Source parsed;
        parsed.Parshe(text);
        if (parsed.HasErrors() || parsed.Anchors.Count() != 1)
            return Fail("Cannot declare the structural template argument type.");
        auto* declaration = static_cast<IContainer*>(parsed.Anchors[0].Get());
        declaration->IsSyntheticFormat = true;
        declaration->CompilerValueType = type;
        declaration->IsClosedTemplateInstance = true;
        _source.Anchors.Add(parsed.Anchors[0]);
        return ValueOperations(TypeInfo::FromName(name.CStr()), scope);
    }
    bool Instantiate(const TemplateUse& supplied, const IContainer* scope, Text& name)
    {
        if (++_depth > 64)
        {
            --_depth;
            return Fail("Template instantiation exceeds 64 levels.");
        }
        TemplateUse use = supplied;
        const auto* definition = Definition(use.Name, scope);
        if (!definition)
        {
            --_depth;
            _error = Text("Cannot resolve template declaration: ");
            _error.Append(use.Name);
            return false;
        }
        while (use.Arguments.Count() < definition->TemplateParameters.Count())
        {
            const auto& formal = definition->TemplateParameters[use.Arguments.Count()];
            if (!formal.IsType ||
                (!formal.Type.IsWildcard() && !formal.Type.IsArray() &&
                 FunctionLookup(_source, definition).ResolveType(formal.Type).Type != TypeInfo::Kind::Unresolved))
                break;
            TemplateUse::Argument argument;
            argument.IsType = true;
            if (formal.Type.IsArray())
            {
                Text error;
                TypeFormatParser::Parse(Tokenizer::Tokenize(Text("Wildcard[]")), argument.Type, error, true);
            }
            else
                argument.Type = TypeInfo::FromName("Wildcard");
            use.Arguments.Add(argument);
        }
        if (definition->TemplateParameters.Count() != use.Arguments.Count())
        {
            --_depth;
            return Fail("Template argument count does not match declaration.");
        }
        FunctionLookup::RestrictionBindings captures;
        VEUtils::Array<Text> arguments, substitutions;
        Text key = DeclarationNames::Qualify(*definition, Text());
        key.Append("<");
        for (size_t n = 0; n < use.Arguments.Count(); ++n)
        {
            const auto& formal = definition->TemplateParameters[n];
            const auto& argument = use.Arguments[n];
            if (formal.IsType != argument.IsType)
            {
                --_depth;
                return Fail("Template argument must match its declared type/value parameter.");
            }
            Text value, substitution;
            if (argument.IsType)
            {
                auto type = argument.Type;
                if (!Concrete(type, scope))
                {
                    --_depth;
                    return false;
                }
                if (formal.Type.IsArray() && !type.IsArray())
                {
                    Text array = Spelling(type);
                    array.Append("[]");
                    Text error;
                    if (!TypeFormatParser::Parse(Tokenizer::Tokenize(array), type, error, true))
                    {
                        _error = error;
                        --_depth;
                        return false;
                    }
                }
                TypeInfo resolved;
                Text error;
                if (!FunctionLookup(_source, scope).TryResolveType(type, resolved, error))
                {
                    _error = error;
                    _error.Append(" (template ");
                    _error.Append(use.Name);
                    _error.Append(", argument ");
                    _error.Append(Spelling(type));
                    _error.Append(")");
                    --_depth;
                    return false;
                }
                auto restriction = formal.Type;
                if ((!restriction.IsArray() && !Concrete(restriction, definition)) ||
                    !FunctionLookup(_source, definition)
                         .AcceptsRestriction(restriction, resolved, _error, nullptr, &captures))
                {
                    --_depth;
                    return false;
                }
                if (!formal.Type.IsArray() && (resolved.Format || resolved.IsArray()) &&
                    !MaterializeFormat(resolved, scope, substitution))
                {
                    --_depth;
                    return false;
                }
                value = Spelling(resolved);
                if (formal.IsConst && formal.Type.IsArray() &&
                    (value.Length() < 6 || !value.Substring(0, 6).Equals(Text("const "))))
                {
                    Text qualified("const ");
                    qualified.Append(value);
                    value = qualified;
                }
            }
            else
            {
                TypeInfo literal;
                if (!AssemblyValidator::TryLiteralType(argument.Value, literal) || !literal.IsInteger())
                {
                    --_depth;
                    return Fail("Template value argument requires an integer literal.");
                }
                uint64_t number = 0;
                size_t at = 0;
                const auto& text = argument.Value;
                if (text.Length() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
                {
                    at = 2;
                    for (; at < text.Length(); ++at)
                    {
                        const char c = text[at];
                        unsigned digit = c >= '0' && c <= '9'   ? unsigned(c - '0')
                                         : c >= 'a' && c <= 'f' ? unsigned(c - 'a' + 10)
                                         : c >= 'A' && c <= 'F' ? unsigned(c - 'A' + 10)
                                                                : 16;
                        if (digit >= 16)
                            break;
                        if (number > (UINT64_MAX - digit) / 16)
                        {
                            --_depth;
                            return Fail("Template integer argument overflows.");
                        }
                        number = number * 16 + digit;
                    }
                }
                else
                    for (; at < text.Length() && VEUtils::IsDigit(text[at]); ++at)
                    {
                        const auto digit = uint64_t(text[at] - '0');
                        if (number > (UINT64_MAX - digit) / 10)
                        {
                            --_depth;
                            return Fail("Template integer argument overflows.");
                        }
                        number = number * 10 + digit;
                    }
                uint64_t maximum = UINT64_MAX;
                switch (formal.Type.Type)
                {
                case TypeInfo::Kind::SignedByte:
                    maximum = INT8_MAX;
                    break;
                case TypeInfo::Kind::UnsignedByte:
                    maximum = UINT8_MAX;
                    break;
                case TypeInfo::Kind::SignedShort:
                    maximum = INT16_MAX;
                    break;
                case TypeInfo::Kind::UnsignedShort:
                    maximum = UINT16_MAX;
                    break;
                case TypeInfo::Kind::SignedInt:
                    maximum = INT32_MAX;
                    break;
                case TypeInfo::Kind::UnsignedInt:
                    maximum = UINT32_MAX;
                    break;
                case TypeInfo::Kind::SignedLong:
                    maximum = INT64_MAX;
                    break;
                default:
                    break;
                }
                if (number > maximum)
                {
                    --_depth;
                    return Fail("Template integer argument is outside its declared type range.");
                }
                value = TypeFormat::Index(size_t(number));
            }
            if (n)
                key.Append(",");
            key.Append(value);
            arguments.Add(value);
            substitutions.Add(substitution.IsEmpty() ? value : substitution);
        }
        for (auto& capture : captures)
        {
            TypeInfo type;
            Text error;
            if (TypeFormatParser::Parse(Tokenizer::Tokenize(capture.Value), type, error, true) &&
                (type.Format || type.IsArray()))
            {
                Text alias;
                if (!MaterializeFormat(type, scope, alias))
                {
                    --_depth;
                    return false;
                }
                capture.Value = alias;
            }
        }
        key.Append(">");
        for (const auto& instance : _instances)
            if (instance.Key.Equals(key))
            {
                name = instance.Name;
                --_depth;
                return true;
            }
        name = TypeFormat::SyntheticName(key);
        name.Append("_template");
        auto tokens = Tokenizer::Tokenize(definition->Generate());
        size_t keyword = 0;
        while (keyword < tokens.Count() && !Is(tokens[keyword], "graph") && !Is(tokens[keyword], "struct") &&
               !Is(tokens[keyword], "library") && !Is(tokens[keyword], "interface"))
            ++keyword;
        if (keyword == tokens.Count())
        {
            --_depth;
            return Fail("Unsupported template declaration kind.");
        }
        const size_t declaredName = Skip(tokens, keyword + 1), open = Skip(tokens, declaredName + 1),
                     end = AngleEnd(tokens, open);
        if (end == SIZE_MAX)
        {
            --_depth;
            return Fail("Malformed template declaration header.");
        }
        size_t body = Skip(tokens, end);
        if (body < tokens.Count() && Is(tokens[body], ":"))
        {
            TypeInfo extension;
            Text error;
            size_t after = body;
            if (!TypeFormatParser::Prefix(tokens, Skip(tokens, body + 1), extension, after, error))
            {
                _error = error;
                --_depth;
                return false;
            }
            body = after;
        }
        else
            while (body < tokens.Count() && !Is(tokens[body], "{"))
                ++body;
        Text base;
        if (Skip(tokens, end) < body && Is(tokens[Skip(tokens, end)], ":"))
            base = Join(tokens, Skip(tokens, Skip(tokens, end) + 1), body);
        const auto replace = [&](const Text& text) -> Text
        {
            Text output;
            for (const auto& token : Tokenizer::Tokenize(text))
            {
                bool done = false;
                if (token.kind == Tokenizer::Token::Identifier)
                {
                    for (size_t n = 0; n < definition->TemplateParameters.Count(); ++n)
                        if (token.text.Equals(definition->TemplateParameters[n].Name))
                        {
                            output.Append(substitutions[n]);
                            done = true;
                            break;
                        }
                    if (!done)
                        for (const auto& capture : captures)
                            if (token.text.Equals(capture.Name))
                            {
                                output.Append(capture.Value);
                                done = true;
                                break;
                            }
                    if (!done && token.text.Equals(definition->Name))
                    {
                        output.Append(token.text);
                        done = true;
                    }
                }
                if (!done)
                    output.Append(token.text);
            }
            return output;
        };
        Text storageType, parseError;
        TypeInfo arrayBase;
        bool arrayLiteral = false;
        if (!base.IsEmpty())
        {
            Text replaced = replace(base);
            auto baseTokens = Tokenizer::Tokenize(replaced);
            size_t start = Skip(baseTokens, 0);
            if (start < baseTokens.Count() && Is(baseTokens[start], "const"))
            {
                TypeFormat::Tokens raw;
                for (size_t n = Skip(baseTokens, start + 1); n < baseTokens.Count(); ++n)
                    raw.Add(baseTokens[n]);
                arrayLiteral = TypeFormatParser::Parse(raw, arrayBase, parseError) && arrayBase.IsArray();
            }
            if (arrayLiteral)
            {
                TypeInfo descriptor;
                if (!TypeFormatParser::Parse(Tokenizer::Tokenize(Spelling(arrayBase)), descriptor, parseError, true))
                {
                    _error = parseError;
                    --_depth;
                    return false;
                }
                arrayBase = descriptor;
                auto storage = VEUtils::SharedObject<TypeFormat>(new TypeFormat(*arrayBase.Format));
                for (auto& node : storage->Nodes)
                    if (node.Form == TypeFormat::Kind::Array)
                    {
                        bool captured = false;
                        for (const auto& dimension : node.Dimensions)
                            captured = captured || dimension.IsParameter;
                        if (captured)
                            node.Dimensions.Clear();
                    }
                storage->Rebuild();
                storageType = storage->Spelling(storage->Root);
                auto element = storage->SubType(storage->Nodes[storage->Root].Element);
                TypeInfo resolved;
                if (!FunctionLookup(_source, scope).TryResolveType(element, resolved, parseError))
                {
                    _error = parseError;
                    --_depth;
                    return false;
                }
                if (resolved.Type == TypeInfo::Kind::Interface || resolved.IsGenericCategory())
                {
                    --_depth;
                    return Fail("Interfaces and abstract type categories cannot be array element storage types.");
                }
            }
        }
        Text text = Join(tokens, 0, declaredName);
        text.Append(name);
        if (!arrayLiteral)
            text.Append(replace(Join(tokens, end, body)));
        text.Append("{\n");
        if (arrayLiteral)
        {
            text.Append("private:\nconst ");
            text.Append(storageType);
            text.Append(" base;\npublic:\n");
        }
        Text contents = replace(Join(tokens, body + 1, tokens.Count()));
        if (arrayLiteral)
        {
            Text rewritten, previous;
            for (const auto& token : Tokenizer::Tokenize(contents))
            {
                if (token.kind == Tokenizer::Token::Identifier && Is(token, "base") && !previous.Equals(Text(".")))
                    rewritten.Append("this.base");
                else
                    rewritten.Append(token.text);
                if (!token.IsTrivia())
                    previous = token.text;
            }
            contents = rewritten;
        }
        text.Append(contents);
        Source parsed;
        parsed.Parshe(text);
        if (parsed.HasErrors() || parsed.Anchors.Count() != 1)
        {
            --_depth;
            _error = Text("Cannot parse specialized template body: ");
            _error.Append(key);
            if (Diagnostic::Count())
            {
                _error.Append(". ");
                _error.Append(Diagnostic::Get(Diagnostic::Count() - 1));
            }
            return false;
        }
        auto anchor = parsed.Anchors[0];
        auto* instance = static_cast<IContainer*>(anchor.Get());
        instance->HasLexicalNamespace = definition->HasLexicalNamespace;
        instance->LexicalNamespace = definition->LexicalNamespace;
        instance->LexicalUsings = definition->LexicalUsings;
        instance->IsClosedTemplateInstance = true;
        instance->SpecializationName = key;
        instance->TemplateDefinition = definition;
        instance->ClosedTemplate = VEUtils::SharedObject<TemplateUse>(new TemplateUse());
        instance->ClosedTemplate->Name = DeclarationNames::Qualified(&_source, *definition);
        for (size_t n = 0; n < arguments.Count(); ++n)
        {
            TemplateUse::Argument argument;
            argument.IsType = definition->TemplateParameters[n].IsType;
            if (argument.IsType)
            {
                Text error;
                if (!TypeFormatParser::Parse(Tokenizer::Tokenize(arguments[n]), argument.Type, error, true))
                {
                    --_depth;
                    return Fail("Cannot preserve concrete template argument metadata.");
                }
            }
            else
                argument.Value = arguments[n];
            instance->ClosedTemplate->Arguments.Add(argument);
        }
        if (arrayLiteral)
            instance->CompilerLiteralExtension = arrayBase;
        if (arrayLiteral)
        {
            for (const auto& section : instance->Attributes)
                for (const auto& attribute : section.Attributes)
                    if (attribute.Name.Equals(Text("ArrayStorage")))
                    {
                        VEUtils::Array<Text> fields;
                        for (const auto& token : attribute.Arguments)
                            if (token.kind == Tokenizer::Token::Identifier)
                                fields.Add(token.text);
                        if (fields.Count() != 2)
                        {
                            --_depth;
                            return Fail("ArrayStorage requires data and size field names.");
                        }
                        instance->LiteralArrayField = fields[0];
                        instance->ArrayCountField = fields[1];
                    }
            // Value operations are compiler-generated ordinary callable functions.
            // Their raw-address API is intentionally available to ASM authors.
            auto element = arrayBase;
            if (element.Format)
                element = element.Format->SubType(element.Format->Nodes[element.Format->Root].Element);
            else
                element.ArrayShape.Clear();
            if (!element.Format && !ValueOperations(element, scope))
            {
                --_depth;
                return false;
            }
        }
        name = DeclarationNames::Qualify(*instance, Text());
        _instances.Add(Instance{key, name, anchor});
        _source.Anchors.Add(anchor);
        const bool okay = Process(*instance);
        if (okay && arrayLiteral && instance->ClosedTemplate->Arguments.Count() == 1 &&
            instance->ClosedTemplate->Arguments[0].IsType && instance->ClosedTemplate->Arguments[0].Type.IsWildcard() &&
            !instance->ClosedTemplate->Arguments[0].Type.IsArray())
            instance->RuntimeTemplateFallback = true;
        if (okay && !instance->LiteralArrayField.IsEmpty())
        {
            bool data = false, size = false;
            for (const auto& fieldAnchor : instance->Fields)
            {
                const auto* field = static_cast<const VariableDeclaration*>(fieldAnchor.Get());
                const auto type = FunctionLookup(_source, instance).ResolveType(field->DeclaredType);
                if (field->Name.Equals(instance->LiteralArrayField))
                    data = type.Type == TypeInfo::Kind::Pointer && !type.IsArray();
                if (field->Name.Equals(instance->ArrayCountField))
                    size = type.Type == TypeInfo::Kind::UnsignedLong && !type.IsArray();
            }
            if (!data || !size)
            {
                --_depth;
                return Fail("ArrayStorage requires existing pointer data and ulong size fields.");
            }
        }
        if (okay && !instance->LiteralArrayField.IsEmpty() && definition->TemplateParameters.Count() == 1 &&
            (definition->TemplateParameters[0].Type.IsWildcard() || definition->TemplateParameters[0].Type.IsArray()))
        {
            auto element = FunctionLookup(_source, instance).ResolveType(instance->ClosedTemplate->Arguments[0].Type);
            if (element.IsArray() && element.Format)
                element = element.Format->SubType(element.Format->Nodes[element.Format->Root].Element);
            if (element.IsWildcard())
            {
                instance->RuntimeTemplateFallback = true;
                TypeInfo buffer;
                Text error;
                if (!TypeFormatParser::Parse(Tokenizer::Tokenize(Text("Wildcard[1]")), buffer, error, true))
                {
                    --_depth;
                    return Fail("Cannot construct runtime Array fallback buffer metadata.");
                }
                Text constructor;
                if (!SelectConstructor(*instance, buffer, constructor))
                {
                    --_depth;
                    return false;
                }
            }
        }
        --_depth;
        return okay;
    }
    bool ValueOperations(const TypeInfo& input, const IContainer* scope)
    {
        const auto type = FunctionLookup(_source, scope).ResolveType(input);
        IContainer* owner =
            type.SymbolId ? const_cast<IContainer*>(reinterpret_cast<const IContainer*>(type.SymbolId)) : nullptr;
        if (!owner)
            for (const auto& anchor : _source.Anchors)
                if (auto* container = dynamic_cast<IContainer*>(anchor.Get()))
                    if (container->Name.Equals(type.Name))
                    {
                        owner = container;
                        break;
                    }
        if (!owner)
        {
            Text declaration("library ");
            declaration.Append(type.Name);
            declaration.Append(" {} ");
            Source parsed;
            parsed.Parshe(declaration);
            if (parsed.HasErrors() || parsed.Anchors.Count() != 1)
                return Fail("Cannot declare compiler value operations for element type.");
            _source.Anchors.Add(parsed.Anchors[0]);
            owner = static_cast<IContainer*>(parsed.Anchors[0].Get());
        }
        // Generated lifecycle nodes are actual members of the type. Never add a
        // synthetic namespace or intercept a spelling such as T.Value.Copy.
        const auto add = [&](const Text& declaration, IContainer::ValueOperation operation) -> bool
        {
            Source parsed;
            parsed.Parshe(declaration);
            if (parsed.HasErrors() || parsed.Anchors.Count() != 1)
                return Fail("Cannot declare type lifecycle node.");
            auto* node = static_cast<IContainer*>(parsed.Anchors[0].Get());
            node->CompilerValueOperation = operation;
            node->CompilerValueType = type;
            node->IsClosedTemplateInstance = true;
            owner->Declarations.Add(parsed.Anchors[0]);
            owner->Members.Add(parsed.Anchors[0]);
            return true;
        };
        const auto exists = [&](const char* name) -> bool
        {
            for (const auto& member : owner->Declarations)
                if (static_cast<IContainer*>(member.Get())->Name.Equals(Text(name)))
                    return true;
            for (const auto& anchor : _source.Anchors)
                if (const auto* other = dynamic_cast<const IContainer*>(anchor.Get()))
                    if (DeclarationNames::Qualified(&_source, *other).Equals(type.Name))
                        for (const auto& member : other->Declarations)
                            if (static_cast<IContainer*>(member.Get())->Name.Equals(Text(name)))
                                return true;
            return false;
        };
        const auto typed = owner->IsSyntheticFormat ? owner->Name : Spelling(type);
        if (!exists("SizeOf") &&
            !add(Text("asm SizeOf(out ulong value) pure {ret;}"), IContainer::ValueOperation::SizeOf))
            return false;
        if (!exists("GetReflection"))
        {
            Text declaration("asm GetReflection(in const ");
            declaration.Append(typed);
            declaration.Append("& value,out pointer type,out pointer data) pure {ret;}");
            if (!add(declaration, IContainer::ValueOperation::Reflection))
                return false;
        }
        if (!exists("Equles"))
        {
            Text declaration("asm Equles(in const ");
            declaration.Append(typed);
            declaration.Append("& A,in const ");
            declaration.Append(typed);
            declaration.Append("& B,out bool value) pure {ret;}");
            if (!add(declaration, IContainer::ValueOperation::Equals))
                return false;
        }
        if (type.Type != TypeInfo::Kind::Graph)
        {
            if (type.Type == TypeInfo::Kind::Struct && !exists("Make"))
            {
                Text declaration("asm Make(out ");
                declaration.Append(typed);
                declaration.Append(" value) pure {ret;}");
                if (!add(declaration, IContainer::ValueOperation::Make))
                    return false;
            }
            if (!exists("Copy"))
            {
                Text declaration("asm Copy(in ");
                declaration.Append(typed);
                declaration.Append("& this,in const ");
                declaration.Append(typed);
                declaration.Append("& source){ret;}");
                if (!add(declaration, IContainer::ValueOperation::Copy))
                    return false;
            }
            if (!exists("Destroy"))
            {
                Text declaration("asm Destroy(in ");
                declaration.Append(typed);
                declaration.Append("& this){ret;}");
                if (!add(declaration, IContainer::ValueOperation::Destroy))
                    return false;
            }
        }
        return true;
    }
    bool BufferExpression(const VariableDeclaration& field, TypeInfo& buffer)
    {
        if (!field.Default || field.Default->IsArray || field.Default->IsGroup)
            return false;
        Text error;
        if (TypeFormatParser::Parse(field.Default->Tokens, buffer, error, true))
            return buffer.IsArray();
        bool bracket = false, call = false;
        for (const auto& token : field.Default->Tokens)
        {
            bracket = bracket || Is(token, "[");
            call = call || Is(token, "(");
        }
        if (bracket && !call)
        {
            _error = Text("Invalid array construction shape: ");
            _error.Append(error);
        }
        return false;
    }
    bool SelectConstructor(IContainer& implementation, const TypeInfo& buffer, Text& name)
    {
        if (!buffer.Format)
            return Fail("Constructor buffer shape metadata is missing.");
        const auto& actual = buffer.Format->Nodes[buffer.Format->Root];
        size_t total = 0;
        if (!buffer.Format->FixedCount(buffer.Format->Root, total) || !actual.Dimensions.Count())
            return Fail("Constructor dimensions must be positive compile-time counts.");
        const auto element = buffer.Format->SubType(actual.Element);
        NodeDeclaration* chosen = nullptr;
        FunctionLookup::ArrayBindings captured;
        size_t best = SIZE_MAX;
        bool ambiguous = false;
        const size_t definitions = implementation.Declarations.Count();
        for (size_t n = 0; n < definitions; ++n)
        {
            auto* candidate = dynamic_cast<NodeDeclaration*>(implementation.Declarations[n].Get());
            if (!candidate || !candidate->Name.Equals(Text("Make")) || candidate->Pins.Count() != 1)
                continue;
            const auto* pin = candidate->GetPin(0);
            if (pin->Flow != VariableDeclaration::Direction::In || !pin->IsConst || !pin->DeclaredType.IsArray())
                continue;
            TypeInfo expected = pin->DeclaredType;
            if (expected.Format)
                expected = expected.Format->SubType(expected.Format->Nodes[expected.Format->Root].Element);
            else
                expected.ArrayShape.Clear();
            if (expected.Format)
            {
                auto tree = VEUtils::SharedObject<TypeFormat>(new TypeFormat(*expected.Format));
                for (auto& node : tree->Nodes)
                    if (node.Form == TypeFormat::Kind::Array)
                    {
                        bool parameter = false;
                        for (const auto& dim : node.Dimensions)
                            parameter = parameter || dim.IsParameter;
                        if (parameter)
                            node.Dimensions.Clear();
                    }
                tree->Rebuild();
                expected = tree->Nodes[tree->Root].Type;
                expected.Format = tree;
            }
            if (!expected.Name.Equals(element.Name))
                continue;
            auto shape = Tokenizer::Tokenize(pin->DeclaredType.ArrayShape);
            VEUtils::Array<Tokenizer::Token> dims;
            for (const auto& token : shape)
                if (token.kind == Tokenizer::Token::Identifier || token.kind == Tokenizer::Token::Number)
                    dims.Add(token);
            if (dims.Count() && dims.Count() != 1 && dims.Count() != actual.Dimensions.Count())
                continue;
            FunctionLookup::ArrayBindings binding;
            bool valid = true;
            size_t literals = 0;
            for (size_t d = 0; d < dims.Count(); ++d)
            {
                const size_t value = dims.Count() == 1 ? total : size_t(actual.Dimensions[d].Value);
                if (dims[d].kind == Tokenizer::Token::Number)
                {
                    if (!dims[d].text.Equals(TypeFormat::Index(value)))
                        valid = false;
                    else
                        ++literals;
                    continue;
                }
                bool found = false;
                for (const auto& old : binding)
                    if (old.Name.Equals(dims[d].text))
                    {
                        if (old.Count != value)
                            valid = false;
                        found = true;
                    }
                if (!found)
                {
                    FunctionLookup::ArrayBinding capture;
                    capture.Name = dims[d].text;
                    capture.Count = value;
                    binding.Add(capture);
                }
            }
            if (!valid)
                continue;
            const size_t rank =
                !dims.Count() ? 2000
                              : (dims.Count() == actual.Dimensions.Count() ? 0 : 1000) + (dims.Count() - literals);
            if (rank < best)
            {
                best = rank;
                chosen = candidate;
                captured = binding;
                ambiguous = false;
            }
            else if (rank == best)
                ambiguous = true;
        }
        if (!chosen)
            return Fail("No Make constructor matches the buffer element type and dimension captures.");
        if (ambiguous)
            return Fail("Ambiguous Make dimension capture; capture names do not distinguish overloads.");
        Text key = chosen->Generate();
        key.Append(buffer.ArrayShape);
        name = TypeFormat::SyntheticName(key);
        name.Append("_Make");
        for (const auto& child : implementation.Declarations)
            if (static_cast<IContainer*>(child.Get())->Name.Equals(name))
                return true;
        Text error;
        auto specialized = FunctionLookup::SpecializeArrays(*chosen, captured, error);
        if (!specialized)
        {
            _error = error;
            return false;
        }
        auto* node = static_cast<NodeDeclaration*>(specialized.Get());
        node->Name = name;
        if (chosen->GetPin(0)->DeclaredType.ArrayShape.Equals(Text("[]")))
        {
            node->GetPin(0)->DeclaredType = buffer;
            node->GetPin(0)->TypeTokens = Tokenizer::Tokenize(Spelling(element));
            node->GetPin(0)->ArrayShape = Tokenizer::Tokenize(buffer.ArrayShape);
        }
        node->Build();
        node->IsClosedTemplateInstance = true;
        node->CompilerArrayConstructor = true;
        for (size_t p = 0; p < node->Pins.Count(); ++p)
            if (node->GetPin(p)->DeclaredType.IsArray())
            {
                auto* pin = node->GetPin(p);
                TypeInfo descriptor;
                Text descriptorError;
                if (!TypeFormatParser::Parse(
                        Tokenizer::Tokenize(Spelling(pin->DeclaredType)), descriptor, descriptorError, true))
                    return Fail("Cannot preserve captured buffer descriptor.");
                if (descriptor.Format)
                {
                    auto tree = VEUtils::SharedObject<TypeFormat>(new TypeFormat(*descriptor.Format));
                    for (size_t n = 0; n < tree->Nodes.Count(); ++n)
                        if (n != tree->Root && tree->Nodes[n].Form == TypeFormat::Kind::Array)
                        {
                            bool parameter = false;
                            for (const auto& dim : tree->Nodes[n].Dimensions)
                                parameter = parameter || dim.IsParameter;
                            if (parameter)
                                tree->Nodes[n].Dimensions.Clear();
                        }
                    tree->Rebuild();
                    descriptor = tree->Nodes[tree->Root].Type;
                    descriptor.Format = tree;
                }
                pin->DeclaredType = descriptor;
            }
        implementation.Declarations.Add(specialized);
        implementation.Members.Add(specialized);
        return true;
    }
    bool Field(VariableDeclaration& field, IContainer& owner)
    {
        TypeInfo buffer;
        bool hasBuffer = BufferExpression(field, buffer);
        Text selected;
        if (!_error.IsEmpty())
            return false;
        for (const auto& section : field.Attributes)
            for (const auto& attribute : section.Attributes)
                if (attribute.Name.Equals(Text("UseTemplate")))
                {
                    for (const auto& token : attribute.Arguments)
                        if (token.kind == Tokenizer::Token::Identifier && !token.text.Equals(Text("typeof")))
                        {
                            if (!selected.IsEmpty())
                                selected.Append(".");
                            selected.Append(token.text);
                        }
                }
        if (!selected.IsEmpty())
        {
            if (!field.DeclaredType.IsArray())
                return Fail("UseTemplate currently requires an array format.");
            if (field.DeclaredType.Format)
                buffer = field.DeclaredType;
            else
            {
                Text error;
                if (!TypeFormatParser::Parse(Tokenizer::Tokenize(Spelling(field.DeclaredType)), buffer, error, true))
                    return Fail("Invalid constructor buffer format.");
            }
            TemplateUse use;
            use.Name = selected;
            TemplateUse::Argument argument;
            const auto* definition = Definition(selected, &owner);
            argument.Type =
                definition && definition->TemplateParameters.Count() && definition->TemplateParameters[0].Type.IsArray()
                    ? buffer
                    : buffer.Format->SubType(buffer.Format->Nodes[buffer.Format->Root].Element);
            use.Arguments.Add(argument);
            Text name;
            if (!Instantiate(use, &owner, name))
                return false;
            field.DeclaredType = TypeInfo::FromName(name.CStr());
            hasBuffer = true;
        }
        else if (!Concrete(field.DeclaredType, &owner))
            return false;
        if (!hasBuffer && field.Default && (field.Default->IsArray || field.Default->IsGroup))
        {
            const auto resolved = FunctionLookup(_source, &owner).ResolveType(field.DeclaredType);
            if (resolved.Type == TypeInfo::Kind::Graph && resolved.SymbolId)
            {
                const auto* implementation = reinterpret_cast<const IContainer*>(resolved.SymbolId);
                if (implementation->CompilerLiteralExtension.IsArray())
                {
                    buffer = implementation->CompilerLiteralExtension;
                    if (!CompositeInitializer::Infer(buffer, field.Default.Get(), _error))
                        return false;
                    hasBuffer = true;
                }
            }
        }
        if (!hasBuffer)
        {
            const auto resolved = FunctionLookup(_source, &owner).ResolveType(field.DeclaredType);
            if (resolved.SymbolId && resolved.Type == TypeInfo::Kind::Graph)
            {
                const auto* implementation = reinterpret_cast<const IContainer*>(resolved.SymbolId);
                if (implementation->TemplateDefinition && implementation->ClosedTemplate &&
                    implementation->TemplateDefinition->TemplateParameters.Count() == 1 &&
                    implementation->TemplateDefinition->TemplateParameters[0].Type.IsArray() &&
                    !implementation->CompilerLiteralExtension.Name.IsEmpty())
                {
                    const auto& argument = implementation->ClosedTemplate->Arguments[0].Type;
                    size_t count = 0;
                    if (argument.Format && argument.Format->FixedCount(argument.Format->Root, count) && count)
                    {
                        buffer = argument;
                        hasBuffer = true;
                    }
                }
            }
        }
        if (hasBuffer)
        {
            if (!Concrete(buffer, &owner))
                return false;
            const auto resolved = FunctionLookup(_source, &owner).ResolveType(field.DeclaredType);
            if (resolved.Type != TypeInfo::Kind::Graph || !resolved.SymbolId)
                return Fail("An array buffer initializer requires a concrete graph implementation.");
            auto* implementation = const_cast<IContainer*>(reinterpret_cast<const IContainer*>(resolved.SymbolId));
            if (implementation->CompilerLiteralExtension.Name.IsEmpty())
                return Fail("Array construction requires an array-literal base on its implementation.");
            Text name;
            if (!SelectConstructor(*implementation, buffer, name))
                return false;
            auto construction =
                VEUtils::SharedObject<VariableDeclaration::Construction>(new VariableDeclaration::Construction());
            construction->BufferType = buffer;
            construction->ConstructorName = name;
            construction->StorageField = implementation->LiteralArrayField;
            if (field.Default && (field.Default->IsArray || field.Default->IsGroup))
                construction->Initializer = field.Default;
            field.Construct = construction;
            field.HasDefault = false;
            field.Default.Reset();
        }
        // Refresh only the compilation view's type spelling; editor text remains original.
        field.TypeTokens = Tokenizer::Tokenize(Spelling(field.DeclaredType));
        field.ArrayShape.Clear();
        return true;
    }
    bool ConcreteBases(IContainer& owner)
    {
        const auto tokens = Tokenizer::Tokenize(owner.Generate());
        size_t colon = SIZE_MAX, body = SIZE_MAX;
        int square = 0, angle = 0;
        for (size_t n = 0; n < tokens.Count(); ++n)
        {
            if (Is(tokens[n], "["))
                ++square;
            else if (Is(tokens[n], "]"))
                --square;
            if (square)
                continue;
            if (Is(tokens[n], "<"))
                ++angle;
            else if (Is(tokens[n], ">"))
                --angle;
            if (!angle && Is(tokens[n], ":"))
                colon = n;
            if (!angle && Is(tokens[n], "{"))
            {
                body = n;
                break;
            }
        }
        if (colon == SIZE_MAX || body == SIZE_MAX)
            return true;
        Text bases;
        bool changed = false;
        for (size_t first = Skip(tokens, colon + 1); first < body;)
        {
            size_t end = first;
            int depth = 0, brackets = 0;
            while (end < body)
            {
                if (Is(tokens[end], "<"))
                    ++depth;
                else if (Is(tokens[end], ">"))
                    --depth;
                if (Is(tokens[end], "["))
                    ++brackets;
                else if (Is(tokens[end], "]"))
                    --brackets;
                if (!depth && !brackets && Is(tokens[end], ","))
                    break;
                ++end;
            }
            auto spelling = Join(tokens, first, end);
            TypeInfo type;
            Text error;
            if (!TypeFormatParser::Parse(Tokenizer::Tokenize(spelling), type, error, true))
                return Fail("Invalid template base type.");
            if (type.Template)
            {
                if (!Concrete(type, &owner))
                    return false;
                spelling = Spelling(type);
                changed = true;
            }
            if (!bases.IsEmpty())
                bases.Append(", ");
            bases.Append(spelling);
            first = Skip(tokens, end + 1);
        }
        if (!changed)
            return true;
        Text text = Join(tokens, 0, colon + 1);
        text.Append(" ");
        text.Append(bases);
        text.Append(" ");
        text.Append(Join(tokens, body, tokens.Count()));
        Source parsed;
        parsed.Parshe(text);
        if (parsed.HasErrors() || parsed.Anchors.Count() != 1)
            return Fail("Cannot parse specialized base list.");
        auto* next = dynamic_cast<IContainer*>(parsed.Anchors[0].Get());
        if (!next)
            return Fail("Specialized base list lost its declaration.");
        SourceMetadata::Copy(owner, *next);
        owner.SetLines(next->GetLines());
        owner.Parshe();
        if (owner.HasErrors())
            return Fail("Cannot rebuild specialized base list.");
        SourceMetadata::Copy(*next, owner);
        return true;
    }
    bool Process(IContainer& owner)
    {
        if (owner.TemplateParameters.Count() || owner.GetKind() == IContainer::ContainerKind::Blueprint)
            return true;
        if (!ConcreteBases(owner) || !ExpandBlueprintMembers(owner))
            return false;
        bool nativeType = owner.NativeDescriptor || owner.NativeLayout.NativeSymbol;
        for (const auto& section : owner.Attributes)
            for (const auto& attribute : section.Attributes)
                if (attribute.Name.Equals(Text("NativeCppType")))
                    nativeType = true;
        if ((owner.GetKind() == IContainer::ContainerKind::Struct ||
             owner.GetKind() == IContainer::ContainerKind::Enum ||
             owner.GetKind() == IContainer::ContainerKind::Graph) &&
            !owner.IsCompilerDefault && !nativeType && !owner.IsSyntheticFormat)
        {
            auto type = FunctionLookup(_source, &owner)
                            .ResolveType(TypeInfo::FromName(DeclarationNames::Qualified(&_source, owner).CStr()));
            if (!ValueOperations(type, &owner))
                return false;
        }
        if (_blueprintIndex.Count() &&
            (owner.GetKind() == IContainer::ContainerKind::Graph ||
             owner.GetKind() == IContainer::ContainerKind::Library) &&
            !PrepareMacroBlueprintReceiver(owner))
            return false;
        if (owner.GetKind() == IContainer::ContainerKind::Macro &&
            MacroHasBlueprints(static_cast<const NodeDeclaration&>(owner)))
            return true;
        for (const auto& anchor : owner.Fields)
        {
            auto* field = static_cast<VariableDeclaration*>(anchor.Get());
            if (field->Type == VariableDeclaration::Kind::Parameter)
            {
                if (!Concrete(field->DeclaredType, &owner))
                    return false;
                if (owner.IsClosedTemplateInstance && field->DeclaredType.IsArray())
                {
                    TypeInfo descriptor;
                    Text error;
                    if (!TypeFormatParser::Parse(
                            Tokenizer::Tokenize(Spelling(field->DeclaredType)), descriptor, error, true))
                    {
                        _error = error;
                        return false;
                    }
                    field->DeclaredType = descriptor;
                }
                continue;
            }
            if (!Field(*field, owner))
                return false;
            if (field->Default)
            {
                const auto resolved = FunctionLookup(_source, &owner).ResolveType(field->DeclaredType);
                if (resolved.Type == TypeInfo::Kind::Struct && resolved.SymbolId)
                {
                    const auto* record =
                        dynamic_cast<const StructDeclaration*>(reinterpret_cast<const IContainer*>(resolved.SymbolId));
                    if (record && record->IsUnion)
                        return Fail(
                            "Union-containing values use default construction followed by explicit field writes.");
                }
            }
        }
        for (size_t n = 0; n < owner.Declarations.Count(); ++n)
            if (auto* child = dynamic_cast<IContainer*>(owner.Declarations[n].Get()))
            {
                if (owner.IsClosedTemplateInstance)
                    child->IsClosedTemplateInstance = true;
                if (!Process(*child))
                    return false;
            }
        return true;
    }
    TemplateExpander(Source& source, Text& error) : _source(source), _error(error)
    {
        ReindexBlueprints();
    }

public:
    static bool Needed(const Source& source)
    {
        const auto visit = [&](auto&& self, const Source::Anchor& anchor) -> bool
        {
            const auto* container = dynamic_cast<const IContainer*>(anchor.Get());
            if (!container)
                return false;
            if (container->GetKind() == IContainer::ContainerKind::Blueprint)
                return true;
            if ((container->GetKind() == IContainer::ContainerKind::Struct ||
                 container->GetKind() == IContainer::ContainerKind::Enum ||
                 container->GetKind() == IContainer::ContainerKind::Graph) &&
                !container->IsCompilerDefault && !container->NativeLayout.NativeSymbol && !source.TemplatesExpanded)
                return true;
            if (container->TemplateParameters.Count())
            {
                for (const auto& section : container->Attributes)
                    for (const auto& attribute : section.Attributes)
                        if (attribute.Name.Equals(Text("ArrayStorage")))
                            return true;
                return false;
            }
            for (const auto& field : container->Fields)
            {
                const auto* value = static_cast<const VariableDeclaration*>(field.Get());
                if (value->DeclaredType.Template)
                    return true;
                if (value->DeclaredType.Format)
                    for (const auto& node : value->DeclaredType.Format->Nodes)
                        if (node.Type.Template)
                            return true;
                for (const auto& section : value->Attributes)
                    for (const auto& attribute : section.Attributes)
                        if (attribute.Name.Equals(Text("UseTemplate")))
                            return true;
            }
            for (const auto& child : container->Declarations)
                if (self(self, child))
                    return true;
            return false;
        };
        for (const auto& anchor : source.Anchors)
            if (visit(visit, anchor))
                return true;
        return false;
    }
    static Result Expand(const Source& original)
    {
        Result result;
        result.SourceFile = VEUtils::SharedObject<Source>(new Source());
        // Independent source files can each have a file-scoped namespace. Clone
        // declarations separately instead of reparsing their concatenated text.
        for (const auto& anchor : original.Anchors)
        {
            const auto* declaration = dynamic_cast<const IContainer*>(anchor.Get());
            if (!declaration)
            {
                result.SourceFile->Anchors.Add(anchor);
                continue;
            }
            Source parsed;
            parsed.Parshe(declaration->Generate());
            IContainer* clone = nullptr;
            Source::Anchor cloned;
            for (const auto& item : parsed.Anchors)
                if (auto* container = dynamic_cast<IContainer*>(item.Get()))
                {
                    if (clone)
                    {
                        result.Error = Text("Compilation clone produced multiple declarations.");
                        return result;
                    }
                    clone = container;
                    cloned = item;
                }
            if (parsed.HasErrors() || !clone)
            {
                result.Error = Text("Cannot parse the declaration compilation view.");
                return result;
            }
            SourceMetadata::Copy(*declaration, *clone);
            result.SourceFile->Anchors.Add(cloned);
        }
        result.SourceFile->GlobalAttributes = original.GlobalAttributes;
        result.SourceFile->Imports = original.Imports;
        result.SourceFile->FileNamespace = original.FileNamespace;
        result.SourceFile->FileUsings = original.FileUsings;
        result.SourceFile->BindGenerated = original.BindGenerated;
        result.SourceFile->GeneratedContext = original.GeneratedContext;
        TemplateExpander expander(*result.SourceFile, result.Error);
        for (size_t n = 0; n < result.SourceFile->Anchors.Count(); ++n)
            if (auto* container = dynamic_cast<IContainer*>(result.SourceFile->Anchors[n].Get()))
                if (!expander.ExpandBlueprintMembers(*container))
                    return result;
        if (!expander.NormalizeBlueprintAliases())
            return result;
        if (!expander.PrepareMacroBlueprints())
            return result;
        for (size_t n = 0; n < result.SourceFile->Anchors.Count(); ++n)
            if (auto* container = dynamic_cast<IContainer*>(result.SourceFile->Anchors[n].Get()))
            {
                if (!expander.Process(*container))
                    return result;
            }

        const size_t count = result.SourceFile->Anchors.Count();
        for (size_t n = 0; n < count; ++n)
            if (auto* definition = dynamic_cast<IContainer*>(result.SourceFile->Anchors[n].Get()))
                if (definition->GetKind() != IContainer::ContainerKind::Blueprint &&
                    definition->TemplateParameters.Count() == 1 && definition->TemplateParameters[0].IsType &&
                    (definition->TemplateParameters[0].Type.IsWildcard() ||
                     definition->TemplateParameters[0].Type.IsArray()))
                {
                    bool array = false;
                    for (const auto& section : definition->Attributes)
                        for (const auto& attribute : section.Attributes)
                            if (attribute.Name.Equals(Text("ArrayStorage")))
                                array = true;
                    if (array)
                    {
                        TemplateUse use;
                        use.Name = DeclarationNames::Qualified(result.SourceFile.Get(), *definition);
                        Text name;
                        if (!expander.Instantiate(use, definition, name))
                            return result;
                    }
                }
        result.SourceFile->TemplatesExpanded = true;
        if (result.SourceFile->BindGenerated &&
            !result.SourceFile->BindGenerated(result.SourceFile->GeneratedContext, *result.SourceFile, result.Error))
            return result;
        result.Success = true;
        result.Changed = true;
        return result;
    }
};
