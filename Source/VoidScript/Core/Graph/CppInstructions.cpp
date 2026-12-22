#include "Internal/CppBackend.h"

auto CppGenerator::Backend::EmitCall(const I& op, const State& state, Text& body) -> bool
{
    const auto target = FindCall(*Current, op.Paramiters[0].ParamiterText, op.Paramiters[0].CallableDeclaration);
    const auto* decl = CallDeclaration(op);
    if (!decl)
        return Fail("Call has no resolved declaration.");
    const VE_Reflect::Function* native = nullptr;
    if (target == None || Module.Functions[target].IsExternal)
    {
        const auto* callee = Callee(op);
        if (!callee || !Options.Native)
            return Fail("Native call requires a compiler-reflected C++ binding.");
        native = Options.Native(Options.Context, *callee, Error);
        if (!native)
            return false;
        for (const auto& layer : native->Result.Layers)
            if (layer.Type == VE_Reflect::Kind::LValueReference || layer.Type == VE_Reflect::Kind::RValueReference)
            {
                bool alias = false;
                if (layer.Type == VE_Reflect::Kind::LValueReference && op.Paramiters.Count())
                    for (const auto& slot : Current->Slots)
                        alias = alias || (slot.IsReference && slot.Type.NativeSymbol &&
                            slot.Name.Equals(op.Paramiters[op.Paramiters.Count() - 1].ParamiterText));
                if (!alias)
                    return Fail("Native reference return requires an addressable alias destination.");
            }

        if (native->Kind != VE_Reflect::FunctionKind::Free && native->Kind != VE_Reflect::FunctionKind::Method &&
            native->Kind != VE_Reflect::FunctionKind::Constructor)
            return Fail("Unsupported native call category.");
        if (native->Source.File && *native->Source.File)
        {
            Text include("#include \"");
            for (const char* c = native->Source.File; *c; ++c)
            {
                const char v = *c == '\\' ? '/' : *c;
                include.Append(&v, 1);
            }
            include.Append("\"\n");
            bool known = false;
            for (const auto& h : Headers)
                if (h.Equals(include))
                    known = true;
            if (!known)
                Headers.Add(include);
        }
    }
    Text args, methodReceiver, methodName, afterCall;
    size_t outIndex = None;
    bool comma = false;
    size_t firstArgument = 1;
    bool graphNativeReceiver = false;
    const bool nativeMethod =
        native && native->Kind == VE_Reflect::FunctionKind::Method && !(native->Flags & VE_Reflect::Static);
    if (nativeMethod)
    {
        const bool result = native->Result.Layers.Count && native->Result.Layers[0].Type != VE_Reflect::Kind::Void;
        if (op.Paramiters.Count() != native->Parameters.Count + (result ? 1 : 0) + 2)
            return Fail("Native member C++ lowering requires an explicit native receiver operand.");
        firstArgument = 2;
        const auto* nativeBinding = Callee(op);
        graphNativeReceiver = nativeBinding && nativeBinding->HasReceiver;
        const auto* receiverPin = decl->GetPin(0);
        if (graphNativeReceiver)
        {
            const Text receiverOwner = op.Paramiters[1].ParamiterText.Equals(Text("this"))
                                           ? Current->Owner
                                           : Resolve(StorageType(op.Paramiters[1])).Name;
            if (!NativeBase(receiverOwner, native->Owner))
            {
                Text detail("Native member receiver ");
                detail.Append(receiverOwner);
                detail.Append(" does not inherit ");
                detail.Append(native->Owner);
                if (const auto* r = Container(receiverOwner))
                {
                    detail.Append("; bases:");
                    for (const auto& b : r->Bases)
                    {
                        detail.Append(" ");
                        detail.Append(b.Name);
                        const auto* parent = Container(b.Name);
                        if (parent)
                        {
                            detail.Append(" native=");
                            detail.Append(NativeName(parent->Declaration));
                            for (const auto& a : parent->Declaration->NativeBases)
                            {
                                detail.Append("/");
                                detail.Append(a);
                            }
                        }
                    }
                }
                return Fail(detail.CStr());
            }
            methodReceiver = Text("static_cast<");
            if (native->Flags & VE_Reflect::ConstMethod)
                methodReceiver.Append("const ");
            methodReceiver.Append("::");
            methodReceiver.Append(native->Owner);
            methodReceiver.Append("*>(vs_graph_get(");
            methodReceiver.Append(op.Paramiters[1].ParamiterText.Equals(Text("this"))
                                      ? ReceiverObject()
                                      : Operand(op.Paramiters[1], state));
            methodReceiver.Append("))");
        }
        else if (receiverPin && receiverPin->DeclaredType.NativeSymbol)
        {
            methodReceiver = Text("(");
            methodReceiver.Append(Operand(op.Paramiters[1], state));
            methodReceiver.Append(")");
        }
        else
        {
            methodReceiver = Text("static_cast<");
            if (native->Flags & VE_Reflect::ConstMethod)
                methodReceiver.Append("const ");
            methodReceiver.Append("::");
            methodReceiver.Append(native->Owner);
            methodReceiver.Append("*>(");
            methodReceiver.Append(Operand(op.Paramiters[1], state));
            methodReceiver.Append(")");
        }
    }
    if (!native && Module.Functions[target].ReceiverType.Length())
    {
        const auto* binding = Callee(op);
        if ((binding && !binding->HasReceiver) || op.Paramiters.Count() < 2)
            return Fail("Graph member call has no explicit receiver operand.");
        firstArgument = 2;
        const bool own = op.Paramiters[1].ParamiterText.Equals(Text("this"));
        if (own && EmitInstanceBody && GraphConstructor(*Current) &&
            GraphConstructor(Programs[target]) && !NativeConstructor(Programs[target]))
        {
            methodReceiver = Text("this");
            methodName = Text("__ve_");
            methodName.Append(MemberNames[target]);
            methodName.Append("_body");
        }
        else
        {
            methodReceiver = own && EmitInstanceBody ? Text("this") : Operand(op.Paramiters[1], state);
        }
    }
    for (size_t i = firstArgument; i < op.Paramiters.Count(); ++i)
    {
        const size_t pinIndex = native && !graphNativeReceiver ? i - 1 : i - firstArgument;
        if (pinIndex >= decl->Pins.Count())
            return Fail("Call signature parameter count mismatch.");
        const auto* pin = decl->GetPin(pinIndex);
        const bool output = pin->Flow == VariableDeclaration::Direction::Out;
        if (Exec(pin->DeclaredType) && !output)
            continue;
        if (native && output && i - firstArgument >= native->Parameters.Count)
        {
            outIndex = i;
            continue;
        }
        if (comma)
            args.Append(", ");
        comma = true;
        size_t booleanRegister = 0;
        if (native && Resolve(pin->DeclaredType).Type == K::Enum &&
            AssemblyRegister::TryParse(op.Paramiters[i].ParamiterText, booleanRegister))
        {
            const auto type = Type(pin->DeclaredType);
            const auto value = Cast(type.CStr(), Operand(op.Paramiters[i], state));
            if (pin->IsReference)
            {
                Text temporary("vs_enum_call_");
                temporary.Append(Number(PC));
                temporary.Append("_");
                temporary.Append(Number(i));
                body.Append("    ");
                body.Append(type);
                body.Append(" ");
                body.Append(temporary);
                body.Append(" = ");
                body.Append(value);
                body.Append(";\n");
                args.Append(temporary);
                if (!pin->IsConst)
                {
                    afterCall.Append("    ");
                    afterCall.Append(Reg(booleanRegister, RegisterKind(Resolve(pin->DeclaredType))));
                    afterCall.Append(" = ");
                    afterCall.Append(Cast(ScalarName(RegisterKind(Resolve(pin->DeclaredType))), temporary));
                    afterCall.Append(";\n");
                }
            }
            else
                args.Append(value);
        }
        else if (Resolve(pin->DeclaredType).Type == K::Boolean && (output || (pin->IsReference && !pin->IsConst)) &&
                 AssemblyRegister::TryParse(op.Paramiters[i].ParamiterText, booleanRegister))
        {
            Text temporary("vs_bool_call_");
            temporary.Append(Number(PC));
            temporary.Append("_");
            temporary.Append(Number(i));
            body.Append("    bool ");
            body.Append(temporary);
            body.Append(" = ");
            body.Append(output ? Text("false") : Operand(op.Paramiters[i], state));
            body.Append(";\n");
            args.Append(temporary);
            afterCall.Append("    ");
            afterCall.Append(Reg(booleanRegister, K::SignedInt));
            afterCall.Append(" = ");
            afterCall.Append(temporary);
            afterCall.Append(" ? 1 : 0;\n");
        }
        else if (!native && Resolve(pin->DeclaredType).Type == K::Bit &&
                 (output || pin->IsReference) && AssemblyRegister::TryParse(op.Paramiters[i].ParamiterText, booleanRegister))
        {
            const auto type = Resolve(pin->DeclaredType);
            if (type.PackedBitCount() > 64)
                return Fail("Packed bit arrays cannot be passed in a register.");
            Text temporary("vs_bit_call_");
            temporary.Append(Number(PC));
            temporary.Append("_");
            temporary.Append(Number(i));
            body.Append("    ");
            body.Append(Type(type));
            body.Append(" ");
            body.Append(temporary);
            body.Append(" = ");
            body.Append(output ? Text("{}") : Operand(op.Paramiters[i], state));
            body.Append(";\n");
            args.Append(temporary);
            if (!pin->IsConst)
            {
                afterCall.Append("    ");
                afterCall.Append(Reg(booleanRegister, type.PackedBitCarrier()));
                afterCall.Append(" = ");
                afterCall.Append(temporary);
                afterCall.Append(";\n");
            }
        }
        else if (!native && pin->DeclaredType.Format && pin->DeclaredType.IsArray() &&
                 StorageType(op.Paramiters[i]).IsArray() && !StorageType(op.Paramiters[i]).Format)
        {
            if (output || !pin->IsConst)
                return Fail("Inline array descriptor arguments must be readonly.");
            args.Append("VoidScriptRuntime::BorrowedFormatArray<");
            args.Append(Type(pin->DeclaredType));
            args.Append(">(");
            args.Append(Operand(op.Paramiters[i], state));
            args.Append(")");
        }
        else if (native && (native->Flags & VE_Reflect::DelegateEvent) && Resolve(pin->DeclaredType).Type == K::Pointer && i - firstArgument < native->Parameters.Count)
        {
            args.Append("static_cast<"); args.Append(native->Parameters[i-firstArgument].Type.Canonical); args.Append(">(");
            args.Append(Operand(op.Paramiters[i],state)); args.Append(")");
        }
        else
            args.Append(
                Operand(op.Paramiters[i], state, output, Normalize(RegisterKind(Resolve(pin->DeclaredType)))).CStr());
    }
    body.Append("    ");
    if (native && (native->Flags & VE_Reflect::DelegateBinding))
    {
        const Text name(native->Name);
        if (!nativeMethod || name.Length() <= 4 || !name.Substring(0, 4).Equals(Text("Bind")))
            return Fail("Invalid reflected delegate binding.");
        NeedsCallbacks = true;
        body.Append(methodReceiver);
        body.Append(!graphNativeReceiver && decl->GetPin(0) && decl->GetPin(0)->DeclaredType.NativeSymbol ? "." : "->");
        body.Append(name.Substring(4));
        body.Append(".Bind([callback=VE_Reflect::Callback(");
        body.Append(args);
        body.Append(")](auto&&... values){callback.InvokeValues(values...);});\n");
        return !Error.Length();
    }
    bool construct = false, enumResult = false;
    if (native && outIndex != None)
    {
        for (const auto& slot : Current->Slots)
            if (slot.Type.NativeSymbol && slot.Type.Type != K::Enum &&
                slot.Name.Equals(op.Paramiters[outIndex].ParamiterText))
            {
                body.Append(Name(slot.Name).CStr());
                body.Append(slot.IsReference ? ".Bind(" : ".Construct(");
                construct = true;
                break;
            }
        if (!construct)
        {
            const auto* pin = decl->GetPin(outIndex - (graphNativeReceiver ? 2 : 1));
            body.Append(
                Operand(op.Paramiters[outIndex], state, true, Normalize(RegisterKind(Resolve(pin->DeclaredType))))
                    .CStr());
            body.Append(" = ");
        }
    }
    size_t enumRegister;
    if (native && outIndex != None && !construct && native->Result.Layers.Count &&
        native->Result.Layers[0].Type == VE_Reflect::Kind::Enum &&
        AssemblyRegister::TryParse(op.Paramiters[outIndex].ParamiterText, enumRegister))
    {
        enumResult = true;
        body.Append("static_cast<");
        body.Append(
            ScalarName(RegisterKind(Resolve(decl->GetPin(outIndex - (graphNativeReceiver ? 2 : 1))->DeclaredType))));
        body.Append(">(");
    }
    if (nativeMethod)
    {
        body.Append(methodReceiver);
        body.Append(!graphNativeReceiver && decl->GetPin(0) && decl->GetPin(0)->DeclaredType.NativeSymbol ? "." : "->");
        body.Append(native->Name);
    }
    else if (native)
    {
        body.Append("::");
        body.Append(native->Kind == VE_Reflect::FunctionKind::Constructor ? native->Owner : native->QualifiedName);
    }
    else if (methodReceiver.Length())
    {
        if (!methodReceiver.Equals(Text("this")))
            body.Append("(");
        body.Append(methodReceiver);
        if (!methodReceiver.Equals(Text("this")))
            body.Append(")");
        body.Append(methodReceiver.Equals(Text("this")) ? "->" : ".");
        body.Append(methodName.IsEmpty() ? MemberNames[target] : methodName);
    }
    else
        body.Append(Names[target]);
    if (!native || !(native->Flags & VE_Reflect::StaticValueGetter))
    {
        body.Append("(");
        body.Append(args.CStr());
        body.Append(")");
    }
    if (construct || enumResult)
        body.Append(")");
    body.Append(";\n");
    body.Append(afterCall);
    return !Error.Length();
}

