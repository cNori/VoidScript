#include "Source.h"
#include "TypeFormatParser.h"
#include "../Runtime/CompositeInitializer.h"
#include "../Graph/Names.h"
#include "../Graph/Containers.h"
#include "../../Diagnostic.h"
#include <limits.h>
#include <stdio.h>

class Source::Parser
{
    using Token = Tokenizer::Token;
    static constexpr size_t None = static_cast<size_t>(-1);
    const LineArray& _lines;
    VEUtils::Array<Token> _tokens;
    VEUtils::Array<size_t> _offsets;
    VEUtils::Array<size_t> _lineOffsets;
    VEUtils::Array<size_t> _matches;
    size_t _length = 0;
    bool _errors = false;

    // `local` declares the field scope once; subsequent fields belong in that block.
    void ValidateLocalScopes(size_t first,size_t end)
    {
        bool declared=false;
        for(size_t member=first;member<end;)
        {
            member=Skip(member);if(member>=end)break;
            const size_t open=Skip(member+1);
            if(Is(member,"local")&&Symbol(open,'{'))
            {
                if(declared)Report("Local field scope is already defined; put all local fields in a single local block in this scope.",member);
                declared=true;member=_matches[open]+1;
            }
            else if(Symbol(member,'{'))
            {const size_t close=_matches[member];ValidateLocalScopes(member+1,close);member=close+1;}
            else if(Symbol(member,'(')||Symbol(member,'['))member=_matches[member]+1;
            else ++member;
        }
    }
    void ValidateHighLevelBody(size_t first,size_t end)
    {
        const auto previous=[&](size_t n)->size_t {while(n>first){--n;if(!_tokens[n].IsTrivia())return n;}return None;};
        for(size_t member=first;member<end;)
        {
            member=Skip(member);if(member>=end)break;
            const size_t next=Skip(member+1);
            if(Is(member,"local")&&Symbol(next,'{')) {member=_matches[next]+1;continue;}
            if(Is(member,"blueprint"))
            {size_t keyword=member,finish=0;IContainer::ContainerKind kind;if(FindDeclaration(member,keyword,finish,kind)){member=finish;continue;}}
            if(Symbol(member,'['))
            {
                const size_t before=previous(member);
                if(before==None||Symbol(before,'{')||Symbol(before,';')||Symbol(before,'(')||Symbol(before,',')||Symbol(before,':'))
                {member=_matches[member]+1;continue;}
            }
            if(Symbol(member,'<'))
            {
                const size_t finish=AngleEnd(member),after=finish==None?None:Skip(finish);
                if(finish!=None&&finish<=end&&(Symbol(after,'(')||Symbol(after,'.'))){member=finish;continue;}
                Report("Operators are not supported in high-level code. Use explicit nodes.",member);
            }
            else if(Symbol(member,'>')||Is(member,"&")||Is(member,"?"))Report("Operators are not supported in high-level code. Use explicit nodes.",member);
            else if(Symbol(member,'='))
            {
                const size_t name=previous(member),keyword=name==None?None:previous(name);
                if(name==None||keyword==None||_tokens[name].kind!=Token::Identifier||!Is(keyword,"node"))
                    Report("Assignment statements are not supported. Use an Assign node; '=' only initializes declarations.",member);
            }
            else if(Is(member,"+")||Is(member,"-")||Is(member,"*")||Is(member,"/")||Is(member,"%")||Is(member,"!")||Is(member,"~")||Is(member,"|")||Is(member,"^"))
            {
                const size_t before=previous(member);
                const bool signedLiteral=(Is(member,"+")||Is(member,"-"))&&next<end&&_tokens[next].kind==Token::Number&&
                    (before==None||Symbol(before,'(')||Symbol(before,',')||Symbol(before,'[')||Symbol(before,'{')||Symbol(before,'='));
                if(!signedLiteral)Report("Operators are not supported in high-level code. Use explicit nodes.",member);
            }
            ++member;
        }
    }
    void Report(const char* message, size_t token, bool warning = false)
    {
        if (!warning) _errors = true;
        size_t line = 1, column = 1;
        if (token < _tokens.Count())
        {
            const auto& item = _tokens[token];
            line = _lines[static_cast<size_t>(item.line)].SourceLine + 1;
            column = _lines[static_cast<size_t>(item.line)].SourceColumn + static_cast<size_t>(item.col) + 1;
        }
        char position[96];
        snprintf(position, sizeof(position), "line %llu, column %llu: ",
            static_cast<unsigned long long>(line), static_cast<unsigned long long>(column));
        VEUtils::String text(warning ? "warning VS0302: " : "error VS0301: ");
        text.Append(position);
        text.Append(message);
        Diagnostic::Write(text);
    }

    bool Is(size_t index, const char* text) const
    {
        return index < _tokens.Count() && strcmp(_tokens[index].text.CStr(), text) == 0;
    }
    bool Symbol(size_t index, char value) const
    {
        return index < _tokens.Count() && _tokens[index].kind == Token::ControlChar &&
            _tokens[index].text.Length() == 1 && _tokens[index].text[0] == value;
    }
    bool IsDoc(size_t index) const
    {
        if (index >= _tokens.Count() || _tokens[index].kind != Token::Comment) return false;
        const auto& text = _tokens[index].text;
        return text.Length() >= 3 && text[0] == '/' &&
            ((text[1] == '/' && text[2] == '/' && (text.Length() == 3 || text[3] != '/')) ||
             (text[1] == '*' && text[2] == '*' && (text.Length() == 3 || text[3] != '*')));
    }
    size_t Skip(size_t index) const
    {
        while (index < _tokens.Count() && _tokens[index].IsTrivia()) ++index;
        return index;
    }
    size_t EndOffset(size_t next) const
    {
        return next == 0 ? 0 : _offsets[next - 1] + _tokens[next - 1].text.Length();
    }
    static size_t EndingLength(Line::EndingKind ending)
    {
        return ending == Line::EndingKind::None ? 0 : ending == Line::EndingKind::CRLF ? 2 : 1;
    }
    static const char* EndingText(Line::EndingKind ending)
    {
        return ending == Line::EndingKind::CRLF ? "\r\n" : ending == Line::EndingKind::LF ? "\n" : ending == Line::EndingKind::CR ? "\r" : "";
    }
    static AttributeTarget Target(const VEUtils::String& text)
    {
        const char* name = text.CStr();
        if (!strcmp(name, "assembly")) return AttributeTarget::Assembly;
        if (!strcmp(name, "module")) return AttributeTarget::Module;
        if (!strcmp(name, "type")) return AttributeTarget::Type;
        if (!strcmp(name, "method")) return AttributeTarget::Method;
        if (!strcmp(name, "return")) return AttributeTarget::Return;
        if (!strcmp(name, "field")) return AttributeTarget::Field;
        if (!strcmp(name, "event")) return AttributeTarget::Event;
        if (!strcmp(name, "param")) return AttributeTarget::Param;
        if (!strcmp(name, "property")) return AttributeTarget::Property;
        if (!strcmp(name, "typevar")) return AttributeTarget::TypeVar;
        return AttributeTarget::Unknown;
    }
    AttributeTarget SectionTarget(size_t open) const
    {
        const size_t name = Skip(open + 1);
        return name < _tokens.Count() && Symbol(Skip(name + 1), ':') ? Target(_tokens[name].text) : AttributeTarget::Default;
    }
    bool ReadSection(size_t open, AttributeSection& section)
    {
        const size_t close = _matches[open];
        if (close == None) return false;
        for (size_t i = open; i <= close; ++i) section.Tokens.Add(_tokens[i]);
        size_t cursor = Skip(open + 1);
        if (cursor < close && Symbol(Skip(cursor + 1), ':'))
        {
            if (_tokens[cursor].kind != Token::Identifier)
            {
                Report("Expected an attribute target name before ':'.", cursor);
                return false;
            }
            section.Target = Target(_tokens[cursor].text);
            section.TargetName = _tokens[cursor].text;
            cursor = Skip(Skip(cursor + 1) + 1);
        }
        if (cursor >= close)
        {
            Report("Attribute lists must contain at least one attribute.", open);
            return false;
        }
        while (cursor < close)
        {
            Attribute attribute;
            if (_tokens[cursor].kind != Token::Identifier)
            {
                Report("Expected an attribute name.", cursor);
                return false;
            }
            attribute.Name = _tokens[cursor].text;
            cursor = Skip(cursor + 1);
            while (cursor < close && Symbol(cursor, '.'))
            {
                cursor = Skip(cursor + 1);
                if (cursor >= close || _tokens[cursor].kind != Token::Identifier)
                {
                    Report("Expected a qualified attribute name after '.'.", cursor);
                    return false;
                }
                attribute.Name.Append(".");
                attribute.Name.Append(_tokens[cursor].text.CStr());
                cursor = Skip(cursor + 1);
            }
            if (cursor < close && Symbol(cursor, '('))
            {
                attribute.HasArgumentList = true;
                const size_t end = _matches[cursor];
                if (end == None || end >= close) return false;
                for (size_t i = cursor + 1; i < end; ++i) attribute.Arguments.Add(_tokens[i]);
                cursor = Skip(end + 1);
            }
            section.Attributes.Add(static_cast<Attribute&&>(attribute));
            if (cursor == close) break;
            if (!Symbol(cursor, ','))
            {
                Report("Expected ',' or ']' after an attribute.", cursor);
                return false;
            }
            cursor = Skip(cursor + 1); // A single trailing comma is allowed, as in C#.
        }
        return true;
    }

