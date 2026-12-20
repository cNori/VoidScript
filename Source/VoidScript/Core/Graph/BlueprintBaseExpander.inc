// A blueprint in a graph base list inserts its declarations and substitutes its
// own base list. It never becomes a runtime base or an extra data wrapper.
bool ExpandBlueprintBases(IContainer& owner)
{
    if (owner.GetKind() != IContainer::ContainerKind::Graph)
        return true;
    for (size_t round = 0; round < 64; ++round)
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
        Text bases, members;
        bool changed = false;
        struct BaseCall
        {
            Text Name, Target;
        };
        VEUtils::Array<BaseCall> calls;
        for (size_t start = Skip(tokens, colon + 1); start < body;)
        {
            size_t end = start;
            int depth = 0;
            while (end < body)
            {
                if (Is(tokens[end], "<"))
                    ++depth;
                else if (Is(tokens[end], ">"))
                    --depth;
                if (!depth && Is(tokens[end], ","))
                    break;
                ++end;
            }
            TypeInfo type;
            Text error;
            const Text spelling = Join(tokens, start, end);
            if (!TypeFormatParser::Parse(Tokenizer::Tokenize(spelling), type, error, true))
                return Fail("Invalid blueprint base type.");
            TemplateUse use;
            if (type.Template)
                use = *type.Template;
            else
                use.Name = type.Name;
            const auto* blueprint = FindBlueprint(use.Name, &owner);
            Text replacement = spelling;
            if (blueprint)
            {
                changed = true;
                BlueprintAlias alias;
                Text inserted;
                if (!GenerateNamedBlueprint(use, &owner, *blueprint, Text(), inserted, alias, true))
                    return false;
                Source parsed;
                Text wrapper("graph __BaseMembers { ");
                wrapper.Append(inserted);
                wrapper.Append(" }");
                parsed.Parshe(wrapper);
                if (parsed.HasErrors() || parsed.Anchors.Count() != 1)
                    return Fail("Cannot parse blueprint base members.");
                const auto* container = static_cast<const IContainer*>(parsed.Anchors[0].Get());
                for (const auto& item : container->Members)
                {
                    auto* method = dynamic_cast<NodeDeclaration*>(item.Get());
                    if (!method)
                    {
                        item->AppendTo(members);
                        continue;
                    }
                    const Text originalName = method->Name;
                    bool copy = false;
                    for (const auto& section : method->Attributes)
                        for (const auto& attr : section.Attributes)
                            if (attr.Name.Equals(Text("NativeCppCopyConstructor")))
                                copy = true;
                    if (copy && method->Pins.Count() == 1)
                    {
                        auto* pin = method->GetPin(0);
                        pin->DeclaredType = TypeInfo::FromName(DeclarationNames::Qualified(&_source, owner).CStr());
                        pin->TypeTokens = Tokenizer::Tokenize(pin->DeclaredType.Name);
                        method->Build();
                    }
                    Text hidden("__base_");
                    hidden.Append(BlueprintIdentifier(DeclarationNames::Qualified(&_source, *blueprint)));
                    hidden.Append("_");
                    hidden.Append(originalName);
                    bool known = false;
                    for (const auto& old : calls)
                        if (old.Name.Equals(originalName))
                        {
                            if (!old.Target.Equals(hidden))
                                return Fail("Ambiguous blueprint base member; qualify the base explicitly.");
                            known = true;
                        }
                    if (!known)
                        calls.Add(BaseCall{originalName, hidden});
                    bool overridden = false;
                    for (const auto& child : owner.Declarations)
                        if (const auto* local = dynamic_cast<const NodeDeclaration*>(child.Get()))
                            if (local->Name.Equals(originalName))
                                overridden = true;
                    if (!overridden)
                    {
                        members.Append("\npublic:\n");
                        method->AppendTo(members);
                    }
                    if (blueprint->CompilerLiteralExtension.IsArray() && originalName.Equals(Text("Make")))
                        _literalBindings.Add(
                            LiteralBinding{DeclarationNames::Qualified(&_source, owner), hidden, Text("base")});
                    method->Name = hidden;
                    method->Build();
                    members.Append("\nprivate:\n[BaseImplementation]\n");
                    method->AppendTo(members);
                }
                // A generator's native base remains an ordinary native graph
                // declaration, with its normal C++ class identity.
                replacement = alias.Bases;
            }
            else if (_error.Length())
                return false;
            if (replacement.Length())
            {
                if (bases.Length())
                    bases.Append(", ");
                bases.Append(replacement);
            }
            start = Skip(tokens, end + 1);
        }
        if (!changed)
            return true;
        Text text = Join(tokens, 0, colon);
        if (bases.Length())
        {
            text.Append(": ");
            text.Append(bases);
        }
        text.Append(" {\n");
        text.Append(members);
        text.Append("\npublic:\n");
        text.Append(Join(tokens, body + 1, tokens.Count()));
        // `base.Member(...)` is a statically selected implementation using
        // the current graph receiver. It never performs virtual redispatch.
        const auto bodyTokens = Tokenizer::Tokenize(text);
        Text rewritten;
        for (size_t n = 0; n < bodyTokens.Count(); ++n)
        {
            if (bodyTokens[n].kind == Tokenizer::Token::EndOfFile)
                continue;
            if (Is(bodyTokens[n], "base"))
            {
                const size_t dot = Skip(bodyTokens, n + 1), member = Skip(bodyTokens, dot + 1);
                if (dot < bodyTokens.Count() && Is(bodyTokens[dot], ".") && member < bodyTokens.Count())
                    for (const auto& call : calls)
                        if (call.Name.Equals(bodyTokens[member].text))
                        {
                            rewritten.Append(call.Target);
                            n = member;
                            break;
                        }
                if (n == member)
                    continue;
            }
            rewritten.Append(bodyTokens[n].text);
        }
        if (!ReparseBlueprintContainer(owner, rewritten))
            return false;
    }
    return Fail("Recursive blueprint base expansion exceeds 64 levels.");
}
