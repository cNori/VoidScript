#include "Internal/CppBackend.h"

auto CppGenerator::Backend::MemoryBound(const MemoryRange::Bound& bound, const State& state, Text& body) -> Text
{
    if (!bound.IsRegister)
    {
        Text value = Number(static_cast<size_t>(bound.Value));
        value.Append("ull");
        return value;
    }
    const K kind = Single(state.Types[bound.Register]);
    TypeInfo type;
    type.Type = kind;
    if (!type.IsInteger())
    {
        Fail("Memory range bounds must be integer registers.");
        return {};
    }
    const Text value = Reg(bound.Register, kind);
    if (type.IsSignedInteger())
    {
        body.Append("    if (");
        body.Append(value.CStr());
        body.Append(" < 0) abort();\n");
    }
    return Cast("uint64_t", value);
}

auto CppGenerator::Backend::MemorySpan(
    const P& range, const State& state, const Text& base, const char* prefix, Text& body) -> bool
{
    const Text type = Type(range.DefincionType);
    if (Error.Length())
        return false;
    const Text start = MemoryBound(range.Range.Start, state, body), end = MemoryBound(range.Range.End, state, body);
    body.Append("    size_t ");
    body.Append(prefix);
    body.Append("_first=vs_memory_bytes(");
    body.Append(start.CStr());
    body.Append(",sizeof(");
    body.Append(type.CStr());
    body.Append("));\n    size_t ");
    body.Append(prefix);
    body.Append("_last=vs_memory_bytes(");
    body.Append(end.CStr());
    body.Append(",sizeof(");
    body.Append(type.CStr());
    body.Append("));\n    if (");
    body.Append(prefix);
    body.Append("_last < ");
    body.Append(prefix);
    body.Append("_first) abort();\n    size_t ");
    body.Append(prefix);
    body.Append("_size=");
    body.Append(prefix);
    body.Append("_last-");
    body.Append(prefix);
    body.Append("_first;\n");
    if (base.Length())
    {
        body.Append("    void* ");
        body.Append(prefix);
        body.Append("_ptr=vs_memory_span(");
        body.Append(base.CStr());
        body.Append(",");
        body.Append(prefix);
        body.Append("_first,");
        body.Append(prefix);
        body.Append("_size);\n");
    }
    return !Error.Length();
}

auto CppGenerator::Backend::MemoryRegister(const P& p, const State& state) -> Text
{
    if (Single(ValueType(p, state)) != K::Pointer)
    {
        Fail("Memory operation needs a pointer register.");
        return {};
    }
    return Operand(p, state);
}

auto CppGenerator::Backend::EmitMemory(const I& op, const State& state, const State& after, Text& body) -> bool
{
    NeedsMemory = true;
    body.Append("    {\n");
    if (op.Kind == I::New)
    {
        if (!MemorySpan(op.Paramiters[1], state, Text(), "vs_alloc", body))
            return false;
        const Text reg = Operand(op.Paramiters[0], after, true, K::Pointer),
                   type = Type(op.Paramiters[1].DefincionType);
        body.Append("    if (!vs_memory_heap().Allocate(vs_alloc_size,alignof(");
        body.Append(type.CStr());
        body.Append("),");
        body.Append(reg.CStr());
        body.Append(")) abort();\n");
    }
    else if (op.Kind == I::Free)
    {
        const Text value = MemoryRegister(op.Paramiters[0], state);
        body.Append("    if (!vs_memory_heap().Free(");
        body.Append(value.CStr());
        body.Append(")) abort();\n");
    }
    else if (op.Kind == I::Fill)
    {
        if (!MemorySpan(op.Paramiters[1], state, MemoryRegister(op.Paramiters[0], state), "vs_fill", body))
            return false;
        const K kind = Single(ValueType(op.Paramiters[2], state));
        TypeInfo type;
        type.Type = kind;
        if (!type.IsInteger())
            return Fail("memset fill value must be an integer byte value.");
        body.Append("    if (vs_fill_size) memset(vs_fill_ptr,static_cast<unsigned char>(");
        body.Append(Operand(op.Paramiters[2], state).CStr());
        body.Append("),vs_fill_size);\n");
    }
    else if (op.Kind == I::Copy)
    {
        if (!MemorySpan(op.Paramiters[1], state, MemoryRegister(op.Paramiters[0], state), "vs_source", body) ||
            !MemorySpan(op.Paramiters[3], state, MemoryRegister(op.Paramiters[2], state), "vs_target", body))
            return false;
        body.Append(
            "    if (vs_source_size > vs_target_size) abort();\n    if (vs_source_size) memcpy(vs_target_ptr,vs_source_ptr,vs_source_size);\n");
    }
    else
    {
        const auto& a = op.Paramiters[0];
        const auto& b = op.Paramiters[1];
        const K from = Resolve(a.DefincionType).Type, to = Resolve(b.DefincionType).Type;
        const Text sourceType = Type(a.DefincionType), targetType = Type(b.DefincionType);
        const Text source = Reg(a.Range.End.Register, Single(state.Types[a.Range.End.Register]));
        const Text target = Reg(b.Range.End.Register, Single(state.Types[b.Range.End.Register]));
        if (Single(state.Types[a.Range.End.Register]) != K::Pointer ||
            Single(state.Types[b.Range.End.Register]) != K::Pointer)
            return Fail("cast/rcast brackets must contain address registers.");
        body.Append("    void* vs_source=vs_memory_span(");
        body.Append(source.CStr());
        body.Append(",0,sizeof(");
        body.Append(sourceType.CStr());
        body.Append("));\n    void* vs_target=vs_memory_span(");
        body.Append(target.CStr());
        body.Append(",0,sizeof(");
        body.Append(targetType.CStr());
        body.Append("));\n");
        if (op.Kind == I::ReinterpretCast || (from == to && a.DefincionType.Name.Equals(b.DefincionType.Name)))
        {
            body.Append("    static_assert(sizeof(");
            body.Append(sourceType.CStr());
            body.Append(")==sizeof(");
            body.Append(targetType.CStr());
            body.Append("),\"rcast requires equal byte sizes\");\n    memcpy(vs_target,vs_source,sizeof(");
            body.Append(sourceType.CStr());
            body.Append("));\n");
        }
        else
        {
            if (!ScalarName(from) || !ScalarName(to) || from == K::Pointer || to == K::Pointer)
                return Fail(
                    "No concrete value conversion exists for these memory types; use an explicit converter node or rcast.");
            body.Append("    ");
            body.Append(sourceType.CStr());
            body.Append(" vs_value; memcpy(&vs_value,vs_source,sizeof(vs_value));\n");
            TypeInfo destination;
            destination.Type = to;
            if (Floating(from) && destination.IsInteger())
            {
                body.Append("    if (!isfinite(vs_value) || trunc(vs_value) < ");
                body.Append(destination.IsSignedInteger() ? "-ldexp(1.0,sizeof(" : "0.0");
                if (destination.IsSignedInteger())
                {
                    body.Append(targetType.CStr());
                    body.Append(")*8-1)");
                }
                body.Append(" || trunc(vs_value) >= ldexp(1.0,sizeof(");
                body.Append(targetType.CStr());
                body.Append(destination.IsSignedInteger() ? ")*8-1)) abort();\n" : ")*8)) abort();\n");
            }
            body.Append("    ");
            body.Append(targetType.CStr());
            body.Append(" vs_result=static_cast<");
            body.Append(targetType.CStr());
            body.Append(">(vs_value); memcpy(vs_target,&vs_result,sizeof(vs_result));\n");
        }
    }
    body.Append("    }\n");
    return !Error.Length();
}
