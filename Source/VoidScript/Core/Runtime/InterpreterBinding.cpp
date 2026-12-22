#include "Internal/InterpreterState.h"
namespace VoidScriptRuntime
{
    Interpreter::Impl::~Impl()
    {
        ClearLocals();
        delete[] Code;
        delete[] Parameters;
        delete[] Cells;
    }

    auto Interpreter::Impl::Label(const Text& text) const -> size_t
    {
        for (size_t i = 0; i < Count; ++i)
            if (Program->Code[i].Kind == I::Label && Program->Code[i].Paramiters[0].ParamiterText.Equals(text))
                return i;
        return None;
    }

    auto Interpreter::Impl::ParseOperand(Operand& out, const I::Paramiter& p) -> bool
    {
        const Text& text = p.ParamiterText;
        if (p.IsIndirect || p.Operand == I::OperandKind::MemoryRange ||
            (p.Operand == I::OperandKind::Unresolved && I::ClassifySyntax(text) == I::SyntaxKind::MemoryRange))
        {
            if (!MemoryRange::Parse(text, out.Range))
                return Fail(ExecutionError::InvalidOperand);
            TypeInfo type = p.TypeResolved ? p.DefincionType : TypeInfo::FromName(out.Range.TypeName.CStr());
            MemoryLayout::Info layout;
            if (!MemoryLayout::Get(type, Host.Symbols, Program->Declaration, layout))
                return Fail(ExecutionError::InvalidType);
            if (Host.Symbols)
                out.Range.TypeName = FunctionLookup(*Host.Symbols, Program->Declaration).ResolveType(type).Name;
            out.Kind = p.IsIndirect ? OperandKind::Indirect : OperandKind::Range;
            out.GraphView = false;
            out.Alignment = layout.Alignment;
            out.Size = layout.Size;
            out.Hint = Interpreter::ScalarType(layout.Primitive);
            return true;
        }
        if (p.IsAddress)
        {
            const size_t cell = AddCell(p.AddressSource, false, false, false, false, &p.AddressType);
            if (cell == None)
                return false;
            out.Kind = OperandKind::Address;
            out.Index = cell;
            return true;
        }
        const size_t reg = AssemblyRegister::Parse(text);
        if (reg != None)
        {
            out.Kind = OperandKind::Reg;
            out.Index = reg;
            out.Hint = Interpreter::ScalarType(p.DefincionType);
            if (out.Hint == Scalar::Opaque)
                out.Hint = Scalar::Unset;
            return true;
        }
        if (text.Length() > 1 && text[0] == 'r' && text[1] >= '0' && text[1] <= '9')
        {
            bool digits = true;
            for (size_t i = 2; i < text.Length(); ++i)
                if (text[i] < '0' || text[i] > '9')
                    digits = false;
            if (digits)
                return Fail(ExecutionError::InvalidOperand);
        }
        if (text.Equals(Text("_")))
        {
            out.Kind = OperandKind::Discard;
            return true;
        }
        uint64_t enumBits;
        if (AssemblyValidator::TryEnumValue(p, enumBits))
        {
            out.Kind = OperandKind::Literal;
            out.Constant = {enumBits, Interpreter::ScalarType(p.DefincionType)};
            return true;
        }
        if (Literal(text.CStr(), out.Constant))
        {
            out.Kind = OperandKind::Literal;
            return true;
        }
        if (text.Length() >= 2 && text[0] == '[' && text[text.Length() - 1] == ']')
        {
            // Flat fixed-size payloads are useful for select and raw memory ops.
            // Nested aggregates are supplied as host storage with a known layout.
            size_t begin = 1, elements = 0, bytes = 0;
            Scalar kind = Scalar::Unset;
            out.Bytes = malloc(text.Length() * 8);
            if (!out.Bytes)
                return Fail(ExecutionError::OutOfMemory);
            for (size_t i = 1; i < text.Length(); ++i)
                if (text[i] == ',' || i == text.Length() - 1)
                {
                    Text item = text.Substring(begin, i - begin);
                    while (item.Length() && (item[0] == ' ' || item[0] == '\t'))
                        item = item.Substring(1, item.Length() - 1);
                    while (item.Length() && (item[item.Length() - 1] == ' ' || item[item.Length() - 1] == '\t'))
                        item = item.Substring(0, item.Length() - 1);
                    RegisterWord value;
                    if (!Literal(item.CStr(), value) || (kind != Scalar::Unset && kind != value.Type))
                        return Fail(ExecutionError::InvalidOperand);
                    kind = value.Type;
                    const size_t size = Interpreter::ScalarSize(kind);
                    memcpy(static_cast<unsigned char*>(out.Bytes) + bytes, &value.Bits, size);
                    bytes += size;
                    ++elements;
                    begin = i + 1;
                }
            if (!elements)
                return Fail(ExecutionError::InvalidOperand);
            out.Kind = OperandKind::Literal;
            out.Size = bytes;
            out.Hint = kind;
            return true;
        }
        if (Label(text) != None)
            return Fail(ExecutionError::LabelAsValue);
        // A type operand provides a zero-filled, fixed-size memory payload.
        TypeInfo builtin;
        if (TypeInfo::TryBuiltin(text.CStr(), builtin))
        {
            out.Constant = {0, Interpreter::ScalarType(builtin)};
            out.Kind = OperandKind::Literal;
            return true;
        }
        const size_t cell = AddCell(text, false, false, false, false, &p.DefincionType);
        if (cell == None)
            return false;
        out.Kind = OperandKind::Cell;
        out.Index = cell;
        const auto* type = Type(text);
        if (type && type->IsArray())
        {
            bool flat = true;
            for (size_t i = 1; i < type->ArrayShape.Length(); ++i)
                if (type->ArrayShape[i] == '[')
                    flat = false;
            if (flat)
            {
                TypeInfo element = *type;
                element.ArrayShape.Clear();
                out.Hint = Interpreter::ScalarType(element);
            }
        }
        return true;
    }