    bool DeclarationKind(size_t index, IContainer::ContainerKind& kind) const
    {
        using K = IContainer::ContainerKind;
        if (Is(index, "graph")) kind = K::Graph;
        else if (Is(index, "struct")) kind = K::Struct;
        else if (Is(index, "blueprint")) kind = K::Blueprint;
        else if (Is(index, "interface")) kind = K::Interface;
        else if (Is(index, "enum")) kind = K::Enum;
        else if (Is(index, "library")) kind = K::Library;
        else if (Is(index, "node")) kind = K::Node;
        else if (Is(index, "asm")) kind = K::Assembly;
        else if (Is(index, "macro")) kind = K::Macro;
        else if (Is(index, "event")) kind = K::Event;
        else return false;
        return true;
    }
    bool IsModifier(size_t index) const
    {
        return Is(index, "public") || Is(index, "private") || Is(index, "protected") || Is(index, "internal") ||
            Is(index, "static") || Is(index, "abstract") || Is(index, "sealed") || Is(index, "partial");
    }
    bool AccessAt(size_t index, VariableDeclaration::Access& access) const
    {
        using A = VariableDeclaration::Access;
        if (Is(index, "public")) access = A::Public;
        else if (Is(index, "private")) access = A::Private;
        else if (Is(index, "protected")) access = A::Protected;
        else if (Is(index, "internal")) access = A::Internal;
        else return false;
        return true;
    }
    bool InlineAccess(size_t index)
    {
        VariableDeclaration::Access access;
        if(!AccessAt(index,access))return false;
        Report("Access modifiers are sections, not declaration prefixes. Use 'public:', 'private:', 'protected:' or 'internal:' inside a container; file-level declarations have no access prefix.",index);
        return true;
    }
    bool FindDeclaration(size_t start, size_t& keyword, size_t& next, IContainer::ContainerKind& kind)
    {
        keyword = Skip(start);
        while (Symbol(keyword, '[')) keyword = Skip(_matches[keyword] + 1);
        while (IsModifier(keyword)) { if(InlineAccess(keyword))return false; keyword = Skip(keyword + 1); }
        if (!DeclarationKind(keyword, kind))
        {
            Report("Expected a graph, struct, blueprint, interface, enum, library or node declaration.", keyword);
            return false;
        }
        const size_t name = Skip(keyword + 1);
        if (name >= _tokens.Count() || _tokens[name].kind != Token::Identifier)
        {
            Report("Expected a declaration name.", name);
            return false;
        }
        size_t cursor = Skip(name + 1);
        using K = IContainer::ContainerKind;
        const bool function = kind == K::Node || kind == K::Assembly || kind == K::Macro || kind == K::Event;
        if(!function && Symbol(cursor,'<')){const size_t angleEnd=AngleEnd(cursor);if(angleEnd==None){Report("Unclosed template parameter list.",cursor);return false;}cursor=Skip(angleEnd);}
        if (function)
        {
            if (!Symbol(cursor, '('))
            {
                Report("Expected a parameter list after the node name.", cursor);
                return false;
            }
            cursor = Skip(_matches[cursor] + 1);
        }
        if(!function&&Symbol(cursor,':')&&Is(Skip(cursor+1),"const"))
        {TypeInfo extension;VEUtils::String error;size_t after=cursor;if(!TypeFormatParser::Prefix(_tokens,Skip(cursor+1),extension,after,error)){Report(error.CStr(),cursor);return false;}cursor=after;}
        while (cursor < _tokens.Count())
        {
            if (Symbol(cursor, '{'))
            {
                next = _matches[cursor] + 1;
                // Lowered C-like VASM may terminate a data container with };.
                // Keep the terminator in its source anchor for lossless writing.
                const size_t terminator = Skip(next);
                if (Symbol(terminator, ';')) next = terminator + 1;
                return true;
            }
            if (Symbol(cursor, ';'))
            {
                if (!function)
                {
                    Report("Expected a container body before ';'.", cursor);
                    return false;
                }
                next = cursor + 1;
                return true;
            }
            IContainer::ContainerKind following;
            if (DeclarationKind(cursor, following))
            {
                Report("Declaration is missing its body before the next declaration.", cursor);
                return false;
            }
            if (Symbol(cursor, '(') || Symbol(cursor, '[')) cursor = _matches[cursor] + 1;
            else ++cursor;
            cursor = Skip(cursor);
        }
        Report("Expected a declaration body or terminating semicolon.", keyword);
        return false;
    }

    size_t IncludeTrailing(size_t next) const
    {
        while (next < _tokens.Count())
        {
            if (_tokens[next].kind == Token::NewLine) return next + 1;
            if (!_tokens[next].IsTrivia()) break;
            ++next;
        }
        return next;
    }
    LineArray Slice(size_t first, size_t last) const
    {
        LineArray output;
        if (first >= last) return output;
        size_t low = 0, high = _lines.Count();
        while (low < high)
        {
            const size_t middle = low + (high - low) / 2;
            if (_lineOffsets[middle] <= first) low = middle + 1;
            else high = middle;
        }
        for (size_t i = low ? low - 1 : 0; i < _lines.Count() && _lineOffsets[i] < last; ++i)
        {
            const auto& original = _lines[i];
            const size_t length = original.Raw.Length() + EndingLength(original.Ending);
            const size_t from = first > _lineOffsets[i] ? first - _lineOffsets[i] : 0;
            const size_t to = last - _lineOffsets[i] < length ? last - _lineOffsets[i] : length;
            if (from >= to) continue;
            Line line;
            line.SourceLine = original.SourceLine;
            line.SourceColumn = original.SourceColumn + from;
            const size_t rawFrom = from < original.Raw.Length() ? from : original.Raw.Length();
            const size_t rawTo = to < original.Raw.Length() ? to : original.Raw.Length();
            line.Raw = original.Raw.Substring(rawFrom, rawTo - rawFrom);
            if (to > original.Raw.Length())
            {
                const size_t begin = from > original.Raw.Length() ? from - original.Raw.Length() : 0;
                const size_t count = to - original.Raw.Length() - begin;
                line.Ending = count == 2 ? Line::EndingKind::CRLF :
                    EndingText(original.Ending)[begin] == '\r' ? Line::EndingKind::CR : Line::EndingKind::LF;
            }
            for (const auto& token : original.Tokens)
            {
                const size_t tokenStart = static_cast<size_t>(token.col), tokenEnd = tokenStart + token.text.Length();
                const size_t begin = tokenStart > from ? tokenStart : from;
                const size_t finish = tokenEnd < to ? tokenEnd : to;
                if (begin >= finish) continue;
                Token fragment = token;
                fragment.text = token.text.Substring(begin - tokenStart, finish - begin);
                fragment.line = static_cast<int>(output.Count());
                fragment.col = static_cast<int>(begin - from);
                line.Tokens.Add(static_cast<Token&&>(fragment));
            }
            output.Add(static_cast<Line&&>(line));
        }
        return output;
    }
    void AddText(VEUtils::Array<Anchor>& anchors, size_t first, size_t last)
    {
        if (first == last) return;
        auto segment = MakeAnchor<FileSegment>();
        segment->SetLines(Slice(first, last));
        anchors.Add(static_cast<Anchor&&>(segment));
    }

    size_t ByteAt(size_t token) const { return token < _offsets.Count() ? _offsets[token] : _length; }
    size_t TrimEnd(size_t first, size_t end) const
    {
        while (end > first && _tokens[end - 1].IsTrivia()) --end;
        return end;
    }
    void CopyTokens(size_t first, size_t end, VEUtils::Array<Token>& output) const
    {
        for (size_t i = first; i < end; ++i) output.Add(_tokens[i]);
    }
    size_t ReadPrefix(size_t cursor, size_t end, VEUtils::Array<AttributeSection>& attributes,
        VEUtils::Array<Token>* docs = nullptr)
    {
        bool seenAttributes = false;
        while (cursor < end)
        {
            if (_tokens[cursor].IsTrivia())
            {
                if (docs && IsDoc(cursor))
                {
                    if (seenAttributes) Report("Documentation comments must precede attributes.", cursor, true);
                    else docs->Add(_tokens[cursor]);
                }
                ++cursor;
                continue;
            }
            if (!Symbol(cursor, '[') || _matches[cursor] >= end) break;
            AttributeSection section;
            if (!ReadSection(cursor, section)) return end;
            // No host-specific target filtering: retain the exact target and every repeated attribute.
            attributes.Add(static_cast<AttributeSection&&>(section));
            seenAttributes = true;
            cursor = _matches[cursor] + 1;
        }
        return cursor;
    }

    VEUtils::SharedObject<VariableDeclaration::Value> ReadValue(size_t first, size_t end)
    {
        using Value = VariableDeclaration::Value;
        end = TrimEnd(first, end);
        auto value = VEUtils::SharedObject<Value>(new Value());
        CopyTokens(first, end, value->Tokens);
        size_t cursor = Skip(first);
        // A bracket ending at the value boundary is the array literal itself. Otherwise it
        // can prefix another value with attributes: [Row] [[Cell] a, [Cell] b].
        while (cursor < end && Symbol(cursor, '[') && _matches[cursor] + 1 < end)
        {
            const size_t after = Skip(_matches[cursor] + 1);
            if (after >= end || (Symbol(after, '.') || Symbol(after, ','))) break;
            const size_t name = Skip(cursor + 1);
            if (name >= _matches[cursor] || _tokens[name].kind != Token::Identifier) break;
            AttributeSection section;
            if (!ReadSection(cursor, section)) return VEUtils::SharedObject<Value>();
            value->Attributes.Add(static_cast<AttributeSection&&>(section));
            cursor = after;
        }
        if (cursor >= end)
        {
            Report("Expected a value after its attributes.", first);
            return VEUtils::SharedObject<Value>();
        }
        if ((Symbol(cursor, '[') || Symbol(cursor, '{')) && _matches[cursor] == end - 1)
        {
            value->IsArray = Symbol(cursor, '[');
            value->IsGroup = Symbol(cursor, '{');
            size_t element = cursor + 1;
            while (Skip(element) < end - 1)
            {
                size_t finish = element;
                while (finish < end - 1 && !Symbol(finish, ','))
                {
                    if (Symbol(finish, '[') || Symbol(finish, '(') || Symbol(finish, '{')) finish = _matches[finish] + 1;
                    else ++finish;
                }
                if (Skip(element) == finish)
                {
                    Report("Missing array element.", finish);
                    return VEUtils::SharedObject<Value>();
                }
                auto child = ReadValue(element, finish);
                if (!child) return VEUtils::SharedObject<Value>();
                value->Elements.Add(static_cast<VEUtils::SharedObject<Value>&&>(child));
                element = finish < end - 1 ? finish + 1 : end - 1;
            }
        }
        return value;
    }

