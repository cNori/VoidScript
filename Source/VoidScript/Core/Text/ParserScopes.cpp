#include "Internal/SourceParser.h"

auto Source::Parser::ValidateLocalScopes(size_t first, size_t end) -> void
{
    bool declared = false;
    for (size_t member = first; member < end;)
    {
        member = Skip(member);
        if (member >= end)
            break;
        const size_t open = Skip(member + 1);
        if (Is(member, "local") && Symbol(open, '{'))
        {
            if (declared)
                Report(
                    "Local field scope is already defined; put all local fields in a single local block in this scope.",
                    member);
            declared = true;
            member = _matches[open] + 1;
        }
        else if (Symbol(member, '{'))
        {
            const size_t close = _matches[member];
            ValidateLocalScopes(member + 1, close);
            member = close + 1;
        }
        else if (Symbol(member, '(') || Symbol(member, '['))
            member = _matches[member] + 1;
        else
            ++member;
    }
}

auto Source::Parser::ValidateHighLevelBody(size_t first, size_t end) -> void
{
    const auto previous = [&](size_t n) -> size_t
    {
        while (n > first)
        {
            --n;
            if (!_tokens[n].IsTrivia())
                return n;
        }
        return None;
    };
    for (size_t member = first; member < end;)
    {
        member = Skip(member);
        if (member >= end)
            break;
        const size_t next = Skip(member + 1);
        if (Is(member, "local") && Symbol(next, '{'))
        {
            member = _matches[next] + 1;
            continue;
        }
        if (Is(member, "blueprint"))
        {
            size_t keyword = member, finish = 0;
            IContainer::ContainerKind kind;
            if (FindDeclaration(member, keyword, finish, kind))
            {
                member = finish;
                continue;
            }
        }
        if (Symbol(member, '['))
        {
            const size_t before = previous(member);
            if (before == None || Symbol(before, '{') || Symbol(before, ';') || Symbol(before, '(') ||
                Symbol(before, ',') || Symbol(before, ':'))
            {
                member = _matches[member] + 1;
                continue;
            }
        }
        if (Symbol(member, '<'))
        {
            const size_t finish = AngleEnd(member), after = finish == None ? None : Skip(finish);
            if (finish != None && finish <= end && (Symbol(after, '(') || Symbol(after, '.')))
            {
                member = finish;
                continue;
            }
            Report("Operators are not supported in high-level code. Use explicit nodes.", member);
        }
        else if (Symbol(member, '>') || Is(member, "&") || Is(member, "?"))
            Report("Operators are not supported in high-level code. Use explicit nodes.", member);
        else if (Symbol(member, '='))
        {
            const size_t name = previous(member), keyword = name == None ? None : previous(name);
            if (name == None || keyword == None || _tokens[name].kind != Token::Identifier || !Is(keyword, "node"))
                Report(
                    "Assignment statements are not supported. Use an Assign node; '=' only initializes declarations.",
                    member);
        }
        else if (Is(member, "+") || Is(member, "-") || Is(member, "*") || Is(member, "/") || Is(member, "%") ||
                 Is(member, "!") || Is(member, "~") || Is(member, "|") || Is(member, "^"))
        {
            const size_t before = previous(member);
            const bool signedLiteral = (Is(member, "+") || Is(member, "-")) && next < end &&
                                       _tokens[next].kind == Token::Number &&
                                       (before == None || Symbol(before, '(') || Symbol(before, ',') ||
                                        Symbol(before, '[') || Symbol(before, '{') || Symbol(before, '='));
            if (!signedLiteral)
                Report("Operators are not supported in high-level code. Use explicit nodes.", member);
        }
        ++member;
    }
}

