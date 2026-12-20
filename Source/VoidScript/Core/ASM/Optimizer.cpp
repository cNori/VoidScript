#include "Optimizer.h"
#include "Register.h"
#include <stdint.h>
#include <stdio.h>
#include "../Text/Tokenizer.h"

namespace
{
    using Text = AssemblyProgram::Text;
    using Indices = AssemblyProgram::Indices;
    using I = AssemblyInstruction;
    constexpr size_t None = static_cast<size_t>(-1);
    bool Immediate(const Text& text)
    {
        const auto tokens = Tokenizer::Tokenize(text);
        decltype(Tokenizer::Tokenize(text)) meaningful;
        for (const auto& token : tokens)
            if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                meaningful.Add(token);
        size_t number = 0;
        if (meaningful.Count() && (meaningful[0].text.Equals(Text("-")) || meaningful[0].text.Equals(Text("+"))))
            number = 1;
        if (number < meaningful.Count() && meaningful[number].kind == Tokenizer::Token::Number)
        {
            if (meaningful.Count() == number + 1)
                return true;
            if (meaningful.Count() == number + 2 && meaningful[number + 1].kind == Tokenizer::Token::Identifier)
                return true;
            if (meaningful.Count() == number + 3 && meaningful[number + 1].text.Equals(Text(".")) &&
                meaningful[number + 2].kind == Tokenizer::Token::Number)
                return true;
        }
        if (meaningful.Count() == 1)
            return meaningful[0].kind == Tokenizer::Token::Number || meaningful[0].kind == Tokenizer::Token::String ||
                   meaningful[0].kind == Tokenizer::Token::Character || meaningful[0].text.Equals(Text("true")) ||
                   meaningful[0].text.Equals(Text("false")) || meaningful[0].text.Equals(Text("null"));
        if (meaningful.Count() == 2)
            return ((meaningful[0].text.Equals(Text("-")) || meaningful[0].text.Equals(Text("+"))) &&
                    meaningful[1].kind == Tokenizer::Token::Number) ||
                   ((meaningful[0].text.Equals(Text("u")) || meaningful[0].text.Equals(Text("u8"))) &&
                    (meaningful[1].kind == Tokenizer::Token::String ||
                     meaningful[1].kind == Tokenizer::Token::Character));
        return false;
    }

    size_t Hash(const Text& text)
    {
        uint64_t value = 14695981039346656037ull;
        for (size_t i = 0; i < text.Length(); ++i)
        {
            value ^= static_cast<unsigned char>(text[i]);
            value *= 1099511628211ull;
        }
        return static_cast<size_t>(value);
    }
    class Labels
    {
        const AssemblyProgram& _program;
        Indices _table;

    public:
        bool Valid = true;
        explicit Labels(const AssemblyProgram& program) : _program(program)
        {
            size_t size = 8;
            while (size < program.Code.Count() * 2 + 1)
                size *= 2;
            _table.Resize(size);
            for (size_t i = 0; i < program.Code.Count(); ++i)
            {
                const auto& op = program.Code[i];
                if (op.Kind != I::Label)
                    continue;
                const auto& name = op.Paramiters[0].ParamiterText;
                if (Find(name) != None || program.IsExecOutput(name))
                {
                    Valid = false;
                    return;
                }
                size_t slot = Hash(name) & (size - 1);
                while (_table[slot])
                    slot = (slot + 1) & (size - 1);
                _table[slot] = i + 1;
            }
        }
        size_t Find(const Text& name) const
        {
            size_t slot = Hash(name) & (_table.Count() - 1);
            while (_table[slot])
            {
                const size_t index = _table[slot] - 1;
                if (_program.Code[index].Paramiters[0].ParamiterText.Equals(name))
                    return index;
                slot = (slot + 1) & (_table.Count() - 1);
            }
            return None;
        }
    };
    void Compact(AssemblyProgram& program, const Indices& keep)
    {
        decltype(program.Code) code;
        decltype(program.Origins) origins;
        code.Reserve(program.Code.Count());
        origins.Reserve(program.Code.Count());
        for (size_t i = 0; i < program.Code.Count(); ++i)
            if (keep[i])
            {
                code.Add(static_cast<I&&>(program.Code[i]));
                origins.Add(static_cast<AssemblyProgram::Origin&&>(program.Origins[i]));
            }
        program.Code = static_cast<decltype(code)&&>(code);
        program.Origins = static_cast<decltype(origins)&&>(origins);
    }
} // namespace

