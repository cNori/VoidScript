#include "Internal/InterpreterState.h"
namespace VoidScriptRuntime
{
    auto Interpreter::Impl::AddCell(
        const Text& name, bool parameter, bool output, bool reference, bool readOnly, const TypeInfo* operandType)
        -> size_t
    {
        if (!parameter)
            for (const auto& field : Program->Fields)
                if (field.IsGlobal && field.Declaration)
                {
                    Text qualified = field.Owner;
                    qualified.Append(".");
                    qualified.Append(field.Declaration->Name);
                    if (name.Length() >= qualified.Length() &&
                        name.Substring(0, qualified.Length()).Equals(qualified) &&
                        (name.Length() == qualified.Length() || name[qualified.Length()] == '.' ||
                         name[qualified.Length()] == '['))
                    {
                        Text canonical = field.Name;
                        canonical.Append(name.Substring(qualified.Length()));
                        return AddCell(canonical, parameter, output, reference, readOnly, operandType);
                    }
                }
        size_t found = FindCell(name);
        if (found != None)
            return found;
        if (CellCount == CellCapacity)
        {
            Fail(ExecutionError::OutOfMemory);
            return None;
        }
        Cell& cell = Cells[CellCount];
        cell.Name = name;
        const auto* type = Type(name);
        if (!type)
            type = operandType;
        if (type)
            cell.ValueType = *type;
        if (!parameter)
            for (const auto& slot : Program->Slots)
                if (slot.Name.Equals(name) && !slot.IsInput && !slot.IsOutput && slot.Declaration &&
                    slot.Declaration->Construct)
                {
                    cell.Construction = slot.Declaration;
                    cell.LocalType = slot.Type;
                    break;
                }
        if (!parameter)
            for (const auto& slot : Program->Slots)
                if (slot.Name.Equals(name) && !slot.IsInput && !slot.IsOutput && slot.Declaration &&
                    slot.Declaration->HasDefault && slot.Declaration->Default &&
                    (slot.Type.Type == TypeInfo::Kind::Bit ||
                     ((slot.Declaration->Default->IsArray || slot.Declaration->Default->IsGroup) &&
                      (slot.Type.IsArray() || slot.Type.Format || slot.Type.Type == TypeInfo::Kind::Struct))))
                {
                    cell.Initializer = slot.Declaration;
                    cell.InitializerType = slot.Type;
                    break;
                }
        bool synthetic = false;
        if (!parameter)
        {
            const auto suffix = Text(".IsValid");
            if (name.Length() > suffix.Length() && name.Substring(name.Length() - suffix.Length()).Equals(suffix))
            {
                const auto base = name.Substring(0, name.Length() - suffix.Length());
                const auto* baseType = Type(base);
                if (baseType && baseType->Type != TypeInfo::Kind::Interface)
                {
                    cell.IsValidity = true;
                    cell.Validity = true;
                    synthetic = true;
                    cell.Storage = {&cell.Validity, sizeof(bool), Scalar::Boolean, true};
                    if (!baseType->IsArray() && (baseType->IsWildcard() || baseType->Type == TypeInfo::Kind::Graph))
                    {
                        if (baseType->Type == TypeInfo::Kind::Graph && !Host.GraphRefCount)
                        {
                            Fail(ExecutionError::MissingStorage);
                            return None;
                        }
                        size_t receiver = FindCell(base);
                        if (receiver == None)
                        {
                            // Reserve this cell before recursively linking its field.
                            const size_t query = CellCount++;
                            receiver = AddCell(base, false, false, false, false, baseType);
                            if (receiver == None)
                                return None;
                            Cells[query].Receiver = receiver;
                            Cells[query].IsWildcardValidity = baseType->IsWildcard();
                            return query;
                        }
                        cell.Receiver = receiver;
                        cell.IsWildcardValidity = baseType->IsWildcard();
                    }
                }
            }
        }
        if (!parameter && type && name.Length() && name[name.Length() - 1] == ']')
        {
            size_t open = name.Length();
            while (open && name[open - 1] != '[')
                --open;
            if (open)
            {
                const auto base = name.Substring(0, open - 1), index = name.Substring(open, name.Length() - open - 1);
                AssemblyProgram probe = *Program;
                probe.Code.Clear();
                probe.Origins.Clear();
                Text text("load r99,");
                text.Append(base);
                text.Append(";");
                AssemblyInstruction op;
                if (op.TryParshe(text))
                {
                    probe.Code.Add(op);
                    probe.Origins.Add({});
                    AssemblyValidator::Context context;
                    context.Symbols = Host.Symbols;
                    context.Scope = Program->Declaration;
                    if (AssemblyValidator::Resolve(probe, context).Success)
                    {
                        auto arrayType = probe.Code[0].Paramiters[1].DefincionType;
                        if (arrayType.IsArray() || arrayType.IsPackedBitArray())
                        {
                            const size_t current = CellCount++;
                            const size_t receiver = AddCell(base, false, false, false, false, &arrayType);
                            if (receiver == None)
                                return None;
                            MemoryLayout::Info layout;
                            if (!MemoryLayout::Get(*type, Host.Symbols, Program->Declaration, layout))
                                return None;
                            auto& element = Cells[current];
                            element.IsArrayElement = true;
                            element.InlineArray = !arrayType.Format;
                            element.PackedBitCount = arrayType.PackedBitCount();

                            element.Receiver = receiver;
                            element.MemberType = *type;
                            element.Storage = {nullptr,
                                               layout.Size,
                                               type->Type == TypeInfo::Kind::Graph
                                                   ? Scalar::Opaque
                                                   : Interpreter::ScalarType(layout.Primitive),
                                               readOnly};
                            I::Paramiter indexOperand;
                            indexOperand.ParamiterText = index;
                            indexOperand.DefincionType = TypeInfo::FromName("ulong");
                            if (!ParseOperand(element.ElementIndex, indexOperand))
                                return None;
                            return current;
                        }
                    }
                }
            }
        }
        if (!synthetic && !parameter && Host.Symbols)
        {
            for (size_t split = name.Length(); split > 0; --split)
                if (name[split - 1] == '.')
                {
                    const Text receiverName = name.Substring(0, split - 1), member = name.Substring(split);
                    const auto* receiverType = Type(receiverName);
                    TypeInfo nestedType;
                    if (!receiverType)
                    {
                        const size_t existing = FindCell(receiverName);
                        if (existing != None && Cells[existing].MemberType.Name.Length())
                        {
                            nestedType = Cells[existing].MemberType;
                            receiverType = &nestedType;
                        }
                        else
                        {
                            // Resolve a nested base from its own member metadata.
                            AssemblyProgram probe = *Program;
                            AssemblyInstruction op;
                            Text text("load r99,");
                            text.Append(receiverName);
                            text.Append(";");
                            if (op.TryParshe(text))
                            {
                                probe.Code.Clear();
                                probe.Code.Add(op);
                                probe.Origins.Clear();
                                probe.Origins.Add({});
                                AssemblyValidator::Context context;
                                context.Symbols = Host.Symbols;
                                context.Scope = Program->Declaration;
                                auto resolved = AssemblyValidator::Resolve(probe, context);
                                if (resolved.Success)
                                {
                                    nestedType = probe.Code[0].Paramiters[1].DefincionType;
                                    receiverType = &nestedType;
                                }
                            }
                        }
                    }
                    if (receiverType && receiverType->IsWildcard() && member.Equals(Text("IsValid")))
                    {
                        const size_t current = CellCount++;
                        const size_t receiver = AddCell(receiverName, false, false, false, false, receiverType);
                        if (receiver == None)
                            return None;
                        auto& query = Cells[current];
                        query.IsValidity = true;
                        query.IsWildcardValidity = true;
                        query.Receiver = receiver;
                        query.Storage = {&query.Validity, sizeof(bool), Scalar::Boolean, true};
                        return current;
                    }
                    if (receiverType && receiverType->Type == TypeInfo::Kind::Graph && !receiverType->IsArray() &&
                        !receiverType->Format)
                    {
                        const size_t current = CellCount++;
                        const size_t receiver = AddCell(receiverName, false, false, false, false, receiverType);
                        if (receiver == None)
                            return None;
                        auto& field = Cells[current];
                        field.Receiver = receiver;
                        field.Member = member;
                        if (type)
                            field.MemberType = *type;
                        if (member.Equals(Text("RefCount")))
                        {
                            if (!Host.GraphRefCount)
                                return None;
                            field.IsGraphRefCount = true;
                            field.Storage = {&field.GraphCount, sizeof(uint64_t), Scalar::U64, true};
                            return current;
                        }
                        if (member.Equals(Text("IsValid")))
                        {
                            if (!Host.GraphRefCount)
                                return None;
                            field.IsValidity = true;
                            field.Storage = {&field.Validity, sizeof(bool), Scalar::Boolean, true};
                            return current;
                        }
                        if (!Host.ResolveMember ||
                            !Host.ResolveMember(Host.Context, nullptr, member.CStr(), type, field.Storage))
                            return None;
                        field.Storage.ReadOnly = readOnly;
                        return current;
                    }
                    if (!receiverType || (!receiverType->Format && receiverType->Type != TypeInfo::Kind::Struct))
                        continue;
                    TypeInfo fieldType;
                    size_t offset = 0;
                    MemoryLayout::BitSlice bits;
                    if (!MemoryLayout::Member(
                            *receiverType, member, Host.Symbols, Program->Declaration, fieldType, offset, &bits))
                        continue;
                    const size_t current = CellCount++;
                    const size_t receiver = AddCell(receiverName, false, false, false, false, receiverType);
                    if (receiver == None)
                        return None;
                    MemoryLayout::Info layout;
                    if (!MemoryLayout::Get(fieldType, Host.Symbols, Program->Declaration, layout))
                        return None;
                    auto& field = Cells[current];
                    field.IsSourceMember = true;
                    field.Receiver = receiver;
                    field.MemberType = fieldType;
                    field.MemberOffset = offset;

                    field.Storage = {nullptr, layout.Size, Interpreter::ScalarType(layout.Primitive), readOnly};
                    if (bits.Width)
                        field.Storage = {nullptr, (bits.Offset + bits.Width + 7) / 8,
                                         Interpreter::ScalarType(fieldType), readOnly || bits.ReadOnly,
                                         bits.Offset, bits.Width, true};
                    else if (fieldType.PackedBitCarrier() != TypeInfo::Kind::Unresolved)
                        field.Storage.BitWidth = static_cast<unsigned>(fieldType.PackedBitCount());
                    return current;
                }
        }
        if (!synthetic && !parameter && (Host.ResolveMember || Host.GraphRefCount))
        {
            for (size_t split = name.Length(); split > 0; --split)
                if (name[split - 1] == '.')
                {
                    const Text receiverName = name.Substring(0, split - 1);
                    const size_t receiver = FindCell(receiverName);
                    const auto* receiverType = Type(receiverName);
                    if (receiver == None || !receiverType ||
                        (receiverType->Type != TypeInfo::Kind::Graph &&
                         receiverType->Type != TypeInfo::Kind::Interface))
                        continue;
                    cell.Receiver = receiver;
                    cell.Member = name.Substring(split);
                    if (type)
                        cell.MemberType = *type;
                    if (receiverType->Type == TypeInfo::Kind::Graph && !receiverType->IsArray() &&
                        cell.Member.Equals(Text("RefCount")))
                    {
                        if (!Host.GraphRefCount)
                        {
                            Fail(ExecutionError::MissingStorage);
                            return None;
                        }
                        cell.IsGraphRefCount = true;
                        cell.Storage = {&cell.GraphCount, sizeof(uint64_t), Scalar::U64, true};
                        break;
                    }
                    if (!Host.ResolveMember ||
                        !Host.ResolveMember(Host.Context, nullptr, cell.Member.CStr(), type, cell.Storage))
                    {
                        Fail(ExecutionError::MissingStorage);
                        return None;
                    }
                    break;
                }
        }
        if (!synthetic && cell.Receiver == None &&
            !(Host.Resolve && Host.Resolve(Host.Context, name.CStr(), type, cell.Storage)))
        {
            if (type && type->Type != TypeInfo::Kind::Enum && type->NativeSymbol && parameter && reference)
                cell.Storage = {nullptr, type->NativeSize, Scalar::Opaque, readOnly};
            else if (type && !type->NativeRequiresLifetime &&
                     (type->Format || type->Type == TypeInfo::Kind::Struct || type->Type == TypeInfo::Kind::Graph ||
                      type->IsWildcard()))
            {
                Text error;
                if (!cell.Composite.Configure(
                        *type, Host.Symbols, Program->Declaration, error, nullptr, Host.RuntimeTypes))
                {
                    Fail(ExecutionError::InvalidType);
                    return None;
                }
                cell.Storage = {cell.Composite.Data(), cell.Composite.Size(), Scalar::Opaque, readOnly};
            }
            else if (type && type->IsArray())
            {
                MemoryLayout::Info layout;
                if (!MemoryLayout::Get(*type, Host.Symbols, Program->Declaration, layout))
                {
                    Fail(ExecutionError::InvalidType);
                    return None;
                }
                cell.Owned = calloc(1, layout.Size);
                if (!cell.Owned)
                {
                    Fail(ExecutionError::OutOfMemory);
                    return None;
                }
                cell.Storage = {cell.Owned, layout.Size, Scalar::Opaque, readOnly};
            }
            else if (type && type->Type != TypeInfo::Kind::Enum && !type->IsArray() && type->NativeSize &&
                     type->NativeAlignment && !(type->NativeAlignment & (type->NativeAlignment - 1)))
            {
                if (type->NativeSize > SIZE_MAX - type->NativeAlignment)
                {
                    Fail(ExecutionError::OutOfMemory);
                    return None;
                }
                cell.Owned = calloc(1, type->NativeSize + type->NativeAlignment - 1);
                if (!cell.Owned)
                {
                    Fail(ExecutionError::OutOfMemory);
                    return None;
                }
                const uintptr_t address = (reinterpret_cast<uintptr_t>(cell.Owned) + type->NativeAlignment - 1) &
                                          ~(uintptr_t(type->NativeAlignment) - 1);
                cell.Storage = {reinterpret_cast<void*>(address), type->NativeSize, Scalar::Opaque, readOnly};
                if (type->NativeRequiresLifetime && Host.Symbols)
                {
                    const auto visit = [&](auto&& recurse, const Source::Anchor& anchor) -> void
                    {
                        const auto* record = dynamic_cast<const IContainer*>(anchor.Get());
                        if (!record)
                            return;
                        const auto* native = static_cast<const VE_Reflect::Type*>(record->NativeDescriptor);
                        if (native && native->Symbol == type->NativeSymbol)
                            for (const auto* function : native->Functions)
                                if (function->Kind == VE_Reflect::FunctionKind::Destructor && function->Invoke)
                                    cell.NativeDestroy = function->Invoke;
                        for (const auto& child : record->Declarations)
                            recurse(recurse, child);
                    };
                    for (const auto& anchor : Host.Symbols->Anchors)
                        visit(visit, anchor);
                    if (!cell.NativeDestroy)
                    {
                        Fail(ExecutionError::InvalidType);
                        return None;
                    }
                }
            }
            else
            {
                bool addressTaken = false;
                for (const auto& slot : Program->Slots)
                    if (slot.Name.Equals(name) && slot.IsAddressTaken)
                        addressTaken = true;
                if (type && type->PackedBitCount() > 64)
                {
                    MemoryLayout::Info layout;
                    if (!MemoryLayout::Get(*type, Host.Symbols, Program->Declaration, layout))
                        return None;
                    if (!parameter)
                    {
                        cell.Owned = calloc(1, layout.Size);
                        if (!cell.Owned)
                        {
                            Fail(ExecutionError::OutOfMemory);
                            return None;
                        }
                    }
                    cell.Storage = {cell.Owned, layout.Size, Scalar::Opaque, readOnly};
                }
                else if (type && (addressTaken || (!parameter && (type->Type == TypeInfo::Kind::Enum ||
                                                                 type->Type == TypeInfo::Kind::Bit))) &&
                    Interpreter::ScalarSize(Interpreter::ScalarType(*type)))
                {
                    const size_t width = Interpreter::ScalarSize(Interpreter::ScalarType(*type));
                    cell.Owned = calloc(1, width);
                    if (!cell.Owned)
                    {
                        Fail(ExecutionError::OutOfMemory);
                        return None;
                    }
                    cell.Storage = {cell.Owned, width, Interpreter::ScalarType(*type), false};
                }
                else
                {
                    if (!parameter || !type)
                    {
                        Fail(ExecutionError::MissingStorage);
                        return None;
                    }
                    cell.Storage.Type = Interpreter::ScalarType(*type);
                    cell.Storage.Size = Interpreter::ScalarSize(cell.Storage.Type);
                    if (type->IsWildcard() && !type->IsArray())
                        cell.Storage = {nullptr, sizeof(WildcardValue), Scalar::Opaque, readOnly};
                    if (!cell.Storage.Size)
                    {
                        Fail(ExecutionError::InvalidType);
                        return None;
                    }
                }
            }
        }
        if (!cell.Storage.Size || (cell.Storage.Type != Scalar::Opaque && cell.Storage.Type != Scalar::Unset &&
                                   cell.Storage.Size < Interpreter::ScalarSize(cell.Storage.Type)))
        {
            Fail(ExecutionError::InvalidType);
            return None;
        }
        if (cell.Storage.Type == Scalar::Unset && type)
            cell.Storage.Type = Interpreter::ScalarType(*type);
        // Host capacity may exceed the object's size. Value copies and memory
        // payloads use the type's width, not the available backing capacity.
        const size_t scalarSize = Interpreter::ScalarSize(cell.Storage.Type);
        if (type && type->Type == TypeInfo::Kind::Bit && scalarSize && !cell.Storage.BitWidth)
            cell.Storage.BitWidth = static_cast<unsigned>(type->PackedBitCount());
        if (scalarSize)
            cell.Storage.Size = scalarSize;
        // Managed out values use the caller's constructed storage, as native out T& does.
        if (parameter && output && type && (type->IsWildcard() || type->Type == TypeInfo::Kind::Graph))
            reference = true;
        cell.Parameter = parameter;
        cell.Output = output;
        cell.Reference = reference;
        if (parameter)
        {
            if (output && !readOnly && cell.Storage.ReadOnly)
            {
                Fail(ExecutionError::ReadOnlyStorage);
                return None;
            }
            const size_t alignment = type && type->NativeAlignment ? type->NativeAlignment : alignof(uint64_t);
            if (cell.Storage.Size > SIZE_MAX - alignment)
            {
                Fail(ExecutionError::OutOfMemory);
                return None;
            }
            if (type &&
                (type->Format || type->Type == TypeInfo::Kind::Struct || type->Type == TypeInfo::Kind::Graph ||
                 type->IsWildcard()) &&
                !(type->NativeSymbol && reference))
            {
                Text error;
                if (!cell.CompositeCopy.Configure(
                        *type, Host.Symbols, Program->Declaration, error, nullptr, Host.RuntimeTypes))
                {
                    Fail(ExecutionError::InvalidType);
                    return None;
                }
                cell.Copy = cell.CompositeCopy.Data();
                cell.CopySize = cell.CompositeCopy.Size();
            }
            else
            {
                cell.CopyAllocation = calloc(1, cell.Storage.Size + alignment - 1);
                cell.CopySize = cell.Storage.Size;
            }
            if (cell.CopyAllocation)
                cell.Copy = reinterpret_cast<void*>((reinterpret_cast<uintptr_t>(cell.CopyAllocation) + alignment - 1) &
                                                    ~(uintptr_t(alignment) - 1));
            if (!cell.Copy)
            {
                Fail(ExecutionError::OutOfMemory);
                return None;
            }
            if (type && type->IsWildcard() && !type->IsArray())
            {
                if (!reference || cell.Storage.Size != sizeof(WildcardValue))
                {
                    Fail(ExecutionError::InvalidType);
                    return None;
                }
                new (cell.Copy) WildcardValue();
                cell.WildcardCopy = true;
            }
            if (!cell.Storage.Address)
                cell.Storage.Address = cell.Copy;
            for (const auto& p : Program->Parameters)
                if (p.Name.Equals(name) && p.HasDefault && cell.Storage.Address == cell.Copy)
                {
                    RegisterWord value;
                    if (!Literal(p.Default.CStr(), value) ||
                        (value.Type != cell.Storage.Type &&
                         !(cell.Storage.Type == Scalar::Boolean && value.Type == Scalar::I32)))
                    {
                        free(cell.CopyAllocation);
                        cell.CopyAllocation = nullptr;
                        cell.Copy = nullptr;
                        Fail(ExecutionError::InvalidType);
                        return None;
                    }
                    memcpy(cell.Copy, &value.Bits, cell.CopySize);
                }
            // Copies of input values may be edited; const marks readonly input.
            cell.Storage.ReadOnly = reference ? (cell.Storage.ReadOnly || readOnly) : readOnly;
            Parameters[ParameterCount++] = CellCount;
        }
        else
            for (const auto& field : Program->Fields)
                if (field.IsReadOnly)
                {
                    Text full =
                        field.IsGlobal ? field.Name : (Program->ReceiverType.Length() ? Text("this.") : Program->Owner);
                    if (!field.IsGlobal)
                    {
                        if (!Program->ReceiverType.Length())
                            full.Append(".");
                        full.Append(field.Name.CStr());
                    }
                    if (name.Equals(full))
                        cell.Storage.ReadOnly = true;
                }
        if (!cell.Storage.Address && cell.Receiver == None)
        {
            free(cell.CopyAllocation);
            cell.CopyAllocation = nullptr;
            cell.Copy = nullptr;
            Fail(ExecutionError::MissingStorage);
            return None;
        }
        cell.RootAddress = cell.Storage.Address;
        return CellCount++;
    }