auto Source::Parser::ParseFile(VEUtils::Array<Anchor>& anchors,
                               VEUtils::Array<AttributeSection>& globals,
                               VEUtils::Array<Import>& imports,
                               VEUtils::String& fileNamespace,
                               VEUtils::Array<VEUtils::String>& fileUsings) -> bool
{
    if (_errors)
    {
        AddText(anchors, 0, _length);
        return false;
    }
    size_t cursor = 0, consumed = 0;
    bool seenDeclaration = false;
    VEUtils::String lexicalNamespace;
    VEUtils::Array<VEUtils::String> lexicalUsings;
    struct NamespaceFrame
    {
        VEUtils::String Name;
        VEUtils::Array<VEUtils::String> Usings;
        bool Seen = false;
    };
    VEUtils::Array<NamespaceFrame> namespaces;
    bool fileScopedNamespace = false, namespaceBlock = false;
    const auto directiveName = [&](size_t& at, VEUtils::String& name) -> bool
    {
        if (at >= _tokens.Count() || _tokens[at].kind != Token::Identifier)
        {
            Report("Expected a namespace path.", at);
            return false;
        }
        name = _tokens[at].text;
        at = Skip(at + 1);
        while (Symbol(at, '.'))
        {
            at = Skip(at + 1);
            if (at >= _tokens.Count() || _tokens[at].kind != Token::Identifier)
            {
                Report("Expected a name after '.' in namespace path.", at);
                return false;
            }
            name.Append(".");
            name.Append(_tokens[at].text);
            at = Skip(at + 1);
        }
        return true;
    };
    while (cursor < _tokens.Count())
    {
        const size_t significant = Skip(cursor);
        if (significant == _tokens.Count())
        {
            for (size_t i = cursor; i < significant; ++i)
                if (IsDoc(i))
                    Report("Documentation comment has no declaration to document.", i, true);
            break;
        }
        if (Symbol(significant, '}'))
        {
            if (!namespaces.Count())
            {
                Report("Unexpected closing namespace brace.", significant);
                break;
            }
            const size_t after = significant + 1, end = EndOffset(after);
            AddText(anchors, consumed, end);
            consumed = end;
            cursor = after;
            auto& frame = namespaces[namespaces.Count() - 1];
            lexicalNamespace = frame.Name;
            lexicalUsings = frame.Usings;
            seenDeclaration = frame.Seen;
            namespaces.RemoveAt(namespaces.Count() - 1);
            continue;
        }
        if (Is(significant, "namespace"))
        {
            size_t after = Skip(significant + 1);
            VEUtils::String name;
            if (!directiveName(after, name))
                break;
            if (Symbol(after, ';'))
            {
                if (fileScopedNamespace || namespaceBlock || namespaces.Count() || seenDeclaration)
                {
                    Report(
                        "A file-scoped namespace must precede declarations and cannot be combined with namespace blocks.",
                        significant);
                    break;
                }
                fileScopedNamespace = true;
                lexicalNamespace = name;
                fileNamespace = name;
            }
            else if (Symbol(after, '{'))
            {
                if (fileScopedNamespace)
                {
                    Report("A file-scoped namespace cannot be combined with namespace blocks.", significant);
                    break;
                }
                NamespaceFrame frame;
                frame.Name = lexicalNamespace;
                frame.Usings = lexicalUsings;
                frame.Seen = true;
                namespaces.Add(frame);
                lexicalNamespace = DeclarationNames::Join(lexicalNamespace, name);
                seenDeclaration = false;
                namespaceBlock = true;
            }
            else
            {
                Report("Expected ';' or '{' after namespace path.", after);
                break;
            }
            ++after;
            const size_t end = EndOffset(after);
            AddText(anchors, consumed, end);
            consumed = end;
            cursor = after;
            continue;
        }
        if (Is(significant, "using"))
        {
            if (seenDeclaration)
            {
                Report("Using directives must precede declarations in their namespace scope.", significant);
                break;
            }
            size_t after = Skip(significant + 1);
            VEUtils::String name;
            if (!directiveName(after, name))
                break;
            if (!Symbol(after, ';'))
            {
                Report("Expected ';' after using namespace path.", after);
                break;
            }
            bool duplicate = false;
            for (const auto& old : lexicalUsings)
                if (old.Equals(name))
                    duplicate = true;
            if (!duplicate)
                lexicalUsings.Add(name);
            if (!namespaces.Count())
                fileUsings = lexicalUsings;
            ++after;
            const size_t end = EndOffset(after);
            AddText(anchors, consumed, end);
            consumed = end;
            cursor = after;
            continue;
        }
        if (Symbol(significant, '#'))
        {

            if (Is(Skip(significant + 1), "tag"))
            {
                size_t open = Skip(Skip(significant + 1) + 1);
                if (!Symbol(open, '['))
                {
                    Report("Expected allowed targets after #tag.", open);
                    break;
                }
                const size_t name = Skip(_matches[open] + 1), parameters = Skip(name + 1);
                if (name >= _tokens.Count() || _tokens[name].kind != Token::Identifier || !Symbol(parameters, '('))
                {
                    Report("Expected #tag [targets] Name(parameters).", name);
                    break;
                }
                size_t after = _matches[parameters] + 1;
                const size_t terminator = Skip(after);
                if (Symbol(terminator, ';'))
                    after = terminator + 1;
                while (after < _tokens.Count() && _tokens[after].kind != Token::NewLine &&
                       _tokens[after].kind != Token::EndOfFile)
                {
                    if (!_tokens[after].IsTrivia())
                    {
                        Report("Tags have no body or trailing declaration text.", after);
                        break;
                    }
                    ++after;
                }
                if (_errors)
                    break;
                if (after < _tokens.Count() && _tokens[after].kind == Token::NewLine)
                    ++after;
                const size_t end = EndOffset(after);
                Anchor anchor = MakeAnchor<TagDeclaration>();
                anchor->SetLines(Slice(consumed, end));
                auto* tag = static_cast<TagDeclaration*>(anchor.Get());
                tag->HasLexicalNamespace = !lexicalNamespace.IsEmpty();
                tag->LexicalNamespace = lexicalNamespace;
                tag->LexicalUsings = lexicalUsings;
                tag->Parshe();
                _errors = _errors || tag->HasErrors();
                anchors.Add(anchor);
                consumed = end;
                cursor = after;
                seenDeclaration = true;
                continue;
            }

            size_t name = Skip(significant + 1), literal = Skip(name + 1);
            if (name >= _tokens.Count() || !_tokens[name].text.Equals(VEUtils::String("include")))
            {
                Report("Expected #include \"file.VoidScript\" or <C/C++ header>.", significant);
                break;
            }
            Import import;
            if (literal < _tokens.Count() && Symbol(literal, '<'))
            {
                import.IsSystem = true;
                size_t end = literal + 1;
                for (; end < _tokens.Count() && !Symbol(end, '>') && _tokens[end].kind != Token::NewLine; ++end)
                    import.Path.Append(_tokens[end].text);
                if (end == _tokens.Count() || !Symbol(end, '>'))
                {
                    Report("Unterminated C/C++ include path; expected '>'.", literal);
                    break;
                }
                literal = end;
            }
            else if (literal < _tokens.Count() && _tokens[literal].kind == Token::String &&
                     _tokens[literal].text.Length() >= 2)
            {
                const auto& value = _tokens[literal].text;
                for (size_t n = 1; n + 1 < value.Length(); ++n)
                {
                    if (value[n] == '\\' && n + 2 < value.Length() && (value[n + 1] == '\\' || value[n + 1] == '"'))
                        ++n;
                    import.Path.Append(value.CStr() + n, 1);
                }
            }
            else
            {
                Report("#include requires a quoted path or <C/C++ header>.", name);
                break;
            }
            auto extension = import.Path;
            for (size_t n = 0; n < extension.Length(); ++n)
                if (extension[n] >= 'A' && extension[n] <= 'Z')
                    extension[n] = char(extension[n] - 'A' + 'a');
            const VEUtils::String suffix(".voidscript");
            import.IsCpp = import.IsSystem || extension.Length() < suffix.Length() ||
                           !extension.Substring(extension.Length() - suffix.Length()).Equals(suffix);
            if (import.Path.IsEmpty())
            {
                Report("#include path cannot be empty.", literal);
                break;
            }
            import.Line = _tokens[significant].line + 1;
            import.Column = _tokens[significant].col + 1;
            size_t after = literal + 1;
            while (after < _tokens.Count() && _tokens[after].kind != Token::NewLine &&
                   _tokens[after].kind != Token::EndOfFile)
            {
                if (!_tokens[after].IsTrivia())
                {
                    Report("Unexpected text after #include path.", after);
                    break;
                }
                ++after;
            }
            if (_errors)
                break;
            if (after < _tokens.Count() && _tokens[after].kind == Token::NewLine)
                ++after;
            const size_t end = EndOffset(after);
            AddText(anchors, consumed, end);
            consumed = end;
            cursor = after;
            imports.Add(static_cast<Import&&>(import));
            continue;
        }
        const AttributeTarget target = Symbol(significant, '[') ? SectionTarget(significant) : AttributeTarget::Default;
        if (target == AttributeTarget::Assembly || target == AttributeTarget::Module)
        {
            AttributeSection section;
            if (!ReadSection(significant, section))
                break;
            if (seenDeclaration)
                Report("Assembly/module attributes must precede declarations.", significant);
            for (size_t i = cursor; i < significant; ++i)
                if (IsDoc(i))
                    Report("Documentation comment does not annotate a file-level attribute.", i, true);
            globals.Add(static_cast<AttributeSection&&>(section));
            cursor = IncludeTrailing(_matches[significant] + 1);
            const size_t end = EndOffset(cursor);
            AddText(anchors, consumed, end);
            consumed = end;
            continue;
        }
        size_t keyword = 0, next = 0;
        IContainer::ContainerKind kind;
        if (!FindDeclaration(cursor, keyword, next, kind))
            break;
        Anchor anchor;
        using K = IContainer::ContainerKind;
        switch (kind)
        {
        case K::Graph:
            anchor = MakeAnchor<GraphDeclaration>();
            break;
        case K::Struct:
            anchor = MakeAnchor<StructDeclaration>();
            break;
        case K::Blueprint:
            anchor = MakeAnchor<BlueprintDeclaration>();
            break;
        case K::Interface:
            anchor = MakeAnchor<GraphInterfaceDeclaration>();
            break;
        case K::Enum:
            anchor = MakeAnchor<EnumDeclaration>();
            break;
        case K::Library:
            anchor = MakeAnchor<LibraryDeclaration>();
            break;
        default:
            anchor = MakeAnchor<NodeDeclaration>();
            static_cast<NodeDeclaration*>(anchor.Get())->Type = kind == K::Assembly ? NodeDeclaration::Assembly
                                                                : kind == K::Macro  ? NodeDeclaration::Macro
                                                                : kind == K::Event  ? NodeDeclaration::Event
                                                                                    : NodeDeclaration::Node;
            break;
        }
        next = IncludeTrailing(next);
        const size_t end = EndOffset(next);
        anchor->SetLines(Slice(consumed, end));
        auto* container = static_cast<IContainer*>(anchor.Get());
        container->HasLexicalNamespace = !lexicalNamespace.IsEmpty();
        container->LexicalNamespace = lexicalNamespace;
        container->LexicalUsings = lexicalUsings;
        container->Parshe();
        _errors = _errors || container->HasErrors();
        anchors.Add(static_cast<Anchor&&>(anchor));
        seenDeclaration = true;
        cursor = next;
        consumed = end;
    }
    if (namespaces.Count() && !_errors)
        Report("Unclosed namespace block.", _tokens.Count() ? _tokens.Count() - 1 : 0);
    AddText(anchors, consumed, _length);
    return !_errors;
}