    bool DescribeFieldType(VariableDeclaration& field)
    {
        VEUtils::Array<Token> tokens=field.TypeTokens;
        for(const auto& token:field.ArrayShape)tokens.Add(token);
        TypeFormat::Text error;
        if(TypeFormatParser::Parse(tokens,field.DeclaredType,error))
        {if(field.DeclaredType.IsLiteralType&&!field.DeclaredType.IsArray())field.IsConst=true;if(!field.Default||CompositeInitializer::Infer(field.DeclaredType,field.Default.Get(),error))return true;}
        size_t location=0;
        if(tokens.Count())for(size_t n=0;n<_tokens.Count();++n)
            if(_tokens[n].line==tokens[0].line && _tokens[n].col==tokens[0].col){location=n;break;}
        Report(error.CStr(),location);
        return false;
    }

    size_t AngleEnd(size_t first) const
    {
        size_t depth=0;
        for(size_t n=first;n<_tokens.Count();++n)
        {
            if(Symbol(n,'<'))++depth;
            else if(Symbol(n,'>') && depth && !--depth)return n+1;
            else if(Symbol(n,';') && depth)return None;
        }
        return None;
    }

    bool ReadField(size_t first, size_t end, VariableDeclaration& field,
        const VEUtils::Array<Token>* inherited = nullptr,bool requireFlow=true)
    {
        end = TrimEnd(first, end);
        size_t cursor = ReadPrefix(first, end, field.Attributes, &field.DocumentationComments);
        if (cursor >= end) return false;
        if (InlineAccess(cursor)) return false;
        if (field.Type == VariableDeclaration::Kind::EnumValue)
        {
            if (_tokens[cursor].kind != Token::Identifier)
            {
                Report("Expected an enum member name.", cursor);
                return false;
            }
            field.Name = _tokens[cursor].text;
            field.InheritedType = true;
            if (inherited) field.TypeTokens = *inherited;
            cursor = Skip(cursor + 1);
        }
        else
        {
            if (requireFlow && field.Type == VariableDeclaration::Kind::Parameter && !Is(cursor, "in") && !Is(cursor, "out"))
            {
                Report("Node parameters must begin with 'in' or 'out'.", cursor);
                return false;
            }
            if (Is(cursor, "in") || Is(cursor, "out"))
            {
                field.Flow = Is(cursor, "in") ? VariableDeclaration::Direction::In : VariableDeclaration::Direction::Out;
                cursor = Skip(cursor + 1);
            }
            if (Is(cursor, "const"))
            {
                field.IsConst = true;
                cursor = Skip(cursor + 1);
            }
            if (cursor >= end || (_tokens[cursor].kind != Token::Identifier && !Symbol(cursor,'{'))) return false;
            const size_t typeFirst = cursor;
            cursor = Symbol(cursor,'{') ? Skip(_matches[cursor]+1) : Skip(cursor + 1);
            while (cursor < end && Symbol(cursor, '.'))
            {
                cursor = Skip(cursor + 1);
                if (cursor >= end || _tokens[cursor].kind != Token::Identifier) return false;
                cursor = Skip(cursor + 1);
            }
            if(Symbol(cursor,'<'))
            {const size_t angleEnd=AngleEnd(cursor);if(angleEnd==None){Report("Unclosed template argument list.",cursor);return false;}cursor=Skip(angleEnd);}
            const size_t typeEnd=TrimEnd(typeFirst,cursor);
            CopyTokens(typeFirst,typeEnd,field.TypeTokens);
            size_t suffixFirst=typeEnd;
            while (cursor < end && (Symbol(cursor, '[') || Symbol(cursor, '{')))
            {
                const size_t next = _matches[cursor] + 1;
                CopyTokens(suffixFirst,next,field.ArrayShape);
                suffixFirst=next;
                cursor = Skip(next);
            }
            if (Is(cursor, "&"))
            {
                field.IsReference = true;
                cursor = Skip(cursor + 1);
            }
            if (cursor >= end || _tokens[cursor].kind != Token::Identifier) return false;
            field.Name = _tokens[cursor].text;
            cursor = Skip(cursor + 1);
        }
        if (cursor < end)
        {
            if (!Symbol(cursor, '=')) return false;
            cursor = Skip(cursor + 1);
            if (Symbol(cursor, '>')) return false; // Property syntax belongs to a later parser.
            field.HasDefault = true;
            if (cursor >= end)
            {
                Report("Expected a field default value after '='.", cursor);
                return false;
            }
            field.Default = ReadValue(cursor, end);
            if (!field.Default) return false;
        }
        return DescribeFieldType(field);
    }

    struct Placement
    {
        size_t First;
        size_t Last;
        Anchor Reference;
    };

    void AddField(IContainer& container, VEUtils::Array<Placement>& placements, size_t first, size_t end,
        size_t sourceEnd, VariableDeclaration::Kind kind, VariableDeclaration::Access access,
        const VEUtils::Array<Token>* inherited = nullptr,bool requireFlow=true)
    {
        auto anchor = MakeAnchor<VariableDeclaration>();
        auto* field = static_cast<VariableDeclaration*>(anchor.Get());
        field->Type = kind;
        field->Accessibility = access;
        field->Ordinal = container.Fields.Count();
        if (!ReadField(first, end, *field, inherited,requireFlow))
        {
            if(!_errors)Report("Expected a field declaration: type format, name, optional default value.",Skip(first));
            return;
        }
        const size_t begin = ByteAt(first), finish = ByteAt(sourceEnd);
        anchor->SetLines(Slice(begin, finish));
        container.Fields.Add(anchor);
        if (kind == VariableDeclaration::Kind::Field || kind == VariableDeclaration::Kind::EnumValue) container.Members.Add(anchor);
        placements.Add({ begin, finish, static_cast<Anchor&&>(anchor) });
    }

    void ApplyPlacements(Source::IAnchor& container, const VEUtils::Array<Placement>& placements, size_t first, size_t last)
    {
        LineArray output;
        size_t consumed = first;
        for (const auto& placement : placements)
        {
            auto raw = Slice(consumed, placement.First);
            for (auto& line : raw) output.Add(static_cast<Line&&>(line));
            output.Add(Line::Placement(placement.Reference));
            consumed = placement.Last;
        }
        auto tail = Slice(consumed, last);
        for (auto& line : tail) output.Add(static_cast<Line&&>(line));
        container.SetLines(static_cast<LineArray&&>(output));
    }

    bool ReadProperty(IContainer& container, VEUtils::Array<Placement>& placements,
        size_t first, size_t keyword, size_t end, VariableDeclaration::Access access, size_t& next)
    {
        // A type may itself contain braces. Locate the property body only
        // after the complete type, optional reference and declaration name.
        size_t open=keyword;
        if(Is(open,"const"))open=Skip(open+1);
        if(open>=end || _tokens[open].kind!=Token::Identifier)return false;
        open=Skip(open+1);
        while(Symbol(open,'.'))
        {open=Skip(open+1);if(open>=end || _tokens[open].kind!=Token::Identifier)return false;open=Skip(open+1);}
        if(Symbol(open,'<')){const size_t finish=AngleEnd(open);if(finish==None)return false;open=Skip(finish);}
        while(open<end && (Symbol(open,'[')||Symbol(open,'{')))open=Skip(_matches[open]+1);
        if(Symbol(open,'&'))open=Skip(open+1);
        if(open>=end || _tokens[open].kind!=Token::Identifier)return false;
        open=Skip(open+1);
        if(open>=end || !Symbol(open,'{'))return false;
        auto anchor = MakeAnchor<PropertyDeclaration>();
        auto* property = static_cast<PropertyDeclaration*>(anchor.Get());
        property->Accessibility = access;
        if (!ReadField(first, open, *property)) return false;
        property->Ordinal = container.Members.Count();
        const size_t close = _matches[open];
        next = close + 1;
        if (Symbol(Skip(next), ';')) next = Skip(next) + 1;
        if (container.GetKind() == IContainer::ContainerKind::Struct || container.GetKind() == IContainer::ContainerKind::Library)
        {
            Report(container.GetKind() == IContainer::ContainerKind::Struct ?
                "Structs contain fields only; properties are not supported here." :
                "Libraries contain fields and functions only; properties are not supported here.", keyword);
            return true;
        }
        VEUtils::Array<Placement> accessors;
        size_t cursor = open + 1;
        while (Skip(cursor) < close)
        {
            const size_t start = cursor;
            size_t name = Skip(cursor);
            while (Symbol(name, '[')) name = Skip(_matches[name] + 1);
            while (IsModifier(name)) name = Skip(name + 1);
            const bool get = Is(name, "get"), set = Is(name, "set");
            if (!get && !set) { Report("Expected a property 'get' or 'set' accessor.", name); break; }
            const size_t body = Skip(name + 1);
            if (!Symbol(body, '{') && !Symbol(body, ';'))
            { Report("Expected an accessor body or ';'.", body); break; }
            const size_t finish = Symbol(body, '{') ? _matches[body] + 1 : body + 1;
            if (finish > close) { Report("Accessor extends outside its property.", body); break; }
            if ((get && property->Getter) || (set && property->Setter))
            { Report("Duplicate property accessor.", name); break; }
            auto nodeAnchor = MakeAnchor<NodeDeclaration>();
            auto* node = static_cast<NodeDeclaration*>(nodeAnchor.Get());
            if (container.GetKind() == IContainer::ContainerKind::Interface)
            {
                node->Type = NodeDeclaration::Event;
                if (!Symbol(body, ';')) Report("Interface property accessors must be signatures ('get;' or 'set;'), not implementation bodies.", body);
            }
            node->Accessor = get ? NodeDeclaration::AccessorKind::Get : NodeDeclaration::AccessorKind::Set;
            auto value = MakeAnchor<VariableDeclaration>();
            auto* parameter = static_cast<VariableDeclaration*>(value.Get());
            *parameter = static_cast<const VariableDeclaration&>(*property);
            parameter->Type = VariableDeclaration::Kind::Parameter;
            parameter->Name.Assign("value");
            parameter->Flow = get ? VariableDeclaration::Direction::Out : VariableDeclaration::Direction::In;
            parameter->Accessibility = VariableDeclaration::Access::Default;
            parameter->HasExplicitAccessibility = false;
            parameter->HasDefault = false;
            parameter->Ordinal = 0;
            parameter->Default.Reset();
            parameter->Attributes.Clear(); parameter->DocumentationComments.Clear();
            parameter->GetLines().Clear();
            node->AccessorValue = value;
            node->SetLines(Slice(ByteAt(start), ByteAt(finish)));
            node->Parshe();
            if (!node->HasExplicitAccessibility) node->Accessibility = property->Accessibility;
            _errors = _errors || node->HasErrors();
            if (get) property->Getter = nodeAnchor; else property->Setter = nodeAnchor;
            accessors.Add({ ByteAt(start), ByteAt(finish), nodeAnchor });
            cursor = finish;
        }
        if (!property->Getter && !property->Setter) Report("A property requires at least one accessor.", open);
        ApplyPlacements(*property, accessors, ByteAt(first), ByteAt(next));
        container.Properties.Add(anchor);
        container.Members.Add(anchor);
        placements.Add({ ByteAt(first), ByteAt(next), anchor });
        return true;
    }

