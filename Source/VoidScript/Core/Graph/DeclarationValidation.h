#pragma once
#include "Lookup.h"
#include "ExternalSignature.h"
#include "InitializerValidation.h"
#include <string>
#include <unordered_map>

// Validate facts that do not depend on template substitution. Unused generators
// still need real concrete types and declared values; calls on T stay dependent.
struct DeclarationValidation
{
    using Text = FunctionLookup::Text;
    using Strings = DeclarationNames::Strings;
    using Chain = DeclarationNames::Chain;
    struct Issue
    {
        Text Message, Token;
        const IContainer* Declaration = nullptr;
        const IContainer* PreviousDeclaration = nullptr;
    };
    static bool Validate(const Source& source, Issue& issue, VEUtils::Array<Issue>* issues = nullptr)
    {
        FunctionLookup::CompilationScope cache(source);
        const auto recover = [&]() -> bool
        {
            if (!issues)
                return false;
            issues->Add(issue);
            return true;
        };
        Strings blueprints, roots, globals, blueprintSites;
        std::unordered_map<std::string, const IContainer*> namedTypes;
        bool duplicateType = false;
        const auto nativeRecord = [](const IContainer& declaration)
        {
            for (const auto& section : declaration.Attributes)
                for (const auto& attribute : section.Attributes)
                    if (attribute.Name.Equals(Text("NativeCppType")))
                        return declaration.NativeCatalogue || declaration.IsCompilerDefault;
            return false;
        };
        const auto nativeCompanion = [](const IContainer& declaration)
        {
            if (declaration.GetKind() != IContainer::ContainerKind::Library ||
                (!declaration.NativeCatalogue && !declaration.IsCompilerDefault) ||
                declaration.Fields.Count() || !declaration.Declarations.Count())
                return false;
            for (const auto& child : declaration.Declarations)
            {
                const auto* node = dynamic_cast<const NodeDeclaration*>(child.Get());
                if (node == nullptr || !ExternalSignature::IsCpp(*node))
                    return false;
            }
            return true;
        };
        const auto add = [](Strings& values, const Text& value) { DeclarationNames::Add(values, value); };
        const auto index = [&](auto&& self, const Source::Anchor& anchor, const Text& prefix) -> void
        {
            const auto* container = dynamic_cast<const IContainer*>(anchor.Get());
            if (!container)
                return;
            const Text qualified = DeclarationNames::Qualify(*container, prefix);
            using Kind = IContainer::ContainerKind;
            const auto kind = container->GetKind();
            if ((kind == Kind::Graph || kind == Kind::Struct || kind == Kind::Interface ||
                 kind == Kind::Blueprint || kind == Kind::Library || kind == Kind::Enum) &&
                !container->Name.IsEmpty())
            {
                auto first = namedTypes.emplace(qualified.CStr(), container);
                const auto* previous = first.first->second;
                if (!first.second && nativeCompanion(*previous) && nativeRecord(*container))
                    first.first->second = container;
                else if (!first.second && previous != container &&
                         !(nativeRecord(*previous) && nativeCompanion(*container)) &&
                         (!duplicateType || issues))
                {
                    issue.Message = Text("Type name already declared: ");
                    issue.Message.Append(qualified);
                    issue.Token = container->Name;
                    issue.Declaration = container;
                    issue.PreviousDeclaration = first.first->second;
                    duplicateType = true;
                    recover();
                }
            }
            Text root;
            for (size_t n = 0; n < qualified.Length() && qualified[n] != '.'; ++n)
                root.Append(qualified[n]);
            add(roots, root);
            if (container->GetKind() == IContainer::ContainerKind::Blueprint)
                add(blueprints, qualified);
            if (const auto* library = dynamic_cast<const LibraryDeclaration*>(container))
                if (library->IsGlobal)
                    for (size_t n = 0; n < library->Fields.Count(); ++n)
                        add(globals, library->GetField(n)->Name);
            for (const auto& child : container->Declarations)
                self(self, child, qualified);
        };
        for (const auto& anchor : source.Anchors)
            index(index, anchor, Text());
        if (duplicateType)
            return false;
        const auto contains = [](const Strings& names, const Text& value)
        {
            for (const auto& name : names)
                if (name.Equals(value))
                    return true;
            return false;
        };
        const auto sites = [&](auto&& self, const Source::Anchor& anchor, const Text& prefix) -> void
        {
            const auto* container = dynamic_cast<const IContainer*>(anchor.Get());
            if (!container)
                return;
            const auto qualified = DeclarationNames::Qualify(*container, prefix);
            for (const auto& field : container->Fields)
            {
                const auto* variable = static_cast<const VariableDeclaration*>(field.Get());
                const auto& type = variable->DeclaredType;
                const auto name = type.Template ? type.Template->Name : type.Name;
                bool blueprint = contains(blueprints, name);
                for (const auto& scope : DeclarationNames::Scopes(source, container))
                    if (contains(blueprints, DeclarationNames::Join(scope, name)))
                        blueprint = true;
                for (const auto& scope : DeclarationNames::Imports(source, container))
                    if (contains(blueprints, DeclarationNames::Join(scope, name)))
                        blueprint = true;
                if (blueprint)
                    add(blueprintSites, DeclarationNames::Join(qualified, variable->Name));
            }
            for (const auto& child : container->Declarations)
                self(self, child, qualified);
        };
        for (const auto& anchor : source.Anchors)
            sites(sites, anchor, Text());
        const auto fail = [&](const char* message, const Text& token, const IContainer& owner) -> bool
        {
            issue.Message = Text(message);
            issue.Message.Append(token);
            if (token.IsEmpty())
            {
                issue.Message.Append(" (declaration ");
                issue.Message.Append(owner.Name);
                issue.Message.Append(")");
            }
            issue.Token = token;
            issue.Declaration = &owner;
            return false;
        };
        const auto unresolved = [&](const Text& name, const IContainer& owner) -> bool
        {
            fail("Cannot resolve type: ", name, owner);
            Text shortName = name;
            size_t dot = name.Length();
            while (dot && name[dot - 1] != '.')
                --dot;
            if (dot)
                shortName = name.Substring(dot);
            const IContainer* match = nullptr;
            Text qualifiedMatch;
            size_t count = 0;
            const auto search = [&](auto&& self, const Source::Anchor& anchor, const Text& prefix) -> void
            {
                const auto* declaration = dynamic_cast<const IContainer*>(anchor.Get());
                if (!declaration)
                    return;
                const auto qualified = DeclarationNames::Qualify(*declaration, prefix);
                if (declaration->Name.Equals(shortName) && declaration->GetKind() != IContainer::ContainerKind::Node &&
                    declaration->GetKind() != IContainer::ContainerKind::Assembly &&
                    declaration->GetKind() != IContainer::ContainerKind::Macro &&
                    declaration->GetKind() != IContainer::ContainerKind::Event)
                {
                    match = declaration;
                    qualifiedMatch = qualified;
                    ++count;
                }
                for (const auto& child : declaration->Declarations)
                    self(self, child, qualified);
            };
            for (const auto& anchor : source.Anchors)
                search(search, anchor, Text());
            if (count == 1 && match && !qualifiedMatch.Equals(name))
            {
                issue.Message.Append(". Found '");
                issue.Message.Append(qualifiedMatch);
                issue.Message.Append("'");
                if (qualifiedMatch.Equals(shortName))
                    issue.Message.Append(" in the global namespace");
                issue.Message.Append(".");
            }
            else
                issue.Message.Append(count > 1 ? ". Multiple declarations have this name; qualify or rename them."
                                               : ". No matching type declaration was found.");
            return false;
        };
        const auto visit =
            [&](auto&& self, const Source::Anchor& anchor, Chain chain, Strings parameters, bool dependent) -> bool
        {
            const auto* container = dynamic_cast<const IContainer*>(anchor.Get());
            if (!container)
                return true;
            if (container->IsCompilerDefault || container->NativeDescriptor)
                return true;
            chain.Add(container);
            dependent = dependent || container->TemplateParameters.Count() ||
                        container->GetKind() == IContainer::ContainerKind::Blueprint;
            if (const auto* node = dynamic_cast<const NodeDeclaration*>(container))
            {
                if (!node->HasValidExecutionPins())
                    return fail(
                        "Execution signature requires both input and output exec pins: ", node->Name, *container);
                if (node->IsPure && (node->GetExecPinCount(VariableDeclaration::Direction::In) ||
                                     node->GetExecPinCount(VariableDeclaration::Direction::Out)))
                    return fail("Pure nodes cannot declare exec pins: ", node->Name, *container);
                for (size_t n = 0; n < node->Pins.Count(); ++n)
                {
                    const auto* pin = node->GetPin(n);
                    if (!pin->DeclaredType.Name.Equals(Text("exec")))
                        continue;
                    if (pin->HasDefault || pin->IsReference || pin->IsConst)
                        return fail("Exec pins cannot have value defaults or reference/const qualifiers: ",
                                    pin->Name,
                                    *container);
                    if (pin->DeclaredType.ArrayShape.Length())
                        for (size_t i = 0; i < pin->DeclaredType.ArrayShape.Length(); ++i)
                            if (pin->DeclaredType.ArrayShape[i] == ',')
                                return fail("Exec arrays must be one-dimensional: ", pin->Name, *container);
                }
            }
            for (const auto& parameter : container->TemplateParameters)
            {
                add(parameters, parameter.Name);
                if (parameter.IsType && !parameter.Type.Template && !parameter.Type.Format &&
                    !parameter.Type.IsBuiltin() && !strchr(parameter.Type.Name.CStr(), '.') &&
                    FunctionLookup(source, container).ResolveType(parameter.Type).Type == TypeInfo::Kind::Unresolved)
                    add(parameters, parameter.Type.Name);
                if (parameter.Type.IsArray())
                {
                    add(parameters, parameter.Type.Name);
                    for (const auto& token : Tokenizer::Tokenize(parameter.Type.ArrayShape))
                        if (token.kind == Tokenizer::Token::Identifier)
                            add(parameters, token.text);
                }
            }
            FunctionLookup lookup(source, container);
            const auto blueprint = [&](const Text& name) -> bool
            {
                if (contains(blueprints, name))
                    return true;
                for (const auto& scope : DeclarationNames::Scopes(source, container))
                    if (contains(blueprints, DeclarationNames::Join(scope, name)))
                        return true;
                for (const auto& scope : DeclarationNames::Imports(source, container))
                    if (contains(blueprints, DeclarationNames::Join(scope, name)))
                        return true;
                return false;
            };
            const auto libraryType = [&](Text name, const IContainer* scope) -> Text
            {
                for (size_t depth = 0; depth < 64; ++depth)
                {
                    const IContainer* declaration = nullptr; size_t matches = 0;
                    if (!FunctionLookup::CachedContainer(source,name,scope,declaration,matches) || matches != 1 || !declaration) return Text();
                    if (declaration->GetKind() == IContainer::ContainerKind::Library)
                        return DeclarationNames::Qualified(&source,*declaration);
                    if (declaration->TypeAliasTarget.Name.IsEmpty()) return Text();
                    name = declaration->TypeAliasTarget.Name; scope = declaration;
                }
                return Text();
            };
            const auto type = [&](auto&& resolve, const TypeInfo& input) -> bool
            {
                const auto library = libraryType(input.Template ? input.Template->Name : input.Name, container);
                if (!library.IsEmpty() && !contains(parameters,input.Name))
                {
                    fail("Library is a static scope and cannot be used as a value type: ",library,*container);
                    issue.Token = input.Name;
                    return false;
                }
                if (input.Template)
                {
                    TypeInfo base = TypeInfo::FromName(input.Template->Name.CStr()), resolved;
                    Text error;
                    if (blueprint(base.Name) && input.IsArray())
                        return fail(
                            "Blueprints expand into their owner and cannot be stored as array elements. Use a graph or struct for values: ",
                            base.Name,
                            *container);
                    if (!contains(parameters, base.Name) && !blueprint(base.Name) &&
                        !lookup.TryResolveType(base, resolved, error, container))
                        return unresolved(base.Name, *container);
                    for (const auto& argument : input.Template->Arguments)
                        if (argument.IsType && !resolve(resolve, argument.Type))
                            return false;
                    return true;
                }
                if (input.Format)
                {
                    for (const auto& node : input.Format->Nodes)
                        if (node.Form == TypeFormat::Kind::Named && !resolve(resolve, node.Type))
                            return false;
                    return true;
                }
                if (input.IsBuiltin() || input.IsGenericCategory() || input.SymbolId || input.Name.Equals(Text("exec")))
                    return true;
                if (contains(parameters, input.Name) || blueprint(input.Name))
                    return true;
                for (const auto& site : blueprintSites)
                    if (input.Name.Length() > site.Length() && input.Name[site.Length()] == '.' &&
                        input.Name.Substring(0, site.Length()).Equals(site))
                        return true;
                TypeInfo resolved;
                Text error;
                return lookup.TryResolveType(input, resolved, error, container) || unresolved(input.Name, *container);
            };
            for (const auto& parameter : container->TemplateParameters)
                if (!type(type, parameter.Type) && !recover())
                    return false;
            VEUtils::Array<unsigned char> invalidFields;
            invalidFields.Resize(container->Fields.Count());
            for (size_t n = 0; n < container->Fields.Count(); ++n)
                if (!type(type, container->GetField(n)->DeclaredType))
                {
                    issue.Message.Append(" Field: ");
                    issue.Message.Append(DeclarationNames::Join(DeclarationNames::Qualified(&source, *container),
                                                                container->GetField(n)->Name));
                    issue.Message.Append(".");
                    invalidFields[n] = 1;
                    if (!recover())
                        return false;
                }
            for (size_t n = 0; n < container->Fields.Count(); ++n)
            {
                if (invalidFields[n])
                    continue; // An unresolved type cannot give useful initializer diagnostics.
                const auto* field = container->GetField(n);
                Text error;
                if (!InitializerValidation::Check(source, *container, *field, dependent, error))
                {
                    issue.Message = Text("Initializer of '");
                    issue.Message.Append(field->Name);
                    issue.Message.Append("': ");
                    issue.Message.Append(error);
                    issue.Token = field->Name;
                    issue.Declaration = container;
                    if (!recover())
                        return false;
                }
            }
            for (const auto& propertyAnchor : container->Properties)
                if (const auto* property = dynamic_cast<const PropertyDeclaration*>(propertyAnchor.Get()))
                    if (!type(type, property->DeclaredType) && !recover())
                        return false;
            bool generator = false;
            for (const auto* owner : chain)
                if (owner->GetKind() == IContainer::ContainerKind::Blueprint)
                    generator = true;
            if (dependent && generator)
                if (const auto* node = dynamic_cast<const NodeDeclaration*>(container))
                    if (node->Type == NodeDeclaration::Node)
                    {
                        Strings values = parameters;
                        if (node->NeedsImplicitExecutionPins())
                        {
                            add(values, Text("execute"));
                            add(values, Text("then"));
                        }
                        const auto members = [&](auto&& recurse, const IContainer& owner, size_t depth) -> void
                        {
                            if (depth > 64)
                                return; // Recursive bases are rejected by expansion.
                            for (size_t n = 0; n < owner.Fields.Count(); ++n)
                                add(values, owner.GetField(n)->Name);
                            for (const auto& child : owner.Declarations)
                                if (const auto* member = dynamic_cast<const IContainer*>(child.Get()))
                                    add(values, member->Name);
                            for (const auto& child : owner.Properties)
                                if (const auto* field = dynamic_cast<const VariableDeclaration*>(child.Get()))
                                    add(values, field->Name);
                            for (const auto& name : DeclarationNames::BaseNames(owner))
                            {
                                Strings candidates;
                                candidates.Add(name);
                                for (const auto& prefix : DeclarationNames::Scopes(source, &owner))
                                    add(candidates, DeclarationNames::Join(prefix, name));
                                for (const auto& prefix : DeclarationNames::Imports(source, &owner))
                                    add(candidates, DeclarationNames::Join(prefix, name));
                                const auto visitBase =
                                    [&](auto&& search, const Source::Anchor& anchor, const Text& prefix) -> void
                                {
                                    const auto* declaration = dynamic_cast<const IContainer*>(anchor.Get());
                                    if (!declaration)
                                        return;
                                    const Text qualified = DeclarationNames::Qualify(*declaration, prefix);
                                    if (contains(candidates, qualified))
                                        recurse(recurse, *declaration, depth + 1);
                                    for (const auto& child : declaration->Declarations)
                                        search(search, child, qualified);
                                };
                                for (const auto& anchor : source.Anchors)
                                    visitBase(visitBase, anchor, Text());
                            }
                        };
                        for (const auto* owner : chain)
                            members(members, *owner, 0);
                        const auto raw = Tokenizer::Tokenize(node->Generate());
                        decltype(Tokenizer::Tokenize(Text())) tokens;
                        for (const auto& token : raw)
                            if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                                tokens.Add(token);
                        const auto close = [&](size_t first, const char* open, const char* end) -> size_t
                        {
                            int depth = 1;
                            for (size_t n = first + 1; n < tokens.Count(); ++n)
                            {
                                if (tokens[n].text.Equals(Text(open)))
                                    ++depth;
                                else if (tokens[n].text.Equals(Text(end)) && !--depth)
                                    return n + 1;
                            }
                            return tokens.Count();
                        };
                        for (size_t n = 0; n + 2 < tokens.Count(); ++n)
                            if (tokens[n].text.Equals(Text("node")) &&
                                tokens[n + 1].kind == Tokenizer::Token::Identifier &&
                                tokens[n + 2].text.Equals(Text("=")))
                                add(values, tokens[n + 1].text);
                        // Array extents introduce compile-time count names, as in exec[Count].
                        for (size_t n = 0; n < node->Fields.Count(); ++n)
                            for (const auto& token : Tokenizer::Tokenize(node->GetField(n)->DeclaredType.ArrayShape))
                                if (token.kind == Tokenizer::Token::Identifier)
                                    add(values, token.text);
                        size_t first = 0;
                        while (first < tokens.Count())
                        {
                            if (tokens[first].text.Equals(Text("(")))
                            {
                                first = close(first, "(", ")");
                                continue;
                            }
                            if (tokens[first].text.Equals(Text("[")))
                            {
                                first = close(first, "[", "]");
                                continue;
                            }
                            if (tokens[first].text.Equals(Text("{")))
                                break;
                            ++first;
                        }
                        for (size_t n = first + 1; n < tokens.Count(); ++n)
                        {
                            const auto& token = tokens[n];
                            if (token.text.Equals(Text("local")) && n + 1 < tokens.Count() &&
                                tokens[n + 1].text.Equals(Text("{")))
                            {
                                n = close(n + 1, "{", "}") - 1;
                                continue;
                            }
                            if (token.text.Equals(Text("[")))
                            {
                                n = close(n, "[", "]") - 1;
                                continue;
                            }
                            if (token.kind != Tokenizer::Token::Identifier)
                                continue;
                            if (n && tokens[n - 1].text.Equals(Text(".")))
                                continue;
                            if (n + 1 < tokens.Count() &&
                                (tokens[n + 1].text.Equals(Text("(")) || tokens[n + 1].text.Equals(Text(":"))))
                                continue;
                            const auto& name = token.text;
                            if (n && tokens[n - 1].kind == Tokenizer::Token::Number &&
                                tokens[n - 1].line == token.line &&
                                size_t(tokens[n - 1].col) + tokens[n - 1].text.Length() == size_t(token.col))
                            {
                                Text literal = tokens[n - 1].text;
                                literal.Append(name);
                                TypeInfo numeric;
                                if (AssemblyValidator::TryLiteralType(literal, numeric))
                                    continue;
                            }
                            if ((name.Equals(Text("u8")) || name.Equals(Text("u"))) && n + 1 < tokens.Count() &&
                                (tokens[n + 1].kind == Tokenizer::Token::String ||
                                 tokens[n + 1].kind == Tokenizer::Token::Character))
                                continue;
                            if (name.Equals(Text("this")) || name.Equals(Text("base")) || name.Equals(Text("node")) ||
                                name.Equals(Text("return")) || name.Equals(Text("goto")) || name.Equals(Text("true")) ||
                                name.Equals(Text("false")) || name.Equals(Text("null")) || name.Equals(Text("typeof")))
                                continue;
                            if (contains(values, name) || contains(globals, name) || contains(roots, name))
                                continue;
                            TypeInfo resolved;
                            Text error;
                            if (lookup.TryResolveType(TypeInfo::FromName(name.CStr()), resolved, error, container))
                                continue;
                            return fail("Unknown value or field: ", name, *container);
                        }
                    }
            for (const auto& child : container->Declarations)
                if (!self(self, child, chain, parameters, dependent) && !recover())
                    return false;
            for (const auto& child : container->Properties)
                if (const auto* property = dynamic_cast<const PropertyDeclaration*>(child.Get()))
                {
                    if (property->Getter && !self(self, property->Getter, chain, parameters, dependent) && !recover())
                        return false;
                    if (property->Setter && !self(self, property->Setter, chain, parameters, dependent) && !recover())
                        return false;
                }
            return true;
        };
        for (const auto& anchor : source.Anchors)
            if (!visit(visit, anchor, Chain(), Strings(), false) && !recover())
                return false;
        return !issues || issues->Count() == 0;
    }
};
