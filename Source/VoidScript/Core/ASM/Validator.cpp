#include "Validator.h"
#include "../Graph/Lowering.h"
#include "AssemblyIndex.h"
#include "MemoryLayout.h"
#include "../Graph/Containers.h"
#include "../Graph/Lookup.h"
#include "../Graph/ExternalSignature.h"
#include <stdlib.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>

namespace
{
    using V = AssemblyValidator;
    using I = AssemblyInstruction;
    using P = I::Paramiter;
    using K = I::OperandKind;
    using Text = AssemblyProgram::Text;
    constexpr size_t None = static_cast<size_t>(-1);
    V::Result Failure(
        const AssemblyProgram& program, size_t instruction, size_t operand, V::Error error, const Text& message)
    {
        V::Result result;
        result.Failure.Kind = error;
        result.Failure.Instruction = instruction;
        result.Failure.Operand = operand;
        if (instruction < program.Origins.Count())
            result.Failure.Source = program.Origins[instruction];
        result.Failure.Message = Text("error VSA1001: ");
        if (result.Failure.Source.Line)
        {
            char line[48];
            snprintf(line, sizeof(line), "line %llu, ", static_cast<unsigned long long>(result.Failure.Source.Line));
            result.Failure.Message.Append(line);
        }
        char position[64];
        snprintf(position,
                 sizeof(position),
                 "instruction %llu, operand %llu: ",
                 static_cast<unsigned long long>(instruction),
                 static_cast<unsigned long long>(operand + 1));
        result.Failure.Message.Append(position);
        result.Failure.Message.Append(message.CStr());
        return result;
    }
    bool Same(const TypeInfo& a, const TypeInfo& b)
    {
        return (a.Type == b.Type && a.Name.Equals(b.Name) && a.ArrayShape.Equals(b.ArrayShape) &&
                (!a.SymbolId || !b.SymbolId || a.SymbolId == b.SymbolId));
    }
    bool Known(const TypeInfo& type)
    {
        return (type.IsBuiltin() && TypeInfo::BuiltinName(type.Type)) ||
               (type.IsUserDefined() && (type.Name.Length() || type.SymbolId)) ||
               (type.Type == TypeInfo::Kind::Unresolved &&
                (type.Name.Equals(Text("bool")) || type.Name.Equals(Text("exec"))));
    }
    bool ValueType(const TypeInfo& type)
    {
        return !type.IsArray() && (type.IsNumeric() || type.Type == TypeInfo::Kind::Pointer ||
                                   type.Type == TypeInfo::Kind::Enum || type.Name.Equals(Text("bool")));
    }
    bool Name(const Text& text, bool qualified)
    {
        bool first = true;
        for (size_t i = 0; i < text.Length(); ++i)
        {
            const char ch = text[i];
            if (qualified && ch == '.')
            {
                if (first)
                    return false;
                first = true;
                continue;
            }
            if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '_' ||
                  (!first && ch >= '0' && ch <= '9')))
                return false;
            first = false;
        }
        return !first;
    }
    const IContainer* FindContainer(const Source* source,
                                    const Text& name,
                                    size_t& matches,
                                    const IContainer* scope = nullptr)
    {
        matches = 0;
        if (!source)
            return nullptr;
        const IContainer* cached = nullptr;
        if (FunctionLookup::CachedContainer(*source, name, scope, cached, matches))
            return cached;
        const auto exact = [&](const Text& target, size_t& count) -> const IContainer*
        {
            const IContainer* found = nullptr;
            count = 0;
            const auto visit = [&](auto&& self, const Source::Anchor& anchor, const Text& prefix) -> void
            {
                auto* container = dynamic_cast<const IContainer*>(anchor.Get());
                if (!container)
                    return;
                const Text full = DeclarationNames::Qualify(*container, prefix);
                if (full.Equals(target))
                {
                    const bool type = container->GetKind() == IContainer::ContainerKind::Graph ||
                                      container->GetKind() == IContainer::ContainerKind::Struct ||
                                      container->GetKind() == IContainer::ContainerKind::Enum ||
                                      container->GetKind() == IContainer::ContainerKind::Interface;
                    if (!found || type)
                    {
                        if (found && found->GetKind() == IContainer::ContainerKind::Library && type)
                            count = 0;
                        found = container;
                        ++count;
                    }
                }
                for (const auto& child : container->Declarations)
                    self(self, child, full);
            };
            for (const auto& anchor : source->Anchors)
                visit(visit, anchor, Text());
            return found;
        };
        size_t directCount = 0;
        const auto* direct = exact(name, directCount);
        if (strchr(name.CStr(), '.') && directCount)
        {
            matches = directCount;
            return direct;
        }
        if (scope)
            for (const auto& prefix : DeclarationNames::Scopes(*source, scope))
            {
                const auto* local = exact(DeclarationNames::Join(prefix, name), matches);
                if (matches)
                    return local;
            }
        if (directCount)
        {
            matches = directCount;
            return direct;
        }
        const IContainer* imported = nullptr;
        size_t total = 0;
        if (scope)
            for (const auto& prefix : DeclarationNames::Imports(*source, scope))
            {
                size_t count = 0;
                const auto* candidate = exact(DeclarationNames::Join(prefix, name), count);
                if (count && candidate != imported)
                {
                    total += count;
                    imported = candidate;
                }
            }
        matches = total;
        return imported;
    }
    bool ResolveType(TypeInfo& type, const V::Context& context)
    {
        if (context.Types && context.Types(context.User, type))
            return Known(type);
        if (type.Format && context.Symbols)
        {
            TypeInfo resolved;
            Text error;
            if (!FunctionLookup(*context.Symbols, context.Scope ? context.Scope : context.Owner)
                     .TryResolveType(type, resolved, error))
                return false;
            type = resolved;
            return Known(type);
        }
        if (context.Symbols && type.Name.Length() && !type.IsBuiltin() && !type.IsGenericCategory() && !type.SymbolId)
        {
            const auto resolved =
                FunctionLookup(*context.Symbols, context.Scope ? context.Scope : context.Owner).ResolveType(type);
            if (resolved.SymbolId)
            {
                type = resolved;
                return true;
            }
        }
        return Known(type);
    }
    bool Literal(const Text& text, TypeInfo& type)
    {
        if (text.Equals(Text("null")))
        {
            type = TypeInfo::FromName("pointer");
            return true;
        }
        if (text.Equals(Text("true")) || text.Equals(Text("false")))
        {
            type = TypeInfo::FromName("bool");
            return true;
        }
        const char* raw = text.CStr();
        if (!*raw)
            return false;
        const char* digits = (*raw == '-' || *raw == '+') ? raw + 1 : raw;
        if (*digits < '0' || *digits > '9')
            return false;
        const bool hex = digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X');
        bool real = false;
        for (const char* p = digits; *p; ++p)
            if (*p == '.' || (!hex && (*p == 'e' || *p == 'E')))
                real = true;
        if (!hex && text.Length() &&
            (text[text.Length() - 1] == 'f' || text[text.Length() - 1] == 'd' || text[text.Length() - 1] == 'h'))
            real = true;
        char* end = nullptr;
        errno = 0;
        if (real)
        {
            VEUtils::ParseDouble(raw, &end);
            if (end == raw || errno == ERANGE)
                return false;
            const char* name = !*end || !strcmp(end, "d") ? "double"
                               : !strcmp(end, "f")        ? "float"
                               : !strcmp(end, "h")        ? "half"
                                                          : nullptr;
            if (!name)
                return false;
            type = TypeInfo::FromName(name);
            return true;
        }
        int base = 10;
        if (hex)
        {
            base = 16;
            digits += 2;
        }
        else if (digits[0] == '0' && (digits[1] == 'b' || digits[1] == 'B') && (digits[2] == '0' || digits[2] == '1'))
        {
            base = 2;
            digits += 2;
        }
        const uint64_t value = strtoull(digits, &end, base);
        if (end == digits || errno == ERANGE)
            return false;
        const char* name = nullptr;
        if (!*end)
            name = value <= INT32_MAX           ? "int"
                   : hex && value <= UINT32_MAX ? "uint"
                   : value <= INT64_MAX         ? "long"
                   : hex                        ? "ulong"
                                                : nullptr;
        else if (!strcmp(end, "sb"))
            name = "byte";
        else if (!strcmp(end, "b"))
            name = "ubyte";
        else if (!strcmp(end, "s"))
            name = "short";
        else if (!strcmp(end, "us"))
            name = "ushort";
        else if (!strcmp(end, "i"))
            name = "int";
        else if (!strcmp(end, "u"))
            name = "uint";
        else if (!strcmp(end, "l"))
            name = "long";
        else if (!strcmp(end, "ul"))
            name = "ulong";
        if (!name)
            return false;
        type = TypeInfo::FromName(name);
        return true;
    }
    struct ResolutionIndex
    {
        AssemblyLabelIndex Labels;
        AssemblyNameIndex Slots, Parameters, Fields;
        explicit ResolutionIndex(const AssemblyProgram& program)
            : Labels(program), Slots(program.Slots.Count() * 2), Parameters(program.Parameters.Count()),
              Fields(program.Fields.Count())
        {
            for (size_t n = 0; n < program.Slots.Count(); ++n)
            {
                Slots.Add(program.Slots[n].Name, n);
                Slots.Add(program.Slots[n].SourceName, n);
            }
            for (size_t n = 0; n < program.Parameters.Count(); ++n)
                Parameters.Add(program.Parameters[n].Name, n);
            for (size_t n = 0; n < program.Fields.Count(); ++n)
            {
                const auto& f = program.Fields[n];
                Text name = f.IsGlobal ? f.Name : program.ReceiverType.Length() ? Text("this.") : program.Owner;
                if (!f.IsGlobal)
                {
                    if (!program.ReceiverType.Length())
                        name.Append(".");
                    name.Append(f.Name.CStr());
                }
                Fields.Add(name, n);
            }
        }
    };
    bool LocalLabel(const ResolutionIndex& lookup, const Text& text)
    {
        return lookup.Labels.Find(text) != None;
    }
    bool ExecLabel(const AssemblyProgram& program, const ResolutionIndex& lookup, const Text& text)
    {
        if (Name(text, false) && I::ClassifySyntax(text) != I::SyntaxKind::Register)
        {
            if (LocalLabel(lookup, text))
                return true;
            for (const auto& parameter : program.Parameters)
                if (parameter.Name.Equals(text) && parameter.Type.IsArray())
                    return false;
            return program.IsExecOutput(text);
        }
        size_t open = 0;
        while (open < text.Length() && text[open] != '[')
            ++open;
        if (!open || open + 2 >= text.Length() || text[text.Length() - 1] != ']' ||
            !Name(text.Substring(0, open), false))
            return false;
        size_t index = 0;
        for (size_t i = open + 1; i + 1 < text.Length(); ++i)
        {
            if (text[i] < '0' || text[i] > '9' || index > (SIZE_MAX - size_t(text[i] - '0')) / 10)
                return false;
            index = index * 10 + size_t(text[i] - '0');
        }
        const Text base = text.Substring(0, open);
        for (const auto& parameter : program.Parameters)
            if (parameter.Name.Equals(base) && parameter.Type.Name.Equals(Text("exec")))
            {
                const Text shape = parameter.Type.ArrayShape;
                if (shape.Length() < 3 || shape[0] != '[' || shape[shape.Length() - 1] != ']')
                    return false;
                size_t count = 0;
                for (size_t i = 1; i + 1 < shape.Length(); ++i)
                {
                    if (shape[i] < '0' || shape[i] > '9' || count > (SIZE_MAX - size_t(shape[i] - '0')) / 10)
                        return false;
                    count = count * 10 + size_t(shape[i] - '0');
                }
                return index < count;
            }
        return false;
    }
    bool StorageRoot(const ResolutionIndex& lookup, const Text& text)
    {
        size_t end = 0;
        while (end < text.Length() && text[end] != '.' && text[end] != '[')
            ++end;
        const auto root = text.Substring(0, end);
        return root.Equals(Text("this")) || lookup.Fields.Find(root) != None || lookup.Parameters.Find(root) != None ||
               lookup.Slots.Find(root) != None;
    }
    bool BoundName(const AssemblyProgram& program,
                   const V::Context& context,
                   const ResolutionIndex& lookup,
                   const Text& text,
                   P& out)
    {
        for (const auto& callback : program.Callbacks)
            if (callback.Symbol.Equals(text))
            {
                out.Operand = K::Variable;
                out.DefincionType = TypeInfo::FromName("Event");
                out.TypeResolved = true;
                out.IsReadOnly = true;
                return true;
            }
        const size_t slotIndex = lookup.Slots.Find(text);
        if (slotIndex != None)
        {
            const auto& slot = program.Slots[slotIndex];
            out.Operand = K::Variable;
            out.DefincionType = slot.Type;
            out.IsReadOnly = slot.IsReadOnly;
            out.StorageDeclaration = slot.Declaration;
            out.TypeResolved = ResolveType(out.DefincionType, context);
            return true;
        }
        const size_t parameterIndex = lookup.Parameters.Find(text);
        if (parameterIndex != None)
        {
            const auto& parameter = program.Parameters[parameterIndex];
            out.Operand = parameter.Type.Name.Equals(Text("exec")) ? K::Label : K::Variable;
            out.DefincionType = parameter.Type;
            out.IsReadOnly = parameter.IsReadOnly;
            out.StorageDeclaration = parameter.Declaration;
            out.TypeResolved = ResolveType(out.DefincionType, context);
            return true;
        }
        if (text.Equals(Text("this")) && program.ReceiverType.Length())
        {
            out.Operand = K::Variable;
            out.DefincionType.Type = TypeInfo::Kind::Graph;
            out.DefincionType.Name = program.Owner;
            out.TypeResolved = true;
            return true;
        }
        const size_t fieldIndex = lookup.Fields.Find(text);
        if (fieldIndex != None)
        {
            const auto& field = program.Fields[fieldIndex];
            out.Operand = K::Variable;
            out.DefincionType = field.Type;
            out.IsReadOnly = field.IsReadOnly;
            out.StorageDeclaration = field.Declaration;
            out.TypeResolved = ResolveType(out.DefincionType, context);
            return true;
        }
        // Storage indexing is resolved before interpreting Type[count] as a raw
        // memory range. It introduces no instruction and preserves the element type.
        if (text.Length() && text[text.Length() - 1] == ']')
        {
            size_t open = text.Length();
            while (open && text[open - 1] != '[')
                --open;
            if (open)
            {
                const Text base = text.Substring(0, open - 1), index = text.Substring(open, text.Length() - open - 1);
                P array;
                if (BoundName(program, context, lookup, base, array) &&
                    (array.DefincionType.IsArray() || array.DefincionType.IsPackedBitArray()))
                {
                    TypeInfo element;
                    size_t count = 0;
                    const bool packed = array.DefincionType.IsPackedBitArray();
                    if (packed)
                    {
                        element = TypeInfo::FromName("bit");
                        count = array.DefincionType.PackedBitCount();
                    }
                    else if (array.DefincionType.Format)
                    {
                        const auto& tree = *array.DefincionType.Format;
                        const auto& shape = tree.Nodes[tree.Root];
                        if (shape.Form != TypeFormat::Kind::Array || !tree.FixedCount(tree.Root, count))
                            return false;
                        element = tree.SubType(shape.Element);
                        array.IsReadOnly = array.IsReadOnly || shape.ReadOnly;
                    }
                    else
                    {
                        MemoryRange range;
                        Text raw = array.DefincionType.Name;
                        raw.Append(array.DefincionType.ArrayShape);
                        if (!MemoryRange::Parse(raw, range) || range.End.IsRegister || range.ExplicitStart)
                            return false;
                        count = size_t(range.End.Value);
                        element = array.DefincionType;
                        element.ArrayShape.Clear();
                    }
                    size_t constant = 0;
                    bool digits = index.Length() != 0;
                    for (size_t n = 0; n < index.Length(); ++n)
                    {
                        if (!VEUtils::IsDigit(index[n]) || constant > (SIZE_MAX - size_t(index[n] - '0')) / 10)
                        {
                            digits = false;
                            break;
                        }
                        constant = constant * 10 + size_t(index[n] - '0');
                    }
                    if (!digits)
                    {
                        P variable;
                        if (I::ClassifySyntax(index) == I::SyntaxKind::Register)
                        {
                            MemoryRange::Bound reg;
                            if (!MemoryRange::ReadBound(index, reg) || !reg.IsRegister)
                                return false;
                        }
                        else if (!BoundName(program, context, lookup, index, variable) ||
                                 !variable.DefincionType.IsInteger())
                            return false;
                    }
                    if (digits && count && constant >= count)
                        return false;
                    out.Operand = K::Variable;
                    out.DefincionType = element;
                    out.IsReadOnly = array.IsReadOnly;
                    out.IsBitField = packed;
                    out.TypeResolved = ResolveType(out.DefincionType, context);
                    return true;
                }
            }
        }
        // Resolve field identity/type from its actual declaring container. Addresses
        // remain the backend's responsibility; readonly storage is not a literal.
        for (size_t split = text.Length(); split > 0; --split)
            if (text[split - 1] == '.')
            {
                const Text base = text.Substring(0, split - 1), member = text.Substring(split, text.Length() - split);
                P receiver;
                const bool boundReceiver = BoundName(program, context, lookup, base, receiver);
                if (boundReceiver && member.Equals(Text("IsValid")) &&
                    (receiver.DefincionType.IsWildcard() || receiver.DefincionType.Type == TypeInfo::Kind::Graph))
                {
                    out.Operand = K::Variable;
                    out.DefincionType = TypeInfo::FromName("bool");
                    out.TypeResolved = true;
                    out.IsReadOnly = true;
                    return true;
                }
                if (boundReceiver && receiver.DefincionType.Type == TypeInfo::Kind::Struct &&
                    !receiver.DefincionType.Format)
                {
                    TypeInfo field;
                    size_t offset = 0;
                    MemoryLayout::BitSlice bits;
                    if (MemoryLayout::Member(
                            receiver.DefincionType, member, context.Symbols, context.Scope, field, offset, &bits))
                    {
                        out.Operand = K::Variable;
                        out.DefincionType = field;
                        out.TypeResolved = ResolveType(out.DefincionType, context);
                        out.IsReadOnly = receiver.IsReadOnly || bits.ReadOnly;
                        out.IsBitField = bits.Width != 0;
                        return true;
                    }
                }
                if (boundReceiver && receiver.DefincionType.Type == TypeInfo::Kind::Graph &&
                    !receiver.DefincionType.IsArray())
                {
                    if (member.Equals(Text("RefCount")))
                    {
                        out.Operand = K::Variable;
                        out.DefincionType = TypeInfo::FromName("ulong");
                        out.IsReadOnly = true;
                        out.TypeResolved = true;
                        return true;
                    }
                    size_t found = 0;
                    const auto* record = FindContainer(context.Symbols, receiver.DefincionType.Name, found);
                    if (found == 1 && record)
                        for (const auto& anchor : record->Fields)
                        {
                            const auto* field = static_cast<const VariableDeclaration*>(anchor.Get());
                            if (field->Name.Equals(member))
                            {
                                out.Operand = K::Variable;
                                out.DefincionType = field->DeclaredType;
                                out.StorageDeclaration = field;
                                out.IsReadOnly = receiver.IsReadOnly || field->IsConst;
                                out.TypeResolved = ResolveType(out.DefincionType, context);
                                return true;
                            }
                        }
                }
                if (boundReceiver && receiver.DefincionType.Format)
                {
                    TypeInfo field;
                    size_t offset = 0;
                    if (MemoryLayout::Member(
                            receiver.DefincionType, member, context.Symbols, context.Scope, field, offset))
                    {
                        out.Operand = K::Variable;
                        out.DefincionType = field;
                        out.TypeResolved = ResolveType(out.DefincionType, context);
                        out.IsReadOnly = receiver.IsReadOnly;
                        const auto& tree = *receiver.DefincionType.Format;
                        const auto& node = tree.Nodes[tree.Root];
                        if (node.Form == TypeFormat::Kind::Array)
                            out.IsReadOnly = true;
                        else
                            for (const auto& item : node.Members)
                                if (item.HasName && item.Name.Equals(member))
                                    out.IsReadOnly = out.IsReadOnly || tree.Nodes[item.Type].ReadOnly;
                        return true;
                    }
                }
                Text owner = base;
                if (base.Equals(Text("this")))
                {
                    owner = program.ReceiverType;
                    for (const auto& p : program.Parameters)
                        if (p.Name.Equals(base))
                            owner = p.Type.Name;
                }
                else
                    for (const auto& p : program.Parameters)
                        if (p.Name.Equals(base))
                            owner = p.Type.Name;
                if (member.Equals(Text("IsValid")))
                {
                    TypeInfo valueType;
                    for (const auto& parameter : program.Parameters)
                        if (parameter.Name.Equals(base))
                            valueType = parameter.Type;
                    for (const auto& slot : program.Slots)
                        if (slot.Name.Equals(base) || slot.SourceName.Equals(base))
                            valueType = slot.Type;
                    for (const auto& field : program.Fields)
                    {
                        Text name = field.IsGlobal ? field.Name : Text("this.");
                        if (!field.IsGlobal)
                            name.Append(field.Name.CStr());
                        if (name.Equals(base))
                            valueType = field.Type;
                    }
                    if (ResolveType(valueType, context) && valueType.Type != TypeInfo::Kind::Interface)
                    {
                        out.Operand = K::Variable;
                        out.DefincionType = TypeInfo::FromName("bool");
                        out.IsReadOnly = true;
                        out.TypeResolved = true;
                        return true;
                    }
                }
                if (member.Equals(Text("RefCount")))
                {
                    TypeInfo graphType;
                    for (const auto& parameter : program.Parameters)
                        if (parameter.Name.Equals(base))
                            graphType = parameter.Type;
                    for (const auto& slot : program.Slots)
                        if (slot.Name.Equals(base))
                            graphType = slot.Type;
                    if (ResolveType(graphType, context) && graphType.Type == TypeInfo::Kind::Graph &&
                        !graphType.IsArray())
                    {
                        out.Operand = K::Variable;
                        out.DefincionType = TypeInfo::FromName("ulong");
                        out.IsReadOnly = true;
                        out.TypeResolved = true;
                        return true;
                    }
                }
                for (const auto& slot : program.Slots)
                    if (slot.Name.Equals(base) || slot.SourceName.Equals(base))
                        owner = slot.Type.Name;
                size_t count = 0;
                const auto* container =
                    FindContainer(context.Symbols, owner, count, context.Scope ? context.Scope : context.Owner);
                if (count == 1 && container && container->GetKind() != IContainer::ContainerKind::Enum)
                    for (size_t f = 0; f < container->Fields.Count(); ++f)
                        if (container->GetField(f)->Name.Equals(member))
                        {
                            const auto* field = container->GetField(f);
                            out.Operand = K::Variable;
                            out.DefincionType = field->DeclaredType;
                            out.StorageDeclaration = field;
                            out.IsReadOnly = field->IsConst;
                            if (context.Symbols)
                                out.DefincionType =
                                    FunctionLookup(*context.Symbols, container).ResolveType(out.DefincionType);
                            out.TypeResolved = ResolveType(out.DefincionType, context);
                            return true;
                        }
            }
        const auto visible = [&](const NodeDeclaration* declaration) -> bool
        {
            if (!context.Symbols)
                return true;
            const auto candidates =
                FunctionLookup(*context.Symbols, context.Scope ? context.Scope : context.Owner).Collect(text.CStr());
            for (const auto& candidate : candidates)
                if (candidate.GetNode() == declaration)
                    return true;
            return false;
        };
        for (const auto& callee : program.Callees)
            if (callee.Symbol.Equals(text) && callee.Declaration &&
                visible(callee.TargetDeclaration ? callee.TargetDeclaration : callee.Declaration) &&
                (!out.CallableDeclaration || out.CallableDeclaration == callee.Declaration) &&
                DeclarationNames::Qualified(context.Symbols,
                                            *(callee.TargetDeclaration ? callee.TargetDeclaration : callee.Declaration))
                    .Equals(text))
            {
                out.CallableDeclaration = callee.Declaration;
                out.Operand = callee.Declaration->Type == NodeDeclaration::Event ? K::Event : K::Node;
                out.TypeResolved = true;
                return true;
            }
        if (context.Symbols)
        {
            const auto candidates =
                FunctionLookup(*context.Symbols, context.Scope ? context.Scope : context.Owner).Collect(text.CStr());
            if (candidates.Count() == 1)
            {
                const auto* node = candidates[0].GetNode();
                if (node->Type == NodeDeclaration::Macro)
                    return false;
                out.CallableDeclaration = node;
                out.Operand = node->Type == NodeDeclaration::Event ? K::Event : K::Node;
                out.TypeResolved = true;
                return true;
            }
        }
        // Enum values are compile-time values, unlike readonly variable storage.
        for (size_t split = text.Length(); split > 0; --split)
            if (text[split - 1] == '.')
            {
                const Text owner = text.Substring(0, split - 1), member = text.Substring(split, text.Length() - split);
                size_t found = 0;
                const auto* type = dynamic_cast<const EnumDeclaration*>(
                    FindContainer(context.Symbols, owner, found, context.Scope ? context.Scope : context.Owner));
                if (found == 1 && type)
                    for (size_t i = 0; i < type->Fields.Count(); ++i)
                        if (type->GetField(i)->Name.Equals(member))
                        {
                            out.Operand = K::Value;
                            out.IsReadOnly = true;
                            out.StorageDeclaration = type->GetField(i);
                            const Text qualified = DeclarationNames::Qualified(context.Symbols, *type);
                            type->TryGetTypeInfo(out.DefincionType, reinterpret_cast<size_t>(type));
                            out.DefincionType.Name = qualified;
                            out.DefincionType = FunctionLookup(*context.Symbols, type).ResolveType(out.DefincionType);
                            out.TypeResolved = true;
                            return true;
                        }
            }
        return false;
    }
    bool Signature(const AssemblyProgram& program,
                   const V::Context& context,
                   const P& target,
                   size_t& count,
                   size_t index,
                   V::CallParameter& out)
    {
        if (target.CallableDeclaration)
        {
            const auto& node = *target.CallableDeclaration;
            count = 0;
            bool receiver = false;
            Text receiverOwner;
            for (const auto& callee : program.Callees)
                if (callee.Symbol.Equals(target.ParamiterText) && callee.Declaration == target.CallableDeclaration)
                {
                    receiver = callee.HasReceiver;
                    receiverOwner = callee.Owner;
                }
            if (!receiver && context.Symbols)
            {
                const IContainer* owner = nullptr;
                FunctionLookup::CachedOwner(*context.Symbols, node, owner);
                if (!owner)
                    owner = NodeLowerer::FindOwner(*context.Symbols, node);
                if (owner && owner->GetKind() == IContainer::ContainerKind::Graph &&
                    node.CompilerValueOperation == IContainer::ValueOperation::None)
                {
                    receiver = true;
                    receiverOwner = DeclarationNames::Qualified(context.Symbols, *owner);
                }
            }
            if (receiver)
            {
                if (!index)
                {
                    out.Type.Type = TypeInfo::Kind::Graph;
                    out.Type.Name = receiverOwner;
                    out.Reference = true;
                }
                ++count;
            }
            for (size_t i = 0; i < node.Fields.Count(); ++i)
            {
                const auto& p = *node.GetField(i);
                if (p.Type != VariableDeclaration::Kind::Parameter)
                    continue;
                if (index == count)
                {
                    out.Type = p.DeclaredType;
                    out.Flow = p.Flow == VariableDeclaration::Direction::Out ? P::Output : P::Input;
                    out.Reference = p.IsReference;
                    out.ReadOnly = p.IsConst;
                }
                ++count;
            }
            if (index != None && index < count && !ResolveType(out.Type, context))
                return false;
            return true;
        }
        return context.Signature && context.Signature(context.User, target.ParamiterText, count, index, out);
    }
    V::Result ResolveOne(const AssemblyProgram& program,
                         const V::Context& context,
                         const ResolutionIndex& lookup,
                         size_t instruction,
                         size_t index,
                         P& p,
                         I::OperandRule rule)
    {
        const P old = p;
        p = P{};
        p.ParamiterText = old.ParamiterText;
        p.DefincionFlow = rule.Flow;
        p.Syntax = I::ClassifySyntax(p.ParamiterText);
        const Text& text = p.ParamiterText;
        const auto fail = [&](V::Error kind, const char* why)
        {
            Text message(why);
            message.Append(" '");
            message.Append(text.CStr());
            message.Append("'.");
            return Failure(program, instruction, index, kind, message);
        };
        V::Result result;
        result.Success = true;
        const bool label = program.Code[instruction].Kind == I::Label || rule.Role == I::OperandRole::Label;
        if (label)
        {
            bool valid = program.Code[instruction].Kind == I::Label
                             ? Name(text, false) && I::ClassifySyntax(text) != I::SyntaxKind::Register
                             : ExecLabel(program, lookup, text);
            if (valid)
            {
                p.Operand = K::Label;
                p.TypeResolved = true;
                p.Syntax = I::SyntaxKind::Label;
            }
            else
                return fail(V::Error::UnknownSymbol, "Expected an existing exec label");
        }
        else if (p.Syntax == I::SyntaxKind::Register)
        {
            size_t reg = 0;
            for (size_t i = 1; i < text.Length(); ++i)
            {
                if (reg > 99)
                    return fail(V::Error::RegisterRange, "Register is outside r0..r99");
                reg = reg * 10 + size_t(text[i] - '0');
            }
            if (reg > 99 || (text.Length() > 2 && text[1] == '0'))
                return fail(V::Error::RegisterRange, "Use canonical register names r0..r99");
            p.Operand = K::Register;
            p.RegisterIndex = reg;
            p.DefincionType = old.DefincionType;
            p.RuntimeType = !ResolveType(p.DefincionType, context);
            p.TypeResolved = true;
            result.RuntimeTypes = p.RuntimeType;
        }
        else if (p.Syntax == I::SyntaxKind::MemoryRange && BoundName(program, context, lookup, text, p))
        {
            p.Syntax = I::SyntaxKind::Name;
        }
        else if (p.Syntax == I::SyntaxKind::MemoryRange)
        {
            if (!MemoryRange::Parse(text, p.Range))
                return fail(V::Error::InvalidSyntax,
                            "Expected Type[count] or Type[start..end], with nonnegative integer/register bounds");
            p.DefincionType = TypeInfo::FromName(p.Range.TypeName.CStr());
            if (!ResolveType(p.DefincionType, context) || p.DefincionType.IsArray() ||
                (p.DefincionType.IsWildcard() && program.Code[instruction].Kind != I::New &&
                 program.Code[instruction].Kind != I::Call && program.Code[instruction].Kind != I::Copy &&
                 program.Code[instruction].Kind != I::Fill) ||
                p.DefincionType.IsGenericCategory())
                return fail(V::Error::UnresolvedType, "Memory range requires a concrete element type");
            const auto kind = program.Code[instruction].Kind;
            if (kind == I::New && p.Range.ExplicitStart)
                return fail(V::Error::InvalidSyntax, "new accepts Type[count], not a subrange");
            if ((kind == I::Call || kind == I::Cast || kind == I::ReinterpretCast) &&
                (p.Range.ExplicitStart || !p.Range.End.IsRegister))
                return fail(V::Error::InvalidSyntax, "cast/rcast require Type[addressRegister] operands");
            MemoryLayout::Info layout;
            if (!MemoryLayout::Get(
                    p.DefincionType, context.Symbols, context.Scope ? context.Scope : context.Owner, layout) ||
                (layout.Managed && kind != I::New && kind != I::Call && kind != I::Copy && kind != I::Fill))
                return fail(V::Error::UnresolvedType,
                            "Memory range element layout is unavailable or not raw value storage");
            p.DefincionType.NativeSize = layout.Size;
            p.DefincionType.NativeAlignment = layout.Alignment;
            p.Operand = kind == I::Call ? K::Variable : K::MemoryRange;
            p.IsIndirect = kind == I::Call;
            p.TypeResolved = true;
        }
        else if (p.Syntax == I::SyntaxKind::Discard)
        {
            p.Operand = K::Discard;
            p.TypeResolved = true;
        }
        else if (p.Syntax == I::SyntaxKind::Literal)
        {
            if (Literal(text, p.DefincionType))
            {
                p.Operand = K::Value;
                p.IsReadOnly = true;
                p.TypeResolved = true;
            }
            else if (!(context.Symbol && context.Symbol(context.User, text, p)))
                return fail(V::Error::UnresolvedType, "Invalid or unresolved constant literal");
        }
        else if (p.Syntax == I::SyntaxKind::Array)
        {
            if (text.Length() < 2 || text[text.Length() - 1] != ']')
                return fail(V::Error::InvalidSyntax, "Unclosed constant array");
            p.Operand = K::ConstantArray;
            p.IsReadOnly = true;
            size_t begin = 1;
            int depth = 0;
            char quote = 0;
            bool hasType = false;
            for (size_t i = 1; i < text.Length(); ++i)
            {
                const char ch = text[i];
                if (quote)
                {
                    if (ch == '\\')
                    {
                        ++i;
                        continue;
                    }
                    if (ch == quote)
                        quote = 0;
                    continue;
                }
                if (ch == '\'' || ch == '"')
                {
                    quote = ch;
                    continue;
                }
                if (ch == '[')
                    ++depth;
                if (ch == ']' && i + 1 < text.Length())
                    --depth;
                if ((ch != ',' || depth) && i + 1 != text.Length())
                    continue;
                P element;
                size_t first = begin, last = i;
                while (first < last && (text[first] == ' ' || text[first] == '\t'))
                    ++first;
                while (last > first && (text[last - 1] == ' ' || text[last - 1] == '\t'))
                    --last;
                if (first == last)
                    return fail(V::Error::UnresolvedType, "An empty array needs an explicit resolved element type");
                element.ParamiterText = text.Substring(first, last - first);
                I::OperandRule elementRule;
                elementRule.Role = I::OperandRole::ValueType;
                const auto resolved = ResolveOne(program, context, lookup, instruction, index, element, elementRule);
                if (!resolved.Success)
                    return resolved;
                if (element.Operand != K::Value || !element.IsReadOnly || !ValueType(element.DefincionType))
                {
                    p.IsReadOnly = false;
                    p.InvalidElement = p.ElementCount;
                }
                if (!hasType)
                {
                    p.DefincionType = element.DefincionType;
                    hasType = true;
                }
                else if (!Same(p.DefincionType, element.DefincionType))
                {
                    p.ElementsMatch = false;
                    p.InvalidElement = p.ElementCount;
                }
                ++p.ElementCount;
                begin = i + 1;
            }
            p.TypeResolved = hasType;
            char shape[48];
            snprintf(shape, sizeof(shape), "[%llu]", static_cast<unsigned long long>(p.ElementCount));
            p.DefincionType.ArrayShape = Text(shape);
        }
        else
        {
            if (!Name(text, true) && !strchr(text.CStr(), '['))
                return fail(V::Error::InvalidSyntax, "Invalid operand name/expression");
            const Text dataSuffix(".Data");
            if (text.Length() > dataSuffix.Length() &&
                text.Substring(text.Length() - dataSuffix.Length()).Equals(dataSuffix))
            {
                P base;
                Text name = text.Substring(0, text.Length() - dataSuffix.Length());
                if (!BoundName(program, context, lookup, name, base))
                {
                    bool found = false;
                    for (const auto& field : program.Fields)
                        if (field.Declaration && field.Declaration->Name.Equals(name))
                        {
                            Text qualified = field.IsGlobal ? field.Name : Text("this.");
                            if (!field.IsGlobal)
                                qualified.Append(field.Name.CStr());
                            if (BoundName(program, context, lookup, qualified, base))
                            {
                                name = qualified;
                                found = true;
                                break;
                            }
                        }
                    if (!found)
                        return fail(V::Error::UnknownSymbol, "Cannot resolve address source");
                }
                if (base.IsBitField)
                    return fail(V::Error::InvalidSyntax, "A packed bitfield does not have a byte address");
                TypeInfo graphBuffer;
                Text storage;
                if (BoundName(program, context, lookup, text, p))
                {
                    p.IsAddress = false;
                    p.AddressSource.Clear();
                }
                else
                {
                    p.Operand = K::Variable;
                    p.DefincionType = TypeInfo::FromName("pointer");
                    p.TypeResolved = true;
                    p.IsReadOnly = true;
                    p.IsAddress = true;
                    p.AddressSource = name;
                    p.AddressType = base.DefincionType;
                    p.StorageDeclaration = base.StorageDeclaration;
                }
            }
            else if (!(p.CallableDeclaration = old.ResolvedText.Equals(text) ? old.CallableDeclaration : nullptr,
                       BoundName(program, context, lookup, text, p)))
            {
                if (old.ResolvedText.Equals(text) && old.CallableDeclaration &&
                    DeclarationNames::Qualified(context.Symbols, *old.CallableDeclaration).Equals(text))
                {
                    p.CallableDeclaration = old.CallableDeclaration;
                    p.Operand = old.Operand;
                    p.TypeResolved = true;
                }
                else if (context.Symbols && program.Code[instruction].Kind == I::Call && index == 0)
                    return fail(V::Error::UnknownSymbol, "Call target is not a declared node or event");
                else if (!(context.Symbol && context.Symbol(context.User, text, p)))
                {
                    if (LocalLabel(lookup, text))
                    {
                        p.Operand = K::Label;
                        p.TypeResolved = true;
                    }
                    else
                        return fail(V::Error::UnknownSymbol, "Unresolved operand symbol");
                }
            }
        }
        if (!p.TypeResolved || p.Operand == K::Unresolved ||
            ((p.Operand == K::Variable || p.Operand == K::Value || p.Operand == K::ConstantArray) &&
             !Known(p.DefincionType)))
            return fail(V::Error::UnresolvedType, "Operand type has not been resolved");
        if (p.Operand == K::Value)
            p.IsReadOnly = true;
        p.ResolvedText = text;
        return result;
    }
} // namespace

