#pragma once
#include "Program.h"
#include "../Graph/Lookup.h"
#include "../Graph/Names.h"
#include "../Runtime/FormatArray.h"
#include "../Runtime/WildcardValue.h"

// Layout for raw, trivially stored source structs and compiler-reflected native
// records. No graph/Wildcard ownership or constructors are implied by a buffer.
struct MemoryLayout
{
    using Text = AssemblyProgram::Text;
    struct Info
    {
        size_t Size = 0, Alignment = 1;
        TypeInfo Primitive;
        bool Managed = false;
        bool Trivial = true;
    };
    static const IContainer* Find(const Source* source, const Text& name)
    {
        if (!source)
            return nullptr;
        const IContainer* found = nullptr;
        if (FunctionLookup::CachedTypeDeclaration(*source, name, found))
            return found && (found->GetKind() == IContainer::ContainerKind::Struct ||
                             found->GetKind() == IContainer::ContainerKind::Enum)
                       ? found
                       : nullptr;
        const auto visit = [&](auto&& self, const Source::Anchor& anchor, const Text& prefix) -> void
        {
            const auto* container = dynamic_cast<const IContainer*>(anchor.Get());
            if (!container)
                return;
            const Text full = DeclarationNames::Qualify(*container, prefix);
            if (full.Equals(name) && (container->GetKind() == IContainer::ContainerKind::Struct ||
                                      container->GetKind() == IContainer::ContainerKind::Enum))
                found = container;
            for (const auto& child : container->Declarations)
                self(self, child, full);
        };
        for (const auto& anchor : source->Anchors)
            visit(visit, anchor, Text());
        return found;
    }
    static bool Get(const TypeInfo& input, const Source* source, const IContainer* scope, Info& info, size_t depth = 0)
    {
        if (depth > 64)
            return false;
        const TypeInfo type = source ? FunctionLookup(*source, scope).ResolveType(input) : input;
        info.Trivial = info.Trivial && !type.NativeRequiresLifetime;
        if (type.Format)
        {
            Text error;
            if (!type.Format->ValidateNaming(error))
                return false;
            const auto& tree = *type.Format;
            const auto& node = tree.Nodes[tree.Root];
            if (node.Form == TypeFormat::Kind::Array)
            {
                info.Managed = true;
                info.Trivial = false;
                info.Size = sizeof(VoidScriptRuntime::FormatArrayData);
                info.Alignment = alignof(VoidScriptRuntime::FormatArrayData);
                return true;
            }
            if (node.Form == TypeFormat::Kind::Group)
            {
                size_t size = 0, alignment = 1;
                for (const auto& member : node.Members)
                {
                    Info item;
                    if (!Get(tree.SubType(member.Type), source, scope, item, depth + 1))
                        return false;
                    info.Managed = info.Managed || item.Managed;
                    info.Trivial = info.Trivial && item.Trivial;
                    const size_t padding = (item.Alignment - size % item.Alignment) % item.Alignment;
                    if (size > SIZE_MAX - padding || size + padding > SIZE_MAX - item.Size)
                        return false;
                    size += padding + item.Size;
                    if (alignment < item.Alignment)
                        alignment = item.Alignment;
                }
                if (!size)
                    size = 1;
                const size_t padding = (alignment - size % alignment) % alignment;
                if (size > SIZE_MAX - padding)
                    return false;
                info.Size = size + padding;
                info.Alignment = alignment;
                return true;
            }
        }
        if (!type.IsArray() && type.IsWildcard())
        {
            info.Managed = true;
            info.Trivial = false;
            info.Size = sizeof(VoidScriptRuntime::WildcardValue);
            info.Alignment = alignof(VoidScriptRuntime::WildcardValue);
            return true;
        }
        if (!type.IsArray() && type.Type == TypeInfo::Kind::Graph)
        {
            info.Managed = true;
            info.Trivial = false;
            info.Size = sizeof(VoidScriptRuntime::GraphLifetime::Reference);
            info.Alignment = alignof(VoidScriptRuntime::GraphLifetime::Reference);
            return true;
        }
        if (type.Type == TypeInfo::Kind::Bit)
        {
            const size_t count = type.PackedBitCount();
            if (!count)
                return false;
            const auto carrier = type.PackedBitCarrier();
            if (carrier != TypeInfo::Kind::Unresolved)
                return Get(TypeInfo::FromName(TypeInfo::BuiltinName(carrier)), source, scope, info, depth + 1);
            info.Size = count / 8 + (count % 8 != 0);
            info.Alignment = 1;
            return true;
        }
        if (type.IsArray())
        {
            MemoryRange range;
            Text text = type.Name;
            text.Append(type.ArrayShape.CStr());
            if (!MemoryRange::Parse(text, range) || range.ExplicitStart || range.End.IsRegister)
                return false;
            TypeInfo element = type;
            element.ArrayShape.Clear();
            Info item;
            if (!Get(element, source, scope, item, depth + 1) || range.End.Value > SIZE_MAX / item.Size)
                return false;
            info.Size = item.Size * static_cast<size_t>(range.End.Value);
            info.Alignment = item.Alignment;
            info.Managed = item.Managed;
            info.Trivial = info.Trivial && item.Trivial;
            return true;
        }
        if (type.Type == TypeInfo::Kind::Pointer || type.Type == TypeInfo::Kind::Event)
        {
            info.Size = sizeof(void*);
            info.Alignment = alignof(void*);
            info.Primitive = type;
            return true;
        }
        if (type.IsNumeric() || type.IsCharacter() || type.Type == TypeInfo::Kind::Boolean)
        {
            info.Size = type.BitWidth() / 8;
            info.Alignment = info.Size;
            info.Primitive = type;
            return info.Size != 0;
        }
        if (type.Type == TypeInfo::Kind::Enum)
            if (const auto* enumeration = dynamic_cast<const EnumDeclaration*>(Find(source, type.Name)))
                return Get(enumeration->UnderlyingType, source, enumeration, info, depth + 1);
        if (type.NativeSize && type.NativeAlignment && (type.NativeSymbol || !source || !Find(source, type.Name)))
        {
            info.Size = type.NativeSize;
            info.Alignment = type.NativeAlignment;
            return true;
        }
        const auto* declaration = Find(source, type.Name);
        if (const auto* enumeration = dynamic_cast<const EnumDeclaration*>(declaration))
            return Get(enumeration->UnderlyingType, source, enumeration, info, depth + 1);
        const auto* structure = dynamic_cast<const StructDeclaration*>(declaration);
        if (!structure)
            return false;
        size_t size = 0, alignment = 1;
        const auto fields = [&](auto&& self, const StructDeclaration& record, size_t level) -> bool
        {
            if (level > 64)
                return false;
            if (record.HasLiteralBase)
            {
                Info item;
                if (!Get(record.LiteralBase, source, &record, item, level + 1))
                    return false;
                if (size > SIZE_MAX - item.Size)
                    return false;
                size += item.Size;
                info.Trivial = info.Trivial && item.Trivial;
                if (alignment < item.Alignment)
                    alignment = item.Alignment;
            }
            for (const auto& anchor : record.Fields)
            {
                const auto* field = static_cast<const VariableDeclaration*>(anchor.Get());
                Info item;
                if (field->IsReference || !Get(field->DeclaredType, source, &record, item, level + 1))
                    return false;
                info.Managed = info.Managed || item.Managed;
                info.Trivial = info.Trivial && item.Trivial;
                if (record.IsUnion && (item.Managed || field->DeclaredType.NativeRequiresLifetime))
                    return false;
                if (field->UnionGroup)
                {
                    bool first = true;
                    for (const auto& earlier : record.Fields)
                    {
                        const auto* other = static_cast<const VariableDeclaration*>(earlier.Get());
                        if (other == field)
                            break;
                        if (other->UnionGroup == field->UnionGroup)
                            first = false;
                    }
                    if (!first)
                        continue;
                    for (const auto& grouped : record.Fields)
                    {
                        const auto* other = static_cast<const VariableDeclaration*>(grouped.Get());
                        if (other->UnionGroup != field->UnionGroup)
                            continue;
                        Info member;
                        if (!Get(other->DeclaredType, source, &record, member, level + 1) || member.Managed ||
                            other->IsReference || other->DeclaredType.NativeRequiresLifetime ||
                            other->DeclaredType.IsArray() || other->DeclaredType.Format)
                            return false;
                        info.Trivial = info.Trivial && member.Trivial;
                        if (item.Size < member.Size)
                            item.Size = member.Size;
                        if (item.Alignment < member.Alignment)
                            item.Alignment = member.Alignment;
                    }
                    item.Size += (item.Alignment - item.Size % item.Alignment) % item.Alignment;
                }
                const size_t padding = (item.Alignment - size % item.Alignment) % item.Alignment;
                if (size > SIZE_MAX - padding || size + padding > SIZE_MAX - item.Size)
                    return false;
                size += padding + item.Size;
                if (alignment < item.Alignment)
                    alignment = item.Alignment;
            }
            for (const auto& base : record.BaseTypes)
            {
                const auto resolved = FunctionLookup(*source, &record).ResolveType(base);
                info.Trivial = info.Trivial && !resolved.NativeRequiresLifetime;
                const auto* parent = dynamic_cast<const StructDeclaration*>(Find(source, resolved.Name));
                if (!parent || !self(self, *parent, level + 1))
                    return false;
            }
            return true;
        };
        if (!fields(fields, *structure, depth))
            return false;
        if (!size)
            size = 1;
        const size_t padding = (alignment - size % alignment) % alignment;
        if (size > SIZE_MAX - padding)
            return false;
        info.Size = size + padding;
        info.Alignment = alignment;
        return true;
    }
    struct BitSlice
    {
        unsigned Offset = 0, Width = 0;
        bool ReadOnly = false;
    };
    static bool Member(const TypeInfo& input,
                       const Text& name,
                       const Source* source,
                       const IContainer* scope,
                       TypeInfo& type,
                       size_t& offset,
                       BitSlice* bits = nullptr)
    {
        const auto resolved = source ? FunctionLookup(*source, scope).ResolveType(input) : input;
        if (resolved.Format)
        {
            const auto& tree = *resolved.Format;
            const auto& node = tree.Nodes[tree.Root];
            if (node.Form == TypeFormat::Kind::Array)
            {
                if (name.Equals(Text("Data")))
                {
                    type = TypeInfo::FromName("pointer");
                    offset = offsetof(VoidScriptRuntime::FormatArrayData, Data);
                    return true;
                }
                if (name.Equals(Text("Count")))
                {
                    type = TypeInfo::FromName(sizeof(size_t) == 8 ? "ulong" : "uint");
                    offset = offsetof(VoidScriptRuntime::FormatArrayData, Count);
                    return true;
                }
            }
            if (node.Form == TypeFormat::Kind::Group)
            {
                size_t cursor = 0;
                for (const auto& member : node.Members)
                {
                    const auto child = tree.SubType(member.Type);
                    Info layout;
                    if (!Get(child, source, scope, layout))
                        return false;
                    cursor += (layout.Alignment - cursor % layout.Alignment) % layout.Alignment;
                    if (member.HasName && member.Name.Equals(name))
                    {
                        type = child;
                        offset = cursor;
                        return true;
                    }
                    cursor += layout.Size;
                }
            }
            return false;
        }
        if (!source || resolved.IsLiteralType)
            return false; // A compiler scalar is a terminal value, not its source wrapper.
        const auto* record = dynamic_cast<const StructDeclaration*>(Find(source, resolved.Name));
        if (!record)
            return false;
        if (resolved.NativeSymbol)
        {
            for (const auto& anchor : record->Fields)
            {
                const auto* field = static_cast<const VariableDeclaration*>(anchor.Get());
                if (!field->Name.Equals(name))
                    continue;
                if (!field->HasNativeField || !field->NativeFieldAccessible || field->NativeFieldStatic ||
                    field->NativeFieldOffsetBits < 0)
                    return false;
                if (field->NativeFieldBit)
                {
                    if (!bits || field->NativeFieldBitWidth <= 0 || field->NativeFieldBitWidth > 64 ||
                        field->DeclaredType.PackedBitCount() != static_cast<size_t>(field->NativeFieldBitWidth))
                        return false;
                    bits->Offset = static_cast<unsigned>(field->NativeFieldOffsetBits % 8);
                    bits->Width = static_cast<unsigned>(field->NativeFieldBitWidth);
                    bits->ReadOnly = field->IsConst;
                }
                else if (field->NativeFieldOffsetBits % 8)
                    return false;
                type = FunctionLookup(*source, record).ResolveType(field->DeclaredType);
                offset = static_cast<size_t>(field->NativeFieldOffsetBits / 8);
                return true;
            }
            return false;
        }
        size_t cursor = 0;
        const auto visit = [&](auto&& self, const StructDeclaration& owner, size_t depth) -> bool
        {
            if (depth > 64)
                return false;
            for (const auto& anchor : owner.Fields)
            {
                const auto* field = static_cast<const VariableDeclaration*>(anchor.Get());
                Info layout;
                if (!Get(field->DeclaredType, source, &owner, layout))
                    return false;
                if (field->UnionGroup)
                {
                    bool first = true;
                    for (const auto& earlier : owner.Fields)
                    {
                        const auto* other = static_cast<const VariableDeclaration*>(earlier.Get());
                        if (other == field)
                            break;
                        if (other->UnionGroup == field->UnionGroup)
                            first = false;
                    }
                    if (!first)
                        continue;
                    for (const auto& grouped : owner.Fields)
                    {
                        const auto* other = static_cast<const VariableDeclaration*>(grouped.Get());
                        if (other->UnionGroup != field->UnionGroup)
                            continue;
                        Info member;
                        if (!Get(other->DeclaredType, source, &owner, member))
                            return false;
                        if (layout.Size < member.Size)
                            layout.Size = member.Size;
                        if (layout.Alignment < member.Alignment)
                            layout.Alignment = member.Alignment;
                    }
                    layout.Size += (layout.Alignment - layout.Size % layout.Alignment) % layout.Alignment;
                }
                const size_t padding = (layout.Alignment - cursor % layout.Alignment) % layout.Alignment;
                if (cursor > SIZE_MAX - padding || cursor + padding > SIZE_MAX - layout.Size)
                    return false;
                cursor += padding;
                if (!field->UnionGroup)
                {
                    if (field->Name.Equals(name))
                    {
                        type = FunctionLookup(*source, &owner).ResolveType(field->DeclaredType);
                        offset = cursor;
                        return true;
                    }
                }
                else
                    for (const auto& grouped : owner.Fields)
                    {
                        const auto* other = static_cast<const VariableDeclaration*>(grouped.Get());
                        if (other->UnionGroup == field->UnionGroup && other->Name.Equals(name))
                        {
                            type = FunctionLookup(*source, &owner).ResolveType(other->DeclaredType);
                            offset = cursor;
                            return true;
                        }
                    }
                cursor += layout.Size;
            }
            for (const auto& base : owner.BaseTypes)
            {
                const auto resolvedBase = FunctionLookup(*source, &owner).ResolveType(base);
                const auto* parent = dynamic_cast<const StructDeclaration*>(Find(source, resolvedBase.Name));
                if (parent && self(self, *parent, depth + 1))
                    return true;
            }
            return false;
        };
        return visit(visit, *record, 0);
    }
};
