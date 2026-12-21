#include "Internal/CppBackend.h"

auto CppGenerator::Backend::StorageType(const P& p) const -> TypeInfo
{
    if (!Current)
        return Resolve(p.DefincionType);
    for (const auto& param : Current->Parameters)
        if (p.ParamiterText.Equals(param.Name))
            return Resolve(param.Type);
    for (const auto& slot : Current->Slots)
        if (p.ParamiterText.Equals(slot.Name))
            return Resolve(slot.Type);
    return Resolve(p.DefincionType);
}

auto CppGenerator::Backend::ValueType(const P& p, const State& state) const -> uint32_t
{
    size_t reg;
    if (AssemblyRegister::TryParse(p.ParamiterText, reg))
        return state.Types[reg];
    return Mask(RegisterKind(StorageType(p)));
}

auto CppGenerator::Backend::Callee(const I& op) const -> const AssemblyProgram::Callee*
{
    for (const auto& c : Current->Callees)
        if (c.Symbol.Equals(op.Paramiters[0].ParamiterText) &&
            (!op.Paramiters[0].CallableDeclaration || c.Declaration == op.Paramiters[0].CallableDeclaration))
            return &c;
    return nullptr;
}

auto CppGenerator::Backend::CallDeclaration(const I& op) const -> const NodeDeclaration*
{
    if (const auto* c = Callee(op))
        return c->Declaration;
    return op.Paramiters[0].CallableDeclaration;
}

auto CppGenerator::Backend::Destination(const I& op, size_t index) const -> K
{
    auto t = StorageType(op.Paramiters[index]);
    if (ScalarName(t.Type))
        return Normalize(t.Type);
    // Cast destinations are annotated by the defining ASM's output storage.
    if (index < op.Paramiters.Count())
        for (size_t i = PC + 1; i < Current->Code.Count(); ++i)
        {
            const auto& use = Current->Code[i];
            if (use.Kind == I::Store && use.Paramiters[0].ParamiterText.Equals(op.Paramiters[index].ParamiterText))
                return Normalize(StorageType(use.Paramiters[1]).Type);
        }
    return K::Unresolved;
}

auto CppGenerator::Backend::Transfer(const I& op, State state) const -> State
{
    size_t destination = None;
    uint32_t type = 1;
    switch (op.Kind)
    {
    case I::Move:
        destination = 0;
        type = ValueType(op.Paramiters[1], state);
        break;
    case I::Load:
        destination = 0;
        {
            const auto t = StorageType(op.Paramiters[1]);
            type = Mask(t.IsArray() || t.Type == K::Struct || t.PackedBitCount() > 64 ? K::Pointer : RegisterKind(t));
        }
        break;
    case I::New:
        destination = 0;
        type = Mask(K::Pointer);
        break;
    case I::Cast:
    case I::ReinterpretCast:
        return state;
    case I::Select:
        destination = 1;
        type = ValueType(op.Paramiters[2], state);
        break;
    case I::Call:
        if (const auto* decl = CallDeclaration(op))
        {
            const auto* binding = Callee(op);
            const size_t called =
                FindCall(*Current, op.Paramiters[0].ParamiterText, op.Paramiters[0].CallableDeclaration);
            const size_t first = (binding && binding->HasReceiver) ||
                                         (!binding && called != None && Module.Functions[called].ReceiverType.Length())
                                     ? 2
                                     : 1;
            for (size_t i = first; i < op.Paramiters.Count() && i - first < decl->Pins.Count(); ++i)
            {
                const auto* p = decl->GetPin(i - first);
                size_t reg;
                if ((p->Flow == VariableDeclaration::Direction::Out || (p->IsReference && !p->IsConst)) &&
                    AssemblyRegister::TryParse(op.Paramiters[i].ParamiterText, reg))
                    state.Types[reg] = Mask(RegisterKind(Resolve(p->DeclaredType)));
            }
        }
        return state;
    case I::Label:
    case I::Store:
    case I::Return:
    case I::Jump:
    case I::Link:
    case I::Yield:
    case I::Trap:
    case I::DebugBreak:
        return state;
    case I::Copy:
    case I::Fill:
    case I::Free:
        return state;
    default:
        destination = 0;
        type = ValueType(op.Paramiters[1], state);
        if (op.Kind >= I::Equal && op.Kind <= I::LessThanEqual)
            type = Mask(K::SignedInt);
        break;
    }
    size_t reg;
    if (destination < op.Paramiters.Count() &&
        AssemblyRegister::TryParse(op.Paramiters[destination].ParamiterText, reg))
        state.Types[reg] = type;
    return state;
}

auto CppGenerator::Backend::Label(const Text& target) const -> size_t
{
    return LabelNames ? LabelNames->Find(target) : None;
}

auto CppGenerator::Backend::Analyze() -> bool
{
    States.Clear();
    States.Resize(Current->Code.Count());
    memset(Used, 0, sizeof(Used));
    if (!States.Count())
        return Fail("Function has no instruction body.");
    NativeEntryPC = 0;
    if (!Current->HasImplicitEntry && Current->Entries.Count())
    {
        if (Current->Entries.Count() != 1)
            return Fail(
                "Multiple explicit exec entries require per-entry native lowering; refusing to choose the first label.");
        NativeEntryPC = Label(Current->Entries[0]);
        if (NativeEntryPC == None)
            return Fail("Declared exec entry label is missing.");
    }
    States[NativeEntryPC].Reachable = true;
    for (auto& t : States[NativeEntryPC].Types)
        t = 1;
    VEUtils::Array<size_t> work;
    work.Add(NativeEntryPC);
    for (size_t cursor = 0; cursor < work.Count(); ++cursor)
    {
        const size_t i = work[cursor];
        PC = i;
        const auto& op = Current->Code[i];
        const auto state = Transfer(op, States[i]);
        size_t edges[2] = {i + 1, None};
        if (op.Kind == I::Return || op.Kind == I::Trap)
            edges[0] = None;
        if (op.Kind == I::Jump)
        {
            edges[0] = Label(op.Paramiters[op.Paramiters.Count() - 1].ParamiterText);
            if (op.Paramiters.Count() == 2)
                edges[1] = i + 1;
        }
        for (auto next : edges)
            if (next < States.Count())
            {
                bool changed = !States[next].Reachable;
                if (!States[next].Reachable)
                    States[next] = state;
                else
                    for (size_t r = 0; r < 100; ++r)
                    {
                        const auto value = States[next].Types[r] | state.Types[r];
                        if (value != States[next].Types[r])
                        {
                            States[next].Types[r] = value;
                            changed = true;
                        }
                    }
                if (changed)
                    work.Add(next);
            }
    }
    return true;
}
