#pragma once
#include "SourceModel.h"

// Owning source-anchor handles, independent of any global reflection registry.
class VE_field
{
    Source::Anchor _anchor;

public:
    VE_field() = default;
    explicit VE_field(const Source::Anchor& anchor) : _anchor(anchor) {}
    VariableDeclaration* Declaration() const
    {
        return dynamic_cast<VariableDeclaration*>(_anchor.Get());
    }
    explicit operator bool() const
    {
        return Declaration() != nullptr;
    }
    const SourceModel::Value* GetValue() const
    {
        auto* field = Declaration();
        return field ? field->Default.Get() : nullptr;
    }
    SourceModel::Text GetName() const
    {
        auto* field = Declaration();
        return field ? field->Name : SourceModel::Text();
    }
    TypeInfo GetType() const
    {
        auto* field = Declaration();
        return field ? field->DeclaredType : TypeInfo();
    }
    bool IsConst() const
    {
        auto* field = Declaration();
        return field && field->IsConst;
    }
    bool ReadString(SourceModel::Text& out, SourceModel::Text& error) const
    {
        auto* value = GetValue();
        if (!value)
        {
            error = SourceModel::Text("Field has no initializer.");
            return false;
        }
        return SourceModel::ReadString(*value, out, error);
    }
    bool ReadBoolean(bool& out, SourceModel::Text& error) const
    {
        auto* value = GetValue();
        if (!value)
        {
            error = SourceModel::Text("Field has no initializer.");
            return false;
        }
        return SourceModel::ReadBoolean(*value, out, error);
    }
    bool ReadUnsigned(uint64_t& out, SourceModel::Text& error) const
    {
        auto* value = GetValue();
        if (!value)
        {
            error = SourceModel::Text("Field has no initializer.");
            return false;
        }
        return SourceModel::ReadUnsigned(*value, out, error);
    }
    bool FormatArray(const SourceModel::ArrayFormat& format, SourceModel::Text& error)
    {
        auto* field = Declaration();
        if (!field)
        {
            error = SourceModel::Text("Invalid field handle.");
            return false;
        }
        return SourceModel::FormatFieldArray(*field, format, error);
    }
    bool SetInitializer(const SourceModel::Text& expression, SourceModel::Text& error)
    {
        auto* field = Declaration();
        if (!field)
        {
            error = SourceModel::Text("Invalid field handle.");
            return false;
        }
        return SourceModel::SetInitializer(*field, expression, error);
    }
};
class VE_container
{
protected:
    Source::Anchor _anchor;

public:
    VE_container() = default;
    explicit VE_container(const Source::Anchor& anchor) : _anchor(anchor) {}
    IContainer* Declaration() const
    {
        return dynamic_cast<IContainer*>(_anchor.Get());
    }
    explicit operator bool() const
    {
        return Declaration() != nullptr;
    }
    SourceModel::Array<SourceModel::Text> GetAllowedTargets() const
    {
        auto* tag = dynamic_cast<TagDeclaration*>(Declaration());
        return tag ? tag->AllowedTargets : SourceModel::Array<SourceModel::Text>();
    }
    VE_field GetField(const char* name) const
    {
        auto* container = Declaration();
        if (container)
            for (const auto& field : container->Fields)
                if (static_cast<VariableDeclaration*>(field.Get())->Name.Equals(SourceModel::Text(name)))
                    return VE_field(field);
        return {};
    }
    VE_container GetDeclaration(const char* name) const
    {
        auto* container = Declaration();
        if (container)
            for (const auto& declaration : container->Declarations)
                if (auto* child = dynamic_cast<IContainer*>(declaration.Get()))
                    if (child->Name.Equals(SourceModel::Text(name)))
                        return VE_container(declaration);
        return {};
    }
    VE_field GetProperty(const char* name) const
    {
        auto* container = Declaration();
        if (container)
            for (const auto& property : container->Properties)
                if (static_cast<VariableDeclaration*>(property.Get())->Name.Equals(SourceModel::Text(name)))
                    return VE_field(property);
        return {};
    }
    bool AddMember(const SourceModel::Text& source, SourceModel::Text& error)
    {
        auto* container = Declaration();
        if (!container)
        {
            error = SourceModel::Text("Invalid container handle.");
            return false;
        }
        return SourceModel::AddMember(*container, source, error);
    }
};
using VE_lib = VE_container;
class VE_SourceReflect
{
    Source& _source;

public:
    explicit VE_SourceReflect(Source& source) : _source(source) {}
    VE_container GetContainer(const char* name) const
    {
        const auto* target = SourceModel::FindContainer(_source, SourceModel::Text(name));
        if (!target)
            return {};
        Source::Anchor result;
        const auto visit = [&](auto&& self, const Source::Anchor& anchor) -> void
        {
            auto* container = dynamic_cast<IContainer*>(anchor.Get());
            if (!container || result)
                return;
            if (container == target)
            {
                result = anchor;
                return;
            }
            for (const auto& child : container->Declarations)
                self(self, child);
        };
        for (const auto& anchor : _source.Anchors)
            visit(visit, anchor);
        VE_container value(result);
        return value;
    }
    VE_container Get(const char* name, IContainer::ContainerKind kind) const
    {
        auto value = GetContainer(name);
        return value && value.Declaration()->GetKind() == kind ? value : VE_container();
    }
    VE_lib GetLibrary(const char* name) const
    {
        return Get(name, IContainer::ContainerKind::Library);
    }
    VE_container GetGraph(const char* name) const
    {
        return Get(name, IContainer::ContainerKind::Graph);
    }
    VE_container GetBlueprint(const char* name) const
    {
        return Get(name, IContainer::ContainerKind::Blueprint);
    }
    VE_container GetStruct(const char* name) const
    {
        return Get(name, IContainer::ContainerKind::Struct);
    }
    VE_container GetEnum(const char* name) const
    {
        return Get(name, IContainer::ContainerKind::Enum);
    }
    VE_container GetInterface(const char* name) const
    {
        return Get(name, IContainer::ContainerKind::Interface);
    }
    VE_container GetTag(const char* name) const
    {
        return Get(name, IContainer::ContainerKind::Tag);
    }
    VE_container GetNode(const char* name) const
    {
        auto value = GetContainer(name);
        return value && dynamic_cast<NodeDeclaration*>(value.Declaration()) ? value : VE_container();
    }
    bool Add(const SourceModel::Text& declaration, SourceModel::Text& error)
    {
        return SourceModel::AddRoot(_source, declaration, error);
    }
};
