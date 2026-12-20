#include "VESourceDocument.h"
#include "ProjectConfiguration.h"
#include "../Core/Text/SourceBuilder.h"
#include "../Core/Project/Settings.h"
#include "Engine/Core/Types/String.h"
namespace
{
    using Text = SourceModel::Text;
    Text NativeText(const String& value)
    {
        auto utf8 = value.ToStringAnsi();
        return Text(utf8.Get());
    }
    String HostText(const Text& value)
    {
        return String(StringAnsi(value.CStr(), static_cast<int32>(value.Length())));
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
} // namespace
struct VESourceDocument::State
{
    Source Syntax;
    VE_container Container(const String& name)
    {
        auto text = NativeText(name);
        return VE_SourceReflect(Syntax).GetContainer(text.CStr());
    }
    VE_field Field(const String& container, const String& field)
    {
        auto text = NativeText(field);
        return Container(container).GetField(text.CStr());
    }
};
VESourceDocument::VESourceDocument(const SpawnParams& params) : ScriptingObject(params), _state(new State()) {}
VESourceDocument::~VESourceDocument()
{
    delete _state;
}
bool VESourceDocument::Parse(const String& source)
{
    Source candidate;
    candidate.Parshe(NativeText(source));
    if (candidate.HasErrors())
    {
        _lastError = TEXT("VoidScript parse failed; current document unchanged.");
        return false;
    }
    _state->Syntax = static_cast<Source&&>(candidate);
    _lastError = String::Empty;
    return true;
}
String VESourceDocument::Generate() const
{
    return HostText(_state->Syntax.Generate());
}
String VESourceDocument::GetLastError() const
{
    return _lastError;
}
Array<String> VESourceDocument::GetContainerNames() const
{
    Array<String> names;
    for (const auto& anchor : _state->Syntax.Anchors)
        if (auto* container = dynamic_cast<IContainer*>(anchor.Get()))
            names.Add(HostText(container->Name));
    return names;
}
String VESourceDocument::GetContainerKind(const String& name) const
{
    auto container = _state->Container(name);
    return container ? String(Kind(container.Declaration()->GetKind())) : String::Empty;
}
Array<String> VESourceDocument::GetTagTargets(const String& name) const
{
    Array<String> targets;
    for (const auto& target : _state->Container(name).GetAllowedTargets())
        targets.Add(HostText(target));
    return targets;
}
Array<String> VESourceDocument::GetFieldNames(const String& name) const
{
    Array<String> names;
    auto container = _state->Container(name);
    if (container)
        for (size_t n = 0; n < container.Declaration()->Fields.Count(); ++n)
            names.Add(HostText(container.Declaration()->GetField(n)->Name));
    return names;
}
Array<String> VESourceDocument::GetDeclarationNames(const String& name) const
{
    Array<String> names;
    auto container = _state->Container(name);
    if (container)
        for (const auto& child : container.Declaration()->Declarations)
            if (auto* declaration = dynamic_cast<IContainer*>(child.Get()))
                names.Add(HostText(declaration->Name));
    return names;
}
String VESourceDocument::GetFieldType(const String& container, const String& name) const
{
    auto field = _state->Field(container, name);
    if (!field)
        return String::Empty;
    auto type = field.GetType();
    Text spelling = type.Name;
    spelling.Append(type.ArrayShape);
    return HostText(spelling);
}
String VESourceDocument::GetFieldInitializer(const String& container, const String& name) const
{
    auto field = _state->Field(container, name);
    Text text;
    if (auto* value = field.GetValue())
        for (const auto& token : value->Tokens)
            text.Append(token.text);
    return HostText(text);
}
bool VESourceDocument::IsFieldConst(const String& container, const String& name) const
{
    return _state->Field(container, name).IsConst();
}
String VESourceDocument::ReadStringField(const String& container, const String& name)
{
    Text value, error;
    if (!_state->Field(container, name).ReadString(value, error))
    {
        _lastError = HostText(error);
        return String::Empty;
    }
    _lastError = String::Empty;
    return HostText(value);
}
bool VESourceDocument::AddDeclaration(const String& source)
{
    Text error;
    bool okay = SourceModel::AddRoot(_state->Syntax, NativeText(source), error);
    _lastError = HostText(error);
    return okay;
}
bool VESourceDocument::AddMember(const String& name, const String& source)
{
    Text error;
    auto container = _state->Container(name);
    if (!container)
    {
        _lastError = TEXT("Container not found.");
        return false;
    }
    bool okay = container.AddMember(NativeText(source), error);
    _lastError = HostText(error);
    return okay;
}
bool VESourceDocument::FormatFieldArray(const String& container,
                                        const String& name,
                                        int32 layout,
                                        int32 elementsPerLine)
{
    if (layout < 0 || layout > 2 || elementsPerLine < 1)
    {
        _lastError = TEXT("Invalid array layout options.");
        return false;
    }
    SourceModel::ArrayFormat format(static_cast<SourceModel::ArrayLayout>(layout));
    format.ElementsPerLine = elementsPerLine;
    Text error;
    bool okay = _state->Field(container, name).FormatArray(format, error);
    _lastError = HostText(error);
    return okay;
}
bool VESourceDocument::SetFieldInitializer(const String& container, const String& name, const String& initializer)
{
    Text error;
    auto field = _state->Field(container, name);
    bool okay = field.SetInitializer(NativeText(initializer), error);
    _lastError = HostText(error);
    return okay;
}
bool VESourceDocument::ReadBooleanField(const String& container, const String& name)
{
    Text error;
    bool value = false;
    if (!_state->Field(container, name).ReadBoolean(value, error))
        _lastError = HostText(error);
    else
        _lastError = String::Empty;
    return value;
}
uint64 VESourceDocument::ReadUnsignedField(const String& container, const String& name)
{
    Text error;
    uint64_t value = 0;
    if (!_state->Field(container, name).ReadUnsigned(value, error))
        _lastError = HostText(error);
    else
        _lastError = String::Empty;
    return value;
}
bool VESourceDocument::AddField(const String& container,
                                const String& type,
                                const String& name,
                                const String& initializer,
                                bool isConst,
                                bool isReference)
{
    SourceBuilder::Field field;
    field.Type = NativeText(type);
    field.Name = NativeText(name);
    field.IsConst = isConst;
    field.IsReference = isReference;
    field.HasInitializer = !initializer.IsEmpty();
    field.Initializer = NativeText(initializer);
    return AddMember(container, HostText(field.Generate()));
}
String VESourceDocument::GetFieldSource(const String& container, const String& name) const
{
    auto field = _state->Field(container, name);
    return field ? HostText(field.Declaration()->Generate()) : String::Empty;
}
bool VESourceDocument::IsFieldReference(const String& container, const String& name) const
{
    auto field = _state->Field(container, name);
    return field && field.Declaration()->IsReference;
}
String VESourceDocument::GetFieldDirection(const String& container, const String& name) const
{
    auto field = _state->Field(container, name);
    if (!field)
        return String::Empty;
    return field.Declaration()->Flow == VariableDeclaration::Direction::In    ? TEXT("in")
           : field.Declaration()->Flow == VariableDeclaration::Direction::Out ? TEXT("out")
                                                                              : String::Empty;
}
bool VESourceDocument::CreateDefaultProjectSettings()
{
    Text source, error;
    if (!VoidProjectSettings::CreateDefault(source, error))
    {
        _lastError = HostText(error);
        return false;
    }
    return Parse(HostText(source));
}
bool VESourceDocument::ValidateProjectSettings()
{
    VoidProjectSettings settings;
    Text error;
    if (!settings.Parse(_state->Syntax.Generate(), error))
    {
        _lastError = HostText(error);
        return false;
    }
    _lastError = String::Empty;
    return true;
}
bool VESourceDocument::ActivateProjectSettings(const String& path)
{
    return VoidScriptHost::ProjectConfiguration::Publish(Generate(), path, _lastError);
}
void VESourceDocument::DeactivateProjectSettings(const String& path)
{
    VoidScriptHost::ProjectConfiguration::Clear(path);
}