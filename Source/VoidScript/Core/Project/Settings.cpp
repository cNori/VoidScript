#include "Settings.h"
#include "../Text/SourceBuilder.h"
#include "../../Diagnostic.h"
#include <string.h>
#include <errno.h>
#include <stdlib.h>
using Project = VoidProjectSettings;
using Text = Project::Text;
template <class T> using Array = Project::Array<T>;
namespace
{
    using Token = Tokenizer::Token;
    struct Schema
    {
        const char* Name;
        Project::Kind Kind;
        TypeInfo::Kind Type;
        bool Required;
    };
    const Schema schema[] = {
        {"Type", Project::Kind::String, TypeInfo::Kind::CharByte, true},
        {"Version", Project::Kind::Unsigned, TypeInfo::Kind::UnsignedLong, true},
        {"Info", Project::Kind::Unsigned, TypeInfo::Kind::UnsignedLong, true},
        {"SourceFolders", Project::Kind::Strings, TypeInfo::Kind::CharShort, false},
        {"VEReflectSourceFolders", Project::Kind::Strings, TypeInfo::Kind::CharShort, false},
        {"VEReflectGlobalNamespaceOverwrite", Project::Kind::String, TypeInfo::Kind::CharByte, false},
        {"Enabled", Project::Kind::Boolean, TypeInfo::Kind::Boolean, false},
        {"JustInTimeCompile", Project::Kind::Boolean, TypeInfo::Kind::Boolean, false},
        {"PreferedCppCompile", Project::Kind::Boolean, TypeInfo::Kind::Boolean, false},
        {"CppOutputFolder", Project::Kind::String, TypeInfo::Kind::CharShort, false},
        {"ReflectOutputFolder", Project::Kind::String, TypeInfo::Kind::CharShort, false},
        {"VASMOutputFolder", Project::Kind::String, TypeInfo::Kind::CharShort, false},
        {"OutputCasheFolder", Project::Kind::String, TypeInfo::Kind::CharShort, false},
        {"Defines", Project::Kind::Defines, TypeInfo::Kind::CharByte, false},
        {"CompilerArguments", Project::Kind::Strings, TypeInfo::Kind::CharByte, false},
        {"FlaxCompilerArguments", Project::Kind::String, TypeInfo::Kind::CharByte, false},
        {"CppCompiler", Project::Kind::String, TypeInfo::Kind::CharShort, false},
        {"CppIncludeFolders", Project::Kind::Strings, TypeInfo::Kind::CharShort, false},
        {"CppLibraries", Project::Kind::Strings, TypeInfo::Kind::CharShort, false},
        {"CppLinkArguments", Project::Kind::Strings, TypeInfo::Kind::CharByte, false},
        // Build context replaces hand-written platform, module and per-type settings.
        // Remaining legacy field spellings are accepted for reading older descriptors;
        // the generator does not consume them.
        {"VEReflectEngineFolder", Project::Kind::String, TypeInfo::Kind::CharShort, false},
        {"VEReflectBuildContext", Project::Kind::String, TypeInfo::Kind::CharShort, false},
        {"VEReflectModule", Project::Kind::String, TypeInfo::Kind::CharByte, false},
        {"VEReflectIncludeFolders", Project::Kind::Strings, TypeInfo::Kind::CharShort, false},
        {"VEReflectSourceFiles", Project::Kind::Strings, TypeInfo::Kind::CharShort, false},
        {"VEReflectInstanceMethods", Project::Kind::Boolean, TypeInfo::Kind::Boolean, false},
        {"VEReflectNativeClasses", Project::Kind::Defines, TypeInfo::Kind::CharByte, false},
        {"VEReflectLifetimePolicy", Project::Kind::String, TypeInfo::Kind::CharByte, false},
        {"VEReflectLifetimeHeader", Project::Kind::String, TypeInfo::Kind::CharShort, false},
        {"VEReflectMetadataOnlyFields", Project::Kind::Strings, TypeInfo::Kind::CharByte, false}};
    bool Fail(Text& error, const char* message)
    {
        error = Text(message);
        return false;
    }
    bool PairValue(const VariableDeclaration::Value& value, Project::Pair& out, Text& error)
    {
        Text unused;
        if (SourceModel::ReadString(value, out.Name, unused))
        {
            size_t end = 0;
            while (end < out.Name.Length() && out.Name[end] != '=' && out.Name[end] != ' ' && out.Name[end] != '\t')
                ++end;
            Text definition = out.Name;
            out.Value = end == definition.Length() ? Text("1") : definition.Substring(end + 1);
            out.Name = definition.Substring(0, end);
            return true;
        }
        VariableDeclaration::Value left, right;
        bool colon = false;
        for (const auto& token : value.Tokens)
        {
            if (!token.IsTrivia() && token.text.Equals(Text(":")))
            {
                if (colon)
                    return Fail(error, "Expected one ':' in a settings pair.");
                colon = true;
                continue;
            }
            (colon ? right.Tokens : left.Tokens).Add(token);
        }
        if (!colon)
            return Fail(error, "Expected a string key : string value pair.");
        return SourceModel::ReadString(left, out.Name, error) && SourceModel::ReadString(right, out.Value, error);
    }
    bool Value(const VariableDeclaration& field, Project::Setting& setting, Text& error)
    {
        if (!field.HasDefault)
            return true;
        setting.HasInitializer = true;
        if (!field.Default)
            return Fail(error, "Missing initializer.");
        const auto& value = *field.Default;
        if (setting.Type == Project::Kind::String)
            return SourceModel::ReadString(value, setting.String, error);
        if (setting.Type == Project::Kind::Boolean)
            return SourceModel::ReadBoolean(value, setting.Boolean, error);
        if (setting.Type == Project::Kind::Unsigned)
            return SourceModel::ReadUnsigned(value, setting.Number, error);
        if (!value.IsArray)
            return Fail(error, "Expected a constant array initializer.");
        for (const auto& item : value.Elements)
        {
            // [""] is a valid one-row character table with a known NUL cell.
            // Its empty row supplies no path, option or macro definition.
            Text row, unused;
            if (SourceModel::ReadString(*item, row, unused) && row.IsEmpty())
                continue;
            if (setting.Type == Project::Kind::Defines)
            {
                Project::Pair pair;
                if (!PairValue(*item, pair, error))
                    return false;
                for (const auto& old : setting.Pairs)
                    if (old.Name.Equals(pair.Name))
                        return Fail(error, "Duplicate settings key.");
                setting.Pairs.Add(static_cast<Project::Pair&&>(pair));
            }
            else
            {
                Text text;
                if (!SourceModel::ReadString(*item, text, error))
                    return false;
                setting.Strings.Add(static_cast<Text&&>(text));
            }
        }
        return true;
    }
} // namespace
const Project::Setting* Project::Find(const char* name) const
{
    for (const auto& field : Fields)
        if (field.Name.Equals(Text(name)))
            return &field;
    return nullptr;
}
bool Project::Parse(const Text& text, Text& error)
{
    error.Clear();
    Fields.Clear();
    size_t diagnosticStart = Diagnostic::Count();
    Syntax.Parshe(text);
    if (Syntax.HasErrors())
    {
        error = Text("Invalid VoidProject source");
        for (size_t n = diagnosticStart; n < Diagnostic::Count(); ++n)
        {
            error.Append("\n");
            error.Append(Diagnostic::Get(n));
        }
        return false;
    }
    const LibraryDeclaration* library = nullptr;
    for (const auto& anchor : Syntax.Anchors)
        if (auto* container = dynamic_cast<IContainer*>(anchor.Get()))
        {
            if (library || container->GetKind() != IContainer::ContainerKind::Library ||
                !container->Name.Equals(Text("VoidProjectInfo")))
                return Fail(error, "Expected only library VoidProjectInfo.");
            library = static_cast<const LibraryDeclaration*>(container);
        }
    VE_SourceReflect reflection(Syntax);
    VE_lib reflectedLibrary = reflection.GetLibrary("VoidProjectInfo");
    if (!library || !reflectedLibrary)
        return Fail(error, "Missing library VoidProjectInfo.");
    if (library->Declarations.Count() || library->Properties.Count() || library->TemplateParameters.Count())
        return Fail(error, "Project settings allow const fields only.");
    for (size_t n = 0; n < library->Fields.Count(); ++n)
    {
        const auto& field = *library->GetField(n);
        const Schema* rule = nullptr;
        for (const auto& entry : schema)
            if (field.Name.Equals(Text(entry.Name)))
            {
                rule = &entry;
                break;
            }
        if (!rule)
        {
            error = Text("Unknown VoidProjectInfo setting: ");
            error.Append(field.Name);
            return false;
        }
        if (Find(field.Name.CStr()))
            return Fail(error, "Duplicate VoidProjectInfo field.");
        bool array = rule->Kind == Kind::String || rule->Kind == Kind::Strings || rule->Kind == Kind::Defines;
        if (!field.IsConst || field.IsReference || field.DeclaredType.Type != rule->Type ||
            field.DeclaredType.IsArray() != array)
        {
            error = Text("Invalid const type for VoidProjectInfo.");
            error.Append(field.Name);
            return false;
        }
        Setting setting;
        setting.Name = field.Name;
        setting.Type = rule->Kind;
        setting.Declaration = library->Fields[n];
        if (!Value(field, setting, error))
        {
            Text detail = Text("VoidProjectInfo.");
            detail.Append(field.Name);
            detail.Append(": ");
            detail.Append(error);
            error = detail;
            return false;
        }
        Fields.Add(static_cast<Setting&&>(setting));
    }
    for (const auto& entry : schema)
        if (entry.Required && (!Find(entry.Name) || !Find(entry.Name)->HasInitializer))
            return Fail(error, "Type, Version and Info require explicit constant initializers.");
    if (!Find("Type")->String.Equals(Text("FE_VES_HOST")))
        return Fail(error, "Unsupported VoidProjectInfo.Type; expected FE_VES_HOST.");
    if (Find("Version")->Number != 0)
        return Fail(error, "Unsupported VoidProjectInfo.Version.");
    if (Find("Info")->Number > 1)
        return Fail(error, "VoidProjectInfo.Info must be Library (0) or Executable (1).");
    return true;
}
bool Project::CreateDefault(Text& output, Text& error)
{
    struct Default
    {
        const char* Name;
        const char* Literal;
    };
    // Supply complete initializers before creating/parsing any declaration.
    // Empty string tables use [""]: the terminator supplies a known extent.
    // Do not emit unknown-sized []/[[]] or parse uninitialized placeholders.
    const Default defaults[] = {{"Type", "u8\"FE_VES_HOST\""},
                                {"Version", "0"},
                                {"Info", "0"},
                                {"SourceFolders", "[u\"Content/\", u\"Plugins/VoidScript/Content/Standard\"]"},
                                {"VEReflectSourceFolders", "[u\"\"]"},
                                {"VEReflectGlobalNamespaceOverwrite", "u8\"FlaxEngine\""},
                                {"Enabled", "true"},
                                {"JustInTimeCompile", "true"},
                                {"PreferedCppCompile", "true"},
                                {"CppOutputFolder", "u\"Cache/VoidScript/Cpp\""},
                                {"ReflectOutputFolder", "u\"Cache/VE_Reflect/Generated\""},
                                {"VASMOutputFolder", "u\"Cache/VoidScript/VASM\""},
                                {"OutputCasheFolder", "u\"Cache/VoidScript\""},
                                {"Defines", "[\"\"]"},
                                {"CompilerArguments", "[\"\"]"},
                                {"FlaxCompilerArguments", "u8\"\""}};
    SourceBuilder::Declaration definition;
    definition.Kind = IContainer::ContainerKind::Library;
    definition.Name = Text("VoidProjectInfo");
    for (const auto& value : defaults)
    {
        const Schema* rule = nullptr;
        for (const auto& entry : schema)
            if (!strcmp(entry.Name, value.Name))
            {
                rule = &entry;
                break;
            }
        if (!rule)
            return Fail(error, "Default project field is absent from the settings schema.");
        SourceBuilder::Field field;
        field.Name = Text(value.Name);
        field.IsConst = true;
        field.Type = Text(TypeInfo::BuiltinName(rule->Type));
        if (rule->Kind == Kind::String)
            field.Type.Append("[]");
        else if (rule->Kind == Kind::Strings || rule->Kind == Kind::Defines)
            field.Type.Append("[,]");
        field.HasInitializer = true;
        field.Initializer = Text(value.Literal);
        definition.Fields.Add(field);
    }
    Source source;
    if (!definition.AddTo(source, error))
        return false;
    Text generated = source.Generate();
    Project validated;
    if (!validated.Parse(generated, error))
        return false;
    output = static_cast<Text&&>(generated);
    return true;
}