bool AssemblyOptimizer::ExpandLinks(AssemblyProgram& input, Text& error)
{
    error.Clear();
    if (input.Code.Count() != input.Origins.Count())
    {
        error = Text("Instruction/source-map counts differ.");
        return false;
    }
    for (const auto& instruction : input.Code)
    {
        auto copy = instruction;
        unsigned long long minimum = 0, maximum = 0;
        if (!copy.GetExpectedParamiterCount(minimum, maximum) || copy.Paramiters.Count() < minimum ||
            copy.Paramiters.Count() > maximum)
        {
            error = Text("Malformed instruction in link expansion.");
            return false;
        }
    }
    const AssemblyProgram source = input;
    Labels labels(source);
    if (!labels.Valid)
    {
        error = Text("Duplicate labels or exec-output collision.");
        return false;
    }
    AssemblyProgram result = source;
    result.Code.Clear();
    result.Origins.Clear();
    result.Operands.Clear();
    Indices active;
    size_t serial = 0;
    const auto fresh = [&]() -> Text
    {
        for (;;)
        {
            char buffer[64];
            snprintf(buffer, sizeof(buffer), "__vs_link_%llu", static_cast<unsigned long long>(serial++));
            Text name(buffer);
            bool used = labels.Find(name) != None || source.IsExecOutput(name);
            for (const auto& op : result.Code)
                if (op.Kind == I::Label && op.Paramiters[0].ParamiterText.Equals(name))
                    used = true;
            if (!used)
                return name;
        }
    };
    const auto emit = [&](const I& op, const AssemblyProgram::Origin& origin)
    {
        result.Code.Add(op);
        result.Origins.Add(origin);
    };
    const auto instruction = [](I::TypeKind kind, const Text& target) -> I
    {
        I op;
        op.Kind = kind;
        I::Paramiter p;
        p.ParamiterText = target;
        op.Paramiters.Add(p);
        return op;
    };
    // Visit only instructions reachable from the linked label. Branch targets
    // receive private names, and every local ret targets this expansion's end.
    const auto expand = [&](auto&& self, size_t entry, const AssemblyProgram::Origin& origin) -> bool
    {
        for (const auto parent : active)
            if (parent == entry)
            {
                error = Text("Recursive link expansion.");
                return false;
            }
        active.Add(entry);
        Indices reachable, pending;
        reachable.Resize(source.Code.Count());
        const auto mark = [&](size_t pc)
        {
            if (pc < reachable.Count() && !reachable[pc])
            {
                reachable[pc] = 1;
                pending.Add(pc);
            }
        };
        mark(entry);
        while (pending.Count())
        {
            const size_t pc = pending[pending.Count() - 1];
            pending.RemoveAt(pending.Count() - 1);
            const auto& op = source.Code[pc];
            if (op.Kind == I::Return || op.Kind == I::Trap)
                continue;
            if (op.Kind == I::Jump)
            {
                const auto& target = op.Paramiters[op.Paramiters.Count() - 1].ParamiterText;
                const size_t destination = labels.Find(target);
                if (destination != None)
                    mark(destination);
                if (op.Paramiters.Count() == 1)
                    continue;
            }
            if (pc + 1 == source.Code.Count())
            {
                error = Text("Linked body falls off the end without ret/jump/trap.");
                return false;
            }
            mark(pc + 1);
        }
        VEUtils::Array<Text> names;
        names.Resize(source.Code.Count());
        for (size_t pc = 0; pc < reachable.Count(); ++pc)
            if (reachable[pc] && source.Code[pc].Kind == I::Label)
                names[pc] = fresh();
        const Text continuation = fresh();
        // Source order need not start with the target label (backward branches).
        emit(instruction(I::Jump, names[entry]), origin);
        for (size_t pc = 0; pc < reachable.Count(); ++pc)
            if (reachable[pc])
            {
                auto op = source.Code[pc];
                const auto location = source.Origins[pc];
                if (op.Kind == I::Link)
                {
                    const size_t target = labels.Find(op.Paramiters[0].ParamiterText);
                    if (target != None)
                    {
                        if (!self(self, target, location))
                            return false;
                        continue;
                    }
                    emit(op, location);
                    continue; // Caller-supplied exec body stays explicit.
                }
                if (op.Kind == I::Return)
                    op = instruction(I::Jump, continuation);
                else if (op.Kind == I::Label)
                    op.Paramiters[0].ParamiterText = names[pc];
                else if (op.Kind == I::Jump)
                {
                    auto& target = op.Paramiters[op.Paramiters.Count() - 1].ParamiterText;
                    const size_t destination = labels.Find(target);
                    if (destination != None)
                        target = names[destination];
                }
                emit(op, location);
            }
        emit(instruction(I::Label, continuation), origin);
        active.RemoveAt(active.Count() - 1);
        return true;
    };
    for (size_t pc = 0; pc < source.Code.Count(); ++pc)
    {
        const auto& op = source.Code[pc];
        if (op.Kind == I::Link)
        {
            const size_t target = labels.Find(op.Paramiters[0].ParamiterText);
            if (target != None)
            {
                if (!expand(expand, target, source.Origins[pc]))
                    return false;
                continue;
            }
        }
        emit(op, source.Origins[pc]);
    }
    input = static_cast<AssemblyProgram&&>(result);
    return true;
}

