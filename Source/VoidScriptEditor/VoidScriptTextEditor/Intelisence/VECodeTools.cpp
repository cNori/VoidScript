#include "VECodeTools.h"
#include "../../LLMLink/Json.h"
#include "Core/Text/SourceDiagnostics.h"
#include "Core/Text/SourceImports.h"
#include "Core/Text/TypeFormatParser.h"
#include "Core/Graph/Names.h"
#include "Host/ProjectConfiguration.h"
#include "Host/EngineBindings.h"
#include "Host/CompilationScheduler.h"
#include "Diagnostic.h"
#include "Engine/Utilities/StringConverter.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>
namespace
{
    using Text = decltype(TypeInfo().Name);
    String LocatedParseError(const Text& text, const String& path, const Text& source);
    String Host(const Text& value)
    {
        String result;
        result.SetUTF8(value.CStr(), static_cast<int>(value.Length()));
        return result;
    }
    const char* Kind(IContainer::ContainerKind kind)
    {
        switch (kind)
        {
        case IContainer::ContainerKind::Node:
            return "node";
        case IContainer::ContainerKind::Assembly:
            return "asm";
        case IContainer::ContainerKind::Macro:
            return "macro";
        case IContainer::ContainerKind::Event:
            return "event";
        case IContainer::ContainerKind::Graph:
            return "graph";
        case IContainer::ContainerKind::Interface:
            return "interface";
        case IContainer::ContainerKind::Struct:
            return "struct";
        case IContainer::ContainerKind::Enum:
            return "enum";
        case IContainer::ContainerKind::Library:
            return "library";
        case IContainer::ContainerKind::Blueprint:
            return "blueprint";
        case IContainer::ContainerKind::Tag:
            return "tag";
        }
        return "";
    }
    void Bounds(const Source::IAnchor& anchor, int& first, int& last)
    {
        for (const auto& line : anchor.GetLines())
        {
            if (line.Type == Source::Line::TypeKind::AnchorReference)
            {
                if (line.Reference)
                    Bounds(*line.Reference.Get(), first, last);
            }
            else
            {
                const int n = static_cast<int>(line.SourceLine);
                if (n < first)
                    first = n;
                if (n > last)
                    last = n;
            }
        }
    }
    Text Type(const VariableDeclaration& field)
    {
        if (field.DeclaredType.Format)
            return field.DeclaredType.Format->Spelling(field.DeclaredType.Format->Root);
        Text type(field.DeclaredType.IsLiteralType ? "const " : "");
        type.Append(field.DeclaredType.Name);
        type.Append(field.DeclaredType.ArrayShape);
        return type;
    }
    TypeInfo FormatType(TypeInfo type)
    {
        if (type.IsArray() && !type.Format)
        {
            Text spelling(type.IsLiteralType ? "const " : "");
            spelling.Append(type.Name);
            spelling.Append(type.ArrayShape);
            TypeInfo parsed;
            Text error;
            if (TypeFormatParser::Parse(Tokenizer::Tokenize(spelling), parsed, error, true))
                return parsed;
        }
        return type;
    }
    Text SymbolType(const TypeInfo& input)
    {
        const auto type = FormatType(input);
        if (type.Format)
            return TypeFormat::SyntheticName(type.Format->Nodes[type.Format->Root].Key);
        Text name(type.IsLiteralType ? "const " : "");
        name.Append(type.Name);
        return name;
    }
    void FormatSymbols(const TypeInfo& input, Array<VECodeSymbol>& output)
    {
        const auto type = FormatType(input);
        if (!type.Format)
            return;
        const auto& tree = *type.Format;
        for (size_t n = 0; n < tree.Nodes.Count(); ++n)
        {
            const auto& node = tree.Nodes[n];
            if (node.Form == TypeFormat::Kind::Named)
                continue;
            Text identity = TypeFormat::SyntheticName(node.Key);
            bool found = false;
            for (const auto& old : output)
                if (old.Kind == TEXT("format") && old.QualifiedName == Host(identity))
                    found = true;
            if (found)
                continue;
            VECodeSymbol record;
            record.Name = record.QualifiedName = Host(identity);
            record.Kind = TEXT("format");
            record.Signature = Host(tree.Spelling(n));
            output.Add(record);
            if (node.Form == TypeFormat::Kind::Group)
                for (const auto& member : node.Members)
                {
                    VECodeSymbol field;
                    field.Owner = record.QualifiedName;
                    field.Name = Host(member.Name);
                    field.QualifiedName = Host(DeclarationNames::Join(identity, member.Name));
                    field.Kind = TEXT("field");
                    field.Type = Host(SymbolType(tree.SubType(member.Type)));
                    field.Signature = Host(tree.Spelling(member.Type)) + TEXT(" ") + field.Name;
                    output.Add(field);
                }
            else
            {
                VECodeSymbol element;
                element.Owner = record.QualifiedName;
                element.Name = TEXT("[]");
                element.Kind = TEXT("arrayelement");
                element.Type = Host(SymbolType(tree.SubType(node.Element)));
                output.Add(element);
                for (const auto* name : {"Data", "Count"})
                {
                    VECodeSymbol field;
                    field.Owner = record.QualifiedName;
                    field.Name = String(name);
                    field.QualifiedName = Host(DeclarationNames::Join(identity, Text(name)));
                    field.Kind = TEXT("field");
                    field.Type = String(!strcmp(name, "Data") ? "pointer" : "ulong");
                    field.Signature = TEXT("readonly ") + field.Type + TEXT(" ") + field.Name;
                    output.Add(field);
                }
            }
        }
    }
    void Visit(const IContainer& container, const Text& enclosing, bool global, Array<VECodeSymbol>& output)
    {
        const auto name = DeclarationNames::Qualify(container, enclosing);
        VECodeSymbol symbol;
        symbol.Name = Host(container.Name);
        symbol.QualifiedName = Host(name);
        Text scope = enclosing;
        DeclarationNames::Namespace(container, scope);
        symbol.Owner = Host(scope);
        symbol.Kind = String(Kind(container.GetKind()));
        symbol.Global = global;
        if (const auto* structure = dynamic_cast<const StructDeclaration*>(&container))
            if (structure->IsUnion)
                symbol.NativeInfo = TEXT("Anonymous union field storage; no active-member tag.");
        int first = 0x7fffffff, last = 0;
        Bounds(container, first, last);
        symbol.StartLine = first == 0x7fffffff ? 0 : first;
        symbol.EndLine = last;
        const auto* tag = dynamic_cast<const TagDeclaration*>(&container);
        Text signature(Kind(container.GetKind()));
        if (tag)
        {
            signature = Text("#tag [");
            for (size_t n = 0; n < tag->AllowedTargets.Count(); ++n)
            {
                if (n)
                    signature.Append(",");
                signature.Append(tag->AllowedTargets[n]);
            }
            signature.Append("]");
        }
        signature.Append(" ");
        signature.Append(name);
        auto* node = dynamic_cast<const NodeDeclaration*>(&container);
        if (node || tag)
        {
            signature.Append("(");
            for (size_t n = 0; n < container.Fields.Count(); ++n)
            {
                const auto* field = container.GetField(n);
                if (field->Type != VariableDeclaration::Kind::Parameter)
                    continue;
                if (signature[signature.Length() - 1] != '(')
                    signature.Append(", ");
                if (field->Flow != VariableDeclaration::Direction::None)
                    signature.Append(field->Flow == VariableDeclaration::Direction::Out ? "out " : "in ");
                if (field->IsConst && !field->DeclaredType.IsLiteralType)
                    signature.Append("const ");
                signature.Append(Type(*field));
                if (field->IsReference)
                    signature.Append("&");
                signature.Append(" ");
                signature.Append(field->Name);
                if (field->HasDefault && field->Default)
                {
                    signature.Append(" = ");
                    for (const auto& token : field->Default->Tokens)
                        signature.Append(token.text);
                }
            }
            signature.Append(")");
            if (node && node->IsPure)
                signature.Append(" pure");
        }
        symbol.Signature = Host(signature);
        if (container.NativeLayout.NativeSymbol)
            symbol.NativeInfo = String::Format(TEXT("VE_Reflect: size {0} bytes, alignment {1} bytes"),
                                               static_cast<uint64>(container.NativeLayout.NativeSize),
                                               static_cast<uint64>(container.NativeLayout.NativeAlignment));
        for (const auto& section : container.Attributes)
            for (const auto& attribute : section.Attributes)
                if (attribute.Name.Equals(Text("NativeCppType")) || attribute.Name.Equals(Text("NativeCppHeader")) ||
                    attribute.Name.Equals(Text("External")))
                {
                    Text detail = attribute.Name;
                    detail.Append("(");
                    for (const auto& token : attribute.Arguments)
                        detail.Append(token.text);
                    detail.Append(")");
                    if (!symbol.NativeInfo.IsEmpty())
                        symbol.NativeInfo += TEXT("\n");
                    symbol.NativeInfo += Host(detail);
                }
        if (!node && container.GetKind() != IContainer::ContainerKind::Library)
        {
            bool bases = false;
            int square = 0, round = 0, angle = 0;
            Text base;
            for (const auto& token : Tokenizer::Tokenize(container.Generate()))
            {
                if (token.IsTrivia())
                    continue;
                if (token.text.Equals(Text("{")) && !square && !round)
                    break;
                if (token.text.Equals(Text("[")))
                    ++square;
                if (token.text.Equals(Text("]")))
                {
                    --square;
                    continue;
                }
                if (square)
                    continue;
                if (token.text.Equals(Text("(")))
                    ++round;
                if (token.text.Equals(Text(")")))
                    --round;
                if (round)
                    continue;
                if (token.text.Equals(Text(":")))
                {
                    bases = true;
                    continue;
                }
                if (!bases)
                    continue;
                if (token.text.Equals(Text("<")))
                    ++angle;
                if (token.text.Equals(Text(">")))
                    --angle;
                if (token.text.Equals(Text(",")) && !angle)
                {
                    if (base.Length())
                        symbol.Bases += Host(base) + TEXT("\n");
                    base.Clear();
                }
                else
                    base.Append(token.text);
            }
            if (base.Length())
                symbol.Bases += Host(base) + TEXT("\n");
        }
        output.Add(symbol);
        if (container.CompilerLiteralExtension.IsArray())
        {
            FormatSymbols(container.CompilerLiteralExtension, output);
            VECodeSymbol base;
            base.Name = TEXT("base");
            base.Owner = Host(name);
            base.QualifiedName = Host(DeclarationNames::Join(name, Text("base")));
            base.Type = Host(SymbolType(container.CompilerLiteralExtension));
            base.Kind = TEXT("field");
            base.Signature = TEXT("readonly literal base");
            base.StartLine = symbol.StartLine;
            base.EndLine = symbol.EndLine;
            output.Add(base);
        }

        for (const auto& parameter : container.TemplateParameters)
        {
            VECodeSymbol value;
            value.Name = Host(parameter.Name);
            value.Owner = Host(name);
            value.QualifiedName = Host(DeclarationNames::Join(name, parameter.Name));
            value.Kind = parameter.IsType ? TEXT("template") : TEXT("templatevalue");
            auto restriction = parameter.Type.Format ? parameter.Type.Format->Spelling(parameter.Type.Format->Root)
                                                     : parameter.Type.Name;
            if (!parameter.Type.Format)
                restriction.Append(parameter.Type.ArrayShape);
            value.Type = Host(restriction);
            if (parameter.IsType && !parameter.Type.IsArray() && !parameter.Type.IsWildcard() &&
                !parameter.Type.IsGenericCategory())
                value.Bases = Host(parameter.Type.Name);
            value.Signature = TEXT("template ") + value.Type + TEXT(" ") + value.Name;
            value.StartLine = symbol.StartLine;
            value.EndLine = symbol.EndLine;
            output.Add(value);
            if (parameter.Type.IsArray() || (parameter.IsType && !parameter.Type.Template && !parameter.Type.Format &&
                                             parameter.Type.Type == TypeInfo::Kind::Unresolved &&
                                             strchr(parameter.Type.Name.CStr(), '.') == nullptr))
            {
                auto capture = value;
                capture.Type = TEXT("Wildcard");
                capture.Bases = String::Empty;
                if (!parameter.Type.Name.Equals(parameter.Name) && parameter.Type.Type == TypeInfo::Kind::Unresolved)
                {
                    capture.Name = Host(parameter.Type.Name);
                    capture.QualifiedName = Host(DeclarationNames::Join(name, parameter.Type.Name));
                    capture.Signature = TEXT("captured element type ") + capture.Name;
                    output.Add(capture);
                }
                for (const auto& token : Tokenizer::Tokenize(parameter.Type.ArrayShape))
                    if (token.kind == Tokenizer::Token::Identifier)
                    {
                        capture.Name = Host(token.text);
                        capture.QualifiedName = Host(DeclarationNames::Join(name, token.text));
                        capture.Kind = TEXT("templatevalue");
                        capture.Type = TEXT("ulong");
                        capture.Signature = TEXT("captured array extent ") + capture.Name;
                        output.Add(capture);
                    }
            }
        }
        for (size_t n = 0; n < container.Fields.Count(); ++n)
        {
            const auto* field = container.GetField(n);
            VECodeSymbol value;
            value.Name = Host(field->Name);
            value.Owner = Host(name);
            value.QualifiedName = Host(DeclarationNames::Join(name, field->Name));
            value.Kind = field->Type == VariableDeclaration::Kind::Parameter ? TEXT("parameter") : TEXT("field");
            value.Type = Host(SymbolType(field->DeclaredType));
            FormatSymbols(field->DeclaredType, output);
            value.Direction = field->Flow == VariableDeclaration::Direction::Out  ? TEXT("out")
                              : field->Flow == VariableDeclaration::Direction::In ? TEXT("in")
                                                                                  : String::Empty;
            value.Signature = Host(field->Generate());
            if (field->HasNativeField)
                value.NativeInfo =
                    String::Format(TEXT("VE_Reflect: native field offset {0} bits"), field->NativeFieldOffsetBits);
            value.StartLine = symbol.StartLine;
            value.EndLine = symbol.EndLine;
            output.Add(value);
        }
        for (const auto& child : container.Properties)
        {
            auto* field = dynamic_cast<const VariableDeclaration*>(child.Get());
            if (!field)
                continue;
            VECodeSymbol value;
            value.Name = Host(field->Name);
            value.Owner = Host(name);
            value.QualifiedName = Host(DeclarationNames::Join(name, field->Name));
            value.Kind = TEXT("property");
            value.Type = Host(Type(*field));
            value.Signature = value.Type + TEXT(" ") + value.Name;
            output.Add(value);
        }
        const auto* library = dynamic_cast<const LibraryDeclaration*>(&container);
        for (const auto& child : container.Declarations)
            if (auto* declaration = dynamic_cast<const IContainer*>(child.Get()))
                Visit(*declaration, name, library && library->IsGlobal, output);
    }
} // namespace
Array<VECodeSymbol> VECodeTools::ParseSymbols(const String& source)
{
    Diagnostic::Clear();
    Source parsed;
    StringAsUTF8<> utf8(source.Get(), source.Length());
    parsed.Parshe(Text(utf8.Get()));
    Array<VECodeSymbol> output;
    for (const auto& anchor : parsed.Anchors)
        if (auto* container = dynamic_cast<const IContainer*>(anchor.Get()))
            Visit(*container, Text(), false, output);
    Diagnostic::Clear();
    return output;
}
Array<String> VECodeTools::ParseDiagnostics(const String& source)
{
    Diagnostic::Clear();
    Source parsed;
    StringAsUTF8<> utf8(source.Get(), source.Length());
    parsed.Parshe(Text(utf8.Get()));
    Array<String> output;
    for (size_t n = 0; n < Diagnostic::Count(); ++n)
        output.Add(LocatedParseError(Diagnostic::Get(n), String::Empty, Text(utf8.Get())));
    if (parsed.HasErrors() && output.IsEmpty())
        output.Add(TEXT("Source is incomplete or contains a parse error."));
    Diagnostic::Clear();
    return output;
}
Array<String> VECodeTools::GetProjectSourceFiles()
{
    Array<String> files;
    String error;
    VoidScriptHost::ProjectConfiguration::CollectSources(VoidScriptHost::ProjectConfiguration::Get(), files, error);
    return files;
}
String VECodeTools::GetNativeSource()
{
    return String(VoidScriptHost::EngineBindings::Source());
}