bool AssemblyValidator::TryLiteralType(const Text& text, TypeInfo& type)
{
    TypeInfo value;
    if (!Literal(text, value))
        return false;
    type = static_cast<TypeInfo&&>(value);
    return true;
}
AssemblyValidator::Result AssemblyValidator::ResolveTypes(AssemblyProgram& input, const Context& context)
{
    AssemblyProgram program = input;
    for (auto& parameter : program.Parameters)
        if (parameter.Type.Type == TypeInfo::Kind::Struct && !parameter.Type.NativeSize)
        {
            MemoryLayout::Info layout;
            if (MemoryLayout::Get(parameter.Type, context.Symbols, context.Scope, layout))
            {
                parameter.Type.NativeSize = layout.Size;
                parameter.Type.NativeAlignment = layout.Alignment;
            }
        }
    for (auto& parameter : program.Parameters)
        if (!ResolveType(parameter.Type, context))
            return Failure(program,
                           0,
                           0,
                           Error::UnresolvedType,
                           Text("Function parameter type is unresolved, including unused parameters."));
    for (auto& slot : program.Slots)
        if (!ResolveType(slot.Type, context))
            return Failure(program, 0, 0, Error::UnresolvedType, Text("Variable/storage type is unresolved."));
    for (auto& field : program.Fields)
        if (!ResolveType(field.Type, context))
            return Failure(program, 0, 0, Error::UnresolvedType, Text("Container field type is unresolved."));
    for (auto& parameter : program.Parameters)
        if (parameter.Type.Type == TypeInfo::Kind::Struct && !parameter.Type.NativeSize)
        {
            MemoryLayout::Info layout;
            if (MemoryLayout::Get(parameter.Type, context.Symbols, context.Scope, layout))
            {
                parameter.Type.NativeSize = layout.Size;
                parameter.Type.NativeAlignment = layout.Alignment;
            }
        }
    for (auto& slot : program.Slots)
        if (slot.Type.Type == TypeInfo::Kind::Struct && !slot.Type.NativeSize)
        {
            MemoryLayout::Info layout;
            if (MemoryLayout::Get(slot.Type, context.Symbols, context.Scope, layout))
            {
                slot.Type.NativeSize = layout.Size;
                slot.Type.NativeAlignment = layout.Alignment;
            }
        }
    input = static_cast<AssemblyProgram&&>(program);
    Result result;
    result.Success = true;
    return result;
}
AssemblyValidator::Result AssemblyValidator::Resolve(AssemblyProgram& input, const Context& context)
{
    AssemblyProgram program = input;
    Result result;
    result.Success = true;
    const auto types = ResolveTypes(program, context);
    if (!types.Success)
        return types;
    const ResolutionIndex lookup(program);
    for (size_t i = 0; i < program.Code.Count(); ++i)
    {
        auto& op = program.Code[i];
        I::Contract format;
        if (!I::GetContract(op.Kind, op.Paramiters.Count(), format))
            return Failure(
                program, i, 0, Error::UnknownInstruction, Text("Instruction is not in the fixed VASM specification."));
        if (op.Paramiters.Count() < format.Minimum || op.Paramiters.Count() > format.Maximum)
            return Failure(
                program, i, 0, Error::ArgumentCount, Text("Operand count does not match the instruction contract."));
        if (op.Kind == I::Label && lookup.Labels.Find(op.Paramiters[0].ParamiterText) != i)
            return Failure(program, i, 0, Error::DuplicateLabel, Text("Duplicate exec label."));
        if (op.Kind == I::Call && context.Symbols)
        {
            auto candidates = FunctionLookup(*context.Symbols, context.Scope ? context.Scope : context.Owner)
                                  .Collect(op.Paramiters[0].ParamiterText.CStr());
            bool boundDeclaration = false;
            for (const auto& callee : program.Callees)
                if (callee.Declaration == op.Paramiters[0].CallableDeclaration &&
                    callee.Symbol.Equals(op.Paramiters[0].ParamiterText) &&
                    DeclarationNames::Qualified(
                        context.Symbols, *(callee.TargetDeclaration ? callee.TargetDeclaration : callee.Declaration))
                        .Equals(callee.Symbol))
                    boundDeclaration = true;
            if (candidates.Count() > 1 && !boundDeclaration)
            {
                for (size_t p = 1; p < op.Paramiters.Count(); ++p)
                {
                    const auto resolved = ResolveOne(program, context, lookup, i, p, op.Paramiters[p], format.Rule(p));
                    if (!resolved.Success)
                        return resolved;
                }
                const NodeDeclaration* selected = nullptr;
                size_t matches = 0;
                for (const auto& candidate : candidates)
                {
                    P target;
                    target.ParamiterText = op.Paramiters[0].ParamiterText;
                    target.CallableDeclaration = candidate.GetNode();
                    size_t count = 0;
                    CallParameter expected;
                    if (!Signature(program, context, target, count, None, expected) ||
                        count != op.Paramiters.Count() - 1)
                        continue;
                    bool viable = true;
                    for (size_t p = 1; p < op.Paramiters.Count(); ++p)
                    {
                        if (!Signature(program, context, target, count, p - 1, expected))
                        {
                            viable = false;
                            break;
                        }
                        const auto& actual = op.Paramiters[p];
                        if (actual.Operand == K::Discard)
                        {
                            if (expected.Flow != P::Output)
                                viable = false;
                            continue;
                        }
                        if (!actual.RuntimeType && !Same(actual.DefincionType, expected.Type) &&
                            !expected.Type.AcceptsCategory(actual.DefincionType))
                            viable = false;
                        if ((expected.Flow == P::Output || (expected.Reference && !expected.ReadOnly)) &&
                            actual.IsReadOnly)
                            viable = false;
                    }
                    if (viable)
                    {
                        selected = candidate.GetNode();
                        ++matches;
                    }
                }
                if (matches != 1)
                    return Failure(
                        program,
                        i,
                        0,
                        Error::CallSignature,
                        Text(
                            "Call requires one matching declared overload; registers without a known type cannot select ambiguous overloads."));
                auto& target = op.Paramiters[0];
                target.CallableDeclaration = selected;
                target.ResolvedText = target.ParamiterText;
                target.Operand = selected->Type == NodeDeclaration::Event ? K::Event : K::Node;
                target.TypeResolved = true;
            }
        }
        for (size_t p = 0; p < op.Paramiters.Count(); ++p)
        {
            const auto resolved = ResolveOne(program, context, lookup, i, p, op.Paramiters[p], format.Rule(p));
            if (!resolved.Success)
                return resolved;
            result.RuntimeTypes |= resolved.RuntimeTypes;
        }
        if (op.Kind == I::Call && (op.Paramiters[0].Operand == K::Node || op.Paramiters[0].Operand == K::Event))
        {
            size_t count = 0;
            CallParameter parameter;
            if (!Signature(program, context, op.Paramiters[0], count, None, parameter))
                return Failure(program,
                               i,
                               0,
                               Error::CallSignature,
                               Text("Resolve the exact node/event signature before validating a call."));
            for (size_t p = 1; p < op.Paramiters.Count() && p <= count; ++p)
            {
                if (!Signature(program, context, op.Paramiters[0], count, p - 1, parameter))
                    return Failure(program, i, p, Error::UnresolvedType, Text("Call parameter type is unresolved."));
                op.Paramiters[p].DefincionFlow = parameter.Flow;
            }
        }
    }
    input = static_cast<AssemblyProgram&&>(program);
    return result;
}
AssemblyValidator::Result AssemblyValidator::ValidateFinalStorage(const AssemblyProgram& program)
{
    return ValidateFinalStorage(program, Storage::Vasm);
}