bool AssemblyOptimizer::Optimize(AssemblyProgram& input,
                                 Stats& stats,
                                 Text& error,
                                 const AssemblyValidator::Context* context)
{
    error.Clear();
    stats = {};
    stats.Before = input.Code.Count();
    AssemblyProgram program = input;
    const auto validation =
        AssemblyValidator::ResolveAndValidate(program, context ? *context : AssemblyValidator::Context{});
    if (!validation.Success)
    {
        error = validation.Failure.Message;
        return false;
    }
    if (!ExpandLinks(program, error))
        return false;
    program.Operands.Clear();
    for (;;)
    {
        ++stats.Passes;
        Labels labels(program);
        if (!labels.Valid)
        {
            error = Text("Duplicate labels or exec-output collision.");
            return false;
        }
        // Thread label -> unconditional jump chains once per pass. Path
        // compression is linear in the chain graph; cyclic chains stay intact.
        Indices firstReal, next, state, path;
        VEUtils::Array<Text> destination;
        const size_t count = program.Code.Count();
        firstReal.Resize(count + 1);
        next.Resize(count);
        state.Resize(count);
        destination.Resize(count);
        firstReal[count] = count;
        for (size_t n = count; n > 0; --n)
            firstReal[n - 1] = program.Code[n - 1].Kind == I::Label ? firstReal[n] : n - 1;
        for (size_t i = 0; i < count; ++i)
        {
            next[i] = None;
            if (program.Code[i].Kind != I::Label)
                continue;
            const size_t body = firstReal[i];
            if (body < count && program.Code[body].Kind == I::Jump && program.Code[body].Paramiters.Count() == 1)
            {
                const auto& target = program.Code[body].Paramiters[0].ParamiterText;
                next[i] = labels.Find(target);
                if (next[i] == None && program.IsExecOutput(target))
                    destination[i] = target;
            }
        }
        for (size_t start = 0; start < count; ++start)
        {
            if (program.Code[start].Kind != I::Label || state[start])
                continue;
            size_t current = start;
            Text final;
            for (;;)
            {
                if (state[current] == 2)
                {
                    final = destination[current];
                    break;
                }
                if (state[current] == 1)
                    break; // No rewrite into or around a cycle.
                state[current] = 1;
                path.Add(current);
                if (next[current] == None)
                {
                    final = destination[current].Length() ? destination[current]
                                                          : program.Code[current].Paramiters[0].ParamiterText;
                    break;
                }
                current = next[current];
            }
            while (path.Count())
            {
                const size_t index = path[path.Count() - 1];
                path.RemoveAt(path.Count() - 1);
                destination[index] = final;
                state[index] = 2;
            }
        }
        for (auto& op : program.Code)
            if (op.Kind == I::Jump)
            {
                auto& target = op.Paramiters[op.Paramiters.Count() - 1].ParamiterText;
                const size_t label = labels.Find(target);
                if (label != None && destination[label].Length() && !destination[label].Equals(target))
                {
                    target = destination[label];
                    ++stats.Threaded;
                }
            }
        Indices reachable, pending;
        reachable.Resize(program.Code.Count());
        const auto mark = [&](size_t pc)
        {
            if (pc < reachable.Count() && !reachable[pc])
            {
                reachable[pc] = 1;
                pending.Add(pc);
            }
        };
        if (program.Entries.Count())
            for (const auto& entry : program.Entries)
            {
                const size_t pc = labels.Find(entry);
                if (pc == None)
                {
                    error = Text("Missing assembly entry label: ");
                    error.Append(entry.CStr());
                    return false;
                }
                mark(pc);
            }
        else
            mark(0);
        // Label arguments to calls escape to explicitly wired exec callbacks.
        for (const auto& op : program.Code)
            if (op.Kind == I::Call)
                for (size_t p = 1; p < op.Paramiters.Count(); ++p)
                    mark(labels.Find(op.Paramiters[p].ParamiterText));
        while (pending.Count())
        {
            const size_t pc = pending[pending.Count() - 1];
            pending.RemoveAt(pending.Count() - 1);
            const auto& op = program.Code[pc];
            if (op.Kind == I::Return || op.Kind == I::Trap)
                continue;
            if (op.Kind == I::Jump)
            {
                mark(labels.Find(op.Paramiters[op.Paramiters.Count() - 1].ParamiterText));
                if (op.Paramiters.Count() == 1)
                    continue;
            }
            if (pc + 1 == program.Code.Count())
            {
                error = Text("Reachable assembly path falls off the end without ret/jump/trap.");
                return false;
            }
            mark(pc + 1);
        }
        Indices keep;
        keep.Resize(program.Code.Count());
        bool changed = false;
        for (size_t pc = 0; pc < keep.Count(); ++pc)
        {
            keep[pc] = reachable[pc];
            if (!keep[pc])
            {
                ++stats.Unreachable;
                changed = true;
            }
        }
        if (changed)
        {
            Compact(program, keep);
            continue;
        }
        // A jump to the immediately following label is plain fallthrough.
        for (size_t pc = 0; pc < program.Code.Count(); ++pc)
        {
            const auto& op = program.Code[pc];
            if (op.Kind != I::Jump || op.Paramiters.Count() != 1)
                continue;
            const size_t target = labels.Find(op.Paramiters[0].ParamiterText);
            if (target <= pc || target == None)
                continue;
            bool adjacent = true;
            for (size_t n = pc + 1; n <= target; ++n)
                if (program.Code[n].Kind != I::Label)
                    adjacent = false;
            if (adjacent)
            {
                keep[pc] = 0;
                ++stats.RedundantJumps;
                changed = true;
            }
        }
        if (changed)
        {
            Compact(program, keep);
            continue;
        }
        // Remove private aliases after their incoming jumps have been retargeted.
        // Declared entries and labels passed to calls keep their identity.
        Indices references;
        references.Resize(program.Code.Count());
        for (const auto& entry : program.Entries)
            references[labels.Find(entry)] = 1;
        if (!program.Entries.Count() && program.Code.Count() && program.Code[0].Kind == I::Label)
            references[0] = 1;
        for (const auto& op : program.Code)
            if (op.Kind != I::Label)
                for (const auto& argument : op.Paramiters)
                {
                    const size_t target = labels.Find(argument.ParamiterText);
                    if (target != None)
                        references[target] = 1;
                }
        for (size_t pc = 0; pc < program.Code.Count(); ++pc)
            if (program.Code[pc].Kind == I::Label && !references[pc])
            {
                keep[pc] = 0;
                ++stats.UnusedLabels;
                changed = true;
            }
        if (changed)
        {
            Compact(program, keep);
            continue;
        }
        // Move a private single-predecessor block into its unconditional jump.
        // This is tail inlining: a ret still exits the node, never a new link
        // continuation. Count implicit fallthrough and aliases as real uses.
        Indices blockOf, starts, ends, bodyStarts, incoming, protectedBlock, used;
        blockOf.Resize(program.Code.Count());
        size_t cursor = 0;
        while (cursor < program.Code.Count())
        {
            const size_t start = cursor, block = starts.Count();
            starts.Add(start);
            while (cursor < program.Code.Count() && program.Code[cursor].Kind == I::Label)
                ++cursor;
            bodyStarts.Add(cursor);
            while (cursor < program.Code.Count() && program.Code[cursor].Kind != I::Label)
                ++cursor;
            ends.Add(cursor);
            for (size_t pc = start; pc < cursor; ++pc)
                blockOf[pc] = block;
        }
        incoming.Resize(starts.Count());
        protectedBlock.Resize(starts.Count());
        used.Resize(starts.Count());
        const auto terminal = [](const I& op) -> bool
        { return op.Kind == I::Return || op.Kind == I::Trap || (op.Kind == I::Jump && op.Paramiters.Count() == 1); };
        for (const auto& entry : program.Entries)
            protectedBlock[blockOf[labels.Find(entry)]] = 1;
        if (!program.Entries.Count() && starts.Count())
            protectedBlock[0] = 1;
        for (const auto& op : program.Code)
            if (op.Kind != I::Label)
                for (const auto& argument : op.Paramiters)
                {
                    const size_t target = labels.Find(argument.ParamiterText);
                    if (target != None)
                        ++incoming[blockOf[target]];
                }
        for (size_t block = 1; block < starts.Count(); ++block)
            if (!terminal(program.Code[starts[block] - 1]))
                ++incoming[block];
        Indices splice, removeBlock;
        splice.Resize(program.Code.Count());
        removeBlock.Resize(starts.Count());
        for (size_t pc = 0; pc < splice.Count(); ++pc)
            splice[pc] = None;
        size_t mergedBlocks = 0;
        // Select disjoint block pairs, so a long chain merges in batches rather
        // than rescanning the entire function for every individual block.
        for (size_t source = 0; source < starts.Count(); ++source)
        {
            if (used[source] || bodyStarts[source] == ends[source])
                continue;
            const size_t pc = ends[source] - 1;
            const auto& jump = program.Code[pc];
            if (jump.Kind != I::Jump || jump.Paramiters.Count() != 1)
                continue;
            const size_t label = labels.Find(jump.Paramiters[0].ParamiterText);
            if (label == None)
                continue;
            const size_t target = blockOf[label];
            if (target == source || used[target] || incoming[target] != 1 || protectedBlock[target] ||
                bodyStarts[target] == ends[target] || !terminal(program.Code[ends[target] - 1]))
                continue;
            used[source] = used[target] = 1;
            removeBlock[target] = 1;
            splice[pc] = target;
            ++mergedBlocks;
        }
        if (mergedBlocks)
        {
            AssemblyProgram merged = program;
            merged.Code.Clear();
            merged.Origins.Clear();
            merged.Operands.Clear();
            for (size_t pc = 0; pc < program.Code.Count(); ++pc)
            {
                if (removeBlock[blockOf[pc]])
                    continue;
                const size_t target = splice[pc];
                if (target == None)
                {
                    merged.Code.Add(program.Code[pc]);
                    merged.Origins.Add(program.Origins[pc]);
                    continue;
                }
                for (size_t body = bodyStarts[target]; body < ends[target]; ++body)
                {
                    merged.Code.Add(program.Code[body]);
                    merged.Origins.Add(program.Origins[body]);
                }
                stats.UnusedLabels += bodyStarts[target] - starts[target];
            }
            stats.BlocksInlined += mergedBlocks;
            stats.RedundantJumps += mergedBlocks;
            program = static_cast<AssemblyProgram&&>(merged);
            continue;
        }
        break;
    }
    if (!OptimizeMoves(program, stats.MovesRemoved, stats.ConstantsPropagated, error, context))
        return false;
    // Function identity supplies the default entry. Only keep its synthetic
    // label when a branch/callback actually refers to it; explicit entries stay.
    if (program.HasImplicitEntry && program.Entries.Count() == 1 && program.Code.Count() &&
        program.Code[0].Kind == I::Label && program.Code[0].Paramiters[0].ParamiterText.Equals(program.Entries[0]))
    {
        const auto& entry = program.Entries[0];
        bool referenced = false;
        for (const auto& op : program.Code)
            if (op.Kind != I::Label)
                for (const auto& parameter : op.Paramiters)
                    if (parameter.ParamiterText.Equals(entry))
                        referenced = true;
        if (!referenced)
        {
            Indices keep;
            keep.Resize(program.Code.Count());
            for (size_t i = 1; i < keep.Count(); ++i)
                keep[i] = 1;
            Compact(program, keep);
            program.Entries.Clear();
            program.Operands.Clear();
            ++stats.UnusedLabels;
        }
    }
    stats.After = program.Code.Count();
    input = static_cast<AssemblyProgram&&>(program);
    return true;
}