    struct ParameterRules
    {
        bool RequireFlow=true;
        bool AllowDefaults=true;
        bool AllowFlow=true;
        bool AllowReferences=true;
        bool AllowExec=true;
    };
    void ReadParameters(IContainer& container, VEUtils::Array<Placement>& placements, size_t open,const ParameterRules* rules=nullptr)
    {
        const size_t close = _matches[open];
        size_t first = open + 1;
        while (Skip(first) < close)
        {
            size_t end = first;
            while (end < close && !Symbol(end, ','))
            {
                if(Symbol(end,'<')){const size_t finish=AngleEnd(end);if(finish==None){Report("Unclosed template argument list.",end);return;}end=finish;}
                else if (Symbol(end, '(') || Symbol(end, '[') || Symbol(end, '{')) end = _matches[end] + 1;
                else ++end;
            }
            const size_t before = container.Fields.Count();
            AddField(container, placements, first, end, end < close ? end + 1 : end,
                VariableDeclaration::Kind::Parameter, VariableDeclaration::Access::Default,nullptr,rules?rules->RequireFlow:true);
            if (container.Fields.Count() == before) Report("Invalid parameter declaration.", first);
            else if(rules)
            {
                const auto* field=container.GetField(before);
                if(!rules->AllowDefaults&&field->HasDefault)Report("Defaults are not allowed in this parameter list.",first);
                if(!rules->AllowFlow&&field->Flow!=VariableDeclaration::Direction::None)Report("in/out is not allowed in this parameter list.",first);
                if(!rules->AllowReferences&&field->IsReference)Report("References are not allowed in this parameter list.",first);
                if(!rules->AllowExec&&field->DeclaredType.Name.Equals(VEUtils::String("exec")))Report("Exec is not allowed in this parameter list.",first);
            }
            first = end < close ? end + 1 : close;
        }
    }


    bool ReadTag(TagDeclaration& tag)
    {
        size_t cursor=Skip(0);
        if(!Symbol(cursor,'#')||!Is(Skip(cursor+1),"tag")){Report("Expected #tag declaration.",cursor);return false;}
        cursor=Skip(Skip(cursor+1)+1);
        if(!Symbol(cursor,'[')){Report("Expected allowed targets after #tag.",cursor);return false;}
        const size_t close=_matches[cursor];tag.AllowedTargets.Clear();
        cursor=Skip(cursor+1);
        while(cursor<close)
        {
            if(_tokens[cursor].kind!=Token::Identifier){Report("Expected an attribute target name.",cursor);return false;}
            const auto target=_tokens[cursor].text;
            for(const auto& old:tag.AllowedTargets)if(old.Equals(target)){Report("Duplicate attribute target.",cursor);return false;}
            tag.AllowedTargets.Add(target);cursor=Skip(cursor+1);
            if(cursor==close)break;
            if(!Symbol(cursor,',')){Report("Expected ',' between attribute targets.",cursor);return false;}
            cursor=Skip(cursor+1);
        }
        if(!tag.AllowedTargets.Count()){Report("A tag must allow at least one target.",cursor);return false;}
        cursor=Skip(close+1);
        if(cursor>=_tokens.Count()||_tokens[cursor].kind!=Token::Identifier){Report("Expected an attribute name after allowed targets.",cursor);return false;}
        tag.Name=_tokens[cursor].text;cursor=Skip(cursor+1);
        if(!Symbol(cursor,'(')){Report("Expected a tag parameter list.",cursor);return false;}
        tag.Fields.Clear();tag.Members.Clear();tag.Declarations.Clear();tag.Properties.Clear();
        ParameterRules rules;rules.RequireFlow=false;rules.AllowDefaults=false;rules.AllowFlow=false;rules.AllowReferences=false;rules.AllowExec=false;
        VEUtils::Array<Placement> placements;ReadParameters(tag,placements,cursor,&rules);
        for(size_t n=0;n<tag.Fields.Count();++n)for(size_t earlier=0;earlier<n;++earlier)
            if(tag.GetField(earlier)->Name.Equals(tag.GetField(n)->Name))Report("Duplicate tag parameter name.",cursor);
        cursor=Skip(_matches[cursor]+1);if(Symbol(cursor,';'))cursor=Skip(cursor+1);
        if(cursor<_tokens.Count()&&_tokens[cursor].kind!=Token::EndOfFile)Report("Tags have no body or execution modifiers.",cursor);
        ApplyPlacements(tag,placements,0,_length);return !_errors;
    }

    static Anchor NewContainer(IContainer::ContainerKind kind)
    {
        using K = IContainer::ContainerKind;
        switch (kind)
        {
        case K::Graph: return MakeAnchor<GraphDeclaration>();
        case K::Struct: return MakeAnchor<StructDeclaration>();
        case K::Blueprint: return MakeAnchor<BlueprintDeclaration>();
        case K::Interface: return MakeAnchor<GraphInterfaceDeclaration>();
        case K::Enum: return MakeAnchor<EnumDeclaration>();
        case K::Library: return MakeAnchor<LibraryDeclaration>();
        default:
            auto anchor = MakeAnchor<NodeDeclaration>();
            static_cast<NodeDeclaration*>(anchor.Get())->Type = kind == K::Assembly ? NodeDeclaration::Assembly :
                kind == K::Macro ? NodeDeclaration::Macro : kind == K::Event ? NodeDeclaration::Event : NodeDeclaration::Node;
            return anchor;
        }
    }

