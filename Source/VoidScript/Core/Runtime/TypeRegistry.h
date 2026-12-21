#pragma once
#include "../Graph/Lowering.h"
#include "../ASM/MemoryLayout.h"
#include "../Reflection/VE_TypeInfo.h"
#include "../Reflection/VE_VTable.h"
#include <stdio.h>

namespace VoidScriptRuntime
{
    // Immutable type/field layouts for the lowered module. Descriptor addresses stay
    // stable until this registry is destroyed. No executable instructions are added.
    class RuntimeTypeRegistry
    {
        using Text = AssemblyProgram::Text;
        struct AttributeStorage
        {
            VEUtils::Array<Text> Names, Targets, Arguments;
            VEUtils::Array<VE_TypeInfo::Attribute> Values;
        };
        struct Entry
        {
            TypeInfo SourceType;
            Text Key, Name;
            VE_TypeInfo Info;
            VE_VTable VTable;
            VEUtils::Array<VE_TypeInfo::Field> Fields;
            VEUtils::Array<VE_TypeInfo::Node> Nodes;
            VEUtils::Array<VE_TypeInfo::Parameter> Parameters;
            VEUtils::Array<VE_TypeInfo::TypeReference> Bases;
            VEUtils::Array<Text> FieldNames, NodeNames, ParameterNames;
            VEUtils::Array<size_t> ParameterStarts, ParameterCounts;
            VEUtils::Array<AttributeStorage*> AttributeGroups;
            bool Building = false, Ready = false;
            ~Entry()
            {
                for (auto* group : AttributeGroups)
                    delete group;
            }
        };
        const NodeLowerer::Module& _module;
        const Source& _source;
        VEUtils::Array<Entry*> _entries;
        VEUtils::Array<const VE_TypeInfo*> _types;
        VE_TypeInfoModule _view{};
        static Text Number(size_t value)
        {
            char text[32];
            snprintf(text, sizeof(text), "%llu", static_cast<unsigned long long>(value));
            return Text(text);
        }
        static bool Align(size_t& cursor, size_t alignment, size_t size)
        {
            if (!alignment)
                return false;
            const size_t padding = (alignment - cursor % alignment) % alignment;
            if (cursor > SIZE_MAX - padding || cursor + padding > SIZE_MAX - size)
                return false;
            cursor += padding + size;
            return true;
        }
        const NodeLowerer::Data* Container(const Text& name) const
        {
            for (const auto& item : _module.Containers)
                if (item.Name.Equals(name))
                    return &item;
            return nullptr;
        }
        static uint32_t Qualifiers(bool constant, bool reference)
        {
            return (constant ? VE_TypeInfo::Const : 0) | (reference ? VE_TypeInfo::Reference : 0);
        }
        Entry* GetEntry(const TypeInfo& input, const IContainer* scope = nullptr)
        {
            TypeInfo type = FunctionLookup(_source, scope).ResolveType(input);
            Text key = Number(size_t(type.Type));
            key.Append(type.IsLiteralType && !type.Format ? ":literal:" : ":");
            if (type.Format)
                key.Append(type.Format->Nodes[type.Format->Root].Key);
            else
            {
                key.Append(type.Name);
                key.Append(type.ArrayShape);
            }
            for (auto* item : _entries)
                if (item->Key.Equals(key))
                    return item;
            auto* entry = new Entry();
            entry->SourceType = type;
            entry->Key = key;
            entry->Name = type.Format ? type.Format->Spelling(type.Format->Root) : type.Name;
            if (!type.Format)
            {
                if (type.IsLiteralType)
                {
                    Text literal("const ");
                    literal.Append(entry->Name);
                    entry->Name = literal;
                }
                entry->Name.Append(type.ArrayShape);
            }
            entry->Info.Id = VE_TypeInfo::Hash(key.CStr());
            entry->Info.Name = entry->Name.CStr();
            entry->Info.Type = static_cast<VE_TypeInfo::Kind>(type.Type);
            _entries.Add(entry);
            Build(*entry, scope);
            return entry;
        }
        static VE_TypeInfo::View<VE_TypeInfo::Attribute> Attributes(
            Entry& entry, const VEUtils::Array<Source::AttributeSection>& sections)
        {
            size_t count = 0;
            for (const auto& section : sections)
                count += section.Attributes.Count();
            if (!count)
                return {};
            auto* storage = new AttributeStorage();
            entry.AttributeGroups.Add(storage);
            for (const auto& section : sections)
                for (const auto& attribute : section.Attributes)
                {
                    storage->Names.Add(attribute.Name);
                    storage->Targets.Add(section.TargetName);
                    Text arguments;
                    for (const auto& token : attribute.Arguments)
                        if (token.kind != Tokenizer::Token::EndOfFile)
                            arguments.Append(token.text);
                    storage->Arguments.Add(arguments);
                    VE_TypeInfo::Attribute value;
                    value.HasArgumentList = attribute.HasArgumentList;
                    storage->Values.Add(value);
                }
            for (size_t n = 0; n < count; ++n)
            {
                storage->Values[n].Name = storage->Names[n].CStr();
                storage->Values[n].Target = storage->Targets[n].CStr();
                storage->Values[n].Arguments = storage->Arguments[n].CStr();
            }
            return {storage->Values.Data(), storage->Values.Count()};
        }
        void Build(Entry& entry, const IContainer* scope)
        {
            if (entry.Building || entry.Ready)
                return;
            entry.Building = true;
            const auto type = entry.SourceType;
            auto& info = entry.Info;
            const auto* record = type.IsLiteralType && !type.IsArray() && !type.Format ? nullptr : Container(type.Name);
            const auto* declaration = record ? record->Declaration : scope;
            if (record && record->Declaration && !record->Declaration->SpecializationName.IsEmpty())
            {
                entry.Name = record->Declaration->SpecializationName;
                info.Name = entry.Name.CStr();
            }
            MemoryLayout::Info layout;
            if (MemoryLayout::Get(type, &_source, declaration, layout))
            {
                info.Size = layout.Size;
                info.Alignment = layout.Alignment;
                info.Flags |= VE_TypeInfo::LayoutKnown;
                if (layout.Managed)
                    info.Flags |= VE_TypeInfo::Managed;
            }
            if (type.IsArray() || type.Format)
            {
                if (type.Format)
                {
                    const auto& tree = *type.Format;
                    const auto& root = tree.Nodes[tree.Root];
                    if (root.Form == TypeFormat::Kind::Array)
                    {
                        info.Type = VE_TypeInfo::Kind::Array;
                        info.Element = &GetEntry(tree.SubType(root.Element), scope)->Info;
                    }
                    else if (root.Form == TypeFormat::Kind::Group)
                        info.Type = VE_TypeInfo::Kind::Group;
                }
                else
                {
                    info.Type = VE_TypeInfo::Kind::Array;
                    auto element = type;
                    element.ArrayShape.Clear();
                    info.Element = &GetEntry(element, scope)->Info;
                }
            }
            const bool graph = type.Type == TypeInfo::Kind::Graph && !type.Format && !type.IsArray();
            if (record && record->Declaration)
                if (const auto* structure = dynamic_cast<const StructDeclaration*>(record->Declaration))
                    if (structure->IsUnion)
                        info.Flags |= VE_TypeInfo::Union;
            if (record && record->Declaration)
                info.Attributes = Attributes(entry, record->Declaration->Attributes);
            if (record && !type.Format && !type.IsArray())
            {
                size_t cursor = 0, alignment = 1;
                bool known = true;
                for (const auto& field : record->Fields)
                {
                    auto* child = GetEntry(field.Type, declaration);
                    auto childType = child->SourceType;
                    size_t offset = 0;
                    bool hasOffset = false;
                    if (graph)
                    {
                        const auto size = child->Info.Size, align = child->Info.Alignment;
                        if (!size || !Align(cursor, align, size))
                            known = false;
                        else
                        {
                            offset = cursor - size;
                            hasOffset = true;
                            if (alignment < align)
                                alignment = align;
                        }
                    }
                    else if (type.Type == TypeInfo::Kind::Struct)
                    {
                        TypeInfo resolved;
                        hasOffset = MemoryLayout::Member(type, field.Name, &_source, declaration, resolved, offset);
                    }
                    entry.FieldNames.Add(field.Declaration ? field.Declaration->Name : field.Name);
                    VE_TypeInfo::Field reflected;
                    reflected.Value = {
                        &child->Info,
                        Qualifiers(field.IsReadOnly, field.Declaration && field.Declaration->IsReference)};
                    reflected.Offset = offset;
                    reflected.HasOffset = hasOffset;
                    if (childType.Type == TypeInfo::Kind::Bit)
                    {
                        reflected.BitWidth = childType.PackedBitCount();
                        if (field.Declaration && field.Declaration->HasNativeField && field.Declaration->NativeFieldBit)
                            reflected.OffsetBits = field.Declaration->NativeFieldOffsetBits;
                    }
                    if (field.Declaration)
                        reflected.Attributes = Attributes(entry, field.Declaration->Attributes);
                    reflected.Accessibility = field.Declaration
                                                  ? static_cast<VE_TypeInfo::Access>(field.Declaration->Accessibility)
                                                  : VE_TypeInfo::Access::Default;
                    entry.Fields.Add(reflected);
                }
                for (size_t n = 0; n < entry.Fields.Count(); ++n)
                    entry.Fields[n].Name = entry.FieldNames[n].CStr();
                info.Fields = {entry.Fields.Data(), entry.Fields.Count()};
                if (graph && known)
                {
                    if (!cursor)
                        cursor = 1;
                    if (Align(cursor, alignment, 0))
                    {
                        info.PayloadSize = cursor;
                        info.PayloadAlignment = alignment;
                        info.Flags |= VE_TypeInfo::PayloadLayoutKnown;
                    }
                }
                if (record->IsExported)
                    info.Flags |= VE_TypeInfo::Exported;
                for (const auto& base : record->Bases)
                {
                    auto* child = GetEntry(base, declaration);
                    entry.Bases.Add({&child->Info, 0});
                }
                if (const auto* structure = dynamic_cast<const StructDeclaration*>(record->Declaration))
                    if (structure->HasLiteralBase && !type.IsBuiltin())
                    {
                        auto* child = GetEntry(structure->LiteralBase, declaration);
                        entry.Bases.Add({&child->Info, VE_TypeInfo::CompilerLiteral});
                    }
                if (record->Declaration && !record->Declaration->CompilerLiteralExtension.Name.IsEmpty())
                {
                    auto* child = GetEntry(record->Declaration->CompilerLiteralExtension, declaration);
                    entry.Bases.Add({&child->Info, VE_TypeInfo::CompilerLiteral});
                }
                info.Extensions = {entry.Bases.Data(), entry.Bases.Count()};
            }
            if (graph || type.Type == TypeInfo::Kind::Interface)
            {
                // Vtable contracts contain events only. Ordinary nodes remain direct calls.
                for (const auto& event : _module.Events)
                    if (event.Owner.Equals(type.Name))
                    {
                        auto* node = static_cast<const NodeDeclaration*>(event.Declaration.Get());
                        entry.ParameterStarts.Add(entry.Parameters.Count());
                        entry.ParameterCounts.Add(node->Pins.Count());
                        for (const auto& anchor : node->Pins)
                        {
                            const auto* pin = static_cast<const VariableDeclaration*>(anchor.Get());
                            VE_TypeInfo::Parameter parameter;
                            parameter.Value = {&GetEntry(pin->DeclaredType, node)->Info,
                                               Qualifiers(pin->IsConst, pin->IsReference)};
                            parameter.Attributes = Attributes(entry, pin->Attributes);
                            parameter.Flow = pin->Flow == VariableDeclaration::Direction::Out
                                                 ? VE_TypeInfo::Direction::Out
                                                 : VE_TypeInfo::Direction::In;
                            entry.Parameters.Add(parameter);
                            entry.ParameterNames.Add(pin->Name);
                        }
                        entry.NodeNames.Add(node->Name);
                        VE_TypeInfo::Node value;
                        value.Kind = VE_TypeInfo::NodeKind::Event;
                        value.Flow = static_cast<VE_TypeInfo::Execution>(node->GetExecutionKind());
                        value.Accessibility = static_cast<VE_TypeInfo::Access>(node->Accessibility);
                        value.Attributes = Attributes(entry, node->Attributes);
                        entry.Nodes.Add(value);
                    }
                for (size_t n = 0; n < entry.Parameters.Count(); ++n)
                    entry.Parameters[n].Name = entry.ParameterNames[n].CStr();
                for (size_t n = 0; n < entry.Nodes.Count(); ++n)
                {
                    entry.Nodes[n].Name = entry.NodeNames[n].CStr();
                    entry.Nodes[n].Parameters = {
                        entry.ParameterCounts[n] ? entry.Parameters.Data() + entry.ParameterStarts[n] : nullptr,
                        entry.ParameterCounts[n]};
                }
                info.Nodes = {entry.Nodes.Data(), entry.Nodes.Count()};
                entry.VTable.Type = &info;
                info.VTable = &entry.VTable;
            }
            entry.Ready = true;
            entry.Building = false;
        }