Array<VECodeSymbol> VECodeTools::GetNativeSymbols()
{
    Diagnostic::Clear();
    Source parsed;
    parsed.Parshe(Text(VoidScriptHost::EngineBindings::Source()));
    Text error;
    const bool projected = VoidScriptHost::EngineBindings::Project(parsed, error);
    Array<VECodeSymbol> output;
    for (const auto& anchor : parsed.Anchors)
        if (auto* container = dynamic_cast<const IContainer*>(anchor.Get()))
            Visit(*container, Text(), false, output);
    if (!projected)
    {
        VECodeSymbol failure;
        failure.Name = TEXT("VE_Reflect");
        failure.Kind = TEXT("diagnostic");
        failure.Signature = Host(error);
        output.Add(failure);
    }
    Diagnostic::Clear();
    return output;
}

Array<VECodeSymbol> VECodeTools::GetInstructionSymbols()
{
    Array<VECodeSymbol> output;
    for (int k = 0; k < static_cast<int>(AssemblyInstruction::Invalid); ++k)
    {
        auto kind = static_cast<AssemblyInstruction::TypeKind>(k);
        if (kind == AssemblyInstruction::Label)
            continue;
        AssemblyInstruction instruction;
        instruction.Kind = kind;
        unsigned long long minimum = 0, maximum = 0;
        if (!instruction.GetExpectedParamiterCount(minimum, maximum))
            continue;
        for (size_t n = 0; n < minimum; ++n)
        {
            AssemblyInstruction::Paramiter parameter;
            parameter.ParamiterText = Text("operand");
            instruction.Paramiters.Add(parameter);
        }
        auto spelling = instruction.Generate();
        size_t length = 0;
        while (length < spelling.Length() && spelling[length] != ' ' && spelling[length] != ';')
            ++length;
        if (!length)
            continue;
        VECodeSymbol symbol;
        symbol.Name = Host(spelling.Substring(0, length));
        symbol.QualifiedName = symbol.Name;
        symbol.Kind = TEXT("instruction");
        Text detail = spelling.Substring(0, length);
        detail.Append(" ");
        AssemblyInstruction::Contract contract;
        if (AssemblyInstruction::GetContract(kind, static_cast<size_t>(minimum), contract))
            for (size_t n = 0; n < minimum; ++n)
            {
                if (n)
                    detail.Append(", ");
                const auto rule = contract.Rule(n);
                detail.Append(rule.Flow == AssemblyInstruction::Paramiter::Output ? "out " : "in ");
                detail.Append(AssemblyInstruction::OperandRoleName(rule.Role));
            }
        detail.Append(";");
        if (maximum != minimum)
            detail.Append(" (additional operand forms supported)");
        symbol.Signature = Host(detail);
        output.Add(symbol);
    }
    return output;
}