    void ReadMembers(IContainer& container, VEUtils::Array<Placement>& placements, size_t first, size_t end,
        VariableDeclaration::Kind fieldKind, const VEUtils::Array<Token>* inherited = nullptr, size_t unionGroup = 0)
    {
        auto access = VariableDeclaration::Access::Default;
        size_t cursor = first;
        while (Skip(cursor) < end)
        {
            const size_t start = cursor, significant = Skip(cursor);
            const size_t after = Skip(significant + 1);
            if (Symbol(after, ':') && (Is(significant, "public") || Is(significant, "private") || Is(significant, "protected") || Is(significant, "internal")))
            {
                access = Is(significant, "public") ? VariableDeclaration::Access::Public :
                    Is(significant, "private") ? VariableDeclaration::Access::Private :
                    Is(significant, "protected") ? VariableDeclaration::Access::Protected : VariableDeclaration::Access::Internal;
                cursor = after + 1;
                continue;
            }
            size_t keyword = significant;
            while (Symbol(keyword, '[')) keyword = Skip(_matches[keyword] + 1);
            while (IsModifier(keyword)) { if(InlineAccess(keyword))return; keyword = Skip(keyword + 1); }
            if(Is(keyword,"union"))
            {
                auto* structure=dynamic_cast<StructDeclaration*>(&container);
                const size_t body=Skip(keyword+1);
                if(!structure||fieldKind!=VariableDeclaration::Kind::Field||unionGroup||!Symbol(body,'{')){Report("Use an anonymous union { fields } block inside a struct.",keyword);return;}
                const size_t close=_matches[body],before=container.Fields.Count(),group=before+1;
                structure->IsUnion=true;
                ReadMembers(container,placements,body+1,close,fieldKind,inherited,group);
                if(container.Fields.Count()==before)Report("An anonymous union requires at least one field.",keyword);
                for(size_t n=before;n<container.Fields.Count();++n)if(container.GetField(n)->Accessibility==VariableDeclaration::Access::Default)container.GetField(n)->Accessibility=access;
                cursor=Skip(close+1);if(Symbol(cursor,';'))++cursor;continue;
            }
            IContainer::ContainerKind childKind;
            if (fieldKind != VariableDeclaration::Kind::EnumValue && fieldKind != VariableDeclaration::Kind::Local && DeclarationKind(keyword, childKind))
            {
                size_t next = 0;
                if (!FindDeclaration(start, keyword, next, childKind)) return;
                if (next > end)
                {
                    Report("Child declaration extends outside its container.", keyword);
                    return;
                }
                const auto* structure=dynamic_cast<const StructDeclaration*>(&container);
                const bool literalMethod=structure && structure->HasLiteralBase &&
                    (childKind==IContainer::ContainerKind::Node || childKind==IContainer::ContainerKind::Assembly || childKind==IContainer::ContainerKind::Event);
                if (container.GetKind() == IContainer::ContainerKind::Struct && !literalMethod)
                {
                    Report("Plain structs contain fields only; compiler-literal structs may also declare node/asm/event methods.", keyword);
                    cursor = next;
                    continue;
                }
                if (container.GetKind() == IContainer::ContainerKind::Library &&
                    childKind != IContainer::ContainerKind::Node && childKind != IContainer::ContainerKind::Assembly &&
                    childKind != IContainer::ContainerKind::Macro && childKind != IContainer::ContainerKind::Event)
                {
                    Report("Libraries contain fields and functions only; nested containers are not supported here.", keyword);
                    cursor = next;
                    continue;
                }
                if (container.GetKind() == IContainer::ContainerKind::Interface)
                {
                    if (childKind != IContainer::ContainerKind::Event)
                    {
                        Report("Interfaces accept event/function-pointer signatures and properties only; use 'event', not node/asm/macro or a nested container.", keyword);
                        cursor = next;
                        continue;
                    }
                    size_t terminator = Skip(keyword + 1);
                    while (terminator < next && !Symbol(terminator, '{') && !Symbol(terminator, ';'))
                    {
                        if (Symbol(terminator, '(') || Symbol(terminator, '[')) terminator = _matches[terminator] + 1;
                        else ++terminator;
                    }
                    if (!Symbol(terminator, ';'))
                    {
                        Report("Interface events cannot have implementation bodies; end the signature with ';'.", terminator);
                        cursor = next;
                        continue;
                    }
                }
                auto child = NewContainer(childKind);
                child->SetLines(Slice(ByteAt(start), ByteAt(next)));
                auto* declaration = static_cast<IContainer*>(child.Get());
                declaration->Parshe();
                if (!declaration->HasExplicitAccessibility) declaration->Accessibility = access;
                _errors = _errors || declaration->HasErrors();
                container.Declarations.Add(child);
                container.Members.Add(child);
                placements.Add({ ByteAt(start), ByteAt(next), static_cast<Anchor&&>(child) });
                cursor = next;
                continue;
            }
            if (fieldKind == VariableDeclaration::Kind::Field)
            {
                size_t next = 0;
                if (ReadProperty(container, placements, start, keyword, end, access, next))
                { if(unionGroup)Report("Union blocks contain fields only; implemented properties belong on graphs or blueprints.",keyword);cursor = next; continue; }
            }
            size_t finish = significant;
            const char separator = fieldKind == VariableDeclaration::Kind::EnumValue ? ',' : ';';
            while (finish < end && !Symbol(finish, separator))
            {
                if (Symbol(finish, '(') || Symbol(finish, '[') || Symbol(finish, '{')) finish = _matches[finish] + 1;
                else ++finish;
            }
            if (fieldKind != VariableDeclaration::Kind::EnumValue && finish == end)
            {
                if (container.GetKind() == IContainer::ContainerKind::Interface) Report("Expected an event or property signature in interface.", significant);
                else Report("Expected a field declaration ending in ';'.", significant);
                return;
            }
            const size_t next = finish < end ? finish + 1 : finish;
            if (container.GetKind() != IContainer::ContainerKind::Interface)
            {
                const size_t before = container.Fields.Count();
                AddField(container, placements, start, finish, next, fieldKind, access, inherited);
                for(size_t n=before;n<container.Fields.Count();++n){auto* field=container.GetField(n);field->UnionGroup=unionGroup;if(unionGroup&&(field->HasDefault||field->IsReference||field->IsConst))Report("Union fields cannot have defaults, const or reference storage.",significant);}
                if (fieldKind == VariableDeclaration::Kind::EnumValue && container.Fields.Count() == before)
                    Report("Invalid enum value declaration.", start);
                else if (container.Fields.Count() == before)
                    Report("Invalid field declaration.", start);
            }
            else Report("Interfaces cannot contain stored variables; declare a property or event signature instead.", significant);
            cursor = next;
        }
    }

    void ReadFields(IContainer& container)
    {
        container.Fields.Clear();
        container.Declarations.Clear();
        container.Properties.Clear();
        container.Members.Clear();
        size_t keyword = 0, afterDeclaration = 0;
        IContainer::ContainerKind kind;
        if (!FindDeclaration(0, keyword, afterDeclaration, kind)) return;
        const size_t name = Skip(keyword + 1);
        size_t cursor = Skip(name + 1);
        container.TemplateParameters.Clear();
        if(Symbol(cursor,'<'))
        {
            const size_t finish=AngleEnd(cursor);if(finish==None){Report("Unclosed template parameter list.",cursor);return;}
            cursor=Skip(cursor+1);
            while(cursor<finish-1)
            {
                IContainer::TemplateParameter parameter;
                if(Is(cursor,"const")){parameter.IsType=false;parameter.IsConst=true;cursor=Skip(cursor+1);}
                if(cursor>=finish || _tokens[cursor].kind!=Token::Identifier){Report("Expected template parameter type.",cursor);return;}
                const size_t parameterStart=cursor,look=Skip(cursor+1);
                const bool ellipsis=Symbol(look,'.')&&Symbol(Skip(look+1),'.')&&Symbol(Skip(Skip(look+1)+1),'.');
                const size_t packName=ellipsis?Skip(Skip(Skip(look+1)+1)+1):None;
                const bool explicitPack=packName<_tokens.Count()&&_tokens[packName].kind==Token::Identifier;
                const bool shorthand=kind==IContainer::ContainerKind::Blueprint && !explicitPack && (Symbol(look,',')||Symbol(look,'>')||ellipsis);
                if(shorthand)
                {
                    parameter.Type=TypeInfo::FromName("Wildcard");parameter.Name=_tokens[cursor].text;cursor=look;
                    if(Symbol(cursor,'.')){for(int n=0;n<3;++n){if(!Symbol(cursor,'.')){Report("Expected '...' after blueprint pack name.",cursor);return;}cursor=Skip(cursor+1);}parameter.IsPack=true;}
                    for(const auto& old:container.TemplateParameters)if(old.Name.Equals(parameter.Name)){Report("Duplicate template parameter name.",parameterStart);return;}
                    container.TemplateParameters.Add(static_cast<IContainer::TemplateParameter&&>(parameter));
                    if(parameter.IsPack&&!Symbol(cursor,'>')){Report("A blueprint type pack must be final.",cursor);return;}
                    if(Symbol(cursor,'>'))break;if(!Symbol(cursor,',')){Report("Expected ',' or '>' after blueprint parameter.",cursor);return;}cursor=Skip(cursor+1);continue;
                }
                const size_t restrictionStart=cursor;
                cursor=Skip(cursor+1);
                while(Symbol(cursor,'.') && !Symbol(Skip(cursor+1),'.'))
                {
                    cursor=Skip(cursor+1);if(cursor>=finish||_tokens[cursor].kind!=Token::Identifier){Report("Expected a qualified template restriction.",cursor);return;}
                    cursor=Skip(cursor+1);
                }
                if(Symbol(cursor,'<')){const size_t end=AngleEnd(cursor);if(end==None){Report("Unclosed template restriction.",cursor);return;}cursor=Skip(end);}
                while(Symbol(cursor,'[')){if(_matches[cursor]==None){Report("Unclosed template array restriction.",cursor);return;}cursor=Skip(_matches[cursor]+1);}
                VEUtils::Array<Token> restrictionTokens;for(size_t n=restrictionStart;n<cursor;++n)restrictionTokens.Add(_tokens[n]);
                VEUtils::String restrictionError;
                if(!TypeFormatParser::Parse(restrictionTokens,parameter.Type,restrictionError,true)){Report("Invalid template restriction.",restrictionStart);return;}
                if(parameter.Type.IsArray())parameter.IsType=true;
                if(!parameter.IsType && !parameter.Type.IsInteger()){Report("Value template parameters require an integer type.",restrictionStart);return;}
                if(Symbol(cursor,'.') && Symbol(Skip(cursor+1),'.') && Symbol(Skip(Skip(cursor+1)+1),'.'))
                {
                    if(kind!=IContainer::ContainerKind::Blueprint || !parameter.IsType){Report("Type packs are supported only in blueprint parameters.",cursor);return;}
                    parameter.IsPack=true;cursor=Skip(Skip(Skip(cursor+1)+1)+1);
                }
                if(cursor>=finish || _tokens[cursor].kind!=Token::Identifier){Report("Expected template parameter name.",cursor);return;}
                parameter.Name=_tokens[cursor].text;
                for(const auto& old:container.TemplateParameters)if(old.Name.Equals(parameter.Name)){Report("Duplicate template parameter name.",cursor);return;}
                container.TemplateParameters.Add(static_cast<IContainer::TemplateParameter&&>(parameter));cursor=Skip(cursor+1);
                if(parameter.IsPack && !Symbol(cursor,'>')){Report("A blueprint type pack must be the final parameter.",cursor);return;}
                if(Symbol(cursor,'>'))break;if(!Symbol(cursor,',')){Report("Expected ',' or '>' after template parameter.",cursor);return;}cursor=Skip(cursor+1);
            }
            cursor=Skip(finish);
        }
        VEUtils::Array<Placement> placements;
        using K = IContainer::ContainerKind;
        const bool function = kind == K::Node || kind == K::Macro || kind == K::Assembly || kind == K::Event;
        if (function)
        {
            ReadParameters(container, placements, cursor);
            cursor = Skip(_matches[cursor] + 1);
        }
        const size_t headerType = cursor;
        if(!function&&Symbol(cursor,':')&&Is(Skip(cursor+1),"const"))
        {TypeInfo extension;VEUtils::String error;size_t after=cursor;if(!TypeFormatParser::Prefix(_tokens,Skip(cursor+1),extension,after,error)){Report(error.CStr(),cursor);return;}container.CompilerLiteralExtension=extension;cursor=after;}
        while (cursor < _tokens.Count() && !Symbol(cursor, '{') && !Symbol(cursor, ';'))
        {
            if (function && Is(cursor, "pure")) static_cast<NodeDeclaration&>(container).IsPure = true;
            if (Symbol(cursor, '(') || Symbol(cursor, '[')) cursor = _matches[cursor] + 1;
            else ++cursor;
        }
        if (Symbol(cursor, '{'))
        {
            const size_t close = _matches[cursor];
            if (kind == K::Enum)
            {
                VEUtils::Array<Token> underlying;
                if (Symbol(headerType, ':')) CopyTokens(Skip(headerType + 1), TrimEnd(headerType + 1, cursor), underlying);
                if (underlying.IsEmpty())
                {
                    if (Symbol(headerType, ':')) Report("Expected a core value type after enum ':'.", headerType);
                    Token type; type.kind = Token::Identifier; type.text.Assign("int"); type.line = 0; type.col = 0;
                    underlying.Add(static_cast<Token&&>(type));
                }
                VariableDeclaration descriptor;
                descriptor.TypeTokens = underlying;
                DescribeFieldType(descriptor);
                static_cast<EnumDeclaration&>(container).UnderlyingType = descriptor.DeclaredType;
                if (!descriptor.DeclaredType.IsCoreValue())
                    Report("Enum underlying type must be a fixed-size core scalar value type; arrays, Wildcard and user-defined types are not supported.", headerType);
                ReadMembers(container, placements, cursor + 1, close, VariableDeclaration::Kind::EnumValue, &underlying);
            }
            else if (!function)
                ReadMembers(container, placements, cursor + 1, close, VariableDeclaration::Kind::Field);
            else
            {
                if(kind==K::Node||kind==K::Macro)ValidateHighLevelBody(cursor+1,close);
                ValidateLocalScopes(cursor+1,close);
                // Only explicit local blocks contain local declarations; node calls remain body source.
                size_t member = cursor + 1;
                while (member < close)
                {
                    member = Skip(member);
                    size_t declarationKeyword=member;
                    while(Symbol(declarationKeyword,'['))declarationKeyword=Skip(_matches[declarationKeyword]+1);
                    if(kind==K::Macro && Is(declarationKeyword,"blueprint"))
                    {
                        size_t next=0;K nestedKind=K::Blueprint;if(!FindDeclaration(member,declarationKeyword,next,nestedKind) || next>close)return;
                        auto child=NewContainer(K::Blueprint);child->SetLines(Slice(ByteAt(member),ByteAt(next)));
                        auto* declaration=static_cast<IContainer*>(child.Get());declaration->Parshe();
                        _errors=_errors||declaration->HasErrors();container.Declarations.Add(child);container.Members.Add(child);
                        placements.Add({ByteAt(member),ByteAt(next),child});member=next;continue;
                    }
                    if (Is(member, "local") && Symbol(Skip(member + 1), '{'))
                    {
                        const size_t open = Skip(member + 1), end = _matches[open];
                        ReadMembers(container, placements, open + 1, end, VariableDeclaration::Kind::Local);
                        member = end + 1;
                    }
                    else if (member < close)
                    {
                        if (!_tokens[member].IsTrivia() && !Symbol(member, ';')) static_cast<NodeDeclaration&>(container).HasUnboundBody = true;
                        if (Symbol(member, '(') || Symbol(member, '[') || Symbol(member, '{')) member = _matches[member] + 1;
                        else ++member;
                    }
                }
            }
        }
        // Replace only recognized source chunks with references; all separators/trivia outside them stay byte-identical.
        ApplyPlacements(container, placements, 0, _length);
    }

public:
    static LineArray ExpandLines(const LineArray& input)
    {
        LineArray output;
        for (const auto& line : input)
        {
            if (line.Type == Line::TypeKind::AnchorReference)
            {
                if (!line.Reference) continue;
                auto child = ExpandLines(line.Reference->GetLines());
                for (auto& item : child) output.Add(static_cast<Line&&>(item));
            }
            else output.Add(line);
        }
        return output;
    }

