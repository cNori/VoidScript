#include "Internal/CppBackend.h"

// Give the native compiler one checked receiver pointer for a straight-line
// region. Never move a check across a branch, call, escaping address, or a
// write through unknown storage. This is deliberately not a lifetime analysis.
auto CppGenerator::Backend::PlanStorageAccess() -> bool
{
    ReceiverAccess.Clear();
    ReceiverAccess.Resize(Current->Code.Count());
    if (!Options.OptimizeStorageAccess || Current->ReceiverType.IsEmpty())
        return true;
    const auto directField = [&](const P& operand) -> bool
    {
        const auto& text = operand.ParamiterText;
        if (operand.IsAddress || operand.IsIndirect || text.Length() <= 5 ||
            !text.Substring(0, 5).Equals(Text("this.")))
            return false;
        for (size_t n = 5; n < text.Length(); ++n)
            if (text[n] == '.' || text[n] == '[')
                return false;
        const auto name = text.Substring(5);
        const auto type = StorageType(operand);
        if (type.IsArray() || type.Format || !ScalarName(type.Type))
            return false;
        for (const auto& field : Current->Fields)
            if (!field.IsGlobal && name.Equals(field.Name))
                return true;
        return false;
    };
    size_t firstAccess = None, accesses = 0;
    const auto finish = [&](size_t end)
    {
        if (accesses > 1)
        {
            ReceiverAccess[firstAccess] = 1;
            for (size_t i = firstAccess + 1; i < end; ++i)
                ReceiverAccess[i] = 2;
        }
        firstAccess = None;
        accesses = 0;
    };
    for (size_t i = 0; i < Current->Code.Count(); ++i)
    {
        const auto& op = Current->Code[i];
        const bool scalarOperation = (op.Kind >= I::Add && op.Kind <= I::Remainder) || op.Kind == I::Load ||
                                     op.Kind == I::Move || op.Kind == I::Store ||
                                     (op.Kind >= I::Min && op.Kind <= I::RightShift && op.Kind != I::Nearest);
        bool safe = States[i].Reachable && scalarOperation && op.Paramiters.Count();
        size_t used = 0;
        for (size_t p = 0; safe && p < op.Paramiters.Count(); ++p)
        {
            const auto& operand = op.Paramiters[p];
            size_t reg;
            if (operand.IsAddress || operand.IsIndirect)
                safe = false;
            else if (AssemblyRegister::TryParse(operand.ParamiterText, reg))
                continue;
            else if (directField(operand))
                ++used;
            else
            {
                const auto type = StorageType(operand);
                // No composite/native accessors or graph lifetime queries.
                safe = !type.IsArray() && !type.Format && ScalarName(type.Type) &&
                       !(operand.ParamiterText.Length() >= 5 &&
                         operand.ParamiterText.Substring(0, 5).Equals(Text("this.")));
            }
        }
        if (safe)
        {
            const size_t destination = op.Kind == I::Store ? 1 : 0;
            size_t reg;
            // Stores into parameters/globals/indirect memory might alias the
            // receiver's handle. Only direct scalar receiver writes are proven.
            safe = op.Kind == I::Store ? directField(op.Paramiters[destination])
                                       : AssemblyRegister::TryParse(op.Paramiters[destination].ParamiterText, reg);
        }
        if (!safe)
            finish(i);
        else if (used)
        {
            if (firstAccess == None)
                firstAccess = i;
            accesses += used;
        }
    }
    finish(Current->Code.Count());
    return true;
}