AssemblyValidator::Result AssemblyValidator::ValidateFinalStorage(const AssemblyProgram& program, Storage storage)
{
    AssemblyNameIndex slots(program.Slots.Count());
    for (size_t n = 0; n < program.Slots.Count(); ++n)
        slots.Add(program.Slots[n].Name,n);
    for (size_t i = 0; i < program.Code.Count(); ++i)
    {
        const auto& op = program.Code[i];
        if (op.Kind == I::Label) continue;
        for (size_t p = 0; p < op.Paramiters.Count(); ++p)
        {
            if ((op.Kind == I::Call && p == 0) || op.Kind == I::Link ||
                (op.Kind == I::Jump && p + 1 == op.Paramiters.Count())) continue;
            const auto& text = op.Paramiters[p].ParamiterText;
            Text previous;
            for (const auto& token : Tokenizer::Tokenize(text))
            {
                if (token.IsTrivia() || token.kind == Tokenizer::Token::EndOfFile) continue;
                const bool member = previous.Equals(Text("."));
                previous = token.text;
                if (member || token.kind != Tokenizer::Token::Identifier) continue;
                const size_t index = slots.Find(token.text);
                if (index == SIZE_MAX)
                {
                    if (token.text.Length() < 9 || !token.text.Substring(0,9).Equals(Text("__vs_slot"))) continue;
                    bool declared = false;
                    for (const auto& formal : program.Parameters) declared = declared || formal.Name.Equals(token.text);
                    for (const auto& field : program.Fields) declared = declared || field.Name.Equals(token.text);
                    if (declared) continue;
                    Text message("Undeclared compiler storage is not a VASM variable: "); message.Append(token.text);
                    return Failure(program,i,p,Error::UnknownSymbol,message);
                }
                const auto& slot = program.Slots[index];
                bool parameter = false;
                if (slot.IsInput || slot.IsOutput)
                    for (const auto& formal : program.Parameters)
                        parameter = parameter || formal.Name.Equals(slot.SourceName);
                if (parameter) continue;
                if (storage == Storage::NativeCpp && slot.Type.Type == TypeInfo::Kind::Struct &&
                    !slot.Type.IsArray())
                {
                    if (slot.Type.NativeSymbol && slot.Type.NativeSize && slot.Type.NativeAlignment)
                        continue;
                    const auto* declaration = reinterpret_cast<const IContainer*>(slot.Type.SymbolId);
                    MemoryLayout::Info layout;
                    if (declaration && declaration->GetKind() == IContainer::ContainerKind::Struct &&
                        MemoryLayout::Get(slot.Type, nullptr, declaration, layout) && layout.Size && layout.Alignment)
                        continue;
                }
                Text message("Local storage has not been lowered to VASM registers or explicit memory: ");
                message.Append(slot.SourceName); message.Append(" ("); message.Append(slot.Name); message.Append(").");
                return Failure(program,i,p,Error::UnknownSymbol,message);
            }
        }
    }
    Result result; result.Success = true; return result;
}
AssemblyValidator::Result AssemblyValidator::Validate(const AssemblyProgram& program, const Context& context)
{
    Result result;
    result.Success = true;
    for (const auto& parameter : program.Parameters)
        if (!Known(parameter.Type))
            return Failure(
                program, 0, 0, Error::UnresolvedType, Text("Resolve all parameter types before validation."));
    for (const auto& slot : program.Slots)
        if (!Known(slot.Type))
            return Failure(program, 0, 0, Error::UnresolvedType, Text("Resolve all storage types before validation."));
    for (const auto& field : program.Fields)
        if (!Known(field.Type))
            return Failure(program, 0, 0, Error::UnresolvedType, Text("Resolve all field types before validation."));
    for (size_t i = 0; i < program.Code.Count(); ++i)
    {
        const auto& op = program.Code[i];
        I::Contract format;
        if (!I::GetContract(op.Kind, op.Paramiters.Count(), format))
            return Failure(
                program, i, 0, Error::UnknownInstruction, Text("Instruction is not in the fixed VASM specification."));
        if (op.Paramiters.Count() < format.Minimum || op.Paramiters.Count() > format.Maximum)
            return Failure(
                program, i, 0, Error::ArgumentCount, Text("Operand count does not match the instruction contract."));
        for (size_t p = 0; p < op.Paramiters.Count(); ++p)
        {
            const auto& argument = op.Paramiters[p];
            const auto rule = format.Rule(p);
            if (argument.Operand == K::Unresolved || !argument.TypeResolved ||
                !argument.ResolvedText.Equals(argument.ParamiterText))
                return Failure(
                    program, i, p, Error::UnresolvedType, Text("Resolve this operand before validating it."));
            if ((argument.Operand == K::Variable || argument.Operand == K::Value ||
                 argument.Operand == K::ConstantArray) &&
                !Known(argument.DefincionType))
                return Failure(program,
                               i,
                               p,
                               Error::UnresolvedType,
                               Text("Resolved category still has an unresolved value type."));
            if (op.Kind != I::Call && argument.DefincionFlow != rule.Flow)
                return Failure(program,
                               i,
                               p,
                               Error::OperandKind,
                               Text("Resolved flow does not match the fixed instruction contract."));
            if (!(rule.Allowed & unsigned(argument.Operand)))
            {
                Text message("Expected ");
                message.Append(I::OperandRoleName(rule.Role));
                message.Append("; got '");
                message.Append(argument.ParamiterText.CStr());
                message.Append("'.");
                return Failure(program, i, p, Error::OperandKind, message);
            }
            if (rule.Writable && argument.IsReadOnly)
            {
                Text message("An output cannot target constant or readonly storage: ");
                message.Append(argument.ParamiterText);
                return Failure(program, i, p, Error::ReadOnly, message);
            }
            if (argument.Operand == K::Register)
            {
                if (argument.RegisterIndex > 99)
                    return Failure(program, i, p, Error::RegisterRange, Text("Register is outside r0..r99."));
                result.RuntimeTypes |= argument.RuntimeType;
            }
            if (argument.Operand == K::Value && rule.Role != I::OperandRole::CallArgument &&
                !ValueType(argument.DefincionType))
                return Failure(program, i, p, Error::OperandKind, Text("This is not a scalar VASM valuetype."));
            if (argument.Operand == K::ConstantArray)
            {
                if (!argument.IsReadOnly || !argument.ElementsMatch)
                    return Failure(
                        program,
                        i,
                        p,
                        Error::ArrayTypeMismatch,
                        Text("Constant array elements must be constant scalar valuetypes of one resolved type."));
                TypeInfo element = argument.DefincionType;
                element.ArrayShape.Clear();
                if (!ValueType(element))
                    return Failure(
                        program, i, p, Error::ArrayTypeMismatch, Text("Array element is not a VASM valuetype."));
            }
            if (argument.Operand == K::Discard && op.Kind != I::Call)
                return Failure(program, i, p, Error::InvalidDiscard, Text("Discard is only valid for a call output."));
        }
        if (op.Kind == I::ReinterpretCast &&
            op.Paramiters[0].DefincionType.NativeSize != op.Paramiters[1].DefincionType.NativeSize)
            return Failure(program,
                           i,
                           1,
                           Error::TypeMismatch,
                           Text("rcast bit reinterpretation requires equal source and destination byte sizes."));
        if (op.Kind == I::Store &&
            (op.Paramiters[1].DefincionType.IsArray() || op.Paramiters[1].DefincionType.Type == TypeInfo::Kind::Struct ||
             op.Paramiters[1].DefincionType.PackedBitCount() > 64))
            return Failure(program,
                           i,
                           1,
                           Error::TypeMismatch,
                           Text("Cannot replace aggregate storage with a register; use typed copy or fill."));
        if (op.Kind == I::Select)
        {
            TypeInfo type = op.Paramiters[2].DefincionType;
            for (size_t p = 3; p < op.Paramiters.Count(); ++p)
                if (!op.Paramiters[2].RuntimeType && !op.Paramiters[p].RuntimeType &&
                    !Same(type, op.Paramiters[p].DefincionType))
                    return Failure(program,
                                   i,
                                   p,
                                   Error::ArrayTypeMismatch,
                                   Text("select candidates must match the first element's resolved type."));
        }
        if (op.Kind == I::Call)
        {
            size_t count = 0;
            CallParameter expected;
            if (!Signature(program, context, op.Paramiters[0], count, None, expected))
                return Failure(program, i, 0, Error::CallSignature, Text("No resolved call signature."));
            if (count != op.Paramiters.Count() - 1)
                return Failure(program,
                               i,
                               0,
                               Error::CallArgumentCount,
                               Text("Every node/event argument must be supplied, including outputs."));
            for (size_t p = 1; p < op.Paramiters.Count(); ++p)
            {
                if (!Signature(program, context, op.Paramiters[0], count, p - 1, expected))
                    return Failure(program, i, p, Error::UnresolvedType, Text("Call parameter type is unresolved."));
                const auto& actual = op.Paramiters[p];
                if (actual.IsBitField)
                    return Failure(program, i, p, Error::OperandKind,
                                   Text("Load a packed bitfield into a register before passing it to a call."));
                if (actual.Operand == K::Discard)
                {
                    if (expected.Flow != P::Output)
                        return Failure(
                            program, i, p, Error::InvalidDiscard, Text("Only output arguments may be discarded."));
                    continue;
                }
                if (expected.Type.Name.Equals(Text("exec")))
                {
                    if (actual.Operand != K::Label)
                        return Failure(
                            program, i, p, Error::OperandKind, Text("An exec argument must resolve to an exec label."));
                    continue;
                }
                if (expected.Flow == P::Output || (expected.Reference && !expected.ReadOnly))
                {
                    bool readonlyAlias = false;
                    if (expected.Flow == P::Output && expected.Reference && expected.ReadOnly &&
                        op.Paramiters[0].CallableDeclaration &&
                        ExternalSignature::IsCpp(*op.Paramiters[0].CallableDeclaration))
                        for (const auto& slot : program.Slots)
                            readonlyAlias = readonlyAlias || (!slot.IsInput && !slot.IsOutput &&
                                slot.IsReference && slot.Name.Equals(actual.ParamiterText));
                    if ((actual.Operand != K::Register && actual.Operand != K::Variable) ||
                        (actual.IsReadOnly && !readonlyAlias))
                        return Failure(
                            program,
                            i,
                            p,
                            Error::ReadOnly,
                            Text("Output/mutable-reference arguments need writable register or variable storage."));
                }
                if (actual.Operand == K::Label || actual.Operand == K::Node || actual.Operand == K::Event)
                    return Failure(
                        program, i, p, Error::OperandKind, Text("Exec/callable identity is not a data argument."));
                if (!actual.RuntimeType && !Same(actual.DefincionType, expected.Type) &&
                    !(expected.Flow == P::Input && (!expected.Reference || expected.ReadOnly) &&
                      expected.Type.AcceptsCategory(actual.DefincionType)))
                    return Failure(
                        program,
                        i,
                        p,
                        Error::TypeMismatch,
                        Text(
                            "Argument type does not match the exact resolved signature; no implicit conversion is assumed."));
            }
        }
    }
    return result;
}
AssemblyValidator::Result AssemblyValidator::ResolveAndValidate(AssemblyProgram& input, const Context& context)
{
    AssemblyProgram program = input;
    auto result = Resolve(program, context);
    if (!result.Success)
        return result;
    auto validated = Validate(program, context);
    if (!validated.Success)
        return validated;
    validated.RuntimeTypes |= result.RuntimeTypes;
    input = static_cast<AssemblyProgram&&>(program);
    return validated;
}