    auto Interpreter::Impl::ResolveSchemaSymbol(void* context, const Text& name, I::Paramiter& out) -> bool
    {
        auto& self = *static_cast<Impl*>(context);
        const CallParameter* parameters = nullptr;
        size_t count = 0;
        bool native = false;
        if (self.Bindings && self.Bindings->Describe(name.CStr(), parameters, count, native))
        {
            out.Operand = native ? I::OperandKind::Event : I::OperandKind::Node;
            out.TypeResolved = true;
            return true;
        }
        const size_t cell = self.FindCell(name);
        if (cell == None)
            return false;
        const auto& storage = self.Cells[cell].Storage;
        out.Operand = I::OperandKind::Variable;
        const auto* declared = self.Type(name);
        out.DefincionType = declared && declared->NativeSymbol ? *declared : ValueType(storage.Type);
        out.TypeResolved = out.DefincionType.NativeSymbol ||
                           (storage.Type != Scalar::Opaque && storage.Type != Scalar::Unset &&
                            (storage.Type != Scalar::Pointer || out.DefincionType.Type == TypeInfo::Kind::Pointer));
        out.IsReadOnly = storage.ReadOnly;
        return true;
    }

    auto Interpreter::Impl::ResolveSchemaSignature(
        void* context, const Text& name, size_t& count, size_t index, AssemblyValidator::CallParameter& out) -> bool
    {
        auto& self = *static_cast<Impl*>(context);
        const CallParameter* parameters = nullptr;
        bool native = false;
        if (!self.Bindings || !self.Bindings->Describe(name.CStr(), parameters, count, native))
            return false;
        if (index == None)
            return true;
        if (index >= count)
            return false;
        const auto& p = parameters[index];
        out.Type = p.AssemblyType ? *p.AssemblyType : ValueType(NativeScalar(p));
        out.Flow = p.SourceParameter
                       ? (p.SourceParameter->Flow == VariableDeclaration::Direction::Out ? I::Paramiter::Output
                                                                                         : I::Paramiter::Input)
                       : (p.Pass == Passing::Result || p.Pass == Passing::ReferenceResult ? I::Paramiter::Output
                                                                                          : I::Paramiter::Input);
        out.Reference = p.Pass == Passing::Reference || p.Pass == Passing::RValueReference;
        out.ReadOnly = !p.Writable;
        return out.Type.IsBuiltin() || out.Type.IsUserDefined() || out.Type.Name.Equals(Text("bool"));
    }