#include "Core/Graph/Lowering.h"
#include "Core/Graph/ProgramEntry.h"
#include "Core/StandardLibrary.h"
#include "Engine/Platform/File.h"
#include "Engine/Platform/Platform.h"
#include "Engine/Threading/JobSystem.h"
namespace
{
    String VisualError(const String& path,
                       int line,
                       int column,
                       const String& message,
                       const Char* code = TEXT("VS0400"),
                       const Char* severity = TEXT("error"))
    {
        String diagnosticCode(code);
        String detail(message);
        // Lowering can wrap an already coded diagnostic with the node name.
        // Keep that context and move the specific code into the outer header.
        const String marker = String(severity) + TEXT(" VS");
        const int32 markerLength = marker.Length();
        for (int32 index = 0; index + markerLength < message.Length(); ++index)
        {
            if (index && (index < 2 || message[index - 2] != ':' || message[index - 1] != ' '))
                continue;
            if (message.Substring(index, markerLength) != marker)
                continue;
            const int32 codeStart = index + markerLength - 2;
            int32 end = index + markerLength;
            if (message[end] == 'A')
                ++end;
            const int32 digits = end;
            while (end < message.Length() && message[end] >= '0' && message[end] <= '9')
                ++end;
            if (end == digits || end + 1 >= message.Length() || message[end] != ':' || message[end + 1] != ' ')
                continue;
            diagnosticCode = message.Substring(codeStart, end - codeStart);
            detail = message.Substring(0, index) + message.Substring(end + 2);
            break;
        }
        if (line > 0)
            return String::Format(
                TEXT("{0}({1},{2}): {3} {4}: {5}"), path, line, column > 0 ? column : 1, severity, diagnosticCode, detail);
        return String::Format(TEXT("{0}: {1} {2}: {3}"), path, severity, diagnosticCode, detail);
    }
    bool MapAnchorPoint(const Source::IAnchor& anchor, size_t wantedLine, size_t wantedColumn, int& line, int& column)
    {
        size_t generatedLine = 1, generatedColumn = 1;
        bool found = false;
        const auto visit = [&](auto&& self, const Source::IAnchor& current) -> void
        {
            for (const auto& part : current.GetLines())
            {
                if (found)
                    return;
                if (part.Type == Source::Line::TypeKind::AnchorReference)
                {
                    if (part.Reference)
                        self(self, *part.Reference.Get());
                    continue;
                }
                if (generatedLine == wantedLine && wantedColumn >= generatedColumn &&
                    wantedColumn <= generatedColumn + part.Raw.Length())
                {
                    line = static_cast<int>(part.SourceLine) + 1;
                    column = static_cast<int>(part.SourceColumn + wantedColumn - generatedColumn) + 1;
                    found = true;
                    return;
                }
                if (part.Ending == Source::Line::EndingKind::None)
                    generatedColumn += part.Raw.Length();
                else
                {
                    ++generatedLine;
                    generatedColumn = 1;
                }
            }
        };
        visit(visit, anchor);
        return found;
    }
    int Utf16Column(const Text& source, int line, int byteColumn)
    {
        size_t start = 0;
        int row = 1;
        for (size_t n = 0; n < source.Length() && row < line; ++n)
        {
            if (source[n] == '\r')
            {
                if (n + 1 < source.Length() && source[n + 1] == '\n')
                    ++n;
                start = n + 1;
                ++row;
            }
            else if (source[n] == '\n')
            {
                start = n + 1;
                ++row;
            }
        }
        size_t end = start;
        while (end < source.Length() && source[end] != '\r' && source[end] != '\n' &&
               end - start < static_cast<size_t>(byteColumn > 0 ? byteColumn - 1 : 0))
            ++end;
        return Host(source.Substring(start, end - start)).Length() + 1;
    }
    bool CheckProgramEntries(const Source& document, const Text& text, const String& path, String& diagnostic)
    {
        for (const auto& entry : ProgramEntry::Collect(document))
        {
            int line = 0, column = 0;
            for (const auto& token : Tokenizer::Tokenize(entry.Declaration->Generate()))
                if (token.kind == Tokenizer::Token::Identifier && token.text.Equals(Text("ProgramEnttry")))
                {
                    MapAnchorPoint(*entry.Declaration, token.line + 1, token.col + 1, line, column);
                    break;
                }
            column = Utf16Column(text, line, column);
            diagnostic = VisualError(
                path,
                line,
                column,
                String::Format(
                    TEXT(
                        "[ProgramEnttry] on '{0}' is not allowed in a Flax library. Flax is the executable; remove this attribute and invoke '{0}.main' explicitly from the host."),
                    Host(entry.Name)),
                TEXT("VS0401"));
            return false;
        }
        return true;
    }
    const IContainer* FindDiagnosticDeclaration(const Source& source, const Text& qualified, const IContainer& target)
    {
        const IContainer* found = nullptr;
        size_t matches = 0;
        const auto visit = [&](auto&& self, const Source::Anchor& anchor, const Text& prefix) -> void
        {
            auto* node = dynamic_cast<const IContainer*>(anchor.Get());
            if (!node)
                return;
            const auto name = DeclarationNames::Qualify(*node, prefix);
            if (name.Equals(qualified) && node->GetKind() == target.GetKind())
            {
                bool same = node->Fields.Count() == target.Fields.Count();
                if (same)
                    for (size_t n = 0; n < node->Fields.Count(); ++n)
                        if (!node->GetField(n)->DeclaredType.Name.Equals(target.GetField(n)->DeclaredType.Name))
                        {
                            same = false;
                            break;
                        }
                if (same)
                {
                    found = node;
                    ++matches;
                }
            }
            for (const auto& child : node->Declarations)
                self(self, child, name);
            for (const auto& child : node->Properties)
                if (auto* property = dynamic_cast<const PropertyDeclaration*>(child.Get()))
                {
                    auto owner = DeclarationNames::Join(name, property->Name);
                    if (property->Getter)
                        self(self, property->Getter, owner);
                    if (property->Setter)
                        self(self, property->Setter, owner);
                }
        };
        for (const auto& anchor : source.Anchors)
            visit(visit, anchor, Text());
        return matches == 1 ? found : nullptr;
    }
    String LocatedLoweringError(const NodeLowerer::Module& module,
                                const Source& symbols,
                                const Source& entry,
                                const Text& entryText,
                                const String& path,
                                const Array<String>& files)
    {
        const auto render =
            [&](const NodeLowerer::ErrorPosition& position, const String& message, const Char* severity, bool directLocation) -> String
        {
            if (!position.Declaration || !position.Line)
                return VisualError(path, 0, 0, message, TEXT("VS0400"), severity);
            const auto* original = position.SourceDeclaration ? position.SourceDeclaration : position.Declaration;
            if (directLocation && original == position.Declaration && !original->DiagnosticFile.IsEmpty())
            {
                int line = 0, column = 0;
                if (MapAnchorPoint(*original, position.Line, position.Column, line, column))
                {
                    const auto file = Host(original->DiagnosticFile);
                    String normalizedFile = file, normalizedPath = path;
                    normalizedFile.Replace('\\', '/');
                    normalizedPath.Replace('\\', '/');
                    if (normalizedFile.ToLower() == normalizedPath.ToLower())
                        return VisualError(file, line, Utf16Column(entryText, line, column), message, TEXT("VS0400"), severity);
                    StringAnsi input;
                    if (!File::ReadAllText(file, input))
                        return VisualError(file, line, Utf16Column(Text(input.Get()), line, column), message, TEXT("VS0400"), severity);
                }
            }
            const auto qualified = DeclarationNames::Qualified(&module.Symbols(symbols), *original);
            const auto locate =
                [&](const Source& document, const Text& text, const String& file, String& output) -> bool
            {
                const auto* declaration = FindDiagnosticDeclaration(document, qualified, *original);
                if (!declaration)
                    return false;
                // Expansion may rebuild whitespace. Map through meaningful tokens before
                // consulting the original source anchors, rather than reusing rebuilt columns.
                auto sourceTokens = Tokenizer::Tokenize(declaration->Generate());
                auto compiledTokens = Tokenizer::Tokenize(position.Declaration->Generate());
                decltype(sourceTokens) original, compiled;
                for (const auto& token : sourceTokens)
                    if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                        original.Add(token);
                for (const auto& token : compiledTokens)
                    if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                        compiled.Add(token);
                size_t selected = SIZE_MAX;
                for (size_t n = 0; n < compiled.Count(); ++n)
                    if (size_t(compiled[n].line) + 1 == position.Line && size_t(compiled[n].col) + 1 >= position.Column)
                    {
                        selected = n;
                        break;
                    }
                size_t originalIndex = SIZE_MAX;
                bool equal = original.Count() == compiled.Count();
                if (equal)
                    for (size_t n = 0; n < original.Count(); ++n)
                        if (!original[n].text.Equals(compiled[n].text))
                        {
                            equal = false;
                            break;
                        }
                if (equal && selected < original.Count())
                    originalIndex = selected;
                else if (selected < compiled.Count())
                {
                    size_t matches = 0;
                    for (size_t n = 0; n < original.Count(); ++n)
                    {
                        bool match = true;
                        for (int offset = -2; offset <= 2; ++offset)
                        {
                            const auto a = static_cast<long long>(selected) + offset,
                                       b = static_cast<long long>(n) + offset;
                            if (a < 0 || b < 0 || a >= static_cast<long long>(compiled.Count()) ||
                                b >= static_cast<long long>(original.Count()))
                                continue;
                            if (!compiled[size_t(a)].text.Equals(original[size_t(b)].text))
                            {
                                match = false;
                                break;
                            }
                        }
                        if (match)
                        {
                            originalIndex = n;
                            ++matches;
                        }
                    }
                    if (matches != 1)
                        originalIndex = SIZE_MAX;
                }
                if (originalIndex == SIZE_MAX)
                    return false;
                int line = 0, column = 0;
                if (!MapAnchorPoint(*declaration,
                                    size_t(original[originalIndex].line) + 1,
                                    size_t(original[originalIndex].col) + 1,
                                    line,
                                    column))
                    return false;
                const int utf16Column = Utf16Column(text, line, column);
                output = VisualError(file, line, utf16Column, message, TEXT("VS0400"), severity);
                size_t begin = 0;
                for (int row = 1; row < line && begin < text.Length(); ++row)
                {
                    while (begin < text.Length() && text[begin] != '\n')
                        ++begin;
                    if (begin < text.Length())
                        ++begin;
                }
                size_t end = begin;
                while (end < text.Length() && text[end] != '\r' && text[end] != '\n')
                    ++end;
                const String sourceLine = Host(text.Substring(begin, end - begin));
                output += String::Format(TEXT("\n {0} | {1}\n   | "), line, sourceLine);
                for (int n = 0; n + 1 < utf16Column && n < sourceLine.Length(); ++n)
                    output += sourceLine[n] == '\t' ? TEXT("\t") : TEXT(" ");
                output += TEXT("^");
                return true;
            };
            String result;
            if (locate(entry, entryText, path, result))
                return result;
            Array<String> diagnosticFiles = files;
            for (const auto& resource : symbols.NativeResources)
                if (resource && !resource->DiagnosticSourcePath.IsEmpty())
                {
                    const auto file = Host(resource->DiagnosticSourcePath);
                    if (!diagnosticFiles.Contains(file))
                        diagnosticFiles.Add(file);
                }
            for (const auto& file : diagnosticFiles)
            {
                if (file.ToLower() == path.ToLower())
                    continue;
                StringAnsi input;
                if (File::ReadAllText(file, input))
                    continue;
                Text text(input.Get());
                Source document;
                document.Parshe(text);
                if (!document.HasErrors() && locate(document, text, file, result))
                    return result;
            }
            return VisualError(path, 0, 0, message, TEXT("VS0400"), severity);
        };
        String output;
        const auto append = [&](const Text& message, const NodeLowerer::ErrorPosition& failure)
        {
            if (output.HasChars())
                output += TEXT("\n");
            output += render(failure, Host(message), TEXT("error"), failure.Related.Count() != 0);
            for (const auto& related : failure.Related)
            {
                NodeLowerer::ErrorPosition position;
                position.Declaration = related.Declaration;
                position.SourceDeclaration = related.SourceDeclaration;
                position.Line = related.Line;
                position.Column = related.Column;
                output += TEXT("\n");
                output += render(position, Host(related.Message), TEXT("note"), true);
            }
        };
        if (module.Issues.Count())
            for (const auto& issue : module.Issues)
                append(issue.Message, issue.Position);
        else
            append(module.Error, module.Position);
        return output;
    }
    String LocatedParseError(const Text& text, const String& path, const Text& source)
    {
        StringAsUTF8<> file(path.Get(), path.Length());
        return Host(SourceDiagnostics::Format(text, Text(file.Get()), source));
    }
} // namespace
VECodeCompileResult VECodeTools::CompileBuffer(const String& source, const String& path)
{
    const double started = Platform::GetTimeSeconds();
    Diagnostic::Clear();
    VECodeCompileResult result;
    const auto finish = [&](bool success, const String& error) -> VECodeCompileResult
    {
        result.Success = success;
        result.Error = error;
        result.Milliseconds = (Platform::GetTimeSeconds() - started) * 1000.0;
        Diagnostic::Clear();
        return result;
    };
    const auto config = VoidScriptHost::ProjectConfiguration::Get();
    if (!config.Loaded)
        return finish(false, TEXT("VoidProjectInfo has not been loaded."));
    Source parsed;
    StringAsUTF8<> utf8(source.Get(), source.Length());
    Text entryText(utf8.Get());
    parsed.Parshe(entryText);
    if (parsed.HasErrors())
        return finish(false,
                      Diagnostic::Count() ? LocatedParseError(SourceDiagnostics::FirstError(), path, entryText)
                                          : VisualError(path, 0, 0, TEXT("VoidScript parse failed.")));
    StringAsUTF8<> entryPath(path.Get(), path.Length());
    SourceImports::SetDeclarationPaths(parsed, Text(entryPath.Get()));
    const Source entrySource = parsed;
    Array<String> files;
    String error;
    if (parsed.Imports.Count())
    {
        if (!VoidScriptHost::ProjectConfiguration::LoadSource(config, source, path, parsed, files, error))
            return finish(false, error);
    }
    else
    {
        if (!VoidScriptHost::ProjectConfiguration::CollectSources(config, files, error))
            return finish(false, error);
        Source dependencies;
        const auto canonical = [&](const String& value)
        {
            String resolved = VoidScriptHost::ProjectConfiguration::Resolve(config, value);
            resolved.Replace('\\', '/');
            return resolved.ToLower();
        };
        Array<String> loadedSources;
        loadedSources.Add(canonical(path));
        for (const auto& file : files)
        {
            const auto selected = canonical(file);
            if (loadedSources.Contains(selected))
                continue;
            StringAnsi input;
            if (File::ReadAllText(file, input))
                return finish(false, VisualError(file, 0, 0, TEXT("Cannot read project source."), TEXT("VS0302")));
            Text dependencyText(input.Get());
            Diagnostic::Clear();
            Source dependency;
            dependency.Parshe(dependencyText);
            if (dependency.HasErrors())
                return finish(false, LocatedParseError(SourceDiagnostics::FirstError(), file, dependencyText));
            if (dependency.Imports.Count())
            {
                Array<String> imported;
                if (!VoidScriptHost::ProjectConfiguration::LoadSource(
                        config, String(input), file, dependency, imported, error, &loadedSources))
                    return finish(false, error);
                for (const auto& importedFile : imported)
                    loadedSources.Add(canonical(importedFile));
            }
            else
            {
                StringAsUTF8<> dependencyPath(file.Get(), file.Length());
                SourceImports::SetDeclarationPaths(dependency, Text(dependencyPath.Get()));
            }
            loadedSources.Add(selected);
            dependencies = StandardLibrary::Compose(dependencies, dependency, false, true);
        }
        if (dependencies.Anchors.Count())
            parsed = StandardLibrary::Compose(dependencies, parsed, false, true);
    }
    Array<String> nativeSources;
    for (const auto& resource : parsed.NativeResources)
        if (resource && !resource->DiagnosticSourcePath.IsEmpty())
        {
            const auto file = Host(resource->DiagnosticSourcePath);
            if (!nativeSources.Contains(file))
            {
                nativeSources.Add(file);
                if (result.NativeSources.HasChars())
                    result.NativeSources += TEXT("\n");
                result.NativeSources += file;
            }
        }
    String entryError;
    {
        if (!CheckProgramEntries(entrySource, entryText, path, entryError))
            return finish(false, entryError);
        for (const auto& file : files)
        {
            if (file.ToLower() == VoidScriptHost::ProjectConfiguration::Resolve(config, path).ToLower())
                continue;
            StringAnsi input;
            if (File::ReadAllText(file, input))
                continue;
            // Empty files are normal while creating a script; StringAnsi::Get can be null.
            if (input.IsEmpty() || !strstr(input.Get(), "ProgramEnttry"))
                continue;
            Source dependency;
            dependency.Parshe(Text(input.Get()));
            if (!dependency.HasErrors() && !CheckProgramEntries(dependency, Text(input.Get()), file, entryError))
                return finish(false, entryError);
        }
    }
    auto combined = StandardLibrary::Compose(parsed, Text(VoidScriptHost::EngineBindings::Source()));
    Text failure;
    if (combined.HasErrors())
        return finish(false,
                      Host(SourceDiagnostics::Format(SourceDiagnostics::FirstError(),
                                                     Text("VE_Reflect"),
                                                     Text(VoidScriptHost::EngineBindings::Source()),
                                                     false)));
    if (!VoidScriptHost::EngineBindings::Project(combined, failure))
        return finish(false, Host(failure));
    auto scheduler = VoidScriptHost::CompilationWorkers::Scheduler();
    // Editor feedback needs validated code quickly; final/native builds optimize separately.
    auto module = NodeLowerer::LowerModule(combined, false, &scheduler, config.Executable, false);
    if (!module.Success)
        return finish(false, LocatedLoweringError(module, combined, entrySource, entryText, path, files));
    if (config.Revision != VoidScriptHost::ProjectConfiguration::Revision())
        return finish(false, TEXT("Project settings changed during compilation; compile again."));
    result.Assembly = Host(module.Generate());
    return finish(true, String::Empty);
}