    public:
        RuntimeTypeRegistry(const NodeLowerer::Module& module, const Source& symbols)
            : _module(module), _source(module.Symbols(symbols))
        {
        }
        ~RuntimeTypeRegistry()
        {
            for (auto* entry : _entries)
                delete entry;
        }
        RuntimeTypeRegistry(const RuntimeTypeRegistry&) = delete;
        RuntimeTypeRegistry& operator=(const RuntimeTypeRegistry&) = delete;
        const VE_TypeInfo* Find(const char* name)
        {
            return Get(TypeInfo::FromName(name));
        }
        const VE_TypeInfo* Get(const TypeInfo& type, const IContainer* scope = nullptr)
        {
            auto* entry = GetEntry(type, scope);
            return &entry->Info;
        }
        static Text LayoutAttribute(const char* role, size_t size, size_t alignment)
        {
            Text out("[RuntimeLayout(\"");
            out.Append(role);
            out.Append("\", ");
            out.Append(Number(size));
            out.Append(", ");
            out.Append(Number(alignment));
            out.Append(")]\n");
            return out;
        }
        static Text CoreDeclarations()
        {
            const char* word = sizeof(size_t) == 8 ? "ulong" : "uint";
            Text out("// C++ runtime object ABI 2; sizes and offsets belong to this compilation target.\n");
            out.Append("struct VE_RuntimeView { pointer Data; ");
            out.Append(word);
            out.Append(" Count; }\n");
            out.Append(LayoutAttribute("type-info", sizeof(VE_TypeInfo), alignof(VE_TypeInfo)));
            out.Append("struct VE_TypeInfo\n{\n    ulong Id; pointer Name; uint Kind; uint Flags;\n    ");
            out.Append(word);
            out.Append(" Size; ");
            out.Append(word);
            out.Append(" Alignment; ");
            out.Append(word);
            out.Append(" PayloadSize; ");
            out.Append(word);
            out.Append(
                " PayloadAlignment;\n    pointer Element;\n    VE_RuntimeView Dimensions; VE_RuntimeView Fields; VE_RuntimeView Nodes; VE_RuntimeView Extensions; VE_RuntimeView Attributes;\n    pointer VTable;\n}\n");
            out.Append(LayoutAttribute("events", sizeof(VE_EventTable), alignof(VE_EventTable)));
            out.Append("struct VE_EventTable { pointer Slots; ");
            out.Append(word);
            out.Append(" Count; ");
            out.Append(word);
            out.Append(" Capacity; }\n");
            out.Append("struct VE_RuntimeGraphPointer { pointer __Sharded; }\n");
            out.Append(LayoutAttribute("graph", sizeof(GraphLifetime::Reference), alignof(GraphLifetime::Reference)));
            out.Append("struct VE_RuntimeGraph { VE_TypeInfo __TypeInfo; VE_RuntimeGraphPointer __Data; }\n");
            out.Append(LayoutAttribute(
                "wildcard-type", sizeof(WildcardValue::RuntimeTypeInfo), alignof(WildcardValue::RuntimeTypeInfo)));
            out.Append("struct VE_WildcardType\n{\n    pointer Identity; ");
            out.Append(word);
            out.Append(" Size; ");
            out.Append(word);
            out.Append(
                " Alignment; bool TrivialCopy;\n    pointer CopyConstruct; pointer Destroy; pointer Equals;\n}\n");
            out.Append(LayoutAttribute("wildcard", sizeof(WildcardValue), alignof(WildcardValue)));
            out.Append("struct Wildcard\n{\n");
            size_t count = 0;
            const auto* fields = WildcardValue::Layout(count);
            for (size_t n = 0; n < count; ++n)
            {
                out.Append("    [RuntimeField(");
                out.Append(Number(fields[n].Offset));
                out.Append(", ");
                out.Append(Number(fields[n].Size));
                out.Append(")] ");
                out.Append(n == 0 ? "VE_WildcardType" : n == 2 ? "bool" : n == 5 ? "VE_RuntimeGraph" : "pointer");
                out.Append(" ");
                out.Append(fields[n].Name);
                out.Append(";\n");
            }
            out.Append("}\n\n");
            return out;
        }
        Text FieldAttribute(const VE_TypeInfo* type, const char* name)
        {
            if (!type)
                return {};
            const auto* field = type->FindField(name);
            if (!field || !field->HasOffset || !field->Value.Type)
                return {};
            Text out("[RuntimeField(");
            out.Append(Number(field->Offset));
            out.Append(", ");
            out.Append(Number(field->Value.Type->Size));
            out.Append(")] ");
            return out;
        }
        Text GraphDeclarations(const Text& name, const Text& payload, const VE_TypeInfo* type)
        {
            if (!type)
                return {};
            Text out;
            out.Append(LayoutAttribute("graph", type->Size, type->Alignment));
            out.Append("struct ");
            out.Append(name);
            out.Append("\n{\n    VE_TypeInfo __TypeInfo;\n    VE_RuntimeGraphPointer __Data; // nullable ");
            out.Append(name);
            out.Append("Shared**\n}\n");
            const auto offset = SharedGraphControl::PayloadOffset(type->PayloadAlignment ? type->PayloadAlignment : 1);
            size_t size = offset + type->PayloadSize;
            const auto alignment =
                type->PayloadAlignment > alignof(VE_GraphHeader) ? type->PayloadAlignment : alignof(VE_GraphHeader);
            Align(size, alignment, 0);
            out.Append(LayoutAttribute("shared-block", size, alignment));
            out.Append("struct ");
            out.Append(name);
            out.Append("Shared\n{\n    ulong RefCount;\n    VE_EventTable __Events;\n    [RuntimeField(");
            out.Append(Number(offset));
            out.Append(", ");
            out.Append(Number(type->PayloadSize));
            out.Append(")] ");
            out.Append(payload);
            out.Append(" __this;\n}\n\n");
            return out;
        }
        const VE_TypeInfoModule& Module()
        {
            for (const auto& data : _module.Containers)
                if (data.Kind == IContainer::ContainerKind::Graph || data.Kind == IContainer::ContainerKind::Struct ||
                    data.Kind == IContainer::ContainerKind::Enum)
                    GetEntry(TypeInfo::FromName(data.Name.CStr()), data.Declaration);
            _types.Clear();
            for (auto* item : _entries)
                _types.Add(&item->Info);
            _view.Types = {_types.Data(), _types.Count()};
            return _view;
        }
    };
} // namespace VoidScriptRuntime