    explicit Parser(const LineArray& lines) : _lines(lines)
    {
        for (size_t i = 0; i < lines.Count(); ++i)
        {
            _lineOffsets.Add(_length);
            for (const auto& item : lines[i].Tokens)
            {
                if (item.kind == Token::EndOfFile) continue;
                Token token = item;
                token.line = static_cast<int>(i);
                _offsets.Add(_length + static_cast<size_t>(item.col));
                _tokens.Add(static_cast<Token&&>(token));
            }
            _length += lines[i].Raw.Length() + EndingLength(lines[i].Ending);
        }
        _matches.Resize(_tokens.Count());
        VEUtils::Array<size_t> stack;
        for (size_t i = 0; i < _tokens.Count(); ++i)
        {
            _matches[i] = None;
            const auto& token = _tokens[i];
            if (token.kind == Token::Invalid && !token.text.IsEmpty() &&
                (token.text[0] == '"' || token.text[0] == '\'' || token.text[0] == '\0' ||
                 (token.text.Length() >= 2 && token.text[0] == '/' && token.text[1] == '*')))
                Report("Unterminated literal/comment or invalid null byte.", i);
            if (Symbol(i, '(') || Symbol(i, '[') || Symbol(i, '{')) stack.Add(i);
            else if (Symbol(i, ')') || Symbol(i, ']') || Symbol(i, '}'))
            {
                const char open = Symbol(i, ')') ? '(' : Symbol(i, ']') ? '[' : '{';
                if (stack.IsEmpty() || !Symbol(stack[stack.Count() - 1], open))
                {
                    Report("Mismatched closing delimiter.", i);
                    continue;
                }
                const size_t match = stack[stack.Count() - 1];
                stack.RemoveAt(stack.Count() - 1);
                _matches[i] = match;
                _matches[match] = i;
            }
        }
        for (const auto index : stack) Report("Unclosed source scope.", index);
    }

    bool AttributeSectionOnly(AttributeSection& section)
    {
        const size_t first=Skip(0);if(_errors||!Symbol(first,'[')||!ReadSection(first,section))return false;
        const size_t end=Skip(_matches[first]+1);return end>=_tokens.Count()||_tokens[end].kind==Token::EndOfFile;
    }

    static LineArray TokenizeLines(const VEUtils::String& source)
    {
        LineArray lines;
        VEUtils::Array<size_t> starts;
        size_t first = 0;
        for (size_t i = 0; i < source.Length(); ++i)
        {
            if (source[i] != '\r' && source[i] != '\n') continue;
            Line line;
            line.Raw = source.Substring(first, i - first);
            line.SourceLine = lines.Count();
            line.Ending = source[i] == '\n' ? Line::EndingKind::LF : Line::EndingKind::CR;
            if (source[i] == '\r' && i + 1 < source.Length() && source[i + 1] == '\n')
            {
                line.Ending = Line::EndingKind::CRLF;
                ++i;
            }
            starts.Add(first);
            lines.Add(static_cast<Line&&>(line));
            first = i + 1;
        }
        Line tail;
        tail.Raw = source.Substring(first);
        tail.SourceLine = lines.Count();
        starts.Add(first);
        lines.Add(static_cast<Line&&>(tail));

        // Tokenize once across the document so block comments keep their lexical context.
        const auto tokens = Tokenizer::Tokenize(source);
        size_t offset = 0, lineIndex = 0;
        for (const auto& token : tokens)
        {
            const size_t end = offset + token.text.Length();
            while (offset < end)
            {
                while (lineIndex + 1 < lines.Count() && offset >= starts[lineIndex + 1]) ++lineIndex;
                const size_t lineEnd = starts[lineIndex] + lines[lineIndex].Raw.Length() + EndingLength(lines[lineIndex].Ending);
                const size_t finish = end < lineEnd ? end : lineEnd;
                Token fragment = token;
                fragment.text = token.text.Substring(offset - (end - token.text.Length()), finish - offset);
                fragment.line = static_cast<int>(lineIndex);
                fragment.col = static_cast<int>(offset - starts[lineIndex]);
                lines[lineIndex].Tokens.Add(static_cast<Token&&>(fragment));
                offset = finish;
            }
        }
        return lines;
    }