    auto Interpreter::Impl::Link(const AssemblyProgram& program,
                                 const InterpreterHost& host,
                                 const CallBindings* bindings) -> bool
    {
        if (program.IsDeferred || !AssemblyValidator::ValidateFinalStorage(program, host.Symbols && host.Symbols->GeneratedContext ? AssemblyValidator::Storage::NativeCpp : AssemblyValidator::Storage::Vasm).Success)
            return Fail(ExecutionError::InvalidOperand);
        SourceProgram = &program;
        Host = host;
        Bindings = bindings;
        Executable = program;
        AssemblyValidator::Context typeContext;
        typeContext.Symbols = Host.Symbols;
        typeContext.Scope = program.Declaration;
        if (!AssemblyValidator::ResolveTypes(Executable, typeContext).Success)
            return Fail(ExecutionError::InvalidType);
        if (!Executable.Origins.Count())
            Executable.Origins.Resize(Executable.Code.Count());
        Text expansionError;
        if (!AssemblyOptimizer::ExpandLinks(Executable, expansionError))
            return Fail(strstr(expansionError.CStr(), "Recursive link") ? ExecutionError::RecursiveExec
                                                                        : ExecutionError::InvalidInstruction);
        Program = &Executable;
        const auto& executable = Executable;
        Count = executable.Code.Count();
        if (!Count || (executable.Origins.Count() && executable.Origins.Count() != Count))
            return Fail(ExecutionError::InvalidInstruction);
        Code = new Op[Count];
        CellCapacity = executable.Parameters.Count() + executable.Slots.Count() + 1;
        for (const auto& op : executable.Code)
        {
            if (CellCapacity > SIZE_MAX - op.Paramiters.Count())
                return Fail(ExecutionError::OutOfMemory);
            CellCapacity += op.Paramiters.Count();
        }
        Cells = new Cell[CellCapacity];
        Parameters = new size_t[CellCapacity];
        for (PC = 0; PC < Count; ++PC)
        {
            auto op = executable.Code[PC];
            unsigned long long min = 0, max = 0;
            if (!op.GetExpectedParamiterCount(min, max) || op.Paramiters.Count() < min || op.Paramiters.Count() > max)
                return Fail(ExecutionError::InvalidInstruction);
            if (op.Kind == I::Label)
            {
                for (size_t j = 0; j < PC; ++j)
                    if (executable.Code[j].Kind == I::Label &&
                        executable.Code[j].Paramiters[0].ParamiterText.Equals(op.Paramiters[0].ParamiterText))
                        return Fail(ExecutionError::DuplicateLabel);
                if (AssemblyRegister::Parse(op.Paramiters[0].ParamiterText) != None)
                    return Fail(ExecutionError::InvalidOperand);
            }
        }
        for (const auto& p : executable.Parameters)
            if (!p.Type.Name.Equals(Text("exec")))
                if (AddCell(p.Name, true, p.IsOutput, p.IsReference, p.IsReadOnly) == None)
                    return false;
        if (!executable.Parameters.Count())
            for (const auto& s : executable.Slots)
                if ((s.IsInput || s.IsOutput) && !s.Type.Name.Equals(Text("exec")))
                    if (AddCell(s.Name, true, s.IsOutput, s.IsReference, s.IsReadOnly) == None)
                        return false;
        for (PC = 0; PC < Count; ++PC)
        {
            const auto& source = executable.Code[PC];
            auto& op = Code[PC];
            op.Kind = source.Kind;
            op.Count = source.Paramiters.Count();
            op.Args = new Operand[op.Count];
            if (op.Kind == I::Label)
                continue;
            for (size_t p = 0; p < op.Count; ++p)
            {
                const Text& text = source.Paramiters[p].ParamiterText;
                if (op.Kind == I::Call && p == 0)
                {
                    RegisterWord literal;
                    if (AssemblyRegister::Parse(text) != None || Literal(text.CStr(), literal) || Label(text) != None)
                        return Fail(ExecutionError::InvalidOperand, p);
                    continue;
                }
                const bool target = (op.Kind == I::Jump && p + 1 == op.Count) || op.Kind == I::Link;
                if (target)
                {
                    const size_t index = Label(text);
                    if (index != None)
                    {
                        op.Args[p].Kind = OperandKind::Label;
                        op.Args[p].Index = index;
                    }
                    else if ((op.Kind == I::Jump || op.Kind == I::Link) && executable.IsExecOutput(text))
                    {
                        if (!Host.Exec)
                            return Fail(ExecutionError::MissingExecHandler, p);
                        op.Args[p].Kind = OperandKind::Exec;
                    }
                    else
                        return Fail(ExecutionError::MissingLabel, p);
                    continue;
                }
                if (!ParseOperand(op.Args[p], source.Paramiters[p]))
                {
                    Error.Operand = p;
                    return false;
                }
            }
            const auto writable = [&](size_t p) -> bool
            {
                const auto kind = op.Args[p].Kind;
                return (kind == OperandKind::Reg || kind == OperandKind::Cell || kind == OperandKind::Discard) &&
                       !Storage(op.Args[p]).ReadOnly;
            };
            if (op.Kind == I::Call)
            {
                if (!Bindings)
                    return Fail(ExecutionError::NativeCall);
                op.Signature = new CallParameter[op.Count - 1];
                op.Addresses = new void*[op.Count - 1];
                LinkingCall = PC;
                LinkingArgument = 0;
                auto call = source;
                for (size_t p = 1; p < op.Count; ++p)
                    if (op.Args[p].Kind == OperandKind::Discard)
                        call.Paramiters[p].ParamiterText = Text("__vm_discard");
                if (!Bindings->Bind(call, ResolveCall, this, Host.NativeReceiver, op.Call, Error.Call))
                    return Fail(ExecutionError::NativeCall, Error.Call.Operand + 1);
                if (LinkingArgument != op.Count - 1)
                    return Fail(ExecutionError::InvalidOperand);
                continue;
            }
            if (op.Kind == I::Jump || op.Kind == I::Link || op.Kind == I::Return || op.Kind == I::Yield ||
                op.Kind == I::Trap || op.Kind == I::DebugBreak || op.Kind == I::Copy || op.Kind == I::Fill ||
                op.Kind == I::Free || op.Kind == I::Cast || op.Kind == I::ReinterpretCast)
                continue;
            size_t output = 0;
            if (op.Kind == I::Store || op.Kind == I::Select || op.Kind == I::Cast || op.Kind == I::ReinterpretCast)
                output = 1;
            if (!writable(output))
                return Fail(ExecutionError::ReadOnlyStorage, output);
            if (op.Kind == I::Load && op.Args[1].Kind != OperandKind::Cell && op.Args[1].Kind != OperandKind::Address)
                return Fail(ExecutionError::InvalidOperand, 1);
        }
        AssemblyProgram validated = executable;
        AssemblyValidator::Context context;
        context.Symbols = Host.Symbols;
        context.Scope = Program->Declaration;
        context.User = this;
        context.Symbol = ResolveSchemaSymbol;
        context.Signature = ResolveSchemaSignature;
        const auto checked = AssemblyValidator::ResolveAndValidate(validated, context);
        if (!checked.Success)
        {
            PC = checked.Failure.Instruction;
            return Fail(ExecutionError::InvalidOperand, checked.Failure.Operand);
        }
        ReceiverCell = FindCell(Text("this"));
        PC = 0;
        Error = {};
        return true;
    }

} // namespace VoidScriptRuntime