bool AssemblyOptimizer::OptimizeMoves(
    AssemblyProgram& input, size_t& removed, size_t& propagated, Text& error, const AssemblyValidator::Context* context)
{
    removed = propagated = 0;
    error.Clear();
    AssemblyProgram resolved = input;
    const auto validation =
        AssemblyValidator::ResolveAndValidate(resolved, context ? *context : AssemblyValidator::Context{});
    if (!validation.Success)
    {
        error = validation.Failure.Message;
        return false;
    }
    if (input.Code.Count() != input.Origins.Count())
    {
        error = Text("Instruction/source-map counts differ.");
        return false;
    }
    for (const auto& instruction : input.Code)
    {
        auto copy = instruction;
        unsigned long long minimum = 0, maximum = 0;
        if (!copy.GetExpectedParamiterCount(minimum, maximum) || copy.Paramiters.Count() < minimum ||
            copy.Paramiters.Count() > maximum)
        {
            error = Text("Malformed instruction in move optimizer.");
            return false;
        }
    }
    struct Value
    {
        size_t Id = 0;
        bool Literal = false;
        I::Paramiter Constant;
    };
    Value values[100];
    size_t serial = 100;
    const auto reset = [&]()
    {
        for (size_t r = 0; r < 100; ++r)
        {
            values[r].Id = r + 1;
            values[r].Literal = false;
        }
        serial = 100;
    };
    const auto number = [](const Text& text) -> size_t
    {
        if (!AssemblyRegister::HasSyntax(text))
            return None;
        size_t r = 0;
        for (size_t i = 1; i < text.Length(); ++i)
        {
            if (r > 99)
                return None;
            r = r * 10 + static_cast<size_t>(text[i] - '0');
        }
        return r < 100 ? r : None;
    };
    const auto scalar = [](const Text& text) -> bool
    {
        if (!Immediate(text))
            return false;
        for (const auto& token : Tokenizer::Tokenize(text))
            if (token.kind == Tokenizer::Token::String)
                return false;
        return true;
    };
    const auto equal = [](const I::Paramiter& a, const I::Paramiter& b) -> bool
    {
        return a.ParamiterText.Equals(b.ParamiterText) && a.DefincionType.Type == b.DefincionType.Type &&
               a.DefincionType.Name.Equals(b.DefincionType.Name) &&
               a.DefincionType.ArrayShape.Equals(b.DefincionType.ArrayShape) &&
               a.DefincionType.SymbolId == b.DefincionType.SymbolId;
    };
    AssemblyProgram program = resolved;
    Indices keep;
    keep.Resize(program.Code.Count());
    reset();
    for (size_t i = 0; i < program.Code.Count(); ++i)
    {
        keep[i] = 1;
        auto& op = program.Code[i];
        if (op.Kind == I::Move)
        {
            const size_t destination = number(op.Paramiters[0].ParamiterText),
                         source = number(op.Paramiters[1].ParamiterText);
            if (destination == None)
            {
                reset();
                continue;
            }
            if (source == destination)
            {
                keep[i] = 0;
                ++removed;
                continue;
            }
            Value value;
            if (source != None)
            {
                value = values[source];
                if (values[destination].Id == value.Id || (value.Literal && values[destination].Literal &&
                                                           equal(value.Constant, values[destination].Constant)))
                {
                    keep[i] = 0;
                    ++removed;
                    continue;
                }
                if (value.Literal)
                {
                    op.Paramiters[1].ParamiterText = value.Constant.ParamiterText;
                    ++propagated;
                }
            }
            else
            {
                value.Id = ++serial;
                value.Literal = scalar(op.Paramiters[1].ParamiterText);
                if (value.Literal)
                {
                    value.Constant = op.Paramiters[1];
                    if (values[destination].Literal && equal(value.Constant, values[destination].Constant))
                    {
                        keep[i] = 0;
                        ++removed;
                        continue;
                    }
                }
            }
            values[destination] = static_cast<Value&&>(value);
            continue;
        }
        size_t output = 0;
        switch (op.Kind)
        {
        case I::Load:
        case I::Add:
        case I::Subtract:
        case I::Divide:
        case I::Multiply:
        case I::Remainder:
        case I::Min:
        case I::Max:
        case I::Nearest:
        case I::Copysign:
        case I::Ceil:
        case I::Floor:
        case I::Truncate:
        case I::Absolute:
        case I::Negation:
        case I::Sqrt:
        case I::Equal:
        case I::NotEqual:
        case I::GreaterThan:
        case I::LessThan:
        case I::GreaterThanEqual:
        case I::LessThanEqual:
        case I::And:
        case I::Or:
        case I::XOr:
        case I::LeftShift:
        case I::RightShift:
            break;
        case I::Select:
        case I::Cast:
        case I::ReinterpretCast:
            output = 1;
            break;
        default:
            reset();
            continue; // Includes calls, yield, memory effects and all block boundaries.
        }
        const size_t destination = number(op.Paramiters[output].ParamiterText);
        if (destination == None)
            reset();
        else
        {
            values[destination].Id = ++serial;
            values[destination].Literal = false;
        }
    }
    // A move overwritten before any read has no effect, even when its value is
    // different. Keep every register live at block boundaries and function exit.
    // Other operations are barriers here; this does not discard loads or effects.
    bool needed[100], exposed[100] = {};
    for (auto& value : needed)
        value = true;
    // Unknown reference arguments may escape into host storage. A later call
    // could observe any register previously exposed to a call, even indirectly.
    for (const auto& op : program.Code)
        if (op.Kind == I::Call)
            for (size_t p = 1; p < op.Paramiters.Count(); ++p)
            {
                const size_t r = number(op.Paramiters[p].ParamiterText);
                if (r != None)
                    exposed[r] = true;
            }
    for (size_t n = program.Code.Count(); n > 0; --n)
    {
        const size_t i = n - 1;
        if (!keep[i])
            continue;
        const auto& op = program.Code[i];
        // A non-inlined call owns its register bank. All passed operands may be
        // read (unknown directions stay conservative); no implicit parent-bank
        // reads exist. Do not assume the call writes any argument/register.
        if (op.Kind == I::Call)
        {
            for (size_t r = 0; r < 100; ++r)
                if (exposed[r])
                    needed[r] = true;
            continue;
        }
        if (op.Kind != I::Move)
        {
            for (auto& value : needed)
                value = true;
            continue;
        }
        const size_t destination = number(op.Paramiters[0].ParamiterText);
        if (destination == None)
        {
            for (auto& value : needed)
                value = true;
            continue;
        }
        if (!needed[destination])
        {
            keep[i] = 0;
            ++removed;
            continue;
        }
        needed[destination] = false;
        const size_t source = number(op.Paramiters[1].ParamiterText);
        if (source != None)
            needed[source] = true;
    }
    if (removed)
        Compact(program, keep);
    if (removed || propagated)
    {
        program.Operands.Clear();
        input = static_cast<AssemblyProgram&&>(program);
    }
    return true;
}

