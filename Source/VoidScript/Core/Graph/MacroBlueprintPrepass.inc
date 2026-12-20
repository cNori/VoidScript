// Plan blueprint-bearing macro placements before evaluating any macro body.
// A placement emits ordinary receiver members and a private macro declaration;
// the normal macro lowerer then consumes that declaration without a generator.
struct MacroBlueprintSite
{
    size_t First = 0, End = 0;
    TemplateUse Use;
    Text Name;
    const IContainer* Definition = nullptr;
};
VEUtils::Array<const NodeDeclaration*> _macroBlueprintProbe, _macroBlueprintActive;
struct MacroBlueprintNeed
{
    const NodeDeclaration* Declaration;
    bool Needed;
};
VEUtils::Array<MacroBlueprintNeed> _macroBlueprintNeeds;
size_t _macroBlueprintSerial = 0;
static size_t BlueprintBody(const TypeFormat::Tokens& tokens)
{
    int round = 0, square = 0;
    for (size_t n = 0; n < tokens.Count(); ++n)
    {
        if (Is(tokens[n], "("))
            ++round;
        else if (Is(tokens[n], ")"))
            --round;
        else if (Is(tokens[n], "["))
            ++square;
        else if (Is(tokens[n], "]"))
            --square;
        else if (!round && !square && Is(tokens[n], "{"))
            return n + 1;
    }
    return tokens.Count();
}
static size_t BlueprintBraceEnd(const TypeFormat::Tokens& tokens, size_t open)
{
    size_t depth = 0;
    for (size_t n = open; n < tokens.Count(); ++n)
    {
        if (Is(tokens[n], "{"))
            ++depth;
        else if (Is(tokens[n], "}") && depth && !--depth)
            return n + 1;
    }
    return tokens.Count();
}
bool MacroBlueprintSites(const NodeDeclaration& macro, VEUtils::Array<MacroBlueprintSite>& sites)
{
    const auto tokens = Tokenizer::Tokenize(macro.Generate());
    for (size_t n = BlueprintBody(tokens); n < tokens.Count(); ++n)
    {
        if (Is(tokens[n], "blueprint"))
        {
            size_t open = n;
            while (open < tokens.Count() && !Is(tokens[open], "{"))
                ++open;
            n = BlueprintBraceEnd(tokens, open) - 1;
            continue;
        }
        if (tokens[n].kind != Tokenizer::Token::Identifier)
            continue;
        size_t end = n + 1;
        Text name = tokens[n].text;
        while (true)
        {
            const size_t dot = Skip(tokens, end), part = Skip(tokens, dot + 1);
            if (dot >= tokens.Count() || !Is(tokens[dot], ".") || part >= tokens.Count() ||
                tokens[part].kind != Tokenizer::Token::Identifier)
                break;
            name.Append(".");
            name.Append(tokens[part].text);
            end = part + 1;
        }
        const auto* definition = FindBlueprint(name, &macro);
        if (!definition)
        {
            if (_error.Length())
                return false;
            continue;
        }
        end = Skip(tokens, end);
        if (end < tokens.Count() && Is(tokens[end], "<"))
        {
            end = AngleEnd(tokens, end);
            if (end == SIZE_MAX)
                return Fail("Unclosed blueprint arguments in macro.");
        }
        const size_t variable = Skip(tokens, end);
        if (variable >= tokens.Count() || tokens[variable].kind != Tokenizer::Token::Identifier)
            continue;
        size_t finish = Skip(tokens, variable + 1);
        if (finish >= tokens.Count() || (!Is(tokens[finish], ";") && !Is(tokens[finish], "=")))
            continue;
        while (finish < tokens.Count() && !Is(tokens[finish], ";"))
            ++finish;
        if (finish == tokens.Count())
            return Fail("Expected ';' after macro blueprint declaration.");
        Text declaration("graph __BlueprintSite { ");
        declaration.Append(Join(tokens, n, finish + 1));
        declaration.Append(" }");
        Source parsed;
        parsed.Parshe(declaration);
        if (parsed.HasErrors() || parsed.Anchors.Count() != 1)
            return Fail("Invalid macro blueprint declaration.");
        const auto* container = static_cast<const IContainer*>(parsed.Anchors[0].Get());
        if (container->Fields.Count() != 1)
            return Fail("Invalid macro blueprint placement.");
        const auto* field = container->GetField(0);
        if (field->HasDefault || field->Default)
            return Fail("Blueprint declarations cannot have a default value or initializer.");
        MacroBlueprintSite site;
        site.First = n;
        site.End = finish + 1;
        site.Name = tokens[variable].text;
        site.Definition = definition;
        if (field->DeclaredType.Template)
            site.Use = *field->DeclaredType.Template;
        else
            site.Use.Name = field->DeclaredType.Name;
        for (const auto& old : sites)
            if (old.Name.Equals(site.Name))
                return Fail("Macro blueprint placements require distinct local names.");
        sites.Add(site);
        n = finish;
    }
    return true;
}
FunctionLookup::Candidates MacroBlueprintCalls(const TypeFormat::Tokens& tokens,
                                               size_t at,
                                               const IContainer* scope,
                                               size_t& end)
{
    FunctionLookup::Candidates result;
    end = at + 1;
    if (tokens[at].kind != Tokenizer::Token::Identifier)
        return result;
    Text name = tokens[at].text;
    while (true)
    {
        const size_t dot = Skip(tokens, end), part = Skip(tokens, dot + 1);
        if (dot >= tokens.Count() || !Is(tokens[dot], ".") || part >= tokens.Count() ||
            tokens[part].kind != Tokenizer::Token::Identifier)
            break;
        name.Append(".");
        name.Append(tokens[part].text);
        end = part + 1;
    }
    const size_t next = Skip(tokens, end);
    if (next >= tokens.Count() || !Is(tokens[next], "("))
        return result;
    for (const auto& candidate : FunctionLookup(_source, scope).Collect(name.CStr()))
        if (candidate.GetNode()->Type == NodeDeclaration::Macro)
            result.Add(candidate);
    return result;
}
bool MacroHasBlueprints(const NodeDeclaration& macro)
{
    if (!_blueprintIndex.Count())
        return false;
    for (const auto& cached : _macroBlueprintNeeds)
        if (cached.Declaration == &macro)
            return cached.Needed;
    const auto cache = [&](bool needed) -> bool
    {
        _macroBlueprintNeeds.Add(MacroBlueprintNeed{&macro, needed});
        return needed;
    };
    VEUtils::Array<MacroBlueprintSite> sites;
    if (!MacroBlueprintSites(macro, sites))
        return false;
    if (sites.Count())
        return cache(true);
    for (const auto& child : macro.Declarations)
        if (static_cast<const IContainer*>(child.Get())->GetKind() == IContainer::ContainerKind::Blueprint)
            return cache(true);
    for (const auto* active : _macroBlueprintProbe)
        if (active == &macro)
            return false;
    if (_macroBlueprintProbe.Count() >= 64)
    {
        Fail("Macro blueprint dependency depth exceeds 64 levels.");
        return false;
    }
    _macroBlueprintProbe.Add(&macro);
    struct Pop
    {
        VEUtils::Array<const NodeDeclaration*>& Values;
        ~Pop()
        {
            Values.RemoveAt(Values.Count() - 1);
        }
    } pop{_macroBlueprintProbe};
    const auto tokens = Tokenizer::Tokenize(macro.Generate());
    for (size_t n = BlueprintBody(tokens); n < tokens.Count(); ++n)
        if (tokens[n].kind == Tokenizer::Token::Identifier)
        {
            size_t end;
            const auto calls = MacroBlueprintCalls(tokens, n, &macro, end);
            for (const auto& call : calls)
                if (MacroHasBlueprints(*call.GetNode()))
                    return cache(true);
            if (_error.Length())
                return false;
            n = end - 1;
        }
    return cache(false);
}
bool PrepareMacroBlueprintCalls(Text& text, const IContainer* scope, IContainer& receiver, Text& generated)
{
    const auto tokens = Tokenizer::Tokenize(text);
    Text rewritten;
    const size_t body = BlueprintBody(tokens);
    for (size_t n = 0; n < tokens.Count(); ++n)
    {
        if (tokens[n].kind == Tokenizer::Token::EndOfFile)
            continue;
        if (n < body || tokens[n].kind != Tokenizer::Token::Identifier)
        {
            rewritten.Append(tokens[n].text);
            continue;
        }
        size_t end;
        const auto calls = MacroBlueprintCalls(tokens, n, scope, end);
        bool needed = false;
        for (const auto& call : calls)
            if (MacroHasBlueprints(*call.GetNode()))
                needed = true;
        if (_error.Length())
            return false;
        if (!needed)
        {
            rewritten.Append(Join(tokens, n, end));
            n = end - 1;
            continue;
        }
        Text cloneName("__blueprint_macro_");
        cloneName.Append(TypeFormat::Index(_macroBlueprintSerial++));
        for (const auto& candidate : calls)
        {
            const auto& macro = *candidate.GetNode();
            for (const auto* active : _macroBlueprintActive)
                if (active == &macro)
                    return Fail("Recursive blueprint-bearing macro expansion is not allowed.");
            if (_macroBlueprintActive.Count() >= 64)
                return Fail("Macro blueprint placement depth exceeds 64 levels.");
            _macroBlueprintActive.Add(&macro);
            Text clone;
            if (!PrepareMacroBlueprint(macro, receiver, cloneName, clone, generated))
                return false;
            _macroBlueprintActive.RemoveAt(_macroBlueprintActive.Count() - 1);
            generated.Append("\nprivate:\n");
            generated.Append(clone);
            generated.Append("\n");
        }
        rewritten.Append(cloneName);
        n = end - 1;
    }
    text = rewritten;
    return true;
}
bool PrepareMacroBlueprint(
    const NodeDeclaration& macro, IContainer& receiver, const Text& name, Text& clone, Text& generated)
{
    VEUtils::Array<MacroBlueprintSite> sites;
    if (!MacroBlueprintSites(macro, sites))
        return false;
    VEUtils::Array<BlueprintAlias> aliases;
    for (const auto& site : sites)
    {
        Text instance = name;
        instance.Append("_");
        instance.Append(site.Name);
        BlueprintAlias alias;
        Text members;
        if (!GenerateNamedBlueprint(site.Use, &receiver, *site.Definition, instance, members, alias))
            return false;
        alias.Name = site.Name;
        aliases.Add(alias);
        generated.Append("\nprivate:\n");
        generated.Append(members);
    }
    const auto tokens = Tokenizer::Tokenize(macro.Generate());
    const size_t body = BlueprintBody(tokens);
    bool renamed = false;
    for (size_t n = 0; n < tokens.Count(); ++n)
    {
        if (tokens[n].kind == Tokenizer::Token::EndOfFile)
            continue;
        bool skip = false;
        for (const auto& site : sites)
            if (n == site.First)
            {
                n = site.End - 1;
                skip = true;
                break;
            }
        if (skip)
            continue;
        if (n >= body && Is(tokens[n], "blueprint"))
        {
            size_t open = n;
            while (open < tokens.Count() && !Is(tokens[open], "{"))
                ++open;
            n = BlueprintBraceEnd(tokens, open) - 1;
            continue;
        }
        if (n < body && !renamed && Is(tokens[n], "macro"))
        {
            clone.Append(tokens[n].text);
            ++n;
            while (n < tokens.Count() && tokens[n].IsTrivia())
                clone.Append(tokens[n++].text);
            clone.Append(name);
            renamed = true;
            continue;
        }
        clone.Append(tokens[n].text);
    }
    clone = RewriteBlueprintAliases(clone, aliases, false);
    if (_error.Length())
        return false;
    return PrepareMacroBlueprintCalls(clone, &macro, receiver, generated);
}
bool PrepareMacroBlueprintReceiver(IContainer& receiver)
{
    if (receiver.TemplateParameters.Count() || receiver.GetKind() == IContainer::ContainerKind::Blueprint)
        return true;
    if (receiver.GetKind() != IContainer::ContainerKind::Graph &&
        receiver.GetKind() != IContainer::ContainerKind::Library)
    {
        for (const auto& child : receiver.Declarations)
            if (auto* c = dynamic_cast<IContainer*>(child.Get()))
                if (!PrepareMacroBlueprintReceiver(*c))
                    return false;
        return true;
    }
    for (size_t round = 0; round < 64; ++round)
    {
        struct Edit
        {
            const Source::IAnchor* Site;
            Text Body;
        };
        VEUtils::Array<Edit> edits;
        Text generated;
        for (const auto& child : receiver.Declarations)
            if (auto* node = dynamic_cast<NodeDeclaration*>(child.Get()))
                if (node->Type == NodeDeclaration::Node)
                {
                    Text text = node->Generate();
                    if (!PrepareMacroBlueprintCalls(text, node, receiver, generated))
                        return false;
                    if (!text.Equals(node->Generate()))
                        edits.Add(Edit{child.Get(), text});
                }
        if (!edits.Count())
            break;
        if (edits.Count())
        {
            Text text;
            for (const auto& line : receiver.GetLines())
            {
                bool replaced = false;
                if (line.Type == Source::Line::TypeKind::AnchorReference)
                    for (const auto& edit : edits)
                        if (line.Reference.Get() == edit.Site)
                        {
                            text.Append(edit.Body);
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
            auto tokens = Tokenizer::Tokenize(text);
            size_t last = tokens.Count();
            while (last && !Is(tokens[last - 1], "}"))
                --last;
            if (!last)
                return Fail("Missing receiving container body.");
            Text output = Join(tokens, 0, last - 1);
            output.Append(generated);
            output.Append(Join(tokens, last - 1, tokens.Count()));
            if (!ReparseBlueprintContainer(receiver, output) || !ExpandBlueprintMembers(receiver))
                return false;
        }
        if (round == 63)
            return Fail("Blueprint macro preparation exceeds 64 levels.");
    }
    for (const auto& child : receiver.Declarations)
        if (auto* c = dynamic_cast<IContainer*>(child.Get()))
            if (!dynamic_cast<NodeDeclaration*>(c) && !PrepareMacroBlueprintReceiver(*c))
                return false;
    return true;
}
bool PrepareMacroBlueprints()
{
    if (!_blueprintIndex.Count())
        return true;
    for (const auto& anchor : _source.Anchors)
        if (auto* c = dynamic_cast<IContainer*>(anchor.Get()))
            if (!PrepareMacroBlueprintReceiver(*c))
                return false;
    return NormalizeBlueprintAliases();
}
