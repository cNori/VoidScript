#pragma once
#include "Containers.h"
#include "Names.h"

// Reparsing joins trivia anchors across files. Transfer semantic metadata by
// declaration identity; source placement indices are not declaration identities.
class SourceMetadata
{
    using Text = VEUtils::String;
    static Text Tokens(const VEUtils::Array<Tokenizer::Token>& tokens)
    {
        Text result;
        for (const auto& token : tokens)
            if (!token.IsTrivia())
            {
                result.Append(token.text);
                result.Append(" ");
            }
        return result;
    }
    static bool SameField(const VariableDeclaration& a, const VariableDeclaration& b)
    {
        return a.Name.Equals(b.Name) && a.Type == b.Type && a.Flow == b.Flow && a.IsConst == b.IsConst &&
               a.IsReference == b.IsReference && Tokens(a.TypeTokens).Equals(Tokens(b.TypeTokens)) &&
               Tokens(a.ArrayShape).Equals(Tokens(b.ArrayShape));
    }
    static bool Same(const IContainer& a, const IContainer& b)
    {
        if (a.GetKind() != b.GetKind() ||
            !DeclarationNames::Qualify(a, Text()).Equals(DeclarationNames::Qualify(b, Text())) ||
            a.TemplateParameters.Count() != b.TemplateParameters.Count())
            return false;
        for (size_t n = 0; n < a.TemplateParameters.Count(); ++n)
        {
            const auto& x = a.TemplateParameters[n];
            const auto& y = b.TemplateParameters[n];
            if (!x.Name.Equals(y.Name) || x.IsType != y.IsType || x.IsPack != y.IsPack || x.IsConst != y.IsConst ||
                !x.Type.Name.Equals(y.Type.Name) || !x.Type.ArrayShape.Equals(y.Type.ArrayShape))
                return false;
        }
        if (dynamic_cast<const NodeDeclaration*>(&a))
        {
            size_t i = 0, j = 0;
            for (;;)
            {
                while (i < a.Fields.Count() && a.GetField(i)->Type != VariableDeclaration::Kind::Parameter)
                    ++i;
                while (j < b.Fields.Count() && b.GetField(j)->Type != VariableDeclaration::Kind::Parameter)
                    ++j;
                if (i == a.Fields.Count() || j == b.Fields.Count())
                    return i == a.Fields.Count() && j == b.Fields.Count();
                if (!SameField(*a.GetField(i++), *b.GetField(j++)))
                    return false;
            }
        }
        return true;
    }

public:
    static void Copy(const IContainer& from, IContainer& to)
    {
        to.DiagnosticFile = from.DiagnosticFile;
        to.HasLexicalNamespace = from.HasLexicalNamespace;
        to.LexicalNamespace = from.LexicalNamespace;
        to.LexicalUsings = from.LexicalUsings;
        to.IsSyntheticFormat = from.IsSyntheticFormat;
        to.CompilerValueType = from.CompilerValueType;
        to.BlueprintMembers = from.BlueprintMembers;
        to.LiteralBaseField = from.LiteralBaseField;
        to.CompilerLiteralExtension = from.CompilerLiteralExtension;
        to.IsReadOnlySource = from.IsReadOnlySource;
        to.IsCompilerDefault = from.IsCompilerDefault;
        to.NativeLayout = from.NativeLayout;
        to.NativeDescriptor = from.NativeDescriptor;
        to.NativeCatalogue = from.NativeCatalogue;
        to.NativeBases = from.NativeBases;
        for (const auto& anchor : to.Fields)
        {
            auto* field = static_cast<VariableDeclaration*>(anchor.Get());
            const VariableDeclaration* match = nullptr;
            bool ambiguous = false;
            for (const auto& old : from.Fields)
                if (SameField(*static_cast<const VariableDeclaration*>(old.Get()), *field))
                {
                    if (match)
                    {
                        ambiguous = true;
                        break;
                    }
                    match = static_cast<const VariableDeclaration*>(old.Get());
                }
            if (!match || ambiguous)
                continue;
            field->DeclaredType = match->DeclaredType;
            field->DeclaredType.SymbolId = 0;
            if (field->DeclaredType.Format)
            {
                field->DeclaredType.Format =
                    decltype(field->DeclaredType.Format)(new TypeFormat(*field->DeclaredType.Format));
                for (auto& node : field->DeclaredType.Format->Nodes)
                    node.Type.SymbolId = 0;
                field->DeclaredType.Format->Rebuild();
            }
        }
        Copy(from.Declarations, to.Declarations);
    }
    static void Copy(const VEUtils::Array<Source::Anchor>& from, const VEUtils::Array<Source::Anchor>& to)
    {
        for (const auto& anchor : to)
        {
            auto* output = dynamic_cast<IContainer*>(anchor.Get());
            if (!output)
                continue;
            const IContainer* match = nullptr;
            bool ambiguous = false;
            for (const auto& old : from)
                if (const auto* input = dynamic_cast<const IContainer*>(old.Get()))
                    if (Same(*input, *output))
                    {
                        if (match)
                        {
                            ambiguous = true;
                            break;
                        }
                        match = input;
                    }
            if (match && !ambiguous)
                Copy(*match, *output);
        }
    }
};