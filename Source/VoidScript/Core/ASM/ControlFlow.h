#pragma once
#include "Program.h"
#include "AssemblyIndex.h"
#include <stdint.h>
#include <stdio.h>

// Pass-local, immutable analysis of lowered VASM. This adds no instructions and
// does not infer structure from label spelling or source macro names.
class AssemblyControlFlow
{
public:
    using Text = AssemblyProgram::Text;
    using Indices = AssemblyProgram::Indices;
    static constexpr size_t None = SIZE_MAX;
    enum class LoopKind
    {
        General,
        While,
        DoWhile,
        For
    };
    struct Block
    {
        size_t Begin = 0, End = 0; // Half-open instruction range, including labels.
        Indices Successors, Predecessors;
        size_t ImmediateDominator = None, ImmediatePostDominator = None;
        bool Reachable = false, CanReachExit = false, PostDominanceValid = false;
    };
    struct Edge
    {
        size_t From = None, To = None;
    };
    struct Loop
    {
        LoopKind Kind = LoopKind::General;
        size_t Header = None, Exit = None, Condition = None, Parent = None;
        bool BodyOnTrue = true;
        Indices Blocks, Latches, ExitBlocks;
        VEUtils::Array<Edge> Breaks, Continues;
        // Counted-loop evidence. These are instructions, not moved statements.
        Text Induction;
        size_t Initialize = None, Compare = None, Step = None;
    };
    struct Branch
    {
        size_t Header = None, Condition = None, True = None, False = None, Merge = None, ParentLoop = None;
        bool HasElse = false;
    };
    struct Result
    {
        bool Success = false, Reducible = true, HasEscapingLabels = false, FallsOffEnd = false;
        Text Error;
        VEUtils::Array<Block> Blocks;
        VEUtils::Array<Loop> Loops;
        VEUtils::Array<Branch> Branches;
        Indices InstructionBlock, Entries, IrreducibleBlocks;
        size_t Entry = None, Exit = None; // Synthetic blocks, after real blocks.
        // Bit matrices are private to this immutable snapshot, never cached on
        // mutable AssemblyProgram instances. Queries use block IDs.
        VEUtils::Array<uint64_t> Dominators, PostDominators;
        size_t Words = 0;
        bool Dominates(size_t a, size_t b) const
        {
            return b < Blocks.Count() && a < Blocks.Count() && Words &&
                   (Dominators[b * Words + a / 64] & (uint64_t(1) << (a % 64))) != 0;
        }
        bool PostDominates(size_t a, size_t b) const
        {
            return b < Blocks.Count() && a < Blocks.Count() && Blocks[b].PostDominanceValid && Words &&
                   (PostDominators[b * Words + a / 64] & (uint64_t(1) << (a % 64))) != 0;
        }
        Text Describe() const
        {
            Text text;
            char line[256];
            if (!Success)
            {
                text.Append(Error);
                return text;
            }
            snprintf(line,
                     sizeof(line),
                     "CFG: %zu blocks, %zu branches, %zu loops; %s\n",
                     Blocks.Count() - 2,
                     Branches.Count(),
                     Loops.Count(),
                     Reducible ? "reducible" : "irreducible");
            text.Append(line);
            for (const auto& branch : Branches)
            {
                snprintf(line,
                         sizeof(line),
                         "if at instruction %zu: true B%zu, false B%zu, merge B%zu\n",
                         branch.Condition,
                         branch.True,
                         branch.False,
                         branch.Merge);
                text.Append(line);
            }
            for (const auto& loop : Loops)
            {
                const char* kind = loop.Kind == LoopKind::For       ? "for"
                                   : loop.Kind == LoopKind::While   ? "while"
                                   : loop.Kind == LoopKind::DoWhile ? "do/while"
                                                                    : "loop";
                snprintf(line,
                         sizeof(line),
                         "%s at B%zu: %zu blocks, %zu latches, %zu exits",
                         kind,
                         loop.Header,
                         loop.Blocks.Count(),
                         loop.Latches.Count(),
                         loop.ExitBlocks.Count());
                text.Append(line);
                if (!loop.Induction.IsEmpty())
                {
                    text.Append("; induction ");
                    text.Append(loop.Induction);
                }
                text.Append("\n");
            }
            return text;
        }
    };

private:
    using I = AssemblyInstruction;
    static bool Contains(const Indices& values, size_t value)
    {
        for (auto x : values)
            if (x == value)
                return true;
        return false;
    }
    static void Add(Indices& values, size_t value)
    {
        if (!Contains(values, value))
            values.Add(value);
    }
    static bool Register(const Text& value)
    {
        if (value.Length() < 2 || value[0] != 'r')
            return false;
        for (size_t n = 1; n < value.Length(); ++n)
            if (value[n] < '0' || value[n] > '9')
                return false;
        return true;
    }
    static bool Writes(const I& op, const Text& value)
    {
        if (op.Kind == I::Call)
        {
            for (size_t n = 1; n < op.Paramiters.Count(); ++n)
                if (op.Paramiters[n].ParamiterText.Equals(value))
                    return true;
            return false;
        }
        switch (op.Kind)
        {
        case I::Label:
        case I::Jump:
        case I::Link:
        case I::Return:
        case I::Trap:
        case I::DebugBreak:
        case I::Yield:
        case I::Free:
        case I::Copy:
        case I::Fill:
        case I::Store:
        case I::Cast:
        case I::ReinterpretCast:
            return false;
        default:
            return op.Paramiters.Count() && op.Paramiters[0].ParamiterText.Equals(value);
        }
    }
    static bool Comparison(I::TypeKind kind)
    {
        return kind == I::Equal || kind == I::NotEqual || kind == I::LessThan || kind == I::LessThanEqual ||
               kind == I::GreaterThan || kind == I::GreaterThanEqual;
    }
    static void Counted(const AssemblyProgram& program, Result& result, Loop& loop)
    {
        if (loop.Kind != LoopKind::While || loop.Condition == None || loop.Latches.Count() != 1)
            return;
        const auto& header = result.Blocks[loop.Header];
        const auto& branch = program.Code[loop.Condition];
        const auto condition = branch.Paramiters[0].ParamiterText;
        size_t compare = None;
        for (size_t pc = header.Begin; pc < loop.Condition; ++pc)
            if (Writes(program.Code[pc], condition))
                compare = pc;
        if (compare == None || !Comparison(program.Code[compare].Kind) || program.Code[compare].Paramiters.Count() != 3)
            return;
        const auto& test = program.Code[compare];
        for (size_t operand = 1; operand < 3; ++operand)
        {
            const Text induction = test.Paramiters[operand].ParamiterText;
            if (!Register(induction))
                continue;
            size_t step = None, writes = 0;
            for (auto block : loop.Blocks)
                for (size_t pc = result.Blocks[block].Begin; pc < result.Blocks[block].End; ++pc)
                    if (Writes(program.Code[pc], induction))
                    {
                        step = pc;
                        ++writes;
                    }
            if (writes != 1)
                continue;
            bool repeated = false;
            for (const auto& child : result.Loops)
                if (child.Header != loop.Header && child.Blocks.Count() < loop.Blocks.Count() &&
                    Contains(child.Blocks, result.InstructionBlock[step]))
                    repeated = true;
            if (repeated)
                continue;
            const auto& update = program.Code[step];
            if ((update.Kind != I::Add && update.Kind != I::Subtract) || update.Paramiters.Count() != 3 ||
                !update.Paramiters[1].ParamiterText.Equals(induction))
                continue;
            // Every continuing iteration must execute this update exactly once.
            if (!result.Dominates(result.InstructionBlock[step], loop.Latches[0]) ||
                result.InstructionBlock[step] == loop.Header)
                continue;
            const auto stable = [&](const Text& value)
            {
                if (!Register(value))
                    return I::ClassifySyntax(value) == I::SyntaxKind::Literal;
                size_t definition = None, definitions = 0;
                for (auto b : loop.Blocks)
                    for (size_t pc = result.Blocks[b].Begin; pc < result.Blocks[b].End; ++pc)
                        if (Writes(program.Code[pc], value))
                        {
                            definition = pc;
                            ++definitions;
                        }
                if (!definitions)
                    return true;
                if (definitions != 1 || result.InstructionBlock[definition] != loop.Header || definition >= compare)
                    return false;
                const auto& load = program.Code[definition];
                if ((load.Kind != I::Load && load.Kind != I::Move) || load.Paramiters.Count() != 2)
                    return false;
                const auto& source = load.Paramiters[1].ParamiterText;
                if (I::ClassifySyntax(source) == I::SyntaxKind::Literal)
                    return true;
                Text inputName = source;
                for (const auto& slot : program.Slots)
                    if (slot.Name.Equals(source) && slot.IsInput)
                        inputName = slot.SourceName;
                bool localInput = false;
                for (const auto& parameter : program.Parameters)
                    if (parameter.Name.Equals(inputName) && !parameter.IsOutput && !parameter.IsReference &&
                        parameter.Type.IsNumeric() && !parameter.Type.IsArray())
                        localInput = true;
                if (!localInput)
                    return false;
                for (auto b : loop.Blocks)
                    for (size_t pc = result.Blocks[b].Begin; pc < result.Blocks[b].End; ++pc)
                    {
                        const auto& instruction = program.Code[pc];
                        if (instruction.Kind == I::Store && instruction.Paramiters.Count() > 1 &&
                            (instruction.Paramiters[1].ParamiterText.Equals(source) ||
                             instruction.Paramiters[1].ParamiterText.Equals(inputName)))
                            return false;
                        for (size_t n = 0; n < instruction.Paramiters.Count(); ++n)
                        {
                            const auto& text = instruction.Paramiters[n].ParamiterText;
                            if (instruction.Kind == I::Call && n && (text.Equals(source) || text.Equals(inputName)))
                                return false;
                            if ((text.Length() > source.Length() && text.Substring(0, source.Length()).Equals(source) &&
                                 text[source.Length()] == '.') ||
                                (text.Length() > inputName.Length() &&
                                 text.Substring(0, inputName.Length()).Equals(inputName) &&
                                 text[inputName.Length()] == '.'))
                                return false;
                        }
                    }
                return true;
            };
            if (!stable(update.Paramiters[2].ParamiterText) ||
                !stable(test.Paramiters[operand == 1 ? 2 : 1].ParamiterText))
                continue;
            size_t preheader = None;
            bool unique = true;
            for (auto pred : header.Predecessors)
                if (!Contains(loop.Blocks, pred))
                {
                    if (preheader != None)
                    {
                        unique = false;
                        break;
                    }
                    preheader = pred;
                }
            if (!unique || preheader == None || preheader == result.Entry)
                continue;
            size_t initialize = None;
            for (size_t pc = result.Blocks[preheader].Begin; pc < result.Blocks[preheader].End; ++pc)
                if (Writes(program.Code[pc], induction))
                    initialize = pc;
            if (initialize == None ||
                (program.Code[initialize].Kind != I::Move && program.Code[initialize].Kind != I::Load))
                continue;
            loop.Kind = LoopKind::For;
            loop.Induction = induction;
            loop.Initialize = initialize;
            loop.Compare = compare;
            loop.Step = step;
            return;
        }
    }

public:
    // Forward through labels/unconditional-jump trampolines, never through an
    // actual loop entry or a cycle. Real exit edges remain available in Breaks.
    static size_t CanonicalTarget(const AssemblyProgram& program, const Result& flow, size_t block)
    {
        const size_t original = block;
        for (size_t budget = 0; budget < flow.Blocks.Count(); ++budget)
        {
            if (block >= flow.Entry)
                return block;
            for (const auto& loop : flow.Loops)
                if (loop.Header == block)
                    return block;
            const auto& candidate = flow.Blocks[block];
            bool transparent = true;
            for (size_t pc = candidate.Begin; pc < candidate.End; ++pc)
            {
                const auto& op = program.Code[pc];
                if (op.Kind == I::Label)
                    continue;
                if (pc + 1 != candidate.End || op.Kind != I::Jump || op.Paramiters.Count() != 1)
                {
                    transparent = false;
                    break;
                }
            }
            if (!transparent || candidate.Successors.Count() != 1)
                return block;
            block = candidate.Successors[0];
        }
        return original;
    }
    // Bounded analysis: a very large function may retain its existing CPU jumps.
    // A shader backend must reject unsupported/irreducible flow explicitly.
    static Result Analyze(const AssemblyProgram& program, size_t maxBlocks = 4096)
    {
        Result result;
        const size_t count = program.Code.Count();
        const auto fail = [&](const char* error) -> Result
        {
            result.Error = Text(error);
            return static_cast<Result&&>(result);
        };
        if (!count)
            return fail("Cannot analyze an empty assembly body.");
        AssemblyLabelIndex labels(program);
        if (labels.Duplicate != None)
            return fail("Duplicate control-flow label.");
        VEUtils::Array<unsigned char> leaders;
        leaders.Resize(count);
        leaders[0] = 1;
        for (size_t pc = 0; pc < count; ++pc)
        {
            const auto& op = program.Code[pc];
            unsigned long long minimum = 0, maximum = 0;
            auto copy = op;
            if (!copy.GetExpectedParamiterCount(minimum, maximum) || op.Paramiters.Count() < minimum ||
                op.Paramiters.Count() > maximum)
                return fail("Malformed instruction in control-flow analysis.");
            if (op.Kind == I::Link)
                return fail("Expand link instructions before control-flow analysis.");
            if (op.Kind == I::Label)
                leaders[pc] = 1;
            if ((op.Kind == I::Jump || op.Kind == I::Return || op.Kind == I::Trap) && pc + 1 < count)
                leaders[pc + 1] = 1;
            if (op.Kind == I::Jump)
            {
                const auto& name = op.Paramiters[op.Paramiters.Count() - 1].ParamiterText;
                const size_t target = labels.Find(name);
                if (target == None && !program.IsExecOutput(name))
                    return fail("Missing control-flow target.");
                if (target != None)
                    leaders[target] = 1;
            }
        }
        result.InstructionBlock.Resize(count);
        for (size_t pc = 0; pc < count; ++pc)
        {
            if (leaders[pc])
            {
                if (result.Blocks.Count() >= maxBlocks)
                    return fail("Control-flow block budget exceeded.");
                Block block;
                block.Begin = pc;
                block.End = count;
                if (result.Blocks.Count())
                    result.Blocks[result.Blocks.Count() - 1].End = pc;
                result.Blocks.Add(static_cast<Block&&>(block));
            }
            result.InstructionBlock[pc] = result.Blocks.Count() - 1;
        }
        const size_t real = result.Blocks.Count();
        result.Entry = real;
        result.Exit = real + 1;
        result.Blocks.Add(Block{});
        result.Blocks.Add(Block{});
        const auto edge = [&](size_t a, size_t b)
        {
            Add(result.Blocks[a].Successors, b);
            Add(result.Blocks[b].Predecessors, a);
        };
        for (size_t b = 0; b < real; ++b)
        {
            const auto& op = program.Code[result.Blocks[b].End - 1];
            if (op.Kind == I::Jump)
            {
                const auto target = labels.Find(op.Paramiters[op.Paramiters.Count() - 1].ParamiterText);
                edge(b, target == None ? result.Exit : result.InstructionBlock[target]);
                if (op.Paramiters.Count() == 1)
                    continue;
            }
            if (op.Kind == I::Return || op.Kind == I::Trap)
                edge(b, result.Exit);
            else
                edge(b, b + 1 < real ? b + 1 : result.Exit);
        }
        if (program.HasImplicitEntry || !program.Entries.Count())
            Add(result.Entries, 0);
        for (const auto& name : program.Entries)
        {
            const auto pc = labels.Find(name);
            if (pc == None)
                return fail("Missing declared assembly entry.");
            Add(result.Entries, result.InstructionBlock[pc]);
        }
        for (const auto& op : program.Code)
            if (op.Kind == I::Call)
                for (size_t p = 1; p < op.Paramiters.Count(); ++p)
                {
                    const auto pc = labels.Find(op.Paramiters[p].ParamiterText);
                    if (pc != None)
                    {
                        result.HasEscapingLabels = true;
                        Add(result.Entries, result.InstructionBlock[pc]);
                    }
                }
        for (auto entry : result.Entries)
            edge(result.Entry, entry);
        Indices pending;
        pending.Add(result.Entry);
        result.Blocks[result.Entry].Reachable = true;
        while (pending.Count())
        {
            const size_t b = pending[pending.Count() - 1];
            pending.RemoveAt(pending.Count() - 1);
            for (auto next : result.Blocks[b].Successors)
                if (!result.Blocks[next].Reachable)
                {
                    result.Blocks[next].Reachable = true;
                    pending.Add(next);
                }
        }
        if (result.Blocks[real - 1].Reachable)
        {
            const auto& end = program.Code[count - 1];
            result.FallsOffEnd =
                end.Kind != I::Return && end.Kind != I::Trap && !(end.Kind == I::Jump && end.Paramiters.Count() == 1);
        }
        pending.Add(result.Exit);
        result.Blocks[result.Exit].CanReachExit = true;
        while (pending.Count())
        {
            const size_t b = pending[pending.Count() - 1];
            pending.RemoveAt(pending.Count() - 1);
            for (auto prev : result.Blocks[b].Predecessors)
                if (result.Blocks[prev].Reachable && !result.Blocks[prev].CanReachExit)
                {
                    result.Blocks[prev].CanReachExit = true;
                    pending.Add(prev);
                }
        }
        // No postdominator proof across a branch into a closed infinite region.
        VEUtils::Array<unsigned char> bad;
        bad.Resize(result.Blocks.Count());
        for (size_t b = 0; b < result.Blocks.Count(); ++b)
            if (result.Blocks[b].Reachable && !result.Blocks[b].CanReachExit)
            {
                bad[b] = 1;
                pending.Add(b);
            }
        while (pending.Count())
        {
            const size_t b = pending[pending.Count() - 1];
            pending.RemoveAt(pending.Count() - 1);
            for (auto prev : result.Blocks[b].Predecessors)
                if (!bad[prev])
                {
                    bad[prev] = 1;
                    pending.Add(prev);
                }
        }
        const size_t total = result.Blocks.Count();
        result.Words = (total + 63) / 64;
        const size_t words = result.Words;
        result.Dominators.Resize(total * words);
        result.PostDominators.Resize(total * words);
        for (size_t b = 0; b < total; ++b)
        {
            auto& block = result.Blocks[b];
            block.PostDominanceValid = block.Reachable && block.CanReachExit && !bad[b];
            for (size_t bit = 0; bit < total; ++bit)
            {
                if (block.Reachable && result.Blocks[bit].Reachable && (b != result.Entry || bit == b))
                    result.Dominators[b * words + bit / 64] |= uint64_t(1) << (bit % 64);
                if (block.PostDominanceValid && result.Blocks[bit].Reachable && result.Blocks[bit].CanReachExit &&
                    (b != result.Exit || bit == b))
                    result.PostDominators[b * words + bit / 64] |= uint64_t(1) << (bit % 64);
            }
        }
        const auto solve = [&](bool reverse)
        {
            auto& bits = reverse ? result.PostDominators : result.Dominators;
            VEUtils::Array<uint64_t> row;
            row.Resize(words);
            bool changed = true;
            while (changed)
            {
                changed = false;
                for (size_t k = 0; k < total; ++k)
                {
                    const size_t b = reverse ? total - k - 1 : k;
                    if (b == (reverse ? result.Exit : result.Entry) ||
                        !(reverse ? result.Blocks[b].PostDominanceValid : result.Blocks[b].Reachable))
                        continue;
                    const auto& neighbors = reverse ? result.Blocks[b].Successors : result.Blocks[b].Predecessors;
                    bool first = true;
                    for (auto next : neighbors)
                    {
                        if (!(reverse ? result.Blocks[next].PostDominanceValid : result.Blocks[next].Reachable))
                            continue;
                        for (size_t w = 0; w < words; ++w)
                            row[w] = first ? bits[next * words + w] : row[w] & bits[next * words + w];
                        first = false;
                    }
                    if (first)
                        for (size_t w = 0; w < words; ++w)
                            row[w] = 0;
                    row[b / 64] |= uint64_t(1) << (b % 64);
                    for (size_t w = 0; w < words; ++w)
                        if (row[w] != bits[b * words + w])
                        {
                            bits[b * words + w] = row[w];
                            changed = true;
                        }
                }
            }
        };
        solve(false);
        solve(true);
        Indices domDepth, postDepth;
        domDepth.Resize(total);
        postDepth.Resize(total);
        for (size_t b = 0; b < total; ++b)
            for (size_t w = 0; w < words; ++w)
            {
                auto bits = result.Dominators[b * words + w];
                while (bits)
                {
                    ++domDepth[b];
                    bits &= bits - 1;
                }
                bits = result.PostDominators[b * words + w];
                while (bits)
                {
                    ++postDepth[b];
                    bits &= bits - 1;
                }
            }
        for (size_t b = 0; b < total; ++b)
            if (result.Blocks[b].Reachable)
            {
                size_t deepest = 0, nearest = 0;
                for (size_t candidate = 0; candidate < total; ++candidate)
                    if (candidate != b)
                    {
                        if (result.Dominates(candidate, b) && domDepth[candidate] > deepest)
                        {
                            deepest = domDepth[candidate];
                            result.Blocks[b].ImmediateDominator = candidate;
                        }
                        if (result.PostDominates(candidate, b) && postDepth[candidate] > nearest)
                        {
                            nearest = postDepth[candidate];
                            result.Blocks[b].ImmediatePostDominator = candidate;
                        }
                    }
            }
        // A reducible graph becomes acyclic after removing dominance backedges.
        Indices indegree, queue;
        indegree.Resize(total);
        for (size_t b = 0; b < real; ++b)
            if (result.Blocks[b].Reachable)
                for (auto next : result.Blocks[b].Successors)
                    if (next < real && !result.Dominates(next, b))
                        ++indegree[next];
        for (size_t b = 0; b < real; ++b)
            if (result.Blocks[b].Reachable && !indegree[b])
                queue.Add(b);
        while (queue.Count())
        {
            auto b = queue[queue.Count() - 1];
            queue.RemoveAt(queue.Count() - 1);
            for (auto next : result.Blocks[b].Successors)
                if (next < real && !result.Dominates(next, b) && !--indegree[next])
                    queue.Add(next);
        }
        for (size_t b = 0; b < real; ++b)
            if (indegree[b] && result.Blocks[b].Reachable)
            {
                result.Reducible = false;
                result.IrreducibleBlocks.Add(b);
            }
        for (size_t latch = 0; latch < real; ++latch)
            if (result.Blocks[latch].Reachable)
                for (auto header : result.Blocks[latch].Successors)
                    if (header < real && result.Dominates(header, latch))
                    {
                        size_t index = None;
                        for (size_t n = 0; n < result.Loops.Count(); ++n)
                            if (result.Loops[n].Header == header)
                                index = n;
                        if (index == None)
                        {
                            Loop loop;
                            loop.Header = header;
                            loop.Blocks.Add(header);
                            result.Loops.Add(static_cast<Loop&&>(loop));
                            index = result.Loops.Count() - 1;
                        }
                        auto& loop = result.Loops[index];
                        Add(loop.Latches, latch);
                        if (!Contains(loop.Blocks, latch))
                        {
                            loop.Blocks.Add(latch);
                            pending.Add(latch);
                        }
                        while (pending.Count())
                        {
                            const auto b = pending[pending.Count() - 1];
                            pending.RemoveAt(pending.Count() - 1);
                            for (auto prev : result.Blocks[b].Predecessors)
                                if (prev != header && result.Dominates(header, prev) && !Contains(loop.Blocks, prev))
                                {
                                    loop.Blocks.Add(prev);
                                    pending.Add(prev);
                                }
                        }
                    }
        for (auto& loop : result.Loops)
        {
            for (auto b : loop.Blocks)
                for (auto next : result.Blocks[b].Successors)
                {
                    if (next == loop.Header)
                        loop.Continues.Add(Edge{b, next});
                    if (!Contains(loop.Blocks, next))
                    {
                        Add(loop.ExitBlocks, CanonicalTarget(program, result, next));
                        loop.Breaks.Add(Edge{b, next});
                    }
                }
            if (loop.ExitBlocks.Count() == 1)
                loop.Exit = loop.ExitBlocks[0];
            else if (loop.ExitBlocks.Count() > 1)
            {
                size_t nearest = 0;
                for (size_t candidate = 0; candidate < total; ++candidate)
                    if (!Contains(loop.Blocks, candidate))
                    {
                        bool common = true;
                        for (auto exit : loop.ExitBlocks)
                            if (!result.PostDominates(candidate, exit))
                                common = false;
                        if (common && postDepth[candidate] > nearest)
                        {
                            nearest = postDepth[candidate];
                            loop.Exit = candidate;
                        }
                    }
            }
            const auto& header = result.Blocks[loop.Header];
            const size_t pc = header.End - 1;
            const auto& op = program.Code[pc];
            if (op.Kind == I::Jump && op.Paramiters.Count() == 2 && header.Successors.Count() == 2 &&
                Contains(loop.Blocks, header.Successors[0]) != Contains(loop.Blocks, header.Successors[1]))
            {
                loop.Kind =
                    loop.Latches.Count() == 1 && loop.Latches[0] == loop.Header ? LoopKind::DoWhile : LoopKind::While;
                loop.Condition = pc;
                loop.BodyOnTrue = Contains(loop.Blocks, header.Successors[0]);
            }
            else if (loop.Latches.Count() == 1)
            {
                const auto latch = loop.Latches[0];
                const auto& tail = result.Blocks[latch];
                const auto& end = program.Code[tail.End - 1];
                if (end.Kind == I::Jump && end.Paramiters.Count() == 2 && tail.Successors.Count() == 2)
                {
                    loop.Kind = LoopKind::DoWhile;
                    loop.Condition = tail.End - 1;
                    loop.BodyOnTrue = tail.Successors[0] == loop.Header;
                }
            }
            if (result.Reducible)
                Counted(program, result, loop);
        }
        for (size_t n = 0; n < result.Loops.Count(); ++n)
            for (size_t parent = 0; parent < result.Loops.Count(); ++parent)
                if (parent != n && result.Loops[parent].Blocks.Count() > result.Loops[n].Blocks.Count())
                {
                    bool contains = true;
                    for (auto b : result.Loops[n].Blocks)
                        if (!Contains(result.Loops[parent].Blocks, b))
                            contains = false;
                    if (contains &&
                        (result.Loops[n].Parent == None ||
                         result.Loops[parent].Blocks.Count() < result.Loops[result.Loops[n].Parent].Blocks.Count()))
                        result.Loops[n].Parent = parent;
                }
        for (size_t b = 0; b < real; ++b)
            if (result.Blocks[b].Reachable)
            {
                const auto& block = result.Blocks[b];
                const size_t pc = block.End - 1;
                const auto& op = program.Code[pc];
                if (op.Kind != I::Jump || op.Paramiters.Count() != 2 || block.Successors.Count() != 2)
                    continue;
                bool loopCondition = false;
                for (const auto& loop : result.Loops)
                    if (loop.Condition == pc)
                        loopCondition = true;
                if (loopCondition)
                    continue;
                Branch branch;
                branch.Header = b;
                branch.Condition = pc;
                branch.True = block.Successors[0];
                branch.False = block.Successors[1];
                branch.Merge = block.ImmediatePostDominator;
                branch.HasElse = branch.True != branch.Merge && branch.False != branch.Merge;
                for (size_t n = 0; n < result.Loops.Count(); ++n)
                    if (Contains(result.Loops[n].Blocks, b) &&
                        (branch.ParentLoop == None ||
                         result.Loops[n].Blocks.Count() < result.Loops[branch.ParentLoop].Blocks.Count()))
                        branch.ParentLoop = n;
                result.Branches.Add(static_cast<Branch&&>(branch));
            }
        result.Success = true;
        return result;
    }
};
