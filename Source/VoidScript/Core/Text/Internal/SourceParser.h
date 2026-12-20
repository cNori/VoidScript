#pragma once
// Source parser state; token/layout, attributes, fields and scopes have separate implementations.
#include "../Source.h"
#include "../../Graph/Names.h"
#include "../../Graph/Containers.h"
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
    void ValidateLocalScopes(size_t first, size_t end);
    void ValidateHighLevelBody(size_t first, size_t end);
    void Report(const char* message, size_t token, bool warning = false);

    bool Is(size_t index, const char* text) const;
    bool Symbol(size_t index, char value) const;
    bool IsDoc(size_t index) const;
    size_t Skip(size_t index) const;
    size_t EndOffset(size_t next) const;
    static size_t EndingLength(Line::EndingKind ending);
    static const char* EndingText(Line::EndingKind ending);
    static AttributeTarget Target(const VEUtils::String& text);
    AttributeTarget SectionTarget(size_t open) const;
    bool ReadSection(size_t open, AttributeSection& section);

    bool DeclarationKind(size_t index, IContainer::ContainerKind& kind) const;
    bool IsModifier(size_t index) const;
    bool AccessAt(size_t index, VariableDeclaration::Access& access) const;
    bool InlineAccess(size_t index);
    bool FindDeclaration(size_t start, size_t& keyword, size_t& next, IContainer::ContainerKind& kind);

    size_t IncludeTrailing(size_t next) const;
    LineArray Slice(size_t first, size_t last) const;
    void AddText(VEUtils::Array<Anchor>& anchors, size_t first, size_t last);

    size_t ByteAt(size_t token) const;
    size_t TrimEnd(size_t first, size_t end) const;
    void CopyTokens(size_t first, size_t end, VEUtils::Array<Token>& output) const;
    size_t ReadPrefix(size_t cursor,
                      size_t end,
                      VEUtils::Array<AttributeSection>& attributes,
                      VEUtils::Array<Token>* docs = nullptr);

    VEUtils::SharedObject<VariableDeclaration::Value> ReadValue(size_t first, size_t end);

    bool DescribeFieldType(VariableDeclaration& field);

    size_t AngleEnd(size_t first) const;

    bool ReadField(size_t first,
                   size_t end,
                   VariableDeclaration& field,
                   const VEUtils::Array<Token>* inherited = nullptr,
                   bool requireFlow = true);

    struct Placement
    {
        size_t First;
        size_t Last;
        Anchor Reference;
    };

    void AddField(IContainer& container,
                  VEUtils::Array<Placement>& placements,
                  size_t first,
                  size_t end,
                  size_t sourceEnd,
                  VariableDeclaration::Kind kind,
                  VariableDeclaration::Access access,
                  const VEUtils::Array<Token>* inherited = nullptr,
                  bool requireFlow = true);

    void ApplyPlacements(Source::IAnchor& container,
                         const VEUtils::Array<Placement>& placements,
                         size_t first,
                         size_t last);

    bool ReadProperty(IContainer& container,
                      VEUtils::Array<Placement>& placements,
                      size_t first,
                      size_t keyword,
                      size_t end,
                      VariableDeclaration::Access access,
                      size_t& next);

    struct ParameterRules
    {
        bool RequireFlow = true;
        bool AllowDefaults = true;
        bool AllowFlow = true;
        bool AllowReferences = true;
        bool AllowExec = true;
    };
    void ReadParameters(IContainer& container,
                        VEUtils::Array<Placement>& placements,
                        size_t open,
                        const ParameterRules* rules = nullptr);

    bool ReadTag(TagDeclaration& tag);

    static Anchor NewContainer(IContainer::ContainerKind kind);

    void ReadMembers(IContainer& container,
                     VEUtils::Array<Placement>& placements,
                     size_t first,
                     size_t end,
                     VariableDeclaration::Kind fieldKind,
                     const VEUtils::Array<Token>* inherited = nullptr,
                     size_t unionGroup = 0);

    void ReadFields(IContainer& container);

public:
    static LineArray ExpandLines(const LineArray& input);

    explicit Parser(const LineArray& lines) : _lines(lines)
    {
        for (size_t i = 0; i < lines.Count(); ++i)
        {
            _lineOffsets.Add(_length);
            for (const auto& item : lines[i].Tokens)
            {
                if (item.kind == Token::EndOfFile)
                    continue;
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
            if (Symbol(i, '(') || Symbol(i, '[') || Symbol(i, '{'))
                stack.Add(i);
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
        for (const auto index : stack)
            Report("Unclosed source scope.", index);
    }

    bool AttributeSectionOnly(AttributeSection& section);

    static LineArray TokenizeLines(const VEUtils::String& source);

    bool ParseHeader(IContainer& container);

    bool ParseFile(VEUtils::Array<Anchor>& anchors,
                   VEUtils::Array<AttributeSection>& globals,
                   VEUtils::Array<Import>& imports,
                   VEUtils::String& fileNamespace,
                   VEUtils::Array<VEUtils::String>& fileUsings);
};