    bool ParseHeader(IContainer& container)
    {
        if(auto* tag=dynamic_cast<TagDeclaration*>(&container))return ReadTag(*tag);
        container.Name.Clear();
        container.Attributes.Clear();
        container.DocumentationComments.Clear();
        if (auto* node = dynamic_cast<NodeDeclaration*>(&container))
        {
            node->IsPure = node->Accessor == NodeDeclaration::AccessorKind::Get;
            node->HasUnboundBody = false;
        }
        container.Accessibility = VariableDeclaration::Access::Default;
        container.HasExplicitAccessibility = false;
        if (_errors) return false;
        size_t cursor = 0;
        bool seenAttributes = false;
        while (cursor < _tokens.Count())
        {
            if (_tokens[cursor].IsTrivia())
            {
                if (IsDoc(cursor))
                {
                    if (seenAttributes) Report("Documentation comments must precede the declaration's attributes.", cursor, true);
                    else container.DocumentationComments.Add(_tokens[cursor]);
                }
                ++cursor;
                continue;
            }
            if (!Symbol(cursor, '[')) break;
            seenAttributes = true;
            AttributeSection section;
            if (!ReadSection(cursor, section)) return false;
            if (section.Target == AttributeTarget::Assembly || section.Target == AttributeTarget::Module)
                Report("Assembly/module attributes belong at file scope before declarations.", cursor);
            else
                container.Attributes.Add(static_cast<AttributeSection&&>(section));
            cursor = _matches[cursor] + 1;
        }
        while (IsModifier(cursor))
        {
            if (AccessAt(cursor, container.Accessibility))
            {
                const auto* accessor=dynamic_cast<const NodeDeclaration*>(&container);
                if(!accessor || accessor->Accessor==NodeDeclaration::AccessorKind::None) {InlineAccess(cursor);return false;}
                container.HasExplicitAccessibility=true;
            }
            cursor = Skip(cursor + 1);
        }
        if (auto* node = dynamic_cast<NodeDeclaration*>(&container))
        {
            if (node->Accessor != NodeDeclaration::AccessorKind::None)
            {
                const char* name = node->Accessor == NodeDeclaration::AccessorKind::Get ? "get" : "set";
                if (!Is(cursor, name) || !node->AccessorValue)
                { Report("Invalid property accessor declaration.", cursor); return false; }
                node->Name.Assign(name);
                const size_t body = Skip(cursor + 1);
                if (!Symbol(body, '{') && !Symbol(body, ';'))
                { Report("Expected an accessor body or ';'.", body); return false; }
                const bool bodyless = Symbol(body, ';');
                // Interface accessors are function-pointer signatures, not
                // automatic properties that request generated backing storage.
                node->IsAutomaticAccessor = bodyless && node->Type != NodeDeclaration::Event;
                node->Fields.Clear(); node->Declarations.Clear(); node->Properties.Clear(); node->Members.Clear();
                node->Fields.Add(node->AccessorValue);
                VEUtils::Array<Placement> placements;
                const size_t finish = bodyless ? body + 1 : _matches[body] + 1;
                if (!bodyless)
                {
                    const size_t close = _matches[body];
                    ValidateHighLevelBody(body+1,close);
                    ValidateLocalScopes(body+1,close);
                    size_t member = body + 1;
                    while (member < close)
                    {
                        member = Skip(member);
                        if (Is(member, "local") && Symbol(Skip(member + 1), '{'))
                        {
                            const size_t open = Skip(member + 1), end = _matches[open];
                            ReadMembers(*node, placements, open + 1, end, VariableDeclaration::Kind::Local);
                            member = end + 1;
                        }
                        else if (member < close)
                        {
                            if (!_tokens[member].IsTrivia() && !Symbol(member, ';')) node->HasUnboundBody = true;
                            if (Symbol(member, '(') || Symbol(member, '[') || Symbol(member, '{')) member = _matches[member] + 1;
                            else ++member;
                        }
                    }
                }
                const size_t tail = Skip(finish);
                if (tail < _tokens.Count() && _tokens[tail].kind != Token::EndOfFile) Report("Unexpected text after property accessor.", tail);
                ApplyPlacements(*node, placements, 0, _length);
                return !_errors;
            }
        }
        IContainer::ContainerKind kind;
        if (!DeclarationKind(cursor, kind) || kind != container.GetKind())
        {
            Report("Source declaration does not match its container type.", cursor);
            return false;
        }
        if(auto* structure=dynamic_cast<StructDeclaration*>(&container))structure->IsUnion=false;
        cursor = Skip(cursor + 1);
        if (cursor >= _tokens.Count() || _tokens[cursor].kind != Token::Identifier)
        {
            Report("Expected a declaration name.", cursor);
            return false;
        }
        container.Name = _tokens[cursor].text;
        if (auto* structure=dynamic_cast<StructDeclaration*>(&container))
        {
            structure->HasLiteralBase=false; structure->LiteralBase=TypeInfo{}; structure->BaseTypes.Clear();
            size_t base=Skip(cursor+1);
            if(structure->IsUnion && Symbol(base,':')){Report("Unions cannot have extensions.",base);return false;}
            if (Symbol(base,':') && (Is(Skip(base+1),"const")||(_tokens[Skip(base+1)].text.Length()>6&&_tokens[Skip(base+1)].text.Substring(0,6).Equals(VEUtils::String("const_")))))
            {
                base=Skip(base+1);if(Is(base,"const"))base=Skip(base+1);
                TypeInfo literal;
                if (base>=_tokens.Count() || !TypeInfo::TryBuiltin(_tokens[base].text.CStr(),literal) ||
                    (!literal.IsCoreValue() && literal.Type!=TypeInfo::Kind::Boolean))
                    Report("Expected a compiler scalar literal after struct ': const'.",base);
                else if (!Symbol(Skip(base+1),'{'))
                    Report("A literal-backed struct has exactly one scalar base and no array shape.",Skip(base+1));
                else { structure->HasLiteralBase=true; structure->LiteralBase=literal; }
            }
            else if (Symbol(base,':'))
            {
                base=Skip(base+1);
                while (base<_tokens.Count() && !Symbol(base,'{'))
                {
                    VEUtils::String name;
                    if (_tokens[base].kind!=Token::Identifier) { Report("Expected a struct extension type.",base); break; }
                    name=_tokens[base].text; base=Skip(base+1);
                    while (Symbol(base,'.'))
                    {
                        base=Skip(base+1);
                        if (_tokens[base].kind!=Token::Identifier) { Report("Expected a qualified struct extension type.",base); break; }
                        name.Append("."); name.Append(_tokens[base].text.CStr()); base=Skip(base+1);
                    }
                    structure->BaseTypes.Add(TypeInfo::FromName(name.CStr()));
                    if (Symbol(base,',')) { base=Skip(base+1); continue; }
                    if (!Symbol(base,'{')) Report("Expected ',' or '{' after struct extension type.",base);
                    break;
                }
                if (!structure->BaseTypes.Count()) Report("Struct extension requires a base type.",base);
            }
        }
        if (kind == IContainer::ContainerKind::Library)
        {
            auto& library = static_cast<LibraryDeclaration&>(container);
            library.IsGlobal = false;
            size_t marker = Skip(cursor + 1);
            if (Symbol(marker, ':'))
            {
                marker = Skip(marker + 1);
                if (!Is(marker, "global")) Report("Expected 'global' after library ':'.", marker);
                else library.IsGlobal = true;
            }
        }
        if (!_errors) ReadFields(container);

        if (const auto* structure=dynamic_cast<const StructDeclaration*>(&container))
            if (structure->HasLiteralBase && structure->Fields.Count())
                Report("Literal-backed structs alias compiler storage; additional instance fields are not allowed.",cursor);
        if(const auto* structure=dynamic_cast<const StructDeclaration*>(&container))if(structure->IsUnion&&structure->BaseTypes.Count())Report("Structs with union storage cannot have extensions yet.",cursor);
        if (auto* node = dynamic_cast<NodeDeclaration*>(&container))
            if ((node->Type == NodeDeclaration::Assembly || node->Type == NodeDeclaration::Macro) && !node->HasValidExecutionPins())
            {
                if(node->Type==NodeDeclaration::Macro&&!node->GetExecPinCount(VariableDeclaration::Direction::In)&&!node->GetExecPinCount(VariableDeclaration::Direction::Out))
                    Report("Non-pure macros require explicit input and output exec pins; macros never receive implicit exec/then pins.",cursor);
                else Report("ASM/macro declarations with explicit exec pins require at least one 'in exec' and one 'out exec'; default execute/then pins are not added to an explicit signature.",cursor);
            }
        return !_errors;
    }

