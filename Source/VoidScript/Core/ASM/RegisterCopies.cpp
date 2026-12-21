#include "Optimizer.h"
#include "Register.h"
#include "AssemblyIndex.h"
#include "../Graph/Containers.h"
#include <stdio.h>
#include "../Text/Tokenizer.h"

bool AssemblyOptimizer::OptimizeRegisterCopies(
    AssemblyProgram& input, bool privateBank, size_t& removed, size_t& propagated, AssemblyProgram::Text& error)
{
    using I = AssemblyInstruction;
    using Text = AssemblyProgram::Text;
    removed = propagated = 0;
    error.Clear();
    if (input.Code.Count() != input.Origins.Count())
    {
        error = Text("Instruction/source-map counts differ.");
        return false;
    }
    for (const auto& instruction : input.Code)
    {
        I::Contract contract;
        if (!I::GetContract(instruction.Kind, instruction.Paramiters.Count(), contract) ||
            instruction.Paramiters.Count() < contract.Minimum || instruction.Paramiters.Count() > contract.Maximum)
        {
            error = Text("Malformed instruction in register-copy optimizer.");
            return false;
        }
    }
    AssemblyProgram result = input;
    const size_t none = SIZE_MAX;
    struct Value
    {
        size_t Id, Owner;
    };
    Value values[100];
    size_t serial = 100;
    const auto reset = [&]()
    {
        for (size_t r = 0; r < 100; ++r)
            values[r] = {r, r};
        serial = 100;
    };
    const auto scalar = [](I::TypeKind kind)
    {
        return (kind >= I::Add && kind <= I::Remainder) || kind == I::Load || kind == I::Store || kind == I::Move ||
               (kind >= I::Min && kind <= I::RightShift && kind != I::Nearest);
    };
    const auto reg = [](const I::Paramiter& p)
    { return p.IsAddress || p.IsIndirect ? SIZE_MAX : AssemblyRegister::Parse(p.ParamiterText); };
    reset();
    for (auto& op : result.Code)
    {
        bool safe = scalar(op.Kind);
        for (const auto& p : op.Paramiters)
            if (p.IsAddress || p.IsIndirect)
                safe = false;
        if (!safe || !op.Paramiters.Count())
        {
            reset();
            continue;
        }
        const size_t output = op.Kind == I::Store ? none : 0;
        for (size_t p = 0; p < op.Paramiters.Count(); ++p)
        {
            if (p == output || (op.Kind == I::Store && p == 1))
                continue;
            const size_t source = reg(op.Paramiters[p]);
            if (source >= 100)
                continue;
            const size_t owner = values[source].Owner;
            if (owner >= 100 || owner == source || values[owner].Id != values[source].Id)
                continue;
            char name[16];
            snprintf(name, sizeof(name), "r%u", static_cast<unsigned>(owner));
            op.Paramiters[p].ParamiterText = Text(name);
            op.Paramiters[p].RegisterIndex = owner;
            op.Paramiters[p].ResolvedText = op.Paramiters[p].ParamiterText;
            ++propagated;
        }
        if (output != none)
        {
            const size_t destination = reg(op.Paramiters[output]);
            if (destination >= 100)
            {
                reset();
                continue;
            }
            const size_t source = op.Kind == I::Move ? reg(op.Paramiters[1]) : none;
            values[destination] = source < 100 ? values[source] : Value{++serial, destination};
        }
        else
            reset(); // Unknown writes can alias address-exposed registers.
    }
    bool exposed[100] = {};
    for (const auto& op : result.Code)
        if (op.Kind == I::Call)
        {
            const NodeDeclaration* declaration = op.Paramiters[0].CallableDeclaration;
            size_t first = 1;
            for (const auto& callee : result.Callees)
                if (callee.Symbol.Equals(op.Paramiters[0].ParamiterText))
                {
                    declaration = callee.Declaration;
                    first = callee.HasReceiver ? 2 : 1;
                    break;
                }
            for (size_t p = 1; p < op.Paramiters.Count(); ++p)
            {
                // A scalar input passed by value cannot expose its caller register.
                const auto* pin = declaration && p >= first ? declaration->GetPin(p - first) : nullptr;
                if (pin && pin->Flow == VariableDeclaration::Direction::In && !pin->IsReference &&
                    (pin->DeclaredType.IsCoreValue() || pin->DeclaredType.Type == TypeInfo::Kind::Boolean))
                    continue;
                for (const auto& token : Tokenizer::Tokenize(op.Paramiters[p].ParamiterText))
                {
                    const size_t r = AssemblyRegister::Parse(token.text);
                    if (r < 100)
                        exposed[r] = true;
                }
            }
        }
    struct Live
    {
        uint64_t Use[2] = {}, Kill[2] = {}, In[2] = {};
        size_t Next = SIZE_MAX, Target = SIZE_MAX;
        bool Exit = false;
    };
    const uint64_t all[2] = {UINT64_MAX, (UINT64_C(1) << 36) - 1};
    uint64_t exit[2] = {};
    for (size_t r = 0; r < 100; ++r)
        if (!privateBank || exposed[r])
            exit[r / 64] |= UINT64_C(1) << (r % 64);
    AssemblyLabelIndex labels(result);
    VEUtils::Array<Live> live;
    live.Resize(result.Code.Count());
    for (size_t i = 0; i < result.Code.Count(); ++i)
    {
        const auto& op = result.Code[i];
        auto& flow = live[i];
        flow.Next = i + 1 < result.Code.Count() ? i + 1 : none;
        flow.Exit = flow.Next == none;
        if (op.Kind == I::Label)
            continue;
        if (op.Kind == I::Return)
        {
            flow.Next = none;
            flow.Exit = true;
            continue;
        }
        if (op.Kind == I::Jump)
        {
            flow.Target = labels.Find(op.Paramiters[op.Paramiters.Count() - 1].ParamiterText);
            if (flow.Target == none)
            {
                flow.Use[0] = all[0];
                flow.Use[1] = all[1];
            }
            if (op.Paramiters.Count() == 1)
            {
                flow.Next = none;
                flow.Exit = false;
                continue;
            }
        }
        else if (op.Kind == I::Trap)
        {
            flow.Next = none;
            flow.Exit = false;
        }
        bool safe = scalar(op.Kind);
        for (const auto& p : op.Paramiters)
            if (p.IsAddress || p.IsIndirect)
                safe = false;
        const size_t destination = safe && op.Kind != I::Store ? reg(op.Paramiters[0]) : none;
        if (destination < 100)
            flow.Kill[destination / 64] |= UINT64_C(1) << (destination % 64);
        if (!safe && op.Kind != I::Call && op.Kind != I::Jump)
        {
            flow.Use[0] = all[0];
            flow.Use[1] = all[1];
            continue;
        }
        const size_t begin = op.Kind == I::Store || op.Kind == I::Jump ? 0 : 1;
        size_t end = op.Paramiters.Count();
        if (op.Kind == I::Jump)
            --end; // Target is a label, never a register read.
        for (size_t p = begin; p < end; ++p)
            for (const auto& token : Tokenizer::Tokenize(op.Paramiters[p].ParamiterText))
            {
                const size_t r = AssemblyRegister::Parse(token.text);
                if (r < 100)
                    flow.Use[r / 64] |= UINT64_C(1) << (r % 64);
            }
        if (op.Kind == I::Call || op.Kind == I::Store)
            for (size_t r = 0; r < 100; ++r)
                if (exposed[r])
                    flow.Use[r / 64] |= UINT64_C(1) << (r % 64);
    }
    const auto outgoing = [&](const Live& flow, size_t word)
    {
        uint64_t value = flow.Exit ? exit[word] : 0;
        if (flow.Next != none)
            value |= live[flow.Next].In[word];
        if (flow.Target != none)
            value |= live[flow.Target].In[word];
        return value;
    };
    bool changed = true;
    while (changed)
    {
        changed = false;
        for (size_t n = live.Count(); n > 0; --n)
            for (size_t w = 0; w < 2; ++w)
            {
                auto& flow = live[n - 1];
                const uint64_t value = flow.Use[w] | (outgoing(flow, w) & ~flow.Kill[w]);
                if (value != flow.In[w])
                {
                    flow.In[w] = value;
                    changed = true;
                }
            }
    }
    AssemblyProgram::Indices keep;
    keep.Resize(result.Code.Count());
    for (size_t i = 0; i < result.Code.Count(); ++i)
    {
        const auto& op = result.Code[i];
        const size_t destination = op.Kind == I::Move ? reg(op.Paramiters[0]) : none;
        keep[i] = 1;
        if (destination < 100 && !exposed[destination] &&
            !(outgoing(live[i], destination / 64) & (UINT64_C(1) << (destination % 64))))
        {
            keep[i] = 0;
            ++removed;
        }
    }
    if (removed || propagated)
    {
        AssemblyProgram compact = result;
        compact.Code.Clear();
        compact.Origins.Clear();
        compact.Operands.Clear();
        for (size_t i = 0; i < result.Code.Count(); ++i)
            if (keep[i])
            {
                compact.Code.Add(result.Code[i]);
                compact.Origins.Add(result.Origins[i]);
            }
        input = static_cast<AssemblyProgram&&>(compact);
    }
    return true;
}
