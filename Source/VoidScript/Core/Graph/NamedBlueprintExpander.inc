// Named blueprint declarations are compile-time insertion sites, never types.
struct BlueprintAlias
{
    Text Scope, Name, Prefix, Suffix, Bases;
};
VEUtils::Array<BlueprintAlias> _blueprintAliases;
struct LiteralBinding
{
    Text Owner, Node, Field;
};
VEUtils::Array<LiteralBinding> _literalBindings;
void BindLiteralMembers(IContainer& owner)
{
    const auto qualified = DeclarationNames::Qualified(&_source, owner);
    for (const auto& child : owner.Declarations)
        if (auto* node = dynamic_cast<IContainer*>(child.Get()))
            for (const auto& binding : _literalBindings)
                if (binding.Owner.Equals(qualified) && binding.Node.Equals(node->Name))
                    node->LiteralBaseField = binding.Field;
}
static Text BlueprintIdentifier(const Text& value)
{
    Text out;
    for (size_t n = 0; n < value.Length(); ++n)
    {
        const char c = value[n];
        if (VEUtils::IsLetterOrDigit(c) || c == '_')
            out.Append(&c, 1);
        else
            out.Append("_");
    }
    return out;
}
struct BlueprintEntry
{
    Text Name;
    const IContainer* Declaration = nullptr;
};
VEUtils::Array<BlueprintEntry> _blueprintIndex;
void ReindexBlueprints()
{
    _blueprintIndex.Clear();
    _macroBlueprintNeeds.Clear();
    const auto visit = [&](auto&& self, const Source::Anchor& anchor, const Text& parent) -> void
    {
        const auto* c = dynamic_cast<const IContainer*>(anchor.Get());
        if (!c)
            return;
        const Text path = DeclarationNames::Qualify(*c, parent);
        if (c->GetKind() == IContainer::ContainerKind::Blueprint)
        {
            if (!c->TypeAliasTarget.Name.IsEmpty()) return;
            _blueprintIndex.Add(BlueprintEntry{path, c});
            return;
        }
        for (const auto& child : c->Declarations)
            self(self, child, path);
    };
    for (const auto& anchor : _source.Anchors)
        visit(visit, anchor, Text());
}
const IContainer* FindBlueprint(const Text& name, const IContainer* scope)
{
    if (!_blueprintIndex.Count())
        return nullptr;
    VEUtils::Array<Text> candidates;
    candidates.Add(name);
    if (scope)
        for (const auto& prefix : DeclarationNames::Scopes(_source, scope))
            candidates.Add(DeclarationNames::Join(prefix, name));
    if (scope)
        for (const auto& prefix : DeclarationNames::Imports(_source, scope))
            candidates.Add(DeclarationNames::Join(prefix, name));
    const IContainer* found = nullptr;
    for (const auto& entry : _blueprintIndex)
        for (const auto& candidate : candidates)
            if (entry.Name.Equals(candidate))
            {
                if (found && found != entry.Declaration)
                {
                    _error = Text("Ambiguous blueprint generator.");
                    return nullptr;
                }
                found = entry.Declaration;
            }
    return found;
}
Text RewriteBlueprintAliases(const Text& text, const VEUtils::Array<BlueprintAlias>& aliases, bool qualified)
{
    Text result = text;
    for (size_t pass = 0; pass < 64; ++pass)
    {
        auto tokens = Tokenizer::Tokenize(result);
        Text out;
        bool changed = false;
        for (size_t at = 0; at < tokens.Count(); ++at)
        {
            bool done = false;
            if (tokens[at].kind == Tokenizer::Token::Identifier)
                for (const auto& alias : aliases)
                {
                    Text key = qualified ? DeclarationNames::Join(alias.Scope, alias.Name) : alias.Name;
                    auto pattern = Tokenizer::Tokenize(key);
                    size_t pos = at;
                    bool match = true;
                    for (const auto& piece : pattern)
                        if (!piece.IsTrivia() && piece.kind != Tokenizer::Token::EndOfFile)
                        {
                            pos = Skip(tokens, pos);
                            if (pos >= tokens.Count() || !tokens[pos].text.Equals(piece.text))
                            {
                                match = false;
                                break;
                            }
                            ++pos;
                        }
                    pos = Skip(tokens, pos);
                    if (!match || pos >= tokens.Count() || !Is(tokens[pos], "."))
                        continue;
                    const size_t member = Skip(tokens, pos + 1);
                    if (member >= tokens.Count() || tokens[member].kind != Tokenizer::Token::Identifier)
                        continue;
                    if (qualified && alias.Scope.Length())
                    {
                        out.Append(alias.Scope);
                        out.Append(".");
                    }
                    out.Append(alias.Prefix);
                    out.Append(tokens[member].text);
                    out.Append(alias.Suffix);
                    at = member;
                    done = changed = true;
                    break;
                }
            if (!done && tokens[at].kind != Tokenizer::Token::EndOfFile)
                out.Append(tokens[at].text);
        }
        result = out;
        if (!changed)
            return result;
    }
    _error = Text("Blueprint alias expansion exceeds 64 levels.");
    return Text();
}
bool GenerateNamedBlueprint(const TemplateUse& use,
                            const IContainer* scope,
                            const IContainer& definition,
                            const Text& instance,
                            Text& output,
                            BlueprintAlias& alias,
                            bool inherited = false)
{
    if (++_depth > 64)
    {
        --_depth;
        return Fail("Blueprint expansion exceeds 64 levels.");
    }
    struct DepthExit
    {
        size_t& Value;
        ~DepthExit()
        {
            --Value;
        }
    } exit{_depth};
    // Flatten blueprint bases before applying the named instance prefix.
    // Otherwise inherited fields/methods are omitted from the insertion site.
    bool blueprintBase = false;
    for (const auto& base : DeclarationNames::BaseNames(definition))
        if (FindBlueprint(base, &definition))
            blueprintBase = true;
    if (blueprintBase)
    {
        Text text;
        bool kind = false;
        for (const auto& token : Tokenizer::Tokenize(definition.Generate()))
        {
            if (token.kind == Tokenizer::Token::EndOfFile)
                continue;
            if (!kind && Is(token, "blueprint"))
            {
                text.Append("graph");
                kind = true;
            }
            else
                text.Append(token.text);
        }
        Source flattened;
        flattened.Parshe(text);
        if (flattened.HasErrors() || flattened.Anchors.Count() != 1)
            return Fail("Cannot prepare inherited blueprint members.");
        auto* owner = dynamic_cast<IContainer*>(flattened.Anchors[0].Get());
        if (!owner)
            return Fail("Invalid inherited blueprint container.");
        ContainerMetadata(definition, *owner);
        if (!ExpandBlueprintBases(*owner))
            return false;
        return GenerateNamedBlueprint(use, scope, *owner, instance, output, alias, inherited);
    }
    FunctionLookup::RestrictionBindings captures;
    VEUtils::Array<Text> values, nativeValues, replacements, nativeReplacements;
    const size_t count = definition.TemplateParameters.Count();
    const bool pack = count && definition.TemplateParameters[count - 1].IsPack;
    const size_t fixed = pack ? count - 1 : count;
    if (use.Arguments.Count() < fixed || (!pack && use.Arguments.Count() != fixed))
        return Fail("Blueprint argument count does not match declaration.");
    const auto nativeType = [&](const TypeInfo& input) -> Text
    {
        const auto t = FunctionLookup(_source, scope).ResolveType(input);
        switch (t.Type)
        {
        case TypeInfo::Kind::SignedByte:
            return Text("signed char");
        case TypeInfo::Kind::UnsignedByte:
            return Text("unsigned char");
        case TypeInfo::Kind::SignedShort:
            return Text("short");
        case TypeInfo::Kind::UnsignedShort:
            return Text("unsigned short");
        case TypeInfo::Kind::SignedInt:
            return Text("int");
        case TypeInfo::Kind::UnsignedInt:
            return Text("unsigned int");
        case TypeInfo::Kind::SignedLong:
            return Text("long long");
        case TypeInfo::Kind::UnsignedLong:
            return Text("unsigned long long");
        default:
            break;
        }
        if (t.SymbolId)
            for (const auto& section : reinterpret_cast<const IContainer*>(t.SymbolId)->Attributes)
                for (const auto& attribute : section.Attributes)
                    if (attribute.Name.Equals(Text("NativeCppType")))
                    {
                        Text value;
                        if (DeclarationNames::Read(attribute, value))
                            return value;
                    }
        return Spelling(t);
    };
    Text key = DeclarationNames::Qualified(&_source, definition);
    key.Append("<");
    for (size_t n = 0; n < use.Arguments.Count(); ++n)
    {
        const auto& formal = definition.TemplateParameters[n < fixed ? n : count - 1];
        const auto& argument = use.Arguments[n];
        if (formal.IsType != argument.IsType)
            return Fail("Blueprint argument must match its declared type/value parameter.");
        Text value, native;
        if (argument.IsType)
        {
            auto type = argument.Type;
            if (!Concrete(type, scope))
                return false;
            if (formal.Type.IsArray() && !type.IsArray())
            {
                Text array = Spelling(type);
                array.Append("[]");
                Text error;
                if (!TypeFormatParser::Parse(Tokenizer::Tokenize(array), type, error, true))
                {
                    _error = error;
                    return false;
                }
            }
            TypeInfo resolved;
            Text error;
            if (!FunctionLookup(_source, scope).TryResolveType(type, resolved, error))
            {
                _error = error;
                return false;
            }
            auto restriction = formal.Type;
            if ((!restriction.IsArray() && !Concrete(restriction, &definition)) ||
                !FunctionLookup(_source, &definition)
                     .AcceptsRestriction(restriction, resolved, _error, nullptr, &captures))
                return false;
            value = Spelling(resolved);
            if (formal.IsConst && formal.Type.IsArray() &&
                (value.Length() < 6 || !value.Substring(0, 6).Equals(Text("const "))))
            {
                Text text("const ");
                text.Append(value);
                value = text;
            }
            native = nativeType(resolved);
        }
        else
        {
            TypeInfo literal;
            if (!AssemblyValidator::TryLiteralType(argument.Value, literal) || !literal.IsInteger())
                return Fail("Blueprint value argument requires an integer literal.");
            value = argument.Value;
            native = value;
            uint64_t number = 0;
            size_t at = 0;
            unsigned base = 10;
            if (value.Length() > 2 && value[0] == '0' && (value[1] == 'x' || value[1] == 'X'))
            {
                base = 16;
                at = 2;
            }
            for (; at < value.Length(); ++at)
            {
                const char c = value[at];
                unsigned digit = c >= '0' && c <= '9'   ? unsigned(c - '0')
                                 : c >= 'a' && c <= 'f' ? unsigned(c - 'a' + 10)
                                 : c >= 'A' && c <= 'F' ? unsigned(c - 'A' + 10)
                                                        : 16;
                if (digit >= base)
                    break;
                if (number > (UINT64_MAX - digit) / base)
                    return Fail("Blueprint integer argument overflows.");
                number = number * base + digit;
            }
            const unsigned bits = formal.Type.BitWidth();
            uint64_t maximum = UINT64_MAX;
            if (bits < 64)
                maximum = (uint64_t(1) << (bits - (formal.Type.IsSignedInteger() ? 1 : 0))) - 1;
            else if (formal.Type.IsSignedInteger())
                maximum = INT64_MAX;
            if (number > maximum)
                return Fail("Blueprint integer argument is outside its declared type range.");
            value = TypeFormat::Index(size_t(number));
            native = value;
        }
        if (n)
            key.Append(",");
        key.Append(value);
        values.Add(value);
        nativeValues.Add(native);
    }
    key.Append(">");
    for (size_t n = 0; n < count; ++n)
    {
        Text joined, native;
        const size_t finish = definition.TemplateParameters[n].IsPack ? values.Count() : n + 1;
        for (size_t a = n; a < finish; ++a)
        {
            if (a > n)
            {
                joined.Append(", ");
                native.Append(", ");
            }
            joined.Append(values[a]);
            native.Append(nativeValues[a]);
        }
        replacements.Add(joined);
        nativeReplacements.Add(native);
    }
    const auto dots = [&](const TypeFormat::Tokens& tokens, size_t at) -> size_t
    {
        for (int n = 0; n < 3; ++n)
        {
            at = Skip(tokens, at);
            if (at >= tokens.Count() || !Is(tokens[at], "."))
                return SIZE_MAX;
            ++at;
        }
        return at;
    };
    const auto nativeString = [&](const Text& text) -> Text
    {
        Text result;
        auto tokens = Tokenizer::Tokenize(text);
        for (size_t at = 0; at < tokens.Count(); ++at)
        {
            bool done = false;
            if (tokens[at].kind == Tokenizer::Token::Identifier)
                for (size_t n = 0; n < count; ++n)
                    if (tokens[at].text.Equals(definition.TemplateParameters[n].Name))
                    {
                        size_t end = at + 1;
                        if (definition.TemplateParameters[n].IsPack)
                        {
                            end = dots(tokens, end);
                            if (end == SIZE_MAX)
                                break;
                        }
                        result.Append(nativeReplacements[n]);
                        at = end - 1;
                        done = true;
                        break;
                    }
            if (!done && tokens[at].kind != Tokenizer::Token::EndOfFile)
                result.Append(tokens[at].text);
        }
        return result;
    };

    alias.Scope = DeclarationNames::Qualified(&_source, *scope);
    alias.Name = instance;
    alias.Prefix = BlueprintIdentifier(DeclarationNames::Qualified(&_source, definition));
    for (const auto& value : values)
    {
        alias.Prefix.Append("_");
        alias.Prefix.Append(BlueprintIdentifier(value));
    }
    alias.Prefix.Append("_");
    alias.Suffix = Text("_");
    alias.Suffix.Append(instance);
    if (inherited)
    {
        alias.Prefix.Clear();
        alias.Suffix.Clear();
    }
    VEUtils::Array<Text> members;
    if (definition.CompilerLiteralExtension.IsArray())
        members.Add(Text("base"));
    for (const auto& field : definition.Fields)
        members.Add(static_cast<const VariableDeclaration*>(field.Get())->Name);
    for (const auto& property : definition.Properties)
        members.Add(static_cast<const PropertyDeclaration*>(property.Get())->Name);
    for (const auto& child : definition.Declarations)
        if (const auto* c = dynamic_cast<const IContainer*>(child.Get()))
        {
            bool known = false;
            for (const auto& name : members)
                if (name.Equals(c->Name))
                    known = true;
            if (!known)
                members.Add(c->Name);
        }
    for (const auto& member : members)
    {
        Text generated = alias.Prefix;
        generated.Append(member);
        generated.Append(alias.Suffix);
        for (const auto& field : scope->Fields)
            if (static_cast<const VariableDeclaration*>(field.Get())->Name.Equals(generated))
            {
                Fail("Blueprint generated member collides with an existing field: ");
                _error.Append(generated);
                _error.Append(" in ");
                _error.Append(scope->Name);
                return false;
            }
    }
    const auto replace = [&](const Text& text, const VEUtils::Array<Text>& shadowed) -> Text
    {
        Text result;
        auto tokens = Tokenizer::Tokenize(text);
        size_t brackets = 0;
        bool nativeAttribute = false;
        for (size_t at = 0; at < tokens.Count(); ++at)
        {
            const auto& token = tokens[at];
            if (token.kind == Tokenizer::Token::EndOfFile)
                continue;
            if (Is(token, "["))
                ++brackets;
            if (brackets && (Is(token, "NativeCppType") || Is(token, "External")))
                nativeAttribute = true;
            if (brackets && Is(token, "NativeCppHeader"))
                nativeAttribute = false;
            bool done = false;
            if (nativeAttribute && token.text.Length() > 1 && token.text[0] == '"')
            {
                result.Append("\"");
                result.Append(nativeString(token.text.Substring(1, token.text.Length() - 2)));
                result.Append("\"");
                done = true;
            }
            if (token.kind == Tokenizer::Token::Identifier)
            {
                for (size_t n = 0; n < count; ++n)
                    if (token.text.Equals(definition.TemplateParameters[n].Name))
                    {
                        size_t end = at + 1;
                        if (definition.TemplateParameters[n].IsPack)
                        {
                            const size_t dot = Skip(tokens, end), property = Skip(tokens, dot + 1);
                            if (dot < tokens.Count() && Is(tokens[dot], ".") && property < tokens.Count() &&
                                Is(tokens[property], "Count"))
                            {
                                result.Append(TypeFormat::Index(values.Count() - fixed));
                                result.Append("ul");
                                at = property;
                                done = true;
                                break;
                            }
                            end = dots(tokens, end);
                            if (end == SIZE_MAX)
                            {
                                _error = Text("Blueprint type pack requires '...' forwarding or '.Count'.");
                                return Text();
                            }
                        }
                        result.Append(replacements[n]);
                        at = end - 1;
                        done = true;
                        break;
                    }
                if (!done)
                    for (const auto& capture : captures)
                        if (token.text.Equals(capture.Name))
                        {
                            result.Append(capture.Value);
                            done = true;
                            break;
                        }
                if (!done)
                {
                    size_t previous = at;
                    while (previous && tokens[previous - 1].IsTrivia())
                        --previous;
                    const bool memberAccess = previous && Is(tokens[previous - 1], ".");
                    size_t receiver = previous ? previous - 1 : 0;
                    while (receiver && tokens[receiver - 1].IsTrivia())
                        --receiver;
                    const bool own = memberAccess && receiver && Is(tokens[receiver - 1], "this");
                    bool shadow = false;
                    for (const auto& name : shadowed)
                        if (name.Equals(token.text))
                            shadow = true;
                    if ((!memberAccess && !shadow) || own)
                        for (const auto& member : members)
                            if (member.Equals(token.text))
                            {
                                if (member.Equals(Text("base")) && !memberAccess &&
                                    scope->GetKind() == IContainer::ContainerKind::Graph)
                                    result.Append("this.");
                                result.Append(alias.Prefix);
                                result.Append(member);
                                result.Append(alias.Suffix);
                                done = true;
                                break;
                            }
                    if (!done && !memberAccess && !shadow)
                    {
                        const auto type =
                            FunctionLookup(_source, &definition).ResolveType(TypeInfo::FromName(token.text.CStr()));
                        if (type.SymbolId && !type.Name.Equals(token.text))
                        {
                            result.Append(type.Name);
                            done = true;
                        }
                    }
                }
            }
            if (!done)
                result.Append(token.text);
            if (Is(token, "]") && brackets && !--brackets)
                nativeAttribute = false;
        }
        return result;
    };
    const auto access = [](VariableDeclaration::Access a) -> Text
    {
        switch (a)
        {
        case VariableDeclaration::Access::Private:
            return Text("private:\n");
        case VariableDeclaration::Access::Protected:
            return Text("protected:\n");
        case VariableDeclaration::Access::Internal:
            return Text("internal:\n");
        default:
            return Text("public:\n");
        }
    };
    if (definition.CompilerLiteralExtension.IsArray())
    {
        VEUtils::Array<Text> shadowed;
        Text spelling = replace(Spelling(definition.CompilerLiteralExtension), shadowed);
        TypeInfo extension;
        Text error;
        if (!TypeFormatParser::Parse(Tokenizer::Tokenize(spelling), extension, error, true))
        {
            _error = error;
            return false;
        }
        auto tree = VEUtils::SharedObject<TypeFormat>(new TypeFormat(*extension.Format));
        for (size_t at = tree->Root;;)
        {
            tree->Nodes[at].ReadOnly = false;
            if (tree->Nodes[at].Form != TypeFormat::Kind::Array)
                break;
            at = tree->Nodes[at].Element;
        }
        for (auto& node : tree->Nodes)
            if (node.Form == TypeFormat::Kind::Array)
            {
                bool capture = false;
                for (const auto& dim : node.Dimensions)
                    capture = capture || dim.IsParameter;
                if (capture)
                    node.Dimensions.Clear();
            }
        tree->Rebuild();
        Text field = alias.Prefix;
        field.Append("base");
        field.Append(alias.Suffix);
        output.Append("private:\nconst ");
        output.Append(tree->Spelling(tree->Root));
        output.Append(" ");
        output.Append(field);
        output.Append(";\n");
        for (const auto& child : definition.Declarations)
            if (const auto* node = dynamic_cast<const NodeDeclaration*>(child.Get()))
                if (node->Name.Equals(Text("Make")) && node->Pins.Count() && node->GetPin(0)->DeclaredType.IsArray())
                {
                    Text callable = alias.Prefix;
                    callable.Append("Make");
                    callable.Append(alias.Suffix);
                    _literalBindings.Add(
                        LiteralBinding{DeclarationNames::Qualified(&_source, *scope), callable, field});
                }
    }
    // Propagate the base list of this already-flattened definition. Reading
    // the original blueprint again would reinsert inherited members twice.
    alias.Bases.Clear();
    if (!definition.CompilerLiteralExtension.IsArray())
    {
        bool bases = false;
        int brackets = 0, angles = 0;
        for (const auto& token : Tokenizer::Tokenize(definition.Generate()))
        {
            if (Is(token, "["))
                ++brackets;
            else if (Is(token, "]"))
                --brackets;
            if (brackets)
                continue;
            if (Is(token, "<"))
                ++angles;
            else if (Is(token, ">"))
                --angles;
            if (!angles && Is(token, "{"))
                break;
            if (!angles && Is(token, ":"))
            {
                bases = true;
                continue;
            }
            if (bases && token.kind != Tokenizer::Token::EndOfFile)
                alias.Bases.Append(token.text);
        }
        VEUtils::Array<Text> none;
        alias.Bases = replace(alias.Bases, none);
    }
    for (const auto& member : definition.Members)
    {
        VEUtils::Array<Text> shadowed;
        VariableDeclaration::Access visibility = VariableDeclaration::Access::Default;
        if (const auto* field = dynamic_cast<const VariableDeclaration*>(member.Get()))
            visibility = field->Accessibility;
        if (dynamic_cast<const PropertyDeclaration*>(member.Get()))
            shadowed.Add(Text("value"));
        if (const auto* c = dynamic_cast<const IContainer*>(member.Get()))
        {
            visibility = c->Accessibility;
            if (const auto* node = dynamic_cast<const NodeDeclaration*>(c))
                for (const auto& field : node->Fields)
                    shadowed.Add(static_cast<const VariableDeclaration*>(field.Get())->Name);
        }
        output.Append(access(visibility));
        output.Append(replace(member->Generate(), shadowed));
        output.Append("\n");
    }
    return !_error.Length();
}
bool ReparseBlueprintContainer(IContainer& owner, const Text& text)
{
    if (owner.Generate().Equals(text))
        return true;
    Source parsed;
    parsed.Parshe(text);
    IContainer* next = nullptr;
    for (const auto& a : parsed.Anchors)
        if (auto* c = dynamic_cast<IContainer*>(a.Get()))
        {
            if (next)
                return Fail("Blueprint produced multiple receiving containers.");
            next = c;
        }
    if (parsed.HasErrors() || !next)
    {
        _error = Text("Cannot parse declarations generated by a named blueprint.");
        if (Diagnostic::Count())
        {
            _error.Append(" ");
            _error.Append(Diagnostic::Get(Diagnostic::Count() - 1));
        }
        return false;
    }
    ContainerMetadata(owner, *next);
    owner.SetLines(next->GetLines());
    owner.Parshe();
    if (owner.HasErrors())
        return Fail("Cannot rebuild the receiving blueprint scope.");
    ContainerMetadata(*next, owner);
    BindLiteralMembers(owner);
    ReindexBlueprints();
    return true;
}
bool ExpandBlueprintMembers(IContainer& owner)
{
    if (!_blueprintIndex.Count() || owner.TemplateParameters.Count() ||
        owner.GetKind() == IContainer::ContainerKind::Blueprint || owner.GetKind() == IContainer::ContainerKind::Macro)
        return true;
    if (!ExpandBlueprintBases(owner))
        return false;
    for (size_t round = 0; round < 64; ++round)
    {
        struct Replacement
        {
            const Source::IAnchor* Site;
            Text Body;
        };
        VEUtils::Array<Replacement> replacements;
        VEUtils::Array<BlueprintAlias> aliases;
        for (const auto& field : owner.Fields)
        {
            const auto* variable = static_cast<const VariableDeclaration*>(field.Get());
            if (variable->DeclaredType.IsBuiltin() && !variable->DeclaredType.Template)
                continue;
            TemplateUse use;
            if (variable->DeclaredType.Template)
                use = *variable->DeclaredType.Template;
            else
                use.Name = variable->DeclaredType.Name;
            const auto* blueprint = FindBlueprint(use.Name, &owner);
            if (!blueprint)
            {
                if (_error.Length())
                    return false;
                continue;
            }
            if (variable->Type != VariableDeclaration::Kind::Field)
                return Fail("Blueprint expansion is a member declaration, not a node parameter or local value.");
            if (variable->HasDefault || variable->Default)
                return Fail("Blueprint declarations cannot have a default value or initializer.");
            if (variable->IsConst || variable->IsReference || variable->DeclaredType.IsArray())
                return Fail("Blueprint declarations have no runtime const/reference/array storage.");
            Replacement replacement;
            replacement.Site = field.Get();
            BlueprintAlias alias;
            if (!GenerateNamedBlueprint(use, &owner, *blueprint, variable->Name, replacement.Body, alias))
                return false;
            aliases.Add(alias);
            _blueprintAliases.Add(alias);
            replacements.Add(replacement);
        }
        if (!replacements.Count())
            break;
        Text text;
        for (const auto& line : owner.GetLines())
        {
            bool replaced = false;
            if (line.Type == Source::Line::TypeKind::AnchorReference)
                for (const auto& item : replacements)
                    if (line.Reference.Get() == item.Site)
                    {
                        text.Append(item.Body);
                        replaced = true;
                        break;
                    }
            if (!replaced)
            {
                if (line.Type == Source::Line::TypeKind::AnchorReference)
                    line.Reference->AppendTo(text);
                else
                {
                    Source::FileSegment segment;
                    segment.GetLines().Add(line);
                    segment.AppendTo(text);
                }
            }
        }
        text = RewriteBlueprintAliases(text, aliases, false);
        if (_error.Length() || !ReparseBlueprintContainer(owner, text))
            return false;
        for (const auto& alias : aliases)
        {
            IContainer::BlueprintMember member;
            member.Name = alias.Name;
            member.Prefix = alias.Prefix;
            member.Suffix = alias.Suffix;
            owner.BlueprintMembers.Add(member);
        }
        if (round == 63)
            return Fail("Recursive blueprint expansion exceeds 64 levels.");
    }
    for (const auto& child : owner.Declarations)
        if (auto* c = dynamic_cast<IContainer*>(child.Get()))
            if (!ExpandBlueprintMembers(*c))
                return false;
    return true;
}
bool NormalizeBlueprintAliases()
{
    if (!_blueprintAliases.Count())
        return true;
    for (const auto& anchor : _source.Anchors)
        if (auto* owner = dynamic_cast<IContainer*>(anchor.Get()))
            if (owner->GetKind() != IContainer::ContainerKind::Blueprint)
            {
                const Text text = RewriteBlueprintAliases(owner->Generate(), _blueprintAliases, true);
                if (_error.Length() || !ReparseBlueprintContainer(*owner, text))
                    return false;
            }
    return true;
}
