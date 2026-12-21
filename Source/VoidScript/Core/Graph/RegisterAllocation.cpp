#include "Internal/LoweringSupport.h"
using namespace VoidScriptLoweringDetail;

bool NodeLowerer::AssignRegisters(AssemblyProgram& input, Text& error, bool eliminateDeadStores)
{
    error.Clear();
    AssemblyProgram program = input;
    if (!AssemblyOptimizer::ExpandLinks(program, error))
        return false;
    if (program.Code.Count() != program.Origins.Count())
    {
        error = Text("Instruction/source-map counts differ.");
        return false;
    }
    AssemblyNameIndex slotNames(program.Slots.Count());
    for (size_t n = 0; n < program.Slots.Count(); ++n)
        slotNames.Add(program.Slots[n].Name, n);
    VEUtils::Array<unsigned char> usedSlots;
    usedSlots.Resize(program.Slots.Count());
    for (const auto& op : program.Code)
        for (const auto& parameter : op.Paramiters)
        {
            const auto& text = parameter.ParamiterText;
            const size_t slot = slotNames.Find(text);
            if (slot != SIZE_MAX)
                usedSlots[slot] = 1;
            for (size_t n = 0; n < text.Length(); ++n)
                if (text[n] == '.' || text[n] == '[')
                {
                    const size_t root = slotNames.Find(text.Substring(0, n));
                    if (root != SIZE_MAX)
                    {
                        usedSlots[root] = 1;
                        program.Slots[root].IsAddressTaken = true;
                    }
                    if (text[n] == '[')
                    {
                        size_t end = n + 1;
                        while (end < text.Length() && text[end] != ']')
                            ++end;
                        if (end < text.Length())
                        {
                            const size_t index = slotNames.Find(text.Substring(n + 1, end - n - 1));
                            if (index != SIZE_MAX)
                            {
                                usedSlots[index] = 1;
                                program.Slots[index].IsAddressTaken = true;
                            }
                        }
                    }
                }
            if (text.Length() > 5 && text.Substring(text.Length() - 5).Equals(Text(".Data")))
            {
                const size_t addressed = slotNames.Find(text.Substring(0, text.Length() - 5));
                if (addressed != SIZE_MAX)
                    program.Slots[addressed].IsAddressTaken = true;
            }
        }
    VEUtils::Array<size_t> variables;
    bool reserved[100] = {};
    for (const auto& instruction : program.Code)
        for (const auto& parameter : instruction.Paramiters)
        {
            const auto& text = parameter.ParamiterText;
            for (size_t n = 0; n < text.Length(); ++n)
                if (text[n] == '[')
                {
                    size_t end = n + 1;
                    while (end < text.Length() && text[end] != ']')
                        ++end;
                    MemoryRange::Bound index;
                    if (end < text.Length() && MemoryRange::ReadBound(text.Substring(n + 1, end - n - 1), index) &&
                        index.IsRegister)
                        reserved[index.Register] = true;
                }
            MemoryRange range;
            if (MemoryRange::Parse(parameter.ParamiterText, range))
            {
                if (range.Start.IsRegister)
                    reserved[range.Start.Register] = true;
                if (range.End.IsRegister)
                    reserved[range.End.Register] = true;
            }
        }
    for (const auto& instruction : program.Code)
        if (instruction.Kind != I::Label)
            for (const auto& parameter : instruction.Paramiters)
                if (AssemblyRegister::HasSyntax(parameter.ParamiterText))
                {
                    size_t number = 0;
                    for (size_t n = 1; n < parameter.ParamiterText.Length(); ++n)
                    {
                        if (number > 99)
                            break;
                        number = number * 10 + static_cast<size_t>(parameter.ParamiterText[n] - '0');
                    }
                    if (number >= 100)
                    {
                        error = Text("Register bank contains only r0 through r99.");
                        return false;
                    }
                    reserved[number] = true;
                }
    for (size_t s = 0; s < program.Slots.Count(); ++s)
    {
        const auto& slot = program.Slots[s];
        if (slot.IsInput || slot.IsOutput || slot.IsAddressTaken)
            continue;
        if (AssemblyRegister::HasSyntax(slot.Name))
        {
            error = Text("Temporary storage name collides with a register: ");
            error.Append(slot.Name.CStr());
            return false;
        }
        if (!usedSlots[s])
            continue;
        if (slot.Type.Type == TypeInfo::Kind::Graph || slot.Type.Type == TypeInfo::Kind::Interface)
            continue; // Runtime handles carry type/ownership state, not one register word.
        if (slot.Type.NativeSize && (slot.Type.NativeSymbol || slot.Type.Type == TypeInfo::Kind::Struct) &&
            !slot.Type.IsArray())
            continue; // Real native memory never occupies a scalar register.
        if (slot.Type.IsArray() ||
            (!slot.Type.IsCoreValue() && !slot.Type.Name.Equals(Text("bool")) &&
             slot.Type.Type != TypeInfo::Kind::Graph && slot.Type.Type != TypeInfo::Kind::Interface &&
             slot.Type.Type != TypeInfo::Kind::Enum && slot.Type.Type != TypeInfo::Kind::Pointer))
        {
            error = Text("Aggregate/unresolved temporary needs explicit memory lowering: ");
            error.Append(slot.SourceName.CStr());
            return false;
        }
        variables.Add(s);
    }
    const size_t count = variables.Count(), length = program.Code.Count();
    if (!count)
    {
        input = static_cast<AssemblyProgram&&>(program);
        return true;
    }
    if (length > SIZE_MAX / count || count > SIZE_MAX / count)
    {
        error = Text("Register analysis size overflow.");
        return false;
    }
    const size_t words = (count + 63) / 64;
    if (length > SIZE_MAX / words)
    {
        error = Text("Register bitset size overflow.");
        return false;
    }
    VEUtils::Array<uint64_t> uses, defs, liveIn, liveOut;
    VEUtils::Array<unsigned char> edges;
    uses.Resize(length * words);
    defs.Resize(length * words);
    liveIn.Resize(length * words);
    liveOut.Resize(length * words);
    edges.Resize(count * count);
    const auto test = [&](const VEUtils::Array<uint64_t>& bits, size_t row, size_t column)
    { return (bits[row * words + column / 64] & (UINT64_C(1) << (column % 64))) != 0; };
    const auto set = [&](VEUtils::Array<uint64_t>& bits, size_t row, size_t column)
    { bits[row * words + column / 64] |= UINT64_C(1) << (column % 64); };
    AssemblyNameIndex variableNames(count);
    for (size_t v = 0; v < count; ++v)
        variableNames.Add(program.Slots[variables[v]].Name, v);
    const AssemblyLabelIndex labels(program);
    const auto variable = [&](const Text& name) -> size_t { return variableNames.Find(name); };
    const auto label = [&](const Text& name) -> size_t { return labels.Find(name); };
    VEUtils::Array<size_t> first, second;
    first.Resize(length);
    second.Resize(length);
    for (size_t i = 0; i < length; ++i)
    {
        const auto& op = program.Code[i];
        first[i] = second[i] = SIZE_MAX;
        if (op.Kind == I::Jump)
        {
            first[i] = label(op.Paramiters[op.Paramiters.Count() - 1].ParamiterText);
            if (op.Paramiters.Count() == 2)
                second[i] = i + 1;
        }
        else if (op.Kind != I::Return && op.Kind != I::Trap)
            first[i] = i + 1;
        if (op.Kind == I::Label)
            continue;
        if (op.Kind == I::Link)
            first[i] = i + 1; // Unexpanded caller-supplied body returns through its host hook.
        for (size_t p = 0; p < op.Paramiters.Count(); ++p)
        {
            if ((op.Kind == I::Call && p == 0) ||
                ((op.Kind == I::Jump && p + 1 == op.Paramiters.Count()) || op.Kind == I::Link))
                continue;
            const size_t v = variable(op.Paramiters[p].ParamiterText);
            if (v == SIZE_MAX)
                continue;
            bool output =
                (op.Kind == I::Store && p == 1) || (op.Kind == I::Move && p == 0) || (op.Kind == I::Load && p == 0);
            if (op.Kind == I::Call)
            {
                // Validation has resolved call direction. An out argument is a
                // definition, not an uninitialized value live from function entry.
                output = op.Paramiters[p].DefincionFlow == I::Paramiter::Output;
                if (output)
                    set(defs, i, v);
                else
                    set(uses, i, v);
                const NodeDeclaration* declaration = op.Paramiters[0].CallableDeclaration;
                size_t skip = 0;
                for (const auto& callee : program.Callees)
                    if (callee.Symbol.Equals(op.Paramiters[0].ParamiterText) &&
                        (!declaration || callee.Declaration == declaration))
                    {
                        declaration = callee.Declaration;
                        skip = callee.HasReceiver ? 1 : 0;
                        break;
                    }
                size_t argument = 1 + skip;
                if (declaration)
                    for (size_t pin = 0; pin < declaration->Pins.Count(); ++pin)
                    {
                        const auto* formal = declaration->GetPin(pin);
                        if (formal->DeclaredType.Name.Equals(Text("exec")))
                            continue;
                        if (argument++ == p && formal->IsReference && !formal->IsConst)
                            set(defs, i, v);
                    }
            }
            else if (output)
                set(defs, i, v);
            else
                set(uses, i, v);
        }
    }
    // Only compiler-owned, nonescaping scalar slots can lose dead stores. Raw
    // registers, parameters, fields and storage exposed to a call stay observable.
    VEUtils::Array<unsigned char> removedStores, exposed;
    removedStores.Resize(length);
    exposed.Resize(count);
    for (const auto& op : program.Code)
        if (op.Kind == I::Call)
            for (size_t p = 1; p < op.Paramiters.Count(); ++p)
            {
                const size_t v = variable(op.Paramiters[p].ParamiterText);
                if (v != SIZE_MAX)
                    exposed[v] = 1;
            }
    for (;;)
    {
        for (size_t n = 0; n < length * words; ++n)
            liveIn[n] = liveOut[n] = 0;
        bool changed = true;
        while (changed)
        {
            changed = false;
            for (size_t n = length; n > 0; --n)
            {
                const size_t i = n - 1;
                for (size_t w = 0; w < words; ++w)
                {
                    uint64_t out = 0;
                    if (first[i] < length)
                        out |= liveIn[first[i] * words + w];
                    if (second[i] < length)
                        out |= liveIn[second[i] * words + w];
                    const uint64_t in = uses[i * words + w] | (out & ~defs[i * words + w]);
                    if (liveOut[i * words + w] != out || liveIn[i * words + w] != in)
                    {
                        changed = true;
                        liveOut[i * words + w] = out;
                        liveIn[i * words + w] = in;
                    }
                }
            }
        }
        bool erased = false;
        if (eliminateDeadStores)
            for (size_t i = 0; i < length; ++i)
            {
                const auto& op = program.Code[i];
                if (removedStores[i] || op.Kind != I::Store)
                    continue;
                const size_t v = variable(op.Paramiters[1].ParamiterText);
                if (v == SIZE_MAX || exposed[v] || test(liveOut, i, v))
                    continue;
                removedStores[i] = 1;
                erased = true;
                for (size_t w = 0; w < words; ++w)
                    uses[i * words + w] = defs[i * words + w] = 0;
            }
        if (!erased)
            break;
    }
    VEUtils::Array<size_t> live, defined, out;
    const auto indices = [&](const VEUtils::Array<uint64_t>& bits, size_t row, VEUtils::Array<size_t>& target)
    {
        target.Clear();
        for (size_t w = 0; w < words; ++w)
        {
            uint64_t value = bits[row * words + w];
            size_t bit = 0;
            while (value)
            {
                if (value & 1)
                    target.Add(w * 64 + bit);
                value >>= 1;
                ++bit;
            }
        }
    };
    for (size_t i = 0; i < length; ++i)
    {
        indices(liveIn, i, live);
        indices(defs, i, defined);
        indices(liveOut, i, out);
        for (size_t a = 0; a < live.Count(); ++a)
            for (size_t b = 0; b < a; ++b)
                edges[live[a] * count + live[b]] = edges[live[b] * count + live[a]] = 1;
        for (auto a : defined)
            for (auto b : out)
                if (a != b)
                    edges[a * count + b] = edges[b * count + a] = 1;
        if (program.Code[i].Kind == I::Call)
        {
            // Distinct argument storage must not become aliases inside native
            // code, even when an input dies as an output becomes live.
            VEUtils::Array<size_t> arguments;
            for (size_t p = 1; p < program.Code[i].Paramiters.Count(); ++p)
            {
                const size_t v = variable(program.Code[i].Paramiters[p].ParamiterText);
                if (v != SIZE_MAX)
                    arguments.Add(v);
            }
            for (size_t a = 0; a < arguments.Count(); ++a)
                for (size_t b = 0; b < a; ++b)
                    if (arguments[a] != arguments[b])
                        edges[arguments[a] * count + arguments[b]] = edges[arguments[b] * count + arguments[a]] = 1;
        }
    }
    VEUtils::Array<size_t> degrees;
    degrees.Resize(count);
    for (size_t a = 0; a < count; ++a)
        for (size_t b = 0; b < count; ++b)
            degrees[a] += edges[a * count + b];
    VEUtils::Array<size_t> order, colors;
    for (size_t a = 0; a < count; ++a)
    {
        order.Add(a);
        colors.Add(SIZE_MAX);
    }
    for (size_t i = 0; i < count; ++i)
    {
        size_t best = i;
        for (size_t n = i + 1; n < count; ++n)
            if (degrees[order[n]] > degrees[order[best]])
                best = n;
        const size_t temporary = order[i];
        order[i] = order[best];
        order[best] = temporary;
        const size_t a = order[i];
        bool unavailable[100];
        memcpy(unavailable, reserved, sizeof(reserved));
        for (size_t b = 0; b < count; ++b)
            if (edges[a * count + b] && colors[b] < 100)
                unavailable[colors[b]] = true;
        size_t reg = 0;
        while (reg < 100 && unavailable[reg])
            ++reg;
        if (reg == 100)
        {
            error = Text("Register pressure exceeds r0..r99; explicit memory storage is required.");
            return false;
        }
        colors[a] = reg;
    }
    for (size_t v = 0; v < count; ++v)
    {
        AssemblyProgram::RegisterValue value;
        value.Slot = variables[v];
        value.Register = colors[v];
        program.RegisterValues.Add(value);
    }
    for (auto& op : program.Code)
        if (op.Kind != I::Label)
        {
            const bool localLoad = op.Kind == I::Load && variable(op.Paramiters[1].ParamiterText) != SIZE_MAX;
            const bool localStore = op.Kind == I::Store && variable(op.Paramiters[1].ParamiterText) != SIZE_MAX;
            for (size_t p = 0; p < op.Paramiters.Count(); ++p)
            {
                if ((op.Kind == I::Call && p == 0) ||
                    ((op.Kind == I::Jump && p + 1 == op.Paramiters.Count()) || op.Kind == I::Link))
                    continue;
                auto& operand = op.Paramiters[p];
                const size_t v = variable(operand.ParamiterText);
                if (v == SIZE_MAX)
                    continue;
                operand.ParamiterText = NumberName("r", colors[v]);
                operand.DefincionType = program.Slots[variables[v]].Type;
                operand.StorageDeclaration = program.Slots[variables[v]].Declaration;
            }
            if (localLoad)
                op.Kind = I::Move;
            if (localStore)
            {
                op.Kind = I::Move;
                const auto source = op.Paramiters[0];
                op.Paramiters[0] = op.Paramiters[1];
                op.Paramiters[1] = source;
            }
        }
    AssemblyProgram compact = program;
    compact.Code.Clear();
    compact.Origins.Clear();
    for (size_t i = 0; i < length; ++i)
        if (!removedStores[i])
        {
            compact.Code.Add(program.Code[i]);
            compact.Origins.Add(program.Origins[i]);
        }
    compact.Operands.Clear();
    input = static_cast<AssemblyProgram&&>(compact);
    return true;
}