    bool ParseFile(VEUtils::Array<Anchor>& anchors, VEUtils::Array<AttributeSection>& globals, VEUtils::Array<Import>& imports,VEUtils::String& fileNamespace,VEUtils::Array<VEUtils::String>& fileUsings)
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
        struct NamespaceFrame { VEUtils::String Name;VEUtils::Array<VEUtils::String> Usings;bool Seen=false; };
        VEUtils::Array<NamespaceFrame> namespaces;
        bool fileScopedNamespace=false,namespaceBlock=false;
        const auto directiveName=[&](size_t& at,VEUtils::String& name)->bool
        {
            if(at>=_tokens.Count()||_tokens[at].kind!=Token::Identifier){Report("Expected a namespace path.",at);return false;}
            name=_tokens[at].text;at=Skip(at+1);
            while(Symbol(at,'.')){at=Skip(at+1);if(at>=_tokens.Count()||_tokens[at].kind!=Token::Identifier){Report("Expected a name after '.' in namespace path.",at);return false;}name.Append(".");name.Append(_tokens[at].text);at=Skip(at+1);}return true;
        };
        while (cursor < _tokens.Count())
        {
            const size_t significant = Skip(cursor);
            if (significant == _tokens.Count())
            {
                for (size_t i = cursor; i < significant; ++i)
                    if (IsDoc(i)) Report("Documentation comment has no declaration to document.", i, true);
                break;
            }
            if(Symbol(significant,'}'))
            {
                if(!namespaces.Count()){Report("Unexpected closing namespace brace.",significant);break;}
                const size_t after=significant+1,end=EndOffset(after);AddText(anchors,consumed,end);consumed=end;cursor=after;
                auto& frame=namespaces[namespaces.Count()-1];lexicalNamespace=frame.Name;lexicalUsings=frame.Usings;seenDeclaration=frame.Seen;namespaces.RemoveAt(namespaces.Count()-1);continue;
            }
            if(Is(significant,"namespace"))
            {
                size_t after=Skip(significant+1);VEUtils::String name;if(!directiveName(after,name))break;
                if(Symbol(after,';'))
                {
                    if(fileScopedNamespace||namespaceBlock||namespaces.Count()||seenDeclaration){Report("A file-scoped namespace must precede declarations and cannot be combined with namespace blocks.",significant);break;}
                    fileScopedNamespace=true;lexicalNamespace=name;fileNamespace=name;
                }
                else if(Symbol(after,'{'))
                {
                    if(fileScopedNamespace){Report("A file-scoped namespace cannot be combined with namespace blocks.",significant);break;}
                    NamespaceFrame frame;frame.Name=lexicalNamespace;frame.Usings=lexicalUsings;frame.Seen=true;namespaces.Add(frame);
                    lexicalNamespace=DeclarationNames::Join(lexicalNamespace,name);seenDeclaration=false;namespaceBlock=true;
                }
                else{Report("Expected ';' or '{' after namespace path.",after);break;}
                ++after;const size_t end=EndOffset(after);AddText(anchors,consumed,end);consumed=end;cursor=after;continue;
            }
            if(Is(significant,"using"))
            {
                if(seenDeclaration){Report("Using directives must precede declarations in their namespace scope.",significant);break;}
                size_t after=Skip(significant+1);VEUtils::String name;if(!directiveName(after,name))break;
                if(!Symbol(after,';')){Report("Expected ';' after using namespace path.",after);break;}
                bool duplicate=false;for(const auto& old:lexicalUsings)if(old.Equals(name))duplicate=true;if(!duplicate)lexicalUsings.Add(name);if(!namespaces.Count())fileUsings=lexicalUsings;
                ++after;const size_t end=EndOffset(after);AddText(anchors,consumed,end);consumed=end;cursor=after;continue;
            }
            if (Symbol(significant, '#'))
            {

                if(Is(Skip(significant+1),"tag"))
                {
                    size_t open=Skip(Skip(significant+1)+1);
                    if(!Symbol(open,'[')){Report("Expected allowed targets after #tag.",open);break;}
                    const size_t name=Skip(_matches[open]+1),parameters=Skip(name+1);
                    if(name>=_tokens.Count()||_tokens[name].kind!=Token::Identifier||!Symbol(parameters,'('))
                    {Report("Expected #tag [targets] Name(parameters).",name);break;}
                    size_t after=_matches[parameters]+1;
                    const size_t terminator=Skip(after);if(Symbol(terminator,';'))after=terminator+1;
                    while(after<_tokens.Count()&&_tokens[after].kind!=Token::NewLine&&_tokens[after].kind!=Token::EndOfFile)
                    {if(!_tokens[after].IsTrivia()){Report("Tags have no body or trailing declaration text.",after);break;}++after;}
                    if(_errors)break;
                    if(after<_tokens.Count()&&_tokens[after].kind==Token::NewLine)++after;
                    const size_t end=EndOffset(after);
                    Anchor anchor=MakeAnchor<TagDeclaration>();anchor->SetLines(Slice(consumed,end));
                    auto* tag=static_cast<TagDeclaration*>(anchor.Get());tag->HasLexicalNamespace=!lexicalNamespace.IsEmpty();tag->LexicalNamespace=lexicalNamespace;tag->LexicalUsings=lexicalUsings;
                    tag->Parshe();_errors=_errors||tag->HasErrors();anchors.Add(anchor);
                    consumed=end;cursor=after;seenDeclaration=true;continue;
                }

                size_t name=Skip(significant+1),literal=Skip(name+1);
                if(name>=_tokens.Count()||!_tokens[name].text.Equals(VEUtils::String("include")))
                {Report("Expected #include \"file.VoidScript\".",significant);break;}
                if(literal>=_tokens.Count()||_tokens[literal].kind!=Token::String||_tokens[literal].text.Length()<2)
                {Report("#include requires a quoted VoidScript file path.",name);break;}
                Import import;const auto& value=_tokens[literal].text;
                for(size_t n=1;n+1<value.Length();++n)
                {
                    if(value[n]=='\\'&&n+2<value.Length()&&(value[n+1]=='\\'||value[n+1]=='"'))++n;
                    import.Path.Append(value.CStr()+n,1);
                }
                if(import.Path.IsEmpty()){Report("#include path cannot be empty.",literal);break;}
                import.Line=_tokens[significant].line+1;import.Column=_tokens[significant].col+1;
                size_t after=literal+1;
                while(after<_tokens.Count()&&_tokens[after].kind!=Token::NewLine&&_tokens[after].kind!=Token::EndOfFile)
                {if(!_tokens[after].IsTrivia()){Report("Unexpected text after #include path.",after);break;}++after;}
                if(_errors)break;
                if(after<_tokens.Count()&&_tokens[after].kind==Token::NewLine)++after;
                const size_t end=EndOffset(after);
                AddText(anchors,consumed,end);consumed=end;cursor=after;imports.Add(static_cast<Import&&>(import));continue;
            }
            const AttributeTarget target = Symbol(significant, '[') ? SectionTarget(significant) : AttributeTarget::Default;
            if (target == AttributeTarget::Assembly || target == AttributeTarget::Module)
            {
                AttributeSection section;
                if (!ReadSection(significant, section)) break;
                if (seenDeclaration) Report("Assembly/module attributes must precede declarations.", significant);
                for (size_t i = cursor; i < significant; ++i)
                    if (IsDoc(i)) Report("Documentation comment does not annotate a file-level attribute.", i, true);
                globals.Add(static_cast<AttributeSection&&>(section));
                cursor = IncludeTrailing(_matches[significant] + 1);
                const size_t end = EndOffset(cursor);
                AddText(anchors, consumed, end);
                consumed = end;
                continue;
            }
            size_t keyword = 0, next = 0;
            IContainer::ContainerKind kind;
            if (!FindDeclaration(cursor, keyword, next, kind)) break;
            Anchor anchor;
            using K = IContainer::ContainerKind;
            switch (kind)
            {
            case K::Graph: anchor = MakeAnchor<GraphDeclaration>(); break;
            case K::Struct: anchor = MakeAnchor<StructDeclaration>(); break;
            case K::Blueprint: anchor = MakeAnchor<BlueprintDeclaration>(); break;
            case K::Interface: anchor = MakeAnchor<GraphInterfaceDeclaration>(); break;
            case K::Enum: anchor = MakeAnchor<EnumDeclaration>(); break;
            case K::Library: anchor = MakeAnchor<LibraryDeclaration>(); break;
            default:
                anchor = MakeAnchor<NodeDeclaration>();
                static_cast<NodeDeclaration*>(anchor.Get())->Type = kind == K::Assembly ? NodeDeclaration::Assembly :
                    kind == K::Macro ? NodeDeclaration::Macro : kind == K::Event ? NodeDeclaration::Event : NodeDeclaration::Node;
                break;
            }
            next = IncludeTrailing(next);
            const size_t end = EndOffset(next);
            anchor->SetLines(Slice(consumed, end));
            auto* container = static_cast<IContainer*>(anchor.Get());
            container->HasLexicalNamespace=!lexicalNamespace.IsEmpty();container->LexicalNamespace=lexicalNamespace;container->LexicalUsings=lexicalUsings;
            container->Parshe();
            _errors = _errors || container->HasErrors();
            anchors.Add(static_cast<Anchor&&>(anchor));
            seenDeclaration = true;
            cursor = next;
            consumed = end;
        }
        if(namespaces.Count()&&!_errors)Report("Unclosed namespace block.",_tokens.Count()? _tokens.Count()-1:0);
        AddText(anchors, consumed, _length);
        return !_errors;
    }
};

void Source::Parshe(VEUtils::String source)
{
    TemplatesExpanded=false;BindGenerated=nullptr;GeneratedContext=nullptr;
    if (source.Length() > static_cast<size_t>(INT_MAX))
    {
        _hasErrors = true;
        VEUtils::String message("error VS0301: Source exceeds the current tokenizer's index range.");
        Diagnostic::Write(message);
        return;
    }
    auto lines = Parser::TokenizeLines(source);
    Parser parser(lines);
    VEUtils::Array<Anchor> anchors;
    VEUtils::Array<AttributeSection> globals;
    VEUtils::Array<Import> imports;
    FileNamespace.Clear();FileUsings.Clear();
    _hasErrors = !parser.ParseFile(anchors, globals, imports,FileNamespace,FileUsings);
    Imports=static_cast<VEUtils::Array<Import>&&>(imports);
    Anchors = static_cast<VEUtils::Array<Anchor>&&>(anchors);
    GlobalAttributes = static_cast<VEUtils::Array<AttributeSection>&&>(globals);
    for(const auto& anchor:Anchors) if(const auto* c=dynamic_cast<const IContainer*>(anchor.Get()))
    { VEUtils::String error; if(!DeclarationNames::Validate(*c,error)) { _hasErrors=true; Diagnostic::Write(error); } }
}

bool Source::ParsheAttributeSection(const VEUtils::String& text,AttributeSection& result,VEUtils::String& error)
{
    auto lines=Parser::TokenizeLines(text);Parser parser(lines);AttributeSection section;
    if(!parser.AttributeSectionOnly(section)){error=VEUtils::String("Invalid attribute section.");return false;}
    result=static_cast<AttributeSection&&>(section);return true;
}

bool Source::ParsheContainer(IContainer& container)
{
    // Builders and virtual placements can change text without updating cached
    // tokens. Retokenize the materialized source, including generated calls.
    auto lines = Parser::TokenizeLines(container.Generate());
    const auto original = Parser::ExpandLines(container.GetLines());
    if (original.Count())
        for (size_t i = 0; i < lines.Count(); ++i)
        {
            lines[i].SourceLine = original[0].SourceLine + i;
            lines[i].SourceColumn = i == 0 ? original[0].SourceColumn : 0;
        }
    Parser parser(lines);
    return parser.ParseHeader(container);
}

void IContainer::Parshe()
{
    _hasErrors = !Source::ParsheContainer(*this);
    VEUtils::String error; if(!DeclarationNames::Validate(*this,error)) { _hasErrors=true; Diagnostic::Write(error); }
}