String VECodeTools::GetSymbolsJson(const String& source, int kind)
{
    const auto symbols = kind == 1 ? GetNativeSymbols() : kind == 2 ? GetInstructionSymbols() : ParseSymbols(source);
    Text json("["); bool first = true;
    for (const auto& symbol : symbols)
    {
        if (!first) json.Append(","); first = false;
        json.Append("{"); bool fieldFirst = true;
        const auto field = [&](const char* name, const String& value)
        {
            if (!fieldFirst) json.Append(","); fieldFirst = false;
            LLMLink::String(json,name); json.Append(":");
            StringAsUTF8<> utf8(*value); LLMLink::String(json,Text(utf8.Get()));
        };
        field("Name",symbol.Name); field("QualifiedName",symbol.QualifiedName);
        field("Owner",symbol.Owner); field("Kind",symbol.Kind); field("Type",symbol.Type);
        field("Direction",symbol.Direction); field("Signature",symbol.Signature);
        field("Bases",symbol.Bases); field("Imports",symbol.Imports); field("NativeInfo",symbol.NativeInfo);
        json.Append(",\"StartLine\":"); LLMLink::Number(json,symbol.StartLine);
        json.Append(",\"EndLine\":"); LLMLink::Number(json,symbol.EndLine);
        json.Append(symbol.Global ? ",\"Global\":true}" : ",\"Global\":false}");
    }
    json.Append("]"); return Host(json);
}