bool AssemblyValidator::TryEnumValue(const Parameter& parameter, uint64_t& bits)
{
    if (parameter.DefincionType.Type != TypeInfo::Kind::Enum || !parameter.DefincionType.SymbolId)
        return false;
    const auto* enumeration =
        dynamic_cast<const EnumDeclaration*>(reinterpret_cast<const IContainer*>(parameter.DefincionType.SymbolId));
    if (!enumeration)
        return false;
    const VariableDeclaration* target = parameter.StorageDeclaration;
    if (!target)
    {
        const char* dot = strrchr(parameter.ParamiterText.CStr(), '.');
        if (!dot)
            return false;
        Text owner = parameter.ParamiterText.Substring(0, size_t(dot - parameter.ParamiterText.CStr()));
        if (!owner.Equals(parameter.DefincionType.Name) && !owner.Equals(enumeration->Name))
            return false;
        for (size_t n = 0; n < enumeration->Fields.Count(); ++n)
            if (enumeration->GetField(n)->Name.Equals(Text(dot + 1)))
                target = enumeration->GetField(n);
    }
    if (!target)
        return false;
    uint64_t next = 0;
    for (size_t n = 0; n < enumeration->Fields.Count(); ++n)
    {
        const auto* field = enumeration->GetField(n);
        bits = next;
        if (field->HasDefault && field->Default)
        {
            Text raw;
            for (const auto& token : field->Default->Tokens)
                if (!token.IsTrivia())
                    raw.Append(token.text);
            TypeInfo literal;
            if (!TryLiteralType(raw, literal) || !literal.IsInteger())
                return false;
            const char* number = raw.CStr();
            bool negative = *number == '-';
            if (*number == '-' || *number == '+')
                ++number;
            errno = 0;
            char* end = nullptr;
            bits = strtoull(number, &end, 0);
            if (errno == ERANGE || end == number)
                return false;
            if (negative)
                bits = uint64_t(0) - bits;
        }
        if (field == target)
            return true;
        next = bits + 1;
    }
    return false;
}