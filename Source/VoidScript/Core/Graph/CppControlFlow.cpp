#include "Internal/CppBackend.h"

auto CppGenerator::Backend::StructureBody(const Text& flat, const VEUtils::Array<size_t>& offsets, Text& structured)
    -> bool
{
    if (!Options.StructureControlFlow)
        return false;
    const auto flow = AssemblyControlFlow::Analyze(*Current);
    if (!flow.Success || !flow.Reducible || flow.FallsOffEnd || flow.HasEscapingLabels || flow.Entries.Count() != 1)
        return false;
    for (const auto& op : Current->Code)
        if (op.Kind == I::Jump && Current->IsExecOutput(op.Paramiters[op.Paramiters.Count() - 1].ParamiterText))
            return false;
    VEUtils::Array<unsigned char> visited;
    visited.Resize(flow.Blocks.Count());
    size_t branches = 0, loops = 0;
    Text result = flat.Substring(0, offsets[0]);
    const auto indent = [&](size_t level)
    {
        for (size_t n = 0; n < level; ++n)
            result.Append("    ");
    };
    const auto line = [&](size_t level, const Text& text)
    {
        indent(level);
        result.Append(text);
        result.Append("\n");
    };
    const auto statement = [&](size_t pc, size_t level)
    {
        Text text = flat.Substring(offsets[pc], offsets[pc + 1] - offsets[pc]);
        for (size_t begin = 0; begin < text.Length();)
        {
            size_t end = begin;
            while (end < text.Length() && text[end] != '\n')
                ++end;
            size_t first = begin;
            if (end - begin >= 4 && text.Substring(begin, 4).Equals(Text("    ")))
                first += 4;
            if (end > first)
            {
                indent(level);
                result.Append(text.Substring(first, end - first));
                result.Append("\n");
            }
            begin = end + 1;
        }
    };
    const auto condition = [&](size_t pc)
    {
        PC = pc;
        return Operand(Current->Code[pc].Paramiters[0], States[pc]);
    };
    const auto sequence =
        [&](auto&& self, size_t current, size_t stop, size_t active, size_t level, size_t depth) -> bool
    {
        if (depth > 256)
            return false;
        while (current != stop && current != flow.Exit)
        {
            if (current >= flow.Entry)
                return false;
            if (active != None)
            {
                const auto& loop = flow.Loops[active];
                bool member = false;
                for (auto b : loop.Blocks)
                    if (b == current)
                        member = true;
                if (!member)
                    current = AssemblyControlFlow::CanonicalTarget(*Current, flow, current);
                if (current == loop.Exit)
                {
                    line(level, Text("break;"));
                    return true;
                }
                if (current == loop.Header && visited[current])
                {
                    line(level, Text("continue;"));
                    return true;
                }
                bool inside = false;
                for (auto b : loop.Blocks)
                    if (b == current)
                        inside = true;
                // A side exit may write an output or run cleanup before the
                // common loop merge. Keep those instructions on that edge.
                if (!inside && (loop.Exit == None || !flow.Dominates(loop.Header, current) ||
                                !flow.PostDominates(loop.Exit, current)))
                    return false;
            }
            size_t nested = None;
            for (size_t n = 0; n < flow.Loops.Count(); ++n)
                if (n != active && flow.Loops[n].Header == current && flow.Loops[n].Parent == active)
                    nested = n;
            if (nested != None)
            {
                const auto& loop = flow.Loops[nested];
                if (loop.ExitBlocks.Count() && loop.Exit == None)
                    return false;
                line(level, Text("while (true)"));
                line(level, Text("{"));
                ++loops;
                if (!self(self, current, None, nested, level + 1, depth + 1))
                    return false;
                line(level, Text("}"));
                if (loop.Exit == None)
                    return true;
                current = loop.Exit;
                continue;
            }
            if (visited[current])
                return false;
            visited[current] = 1;
            const auto& block = flow.Blocks[current];
            const size_t last = block.End - 1;
            const auto& terminal = Current->Code[last];
            for (size_t pc = block.Begin; pc < block.End; ++pc)
                if (Current->Code[pc].Kind != I::Label && Current->Code[pc].Kind != I::Jump)
                    statement(pc, level);
            if (terminal.Kind == I::Return || terminal.Kind == I::Trap)
                return true;
            if (active != None && current == flow.Loops[active].Header && flow.Loops[active].Condition == last &&
                (flow.Loops[active].Kind == AssemblyControlFlow::LoopKind::While ||
                 flow.Loops[active].Kind == AssemblyControlFlow::LoopKind::For))
            {
                const auto& loop = flow.Loops[active];
                if (AssemblyControlFlow::CanonicalTarget(*Current, flow, block.Successors[loop.BodyOnTrue ? 1 : 0]) ==
                    loop.Exit)
                {
                    Text test("if (");
                    if (loop.BodyOnTrue)
                        test.Append("!(");
                    test.Append(condition(last));
                    if (loop.BodyOnTrue)
                        test.Append(")");
                    test.Append(") break;");
                    line(level, test);
                    current = block.Successors[loop.BodyOnTrue ? 0 : 1];
                    continue;
                }
            }
            if (terminal.Kind == I::Jump && terminal.Paramiters.Count() == 2 && block.Successors.Count() == 2)
            {
                const size_t merge = block.ImmediatePostDominator;
                if (merge == None || merge == current)
                    return false;
                // Build both arms before printing the selection. Jump-only
                // paths often produce no statements despite a distinct block ID.
                Text prefix = static_cast<Text&&>(result);
                result.Clear();
                if (!self(self, block.Successors[0], merge, active, level + 1, depth + 1))
                    return false;
                Text whenTrue = static_cast<Text&&>(result);
                result.Clear();
                if (!self(self, block.Successors[1], merge, active, level + 1, depth + 1))
                    return false;
                Text whenFalse = static_cast<Text&&>(result);
                result = static_cast<Text&&>(prefix);
                const auto predicate = condition(last);
                if (whenTrue.IsEmpty() && whenFalse.IsEmpty())
                {
                    Text evaluate("(void)(");
                    evaluate.Append(predicate);
                    evaluate.Append(");");
                    line(level, evaluate);
                }
                else
                {
                    Text test("if (");
                    if (whenTrue.IsEmpty())
                        test.Append("!(");
                    test.Append(predicate);
                    if (whenTrue.IsEmpty())
                        test.Append(")");
                    test.Append(")");
                    line(level, test);
                    line(level, Text("{"));
                    ++branches;
                    result.Append(whenTrue.IsEmpty() ? whenFalse : whenTrue);
                    line(level, Text("}"));
                    if (!whenTrue.IsEmpty() && !whenFalse.IsEmpty())
                    {
                        line(level, Text("else"));
                        line(level, Text("{"));
                        result.Append(whenFalse);
                        line(level, Text("}"));
                    }
                }
                current = merge;
                continue;
            }
            if (block.Successors.Count() != 1)
                return false;
            if (terminal.Kind == I::Jump && terminal.Paramiters.Count() == 2)
            {
                Text evaluate("(void)(");
                evaluate.Append(condition(last));
                evaluate.Append(");");
                line(level, evaluate);
            }
            current = block.Successors[0];
        }
        // A transfer to the virtual exit from a loop must be a real terminal
        // (ret/trap handled above), not a silently dropped loop break.
        return current != flow.Exit || active == None;
    };
    const auto oldPC = PC;
    const bool okay = sequence(sequence, flow.Entries[0], None, None, 1, 0);
    PC = oldPC;
    if (!okay || !Error.IsEmpty())
        return false;
    for (size_t b = 0; b < flow.Entry; ++b)
        if (flow.Blocks[b].Reachable && !visited[b] && AssemblyControlFlow::CanonicalTarget(*Current, flow, b) == b)
            return false;
    structured = static_cast<Text&&>(result);
    StructuredBranches += branches;
    StructuredLoops += loops;
    return true;
}