    auto Interpreter::Impl::ClearLocals() -> void
    {
        for (size_t n = CellCount; n > 0; --n)
        {
            auto& cell = Cells[n - 1];
            if (cell.NativeLive)
            {
                cell.NativeLive = false;
                if (cell.NativeDestroy)
                    cell.NativeDestroy(cell.Storage.Address, nullptr, nullptr);
            }
            if (cell.InitializerLive)
            {
                cell.InitializerLive = false;
                if (cell.InitializerType.Format || cell.InitializerType.Type == TypeInfo::Kind::Struct)
                    cell.Composite.Clear();
            }
            if (cell.LocalLive)
            {
                cell.LocalLive = false;
                if (Host.ReleaseLocal)
                    Host.ReleaseLocal(Host.Context, cell.LocalType, cell.Storage);
            }
        }
    }

    auto Interpreter::Impl::InitializeLocals() -> bool
    {
        ClearLocals();
        for (size_t n = 0; n < CellCount; ++n)
            if (Cells[n].Initializer)
            {
                auto& cell = Cells[n];
                Text error;
                if (cell.InitializerType.Type == TypeInfo::Kind::Bit)
                {
                    CompositeInitializer::BitBytes bytes;
                    if (!CompositeInitializer::PackBits(cell.InitializerType, *cell.Initializer->Default, &bytes, error))
                        return Fail(ExecutionError::InvalidType);
                    memset(cell.Storage.Address, 0, cell.Storage.Size);
                    if (bytes.Count())
                        memcpy(cell.Storage.Address, &bytes[0], bytes.Count());
                }
                else if (cell.InitializerType.Format || cell.InitializerType.Type == TypeInfo::Kind::Struct)
                {
                    if (!cell.Composite.Configure(cell.InitializerType,
                                                  Host.Symbols,
                                                  Program->Declaration,
                                                  error,
                                                  cell.Initializer->Default.Get(),
                                                  Host.RuntimeTypes))
                        return Fail(ExecutionError::InvalidType);
                    cell.Storage = {
                        cell.Composite.Data(), cell.Composite.Size(), Scalar::Opaque, cell.Initializer->IsConst};
                }
                else
                {
                    StateArray array;
                    if (!array.Configure(cell.InitializerType, error) ||
                        !array.Initialize(*cell.Initializer->Default, error))
                        return Fail(ExecutionError::InvalidType);
                    memcpy(cell.Storage.Address, array.Data(), array.Size());
                }
                cell.InitializerLive = true;
            }
        for (size_t n = 0; n < CellCount; ++n)
        {
            auto& cell = Cells[n];
            if (!cell.Construction)
                continue;
            if (!Host.InitializeLocal || !Host.ReleaseLocal ||
                !Host.InitializeLocal(Host.Context, *cell.Construction, cell.LocalType, cell.Storage))
                return Fail(ExecutionError::MissingStorage);
            cell.LocalLive = true;
        }
        return true;
    }

    auto Interpreter::Impl::FindCell(const Text& text) const -> size_t
    {
        for (size_t i = 0; i < CellCount; ++i)
            if (Cells[i].Name.Equals(text))
                return i;
        for (const auto& slot : Program->Slots)
            if ((slot.IsInput || slot.IsOutput) && slot.Name.Equals(text))
                for (size_t i = 0; i < CellCount; ++i)
                    if (Cells[i].Name.Equals(slot.SourceName))
                        return i;
        return None;
    }

    auto Interpreter::Impl::Type(const Text& name) const -> const TypeInfo*
    {
        for (const auto& p : Program->Parameters)
            if (p.Name.Equals(name))
                return &p.Type;
        for (const auto& s : Program->Slots)
            if (s.Name.Equals(name))
                return &s.Type;
        for (const auto& f : Program->Fields)
        {
            Text full = f.IsGlobal ? f.Name : (Program->ReceiverType.Length() ? Text("this.") : Program->Owner);
            if (!f.IsGlobal)
            {
                if (!Program->ReceiverType.Length())
                    full.Append(".");
                full.Append(f.Name.CStr());
            }
            if (full.Equals(name))
                return &f.Type;
        }
        return nullptr;
    }
} // namespace VoidScriptRuntime