bool AssemblyOptimizer::InlineAccessors(AssemblyProgram& input,
                                        const Accessors& accessors,
                                        size_t& inlined,
                                        Text& error)
{
    inlined = 0;
    error.Clear();
    if (input.Code.Count() != input.Origins.Count())
    {
        error.Assign("Instruction/source-map counts differ.");
        return false;
    }
    if (!input.Receiver.Length())
        return true;
    for (size_t i = 0; i < accessors.Count(); ++i)
        for (size_t j = 0; j < i; ++j)
            if (accessors[i].Symbol.Equals(accessors[j].Symbol) && accessors[i].Receiver.Equals(accessors[j].Receiver))
            {
                error.Assign("Ambiguous bound accessor symbol.");
                return false;
            }
    bool used[100] = {};
    for (const auto& op : input.Code)
        if (op.Kind != I::Label)
            for (const auto& param : op.Paramiters)
                if (AssemblyRegister::HasSyntax(param.ParamiterText))
                {
                    unsigned number = 0;
                    for (size_t i = 1; i < param.ParamiterText.Length() && number < 100; ++i)
                        number = number * 10 + static_cast<unsigned>(param.ParamiterText[i] - '0');
                    if (number < 100)
                        used[number] = true;
                }
    unsigned available = 0;
    while (available < 100 && used[available])
        ++available;
    if (available == 100)
        return true; // Keep calls instead of clobbering a live bank.
    char name[16];
    snprintf(name, sizeof(name), "r%u", available);
    const Text scratch(name);
    AssemblyProgram result = input;
    result.Operands.Clear();
    result.Code.Clear();
    result.Origins.Clear();
    size_t count = 0;
    for (size_t i = 0; i < input.Code.Count(); ++i)
    {
        const auto& call = input.Code[i];
        bool replaced = false;
        if (call.Kind == I::Call && call.Paramiters.Count() == 2)
            for (const auto& accessor : accessors)
            {
                if (!accessor.Symbol.Equals(call.Paramiters[0].ParamiterText) ||
                    !accessor.Receiver.Equals(input.Receiver) || !accessor.Storage.Length() ||
                    Immediate(accessor.Storage) || AssemblyRegister::HasSyntax(accessor.Storage))
                    continue;
                const auto& body = accessor.Body;
                if (body.Code.Count() != body.Origins.Count() || body.Slots.Count() != 1 || body.ExecOutputs.Count() ||
                    body.Entries.Count() > 1 || (!accessor.Getter && !accessor.Writable))
                    continue;
                const auto& value = body.Slots[0];
                if (!value.Type.IsCoreValue() || (accessor.Getter && value.IsReference) ||
                    (accessor.Getter ? !value.IsOutput || value.IsInput : !value.IsInput || value.IsOutput))
                    continue;
                Indices instructions;
                bool bodyStarted = false, extraEntry = false;
                for (size_t p = 0; p < body.Code.Count(); ++p)
                {
                    if (body.Code[p].Kind == I::Label)
                    {
                        if (bodyStarted)
                            extraEntry = true;
                    }
                    else
                    {
                        bodyStarted = true;
                        instructions.Add(p);
                    }
                }
                if (extraEntry || instructions.Count() != 3)
                    continue;
                const auto& load = body.Code[instructions[0]];
                const auto& store = body.Code[instructions[1]];
                const auto& ret = body.Code[instructions[2]];
                if (load.Kind != I::Load || store.Kind != I::Store || ret.Kind != I::Return ||
                    load.Paramiters.Count() != 2 || store.Paramiters.Count() != 2 || ret.Paramiters.Count() ||
                    !AssemblyRegister::HasSyntax(load.Paramiters[0].ParamiterText) ||
                    !load.Paramiters[0].ParamiterText.Equals(store.Paramiters[0].ParamiterText))
                    continue;
                if (accessor.Getter ? !load.Paramiters[1].ParamiterText.Equals(accessor.Storage) ||
                                          !store.Paramiters[1].ParamiterText.Equals(value.Name)
                                    : !load.Paramiters[1].ParamiterText.Equals(value.Name) ||
                                          !store.Paramiters[1].ParamiterText.Equals(accessor.Storage))
                    continue;
                const auto& actual = call.Paramiters[1].ParamiterText;
                if (accessor.Getter && Immediate(actual))
                {
                    error.Assign("Accessor output requires writable storage.");
                    return false;
                }
                for (const auto& slot : input.Slots)
                    if (slot.Name.Equals(accessor.Getter ? actual : accessor.Storage) && slot.IsReadOnly)
                    {
                        error.Assign("Accessor write targets readonly storage.");
                        return false;
                    }
                for (const auto& slot : input.Slots)
                    if (slot.Name.Equals(actual) && (!slot.Type.Name.Equals(value.Type.Name) ||
                                                     !slot.Type.ArrayShape.Equals(value.Type.ArrayShape)))
                    {
                        error.Assign("Accessor value type differs from its bound argument.");
                        return false;
                    }
                I read = load, write = store;
                read.Paramiters[0].ParamiterText = scratch;
                read.Paramiters[1].ParamiterText = accessor.Getter ? accessor.Storage : actual;
                if (!accessor.Getter && (Immediate(actual) || AssemblyRegister::HasSyntax(actual)))
                    read.Kind = I::Move;
                write.Paramiters[0].ParamiterText = scratch;
                write.Paramiters[1].ParamiterText = accessor.Getter ? actual : accessor.Storage;
                if (accessor.Getter && AssemblyRegister::HasSyntax(actual))
                {
                    write.Kind = I::Move;
                    write.Paramiters[0].ParamiterText = actual;
                    write.Paramiters[1].ParamiterText = scratch;
                }
                auto readOrigin = input.Origins[i], writeOrigin = input.Origins[i];
                readOrigin.Node = writeOrigin.Node = accessor.Symbol;
                readOrigin.Line = body.Origins[instructions[0]].Line;
                writeOrigin.Line = body.Origins[instructions[1]].Line;
                result.Code.Add(read);
                result.Origins.Add(readOrigin);
                result.Code.Add(write);
                result.Origins.Add(writeOrigin);
                ++count;
                replaced = true;
                break;
            }
        if (!replaced)
        {
            result.Code.Add(call);
            result.Origins.Add(input.Origins[i]);
        }
    }
    input = static_cast<AssemblyProgram&&>(result);
    inlined = count;
    return true;
}