namespace
{
    enum class EditorCodeRequest : int
    {
        SourceSymbols,
        NativeSymbols,
        Instructions,
        NativeSource,
        ProjectFiles,
        Diagnostics,
        Compile
    };

    void JsonString(Text& json, const String& value)
    {
        StringAsUTF8<> utf8(value.Get(), value.Length());
        LLMLink::String(json, Text(utf8.Get()));
    }

    Text JsonStrings(const Array<String>& values)
    {
        Text json("[");
        for (int32 n = 0; n < values.Count(); ++n)
        {
            if (n)
                json.Append(",");
            JsonString(json, values[n]);
        }
        json.Append("]");
        return json;
    }
}

// Editor workers exchange bytes with the DLL. In particular these exports never
// allocate a managed string or touch Flax's managed type cache from a worker.
extern "C" VOIDSCRIPTEDITOR_API char* VE_EditorCodeRequest(int request, const char* text, const char* path,
                                                          int* length) noexcept
{
    if (!length)
        return nullptr;
    *length = 0;
    try
    {
        const auto source = Host(Text(text));
        Text json;
        switch (static_cast<EditorCodeRequest>(request))
        {
        case EditorCodeRequest::SourceSymbols:
        case EditorCodeRequest::NativeSymbols:
        case EditorCodeRequest::Instructions:
        {
            const auto response = VECodeTools::GetSymbolsJson(source, request);
            StringAsUTF8<> utf8(response.Get(), response.Length());
            json = Text(utf8.Get());
            break;
        }
        case EditorCodeRequest::NativeSource:
            JsonString(json, VECodeTools::GetNativeSource());
            break;
        case EditorCodeRequest::ProjectFiles:
            json = JsonStrings(VECodeTools::GetProjectSourceFiles());
            break;
        case EditorCodeRequest::Diagnostics:
            json = JsonStrings(VECodeTools::ParseDiagnostics(source));
            break;
        case EditorCodeRequest::Compile:
        {
            const auto result = VECodeTools::CompileBuffer(source, Host(Text(path)));
            json.Append(result.Success ? "{\"Success\":true" : "{\"Success\":false");
            json.Append(",\"Error\":");
            JsonString(json, result.Error);
            json.Append(",\"Assembly\":");
            JsonString(json, result.Assembly);
            json.Append(",\"NativeSources\":");
            JsonString(json, result.NativeSources);
            json.Append(",\"Microseconds\":");
            LLMLink::Number(json, result.Milliseconds > 0 ? static_cast<unsigned long long>(result.Milliseconds * 1000) : 0);
            json.Append("}");
            break;
        }
        default:
            return nullptr;
        }
        if (!json.Length() || json.Length() > INT_MAX)
            return nullptr;
        auto* output = static_cast<char*>(malloc(json.Length()));
        if (!output)
            return nullptr;
        memcpy(output, json.CStr(), json.Length());
        *length = static_cast<int>(json.Length());
        return output;
    }
    catch (...)
    {
        return nullptr;
    }
}

extern "C" VOIDSCRIPTEDITOR_API void VE_EditorCodeFree(void* bytes) noexcept
{
    free(bytes);
}