auto CppGenerator::Backend::Body(Text& output) -> bool
{

    if (Current->IsAsync)
        return Fail("Async C++ requires host task dispatch; it cannot be emitted as synchronous code.");
    if (Current->Target.Equals(Text("gpu")))
        return Fail("GPU-only node cannot be emitted as a CPU C++ function.");
    AssemblyLabelIndex labels(*Current);
    LabelNames = &labels;
    OperandOffsets.Clear();
    size_t offset = 0;
    for (const auto& op : Current->Code)
    {
        OperandOffsets.Add(offset);
        offset += op.Paramiters.Count();
    }
    OperandOffsets.Add(offset);
    if (offset != Current->Operands.Count())
        return Fail("Instruction/operand index counts differ.");
    VEUtils::Array<unsigned char> usedLabels;
    usedLabels.Resize(Current->Code.Count());
    for (const auto& op : Current->Code)
        if (op.Kind == I::Jump)
        {
            const auto target = Label(op.Paramiters[op.Paramiters.Count() - 1].ParamiterText);
            if (target != None)
                usedLabels[target] = 1;
        }
    if (!Analyze() || !PlanStorageAccess())
        return false;
    if (States[Current->Code.Count() - 1].Reachable)
    {
        const auto& end = Current->Code[Current->Code.Count() - 1];
        if (end.Kind != I::Return && end.Kind != I::Trap && !(end.Kind == I::Jump && end.Paramiters.Count() == 1))
        {
            PC = Current->Code.Count() - 1;
            return Fail("Reachable body falls off the end without ret/jump/trap (VASM MissingReturn).");
        }
    }
    if (NativeEntryPC)
        usedLabels[NativeEntryPC] = 1;
    PC = Current->Code.Count(); // Non-instruction lifecycle emission cannot use a region payload.
    if (Current->Declaration && !Current->Declaration->LiteralBaseField.IsEmpty())
        output.Append(LiteralBaseInitialization(*Current));
    Text body;
    if (GraphConstructor(*Current) && !EmitInstanceBody)
    {
        body.Append("    VoidScriptRuntime::GraphObjectStorage::Make(self);\n");
    }
    VEUtils::Array<size_t> instructionOffsets;
    instructionOffsets.Resize(Current->Code.Count() + 1);
    for (PC = 0; PC < Current->Code.Count(); ++PC)
    {
        instructionOffsets[PC] = body.Length();
        if (!States[PC].Reachable)
            continue;
        const auto& op = Current->Code[PC];
        const auto& state = States[PC];
        const auto after = Transfer(op, state);
        if (ReceiverAccess[PC] == 1)
        {
            body.Append("    __ve_receiver_data=vs_graph_get(");
            body.Append(ReceiverObject());
            body.Append(");\n");
        }
        if (op.Kind == I::Label)
        {
            if (usedLabels[PC])
            {
                body.Append(Name(op.Paramiters[0].ParamiterText).CStr());
                body.Append(":;\n");
            }
            continue;
        }
        if (op.Kind == I::Return)
        {
            body.Append("    return;\n");
            continue;
        }
        if (op.Kind == I::Trap)
        {
            body.Append("    abort();\n");
            continue;
        }
        if (op.Kind == I::DebugBreak)
        {
            body.Append("    VS_DEBUGBREAK();\n");
            continue;
        }
        if (op.Kind == I::Yield)
        {
            body.Append("    // synchronous yield: no operation\n");
            continue;
        }
        if (op.Kind == I::Call)
        {
            if (!EmitCall(op, state, body))
                return false;
            continue;
        }
        if (op.Kind == I::Jump || op.Kind == I::Link)
        {
            const auto& target = op.Paramiters[op.Paramiters.Count() - 1].ParamiterText;
            body.Append("    ");
            if (op.Kind == I::Jump && op.Paramiters.Count() == 2)
            {
                body.Append("if (");
                body.Append(Operand(op.Paramiters[0], state).CStr());
                body.Append(") { ");
            }
            if (Current->IsExecOutput(target))
            {
                bool found = false;
                for (const auto& p : Current->Parameters)
                    if (p.Name.Equals(target))
                    {
                        body.Append(ParameterName(p).CStr());
                        found = true;
                        break;
                    }
                if (!found)
                    return Fail("Unresolved exec callback.");
                body.Append("();");
                if (op.Kind == I::Jump)
                    body.Append(" return;");
            }
            else
            {
                if (op.Kind == I::Link)
                    return Fail("Local links must be expanded before C++ emission.");
                body.Append("goto ");
                body.Append(Name(target).CStr());
                body.Append(";");
            }
            if (op.Paramiters.Count() == 2)
                body.Append(" }");
            body.Append("\n");
            continue;
        }
        if (op.Kind == I::New || op.Kind == I::Free || op.Kind == I::Fill || op.Kind == I::Copy || op.Kind == I::Cast ||
            op.Kind == I::ReinterpretCast)
        {
            if (!EmitMemory(op, state, after, body))
                return false;
            continue;
        }
        if (op.Kind == I::Nearest || op.Kind == I::Select)
            return Fail("Selection instruction needs its defined native implementation.");
        size_t dest = (op.Kind == I::Store || op.Kind == I::Cast || op.Kind == I::ReinterpretCast) ? 1 : 0;
        const K result = Single(ValueType(op.Paramiters[dest], after));
        Text expression;
        if (op.Kind == I::Store)
            expression = Operand(op.Paramiters[0], state);
        else if (op.Kind == I::Move || op.Kind == I::Load)
        {
            expression = Operand(op.Paramiters[1], state);
            const auto type = StorageType(op.Paramiters[1]);
            const size_t width = type.PackedBitCount();
            if (op.Paramiters[1].IsBitField && width && width < 64)
            {
                Text masked("(static_cast<uint64_t>(");
                masked.Append(expression);
                masked.Append(") & UINT64_C(");
                masked.Append(Number((uint64_t(1) << width) - 1));
                masked.Append("))");
                expression = masked;
            }
            if (op.Kind == I::Load && (type.IsArray() || type.Type == K::Struct || type.PackedBitCount() > 64))
            {
                Text address("const_cast<void*>(static_cast<const void*>(&(");
                address.Append(expression.CStr());
                address.Append(")))");
                expression = address;
            }
        }
        else if (op.Kind == I::Cast || op.Kind == I::ReinterpretCast)
        {
            const auto value = Operand(op.Paramiters[0], state);
            const char* type = ScalarName(result);
            if (!type)
                return Fail("Cast destination has no concrete C++ scalar type.");
            if (op.Kind == I::Cast)
            {
                const K input = Single(ValueType(op.Paramiters[0], state));
                if (input == K::Pointer || result == K::Pointer)
                    return Fail(
                        "pointer requires an explicit ReinterpretCast; no numeric pointer conversion is implicit.");
                expression = Cast(type, value);
            }
            else
            {
                expression = Text("vs_bitcast<");
                expression.Append(type);
                expression.Append(">(");
                expression.Append(value.CStr());
                expression.Append(")");
            }
        }
        else
        {
            const auto a = Operand(op.Paramiters[1], state);
            const K input = Single(ValueType(op.Paramiters[1], state));
            const auto b = op.Paramiters.Count() > 2 ? Operand(op.Paramiters[2], state) : Text();
            const bool real = Floating(input);
            if (input == K::Pointer && (op.Kind == I::Add || op.Kind == I::Subtract))
            {
                const K offsetKind = Single(ValueType(op.Paramiters[2], state));
                TypeInfo offsetType;
                offsetType.Type = offsetKind;
                if (!offsetType.IsInteger())
                    return Fail("Address offsets must be integer byte counts.");
                if (offsetType.IsSignedInteger())
                {
                    body.Append("    if (");
                    body.Append(b);
                    body.Append(" < 0) abort();\n");
                }
                body.Append("    if (static_cast<uint64_t>(");
                body.Append(b);
                body.Append(op.Kind == I::Add ? ") > UINTPTR_MAX-reinterpret_cast<uintptr_t>("
                                              : ") > reinterpret_cast<uintptr_t>(");
                body.Append(a);
                body.Append(")) abort();\n");
                expression = Text("reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(");
                expression.Append(a);
                expression.Append(op.Kind == I::Add ? ")+static_cast<uintptr_t>(" : ")-static_cast<uintptr_t>(");
                expression.Append(b);
                expression.Append("))");
            }
            else
            {
                if (op.Paramiters.Count() > 2)
                {
                    const K right = Single(ValueType(op.Paramiters[2], state));
                    // The interpreter reads bool storage/registers as a 0/1 i32.
                    // Preserve that rule for comparisons and logical bit operations.
                    const bool logical = (op.Kind >= I::Equal && op.Kind <= I::LessThanEqual) || op.Kind == I::And ||
                                         op.Kind == I::Or || op.Kind == I::XOr;
                    const bool boolInt = logical && ((input == K::Boolean && right == K::SignedInt) ||
                                                     (input == K::SignedInt && right == K::Boolean));
                    if (input != right && !boolInt)
                        return Fail("Arithmetic operands have different types; insert an explicit Cast node.");
                }
                if (input == K::Pointer && op.Kind != I::Equal && op.Kind != I::NotEqual)
                    return Fail("pointer supports copying and equality, not numeric arithmetic.");
                switch (op.Kind)
                {
                case I::Add:
                case I::Subtract:
                case I::Multiply:
                    expression = Binary(real ? a : Cast("uint64_t", Cast(Unsigned(input), a)),
                                        op.Kind == I::Add        ? " + "
                                        : op.Kind == I::Subtract ? " - "
                                                                 : " * ",
                                        real ? b : Cast("uint64_t", Cast(Unsigned(input), b)));
                    break;
                case I::Divide:
                    expression = Binary(a, " / ", b);
                    break;
                case I::Remainder:
                    if (real)
                    {
                        expression = Text("fmod(");
                        expression.Append(a.CStr());
                        expression.Append(", ");
                        expression.Append(b.CStr());
                        expression.Append(")");
                    }
                    else
                        expression = Binary(a, " % ", b);
                    break;
                case I::And:
                    expression = Binary(a, " & ", b);
                    break;
                case I::Or:
                    expression = Binary(a, " | ", b);
                    break;
                case I::XOr:
                    expression = Binary(a, " ^ ", b);
                    break;
                case I::LeftShift:
                case I::RightShift:
                {
                    const auto shift = Binary(Cast("uint64_t", b),
                                              " % ",
                                              Text(input == K::SignedLong || input == K::UnsignedLong     ? "64"
                                                   : input == K::SignedByte || input == K::UnsignedByte   ? "8"
                                                   : input == K::SignedShort || input == K::UnsignedShort ? "16"
                                                                                                          : "32"));
                    expression = Binary(op.Kind == I::LeftShift ? Cast(Unsigned(input), a) : a,
                                        op.Kind == I::LeftShift ? " << " : " >> ",
                                        shift);
                    break;
                }
                case I::Equal:
                    expression = Binary(a, " == ", b);
                    break;
                case I::NotEqual:
                    expression = Binary(a, " != ", b);
                    break;
                case I::LessThan:
                    expression = Binary(a, " < ", b);
                    break;
                case I::GreaterThan:
                    expression = Binary(a, " > ", b);
                    break;
                case I::LessThanEqual:
                    expression = Binary(a, " <= ", b);
                    break;
                case I::GreaterThanEqual:
                    expression = Binary(a, " >= ", b);
                    break;
                case I::Min:
                case I::Max:
                    if (real)
                    {
                        expression = Text(op.Kind == I::Min ? "vs_min(" : "vs_max(");
                        expression.Append(a.CStr());
                        expression.Append(", ");
                        expression.Append(b.CStr());
                        expression.Append(")");
                    }
                    else
                    {
                        expression = Text("(");
                        expression.Append(Binary(a, op.Kind == I::Min ? " < " : " > ", b).CStr());
                        expression.Append(" ? ");
                        expression.Append(a.CStr());
                        expression.Append(" : ");
                        expression.Append(b.CStr());
                        expression.Append(")");
                    }
                    break;
                case I::Negation:
                    expression = Binary(Text("0"), " - ", real ? a : Cast(Unsigned(input), a));
                    break;
                case I::Absolute:
                    if (real)
                    {
                        expression = Text("fabs(");
                        expression.Append(a.CStr());
                        expression.Append(")");
                    }
                    else
                    {
                        expression = Text("(");
                        expression.Append(a.CStr());
                        expression.Append(" < 0 ? ");
                        expression.Append(Binary(Text("0"), " - ", Cast(Unsigned(input), a)).CStr());
                        expression.Append(" : ");
                        expression.Append(a.CStr());
                        expression.Append(")");
                    }
                    break;
                case I::Sqrt:
                case I::Floor:
                case I::Ceil:
                case I::Truncate:
                case I::Copysign:
                    expression = Text(op.Kind == I::Sqrt       ? "sqrt("
                                      : op.Kind == I::Floor    ? "floor("
                                      : op.Kind == I::Ceil     ? "ceil("
                                      : op.Kind == I::Truncate ? "trunc("
                                                               : "copysign(");
                    expression.Append(a.CStr());
                    if (op.Kind == I::Copysign)
                    {
                        expression.Append(", ");
                        expression.Append(b.CStr());
                    }
                    expression.Append(")");
                    break;
                default:
                    return Fail("Unsupported instruction.");
                }
            }
        }
        if (op.Kind == I::Move || op.Kind == I::Load || op.Kind == I::Store)
        {
            const K source = Single(ValueType(op.Paramiters[op.Kind == I::Store ? 0 : 1], state));
            if (!(op.Kind == I::Load && (StorageType(op.Paramiters[1]).IsArray() || source == K::Struct ||
                                         source == K::Graph || source == K::Wildcard)) &&
                (source == K::Pointer) != (result == K::Pointer))
                return Fail("pointer has no implicit conversion to or from integers or other scalar types.");
        }
        PackedWordBit wordBit;
        const auto destination = Operand(op.Paramiters[dest], after, true, result, &wordBit);
        const size_t bitWidth = StorageType(op.Paramiters[dest]).PackedBitCount();
        if (!AssemblyRegister::HasSyntax(op.Paramiters[dest].ParamiterText) && bitWidth && bitWidth < 64)
        {
            Text packed("(static_cast<uint64_t>(");
            packed.Append(expression);
            packed.Append(") & UINT64_C(");
            packed.Append(Number((uint64_t(1) << bitWidth) - 1));
            packed.Append("))");
            expression = packed;
        }
        body.Append("    ");
        body.Append(destination.CStr());
        body.Append(" = ");
        if (!wordBit.Index.IsEmpty())
        {
            Text update("vs_update_word_bit(static_cast<uint64_t>(");
            update.Append(destination);
            update.Append("),");
            update.Append(wordBit.Index);
            update.Append(",");
            update.Append(expression);
            update.Append(")");
            body.Append(Cast(ScalarName(wordBit.Carrier), update));
        }
        else if (StorageType(op.Paramiters[dest]).Type == K::Enum &&
                 !AssemblyRegister::HasSyntax(op.Paramiters[dest].ParamiterText))
            body.Append(Cast(Type(StorageType(op.Paramiters[dest])).CStr(), expression));
        else if (const char* type = ScalarName(result))
            body.Append(Cast(type, expression).CStr());
        else
            body.Append(expression.CStr());
        body.Append(";\n");
        if (Error.Length())
            return false;
    }
    instructionOffsets[Current->Code.Count()] = body.Length();
    Text structured;
    const bool structuredBody = StructureBody(body, instructionOffsets, structured);
    if (structuredBody)
        body = static_cast<Text&&>(structured);
    else
    {
        if (Options.StructureControlFlow)
            ++UnstructuredFunctions;
        if (NativeEntryPC)
        {
            Text entered = body.Substring(0, instructionOffsets[0]);
            entered.Append("    goto ");
            entered.Append(Name(Current->Entries[0]));
            entered.Append(";\n");
            entered.Append(body.Substring(instructionOffsets[0]));
            body = static_cast<Text&&>(entered);
        }
    }
    for (const auto access : ReceiverAccess)
        if (access == 1)
        {
            output.Append("    ");
            output.Append(RecordName(Current->Owner));
            output.Append("::Data* __ve_receiver_data;\n");
            break;
        }
    for (size_t r = 0; r < 100; ++r)
        for (size_t t = 1; t < 32; ++t)
            if (Used[r][t])
            {
                output.Append("    ");
                output.Append(ScalarName(static_cast<K>(t)));
                output.Append(" ");
                output.Append(Reg(r, static_cast<K>(t)).CStr());
                output.Append(";\n");
            }
    for (const auto& slot : Current->Slots)
        if (!slot.IsInput && !slot.IsOutput && (!slot.Type.NativeSymbol || slot.Type.Type == K::Enum) &&
            (slot.IsAddressTaken || slot.Type.Type == K::Struct || slot.Type.Type == K::Enum ||
             slot.Type.Type == K::Graph || slot.Type.Type == K::Interface))
        {
            output.Append("    ");
            output.Append(Type(slot.Type).CStr());
            output.Append(" ");
            output.Append(Name(slot.Name).CStr());
            if (slot.Declaration && slot.Declaration->Construct)
            {
                AssemblyProgram::Field local;
                local.Owner = Current->Owner;
                local.Owner.Append(Current->Name);
                local.Name = slot.Name;
                local.Type = slot.Type;
                local.Declaration = slot.Declaration;
                output.Append(Initializer(local));
            }
            else if (slot.Declaration && slot.Declaration->HasDefault && slot.Declaration->Default &&
                     (slot.Type.Type == K::Bit || slot.Declaration->Default->IsArray ||
                      slot.Declaration->Default->IsGroup))
            {
                output.Append("=");
                output.Append(FormatInitializer(slot.Type, slot.Declaration->Default.Get()));
            }
            else
            {
                output.Append("=vs_default_value<");
                if (slot.IsReference && slot.IsReadOnly)
                output.Append("const ");
            output.Append(Type(slot.Type));
                output.Append(">(0)");
            }
            output.Append(";\n");
        }
    // Native record temporaries stay real typed storage, never a boxed register.
    for (const auto& slot : Current->Slots)
        if (!slot.IsInput && !slot.IsOutput && slot.Type.NativeSymbol && slot.Type.Type != K::Enum)
        {
            output.Append("    ");
            if (slot.Type.NativeSymbol)
                output.Append("vs_native_slot<");
            if (slot.IsReference && slot.IsReadOnly)
                output.Append("const ");
            output.Append(Type(slot.Type));
            if (slot.Type.NativeSymbol)
                output.Append(">");
            output.Append(" ");
            output.Append(Name(slot.Name));
            if (!slot.Type.NativeSymbol)
                output.Append("{}");
            output.Append(";\n");
        }
    if (Current->ReceiverType.Length() && !EmitInstanceBody && !strstr(body.CStr(), "self"))
        output.Append("    (void)self;\n");
    output.Append(body.CStr());
    return !Error.Length();
}
