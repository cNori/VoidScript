#include "Internal/CppBackend.h"
#ifdef VOIDSCRIPT_COMPILE_PROFILE
#include <time.h>
#define VS_CPP_PHASE(name)                                                                                             \
    do                                                                                                                 \
    {                                                                                                                  \
        clock_t now = clock();                                                                                         \
        fprintf(stderr, "CPP_PROFILE %s %.3f\n", name, double(now - phase) / CLOCKS_PER_SEC);                          \
        phase = now;                                                                                                   \
    } while (0)
#else
#define VS_CPP_PHASE(name) ((void)0)
#endif

auto CppGenerator::Backend::Fail(const char* message) -> bool
{
    if (!Error.Length())
    {
        Error = Text("C++ generation: ");
        if (Current)
        {
            Error.Append(Current->Owner.CStr());
            Error.Append(".");
            Error.Append(Current->Name.CStr());
            Error.Append(" at instruction ");
            Error.Append(Number(PC + 1).CStr());
            Error.Append(": ");
        }
        Error.Append(message);
        if (Current && PC < Current->Code.Count())
        {
            Error.Append(" [");
            auto instruction = Current->Code[PC];
            Error.Append(instruction.Generate());
            Error.Append("]");
        }
    }
    return false;
}

auto CppGenerator::Backend::FindCall(const AssemblyProgram& caller,
                                     const Text& symbol,
                                     const NodeDeclaration* resolved) const -> size_t
{
    if (!resolved)
        for (const auto& op : caller.Code)
            if (op.Kind == I::Call && op.Paramiters.Count() && op.Paramiters[0].ParamiterText.Equals(symbol) &&
                op.Paramiters[0].CallableDeclaration)
            {
                resolved = op.Paramiters[0].CallableDeclaration;
                break;
            }
    if (resolved)
        for (size_t n = 0; n < Module.Functions.Count(); ++n)
            if (Module.Functions[n].Declaration == resolved)
                return n;
    const AssemblyProgram::Callee* callee = nullptr;
    for (const auto& c : caller.Callees)
        if (c.Symbol.Equals(symbol) && (!resolved || c.Declaration == resolved))
        {
            callee = &c;
            break;
        }
    for (size_t i = 0; i < Module.Functions.Count(); ++i)
    {
        const auto& f = Module.Functions[i];
        if (callee && callee->Declaration == f.Declaration && callee->Owner.Equals(f.Owner))
            return i;
        if (!callee)
        {
            Text full = f.Owner;
            if (full.Length())
                full.Append(".");
            full.Append(f.Name.CStr());
            if (symbol.Equals(full))
                return i;
        }
    }
    return None;
}

auto CppGenerator::Backend::HasExports() const -> bool
{
    for (const auto& f : Module.Functions)
        if (f.IsExported)
            return true;
    return false;
}

auto CppGenerator::Backend::LibraryMode() const -> bool
{
    return Module.ProgramEntryOwner.IsEmpty() && !Options.Roots.Count();
}

auto CppGenerator::Backend::Select() -> bool
{
    Keep.Resize(Module.Functions.Count());
    Names.Resize(Module.Functions.Count());
    MemberNames.Resize(Module.Functions.Count());
    for (size_t i = 0; i < Keep.Count(); ++i)
    {
        const auto& f = Module.Functions[i];
        Text id = f.Owner;
        if (id.Length())
            id.Append(".");
        id.Append(f.Name.CStr());
        Names[i] = Name(id);
        if (f.ReceiverType.Length())
        {
            MemberNames[i] = Name(f.Name);
            Names[i] = RecordName(f.Owner);
            Names[i].Append("::");
            Names[i].Append(MemberNames[i]);
        }
        if (f.CompilerValueOperation)
            Names[i] = ValueName(f);
        const auto* owner = Container(f.Owner);
        if (owner && owner->Declaration && owner->Declaration->RuntimeTemplateFallback)
        {
            Keep[i] = !f.IsExternal;
            continue;
        }
        if (f.IsExported)
        {
            Keep[i] = 1;
            continue;
        }
        if (Module.ProgramEntryOwner.Length() && f.Owner.Equals(Module.ProgramEntryOwner) &&
            f.Name.Equals(Text("main")))
        {
            Keep[i] = 1;
            continue;
        }
        if (!Options.FullyOptimize || (LibraryMode() && !HasExports()))
            Keep[i] = !f.IsExternal;
        else if (!f.IsExternal)
        {
            if (Options.Roots.Count())
            {
                for (const auto& root : Options.Roots)
                    if (id.Equals(root) ||
                        (f.Name.Equals(root) &&
                         f.Owner.Equals(Module.ProgramEntryOwner.Length() ? Module.ProgramEntryOwner : Options.Graph)))
                        Keep[i] = 1;
            }
        }
    }
    bool changed = true;
    while (changed)
    {
        changed = false;
        // Compiler-buffer construction is a typed dependency, not an ISA call.
        const auto construct = [&](const TypeInfo& type, const VariableDeclaration* declaration)
        {
            if (!declaration || !declaration->Construct)
                return;
            for (size_t n = 0; n < Keep.Count(); ++n)
                if (!Keep[n] && Module.Functions[n].Owner.Equals(type.Name) &&
                    Module.Functions[n].Name.Equals(declaration->Construct->ConstructorName))
                {
                    Keep[n] = 1;
                    changed = true;
                }
        };
        for (const auto& record : Module.Containers)
            for (const auto& field : record.Fields)
                construct(field.Type, field.Declaration);
        for (size_t n = 0; n < Keep.Count(); ++n)
            if (Keep[n])
                for (const auto& slot : Module.Functions[n].Slots)
                    construct(slot.Type, slot.Declaration);
        // Typed value-copy helpers depend on user Copy for contained graphs.
        const auto copies = [&](auto&& self, const TypeInfo& input, size_t depth) -> void
        {
            if (depth > 64)
                return;
            const auto type = Resolve(input);
            if (type.Format)
            {
                const auto& tree = *type.Format;
                const auto& root = tree.Nodes[tree.Root];
                if (root.Form == TypeFormat::Kind::Array)
                    self(self, tree.SubType(root.Element), depth + 1);
                else if (root.Form == TypeFormat::Kind::Group)
                    for (const auto& member : root.Members)
                        self(self, tree.SubType(member.Type), depth + 1);
                return;
            }
            if (type.Type == K::Graph)
                for (size_t n = 0; n < Keep.Count(); ++n)
                    if (!Keep[n] && Programs[n].Owner.Equals(type.Name) && Programs[n].Name.Equals(Text("Copy")))
                    {
                        Keep[n] = 1;
                        changed = true;
                    }
            if (type.Type == K::Struct)
                if (const auto* data = Container(type.Name))
                    for (const auto& field : data->Fields)
                        self(self, field.Type, depth + 1);
        };
        for (size_t n = 0; n < Keep.Count(); ++n)
            if (Keep[n] && Programs[n].CompilerValueOperation == unsigned(IContainer::ValueOperation::Copy))
                copies(copies, Programs[n].CompilerValueType, 0);
        // Value parameters use the same user Copy constructor as owning C++ handles.
        for (size_t i = 0; i < Keep.Count(); ++i)
            if (Keep[i])
                for (const auto& parameter : Programs[i].Parameters)
                    if (!parameter.IsOutput && !parameter.IsReference && Resolve(parameter.Type).Type == K::Graph &&
                        !parameter.Type.IsArray())
                        for (size_t n = 0; n < Keep.Count(); ++n)
                            if (!Keep[n] && Programs[n].Owner.Equals(Resolve(parameter.Type).Name) &&
                                Programs[n].Name.Equals(Text("Copy")))
                            {
                                Keep[n] = 1;
                                changed = true;
                            }
        // Owning references may run the user destructor without a source call.
        for (size_t i = 0; i < Keep.Count(); ++i)
            if (Keep[i] && Module.Functions[i].ReceiverType.Length())
                for (size_t j = 0; j < Keep.Count(); ++j)
                    if (!Keep[j] && Module.Functions[j].Owner.Equals(Module.Functions[i].Owner) &&
                        Module.Functions[j].Name.Equals(Text("Destroy")) && !Module.Functions[j].Parameters.Count())
                    {
                        Keep[j] = 1;
                        changed = true;
                    }
        for (size_t i = 0; i < Keep.Count(); ++i)
            if (Keep[i])
                for (const auto& callback : Programs[i].Callbacks)
                    for (size_t n = 0; n < Programs.Count(); ++n)
                        if (!Keep[n] && Programs[n].Declaration == callback.Declaration)
                        {
                            Keep[n] = 1;
                            changed = true;
                        }
        for (size_t i = 0; i < Keep.Count(); ++i)
            if (Keep[i])
                for (const auto& op : Module.Functions[i].Code)
                    if (op.Kind == I::Call)
                    {
                        const auto called = FindCall(
                            Module.Functions[i], op.Paramiters[0].ParamiterText, op.Paramiters[0].CallableDeclaration);
                        if (called != None && !Module.Functions[called].IsExternal && !Keep[called])
                        {
                            Keep[called] = 1;
                            changed = true;
                        }
                    }
    }
    size_t count = 0;
    for (auto k : Keep)
        count += k != 0;
    for (size_t i = 0; i < Keep.Count(); ++i)
        if (Keep[i] && Module.Functions[i].IsDeferred)
            return Fail("Compile the selected function and its dependencies before C++ generation.");
    return count || LibraryMode() ||
           Fail("No runtime roots were found; specify graph entry nodes for full optimization.");
}

auto CppGenerator::Backend::Generate(Text& output) -> bool
{
#ifdef VOIDSCRIPT_COMPILE_PROFILE
    clock_t phase = clock();
#endif
    if (!Module.Success)
        return Fail("The input module has not lowered successfully.");
    for (const auto& function : Module.Functions)
    {
        if (function.IsDeferred) continue; // Selection below rejects a deferred reachable body.
        const auto storage = AssemblyValidator::ValidateFinalStorage(function);
        if (!storage.Success)
        {
            Text message = function.Owner; message.Append("."); message.Append(function.Name); message.Append(": ");
            message.Append(storage.Failure.Message);
            return Fail(message.CStr());
        }
    }
    if (!Select())
        return false;
    if (Options.BorrowedNativeState)
        for (size_t i = 0; i < Keep.Count(); ++i)
            if (Keep[i] && Programs[i].ReceiverType.Length())
                if (const auto* record = Container(Programs[i].Owner))
                    if (!DirectNativeBase(*record).IsEmpty())
                        return Fail("Native subclasses require their reflected receiver bridge; JIT cannot reinterpret their physical base layout.");
    VS_CPP_PHASE("select");
    // Consume the same immutable, resolved module used by the VM.
    // Re-running resolution here duplicates the completed compiler pipeline.
    for (size_t i = 0; i < Programs.Count(); ++i)
        if (Keep[i])
        {
            Current = &Programs[i];
            PC = 0;
            for (const auto& op : Current->Code)
                if (op.Kind == I::Link)
                    return Fail("Expand links during module lowering before C++ generation.");
            AssemblyValidator::Context context;
            context.Symbols = &Symbols;
            context.Scope = Current->Declaration;
            context.Owner = NodeLowerer::FindOwner(Symbols, *Current->Declaration);
            const auto validated = AssemblyValidator::Validate(Programs[i], context);
            if (!validated.Success)
            {
                Error = validated.Failure.Message;
                return false;
            }
        }
    VS_CPP_PHASE("validation");
    Text declarations, bodies;
    GraphMemberBodies.Resize(Programs.Count());
    for (size_t i = 0; i < Programs.Count(); ++i)
        if (Keep[i])
        {
            Current = &Programs[i];
            if (Current->CompilerValueOperation)
                continue;
            if (!Current->ReceiverType.Length())
            {
                const auto signature = Signature(i);
                declarations.Append(signature);
                declarations.Append(";\n");
                bodies.Append(signature);
                bodies.Append("\n{\n");
                if (!Body(bodies))
                    return false;
                bodies.Append("}\n\n");
                continue;
            }
            Text method;
            if (GraphLifecycle(*Current))
            {
                method.Append("    ");
                method.Append(Signature(i, true));
                method.Append("\n    {\n");
                Text user("__ve_");
                user.Append(MemberNames[i]);
                user.Append("_body");
                if (GraphConstructor(*Current))
                {
                    const bool nativeCopy = Marked(*Current, "NativeCppCopyConstructor");
                    const auto* record = Container(Current->Owner);
                    const auto nativeBase = record ? DirectNativeBase(*record) : Text();
                    if (nativeCopy && Current->Parameters.Count() == 1)
                    {
                        method.Append(
                            "        if(VoidScriptRuntime::GraphObjectStorage::Valid(__Object) && __Object.__Data.__Sharded==");
                        method.Append(ParameterName(Current->Parameters[0]));
                        method.Append(".__Object.__Data.__Sharded)return;\n");
                    }
                    if (!NativeConstructor(*Current) || nativeCopy || !Marked(*Current, "BaseImplementation"))
                    {
                        method.Append("        ");
                        method.Append(GraphPrepare(Text("(*this)"), Current->Owner));
                        method.Append(";\n");
                    }
                    else
                    {
                        method.Append("        if(!__Object.__Data.__Sharded){");
                        method.Append(GraphPrepare(Text("(*this)"), Current->Owner));
                        method.Append(";}\n");
                    }
                    if (NativeConstructor(*Current) || !NativeConstructors(Current->Owner))
                    {
                        method.Append("        VoidScriptRuntime::GraphObjectStorage::Make(__Object");
                        if (NativeConstructor(*Current))
                            for (const auto& parameter : Current->Parameters)
                            {
                                if (parameter.IsOutput || Exec(parameter.Type))
                                    return Fail("NativeCppConstructor accepts only data input parameters.");
                                method.Append(",");
                                if (nativeCopy)
                                {
                                    method.Append("static_cast<const ::");
                                    method.Append(nativeBase);
                                    method.Append("&>(*vs_graph_get(");
                                    method.Append(ParameterName(parameter));
                                    method.Append("))");
                                }
                                else
                                    method.Append(ParameterName(parameter));
                            }
                        method.Append(");\n");
                    }
                    if (record && record->Declaration && record->Declaration->CompilerLiteralExtension.IsArray() &&
                        Current->Parameters.Count() && Current->Parameters[0].Type.IsArray())
                    {
                        bool base = false;
                        for (const auto& field : record->Fields)
                            if (field.Name.Equals(Text("base")))
                                base = true;
                        if (base)
                        {
                            const auto& input = Current->Parameters[0];
                            Text data = ParameterName(input), count;
                            if (input.Type.Format)
                            {
                                count = data;
                                count.Append(".Count");
                                data.Append(".Data");
                            }
                            else
                            {
                                MemoryRange range;
                                Text shape = input.Type.Name;
                                shape.Append(input.Type.ArrayShape);
                                if (!MemoryRange::Parse(shape, range))
                                    return Fail("Invalid literal base buffer shape.");
                                count = Number(size_t(range.End.Value));
                            }
                            method.Append("        if(!vs_graph_get(*this)->base.Initialize(");
                            method.Append(count);
                            method.Append(",");
                            method.Append(data);
                            method.Append(",");
                            method.Append(count);
                            method.Append("))abort();\n");
                        }
                    }
                    method.Append("        this->");
                    method.Append(user);
                    method.Append("(");
                    for (size_t p = 0; p < Current->Parameters.Count(); ++p)
                    {
                        if (p)
                            method.Append(",");
                        method.Append(ParameterName(Current->Parameters[p]));
                    }
                    method.Append(");\n");
                }
                else
                {
                    method.Append(
                        "        auto object=__Object;\n        if(!VoidScriptRuntime::GraphObjectStorage::BeginDestroy(object)){__Object.__Data.__Sharded=nullptr;VoidScriptRuntime::GraphObjectStorage::ReleaseOwner(object);return;}\n        try{this->");
                    method.Append(user);
                    method.Append(
                        "();}catch(...){vs_graph_storage.FinishDestroy(object);__Object.__Data.__Sharded=nullptr;VoidScriptRuntime::GraphObjectStorage::ReleaseOwner(object);throw;}\n        vs_graph_storage.FinishDestroy(object);\n        __Object.__Data.__Sharded=nullptr;\n        VoidScriptRuntime::GraphObjectStorage::ReleaseOwner(object);\n");
                }
                method.Append("    }\nprivate:\n    ");
                method.Append(Signature(i, true, true));
                method.Append("\n    {\n");
                EmitInstanceBody = true;
                Text memberBody;
                if (!Body(memberBody))
                    return false;
                EmitInstanceBody = false;
                for (size_t start = 0; start < memberBody.Length();)
                {
                    size_t end = start;
                    while (end < memberBody.Length() && memberBody[end] != '\n')
                        ++end;
                    method.Append("    ");
                    method.Append(memberBody.Substring(start, end - start));
                    method.Append("\n");
                    start = end + 1;
                }
                method.Append("    }\npublic:\n");
            }
            else
            {
                method.Append("    ");
                method.Append(Signature(i, true));
                method.Append("\n    {\n");
                if (!NativeConstructors(Current->Owner) && Current->Name.Equals(Text("Copy")) &&
                    Current->Parameters.Count() == 1 && Current->Parameters[0].IsReference &&
                    Current->Parameters[0].IsReadOnly && Resolve(Current->Parameters[0].Type).Type == K::Graph &&
                    Resolve(Current->Parameters[0].Type).Name.Equals(Current->Owner))
                {
                    const auto source = ParameterName(Current->Parameters[0]);
                    method.Append("        if(!VoidScriptRuntime::GraphObjectStorage::Valid(");
                    method.Append(source);
                    method.Append(
                        ".__Object)){__ve_reset();return;}\n        if(!VoidScriptRuntime::GraphObjectStorage::Valid(__Object)){");
                    method.Append(GraphPrepare(Text("(*this)"), Current->Owner));
                    method.Append(";VoidScriptRuntime::GraphObjectStorage::Make(__Object); }\n");
                }
                EmitInstanceBody = true;
                Text memberBody;
                if (!Body(memberBody))
                    return false;
                EmitInstanceBody = false;
                for (size_t start = 0; start < memberBody.Length();)
                {
                    size_t end = start;
                    while (end < memberBody.Length() && memberBody[end] != '\n')
                        ++end;
                    method.Append("    ");
                    method.Append(memberBody.Substring(start, end - start));
                    method.Append("\n");
                    start = end + 1;
                }
                method.Append("    }\n");
            }
            GraphMemberBodies[i] = method;
        }
    VS_CPP_PHASE("bodies");
    Current = nullptr;
    Text data, forwards, borrowedGlobals;
    VEUtils::Array<Text> forwardTemplates;
    for (const auto& d : Module.Containers)
        if (d.Kind == IContainer::ContainerKind::Graph || d.Kind == IContainer::ContainerKind::Struct ||
            d.Kind == IContainer::ContainerKind::Interface)
        {
            if (d.Declaration && d.Declaration->IsSyntheticFormat && d.Declaration->CompilerValueType.Format &&
                d.Declaration->CompilerValueType.Format->Nodes[d.Declaration->CompilerValueType.Format->Root].Form ==
                    TypeFormat::Kind::Array)
                continue;
            if (NativeName(d.Declaration).Length())
                continue;
            TypeInfo builtin;
            if (TypeInfo::TryBuiltin(d.Name.CStr(), builtin))
                continue;
            if (Closed(d))
            {
                bool known = false;
                const auto name = TemplateBase(d);
                for (const auto& existing : forwardTemplates)
                    if (existing.Equals(name))
                        known = true;
                if (known)
                    continue;
                forwardTemplates.Add(name);
                forwards.Append(TemplateHeader(d, true));
                forwards.Append("struct ");
                forwards.Append(name);
                forwards.Append(";\n");
            }
            else
            {
                forwards.Append(d.IsExported ? "struct VS_EXPORT " : "struct ");
                forwards.Append(Name(d.Name));
                forwards.Append(";\n");
            }
        }
    if (Options.BorrowedNativeState)
        borrowedGlobals.Append("static bool ve_jit_bound=false;\n");
    if (Options.BorrowedNativeState && !Options.OptimizeStorageAccess)
        borrowedGlobals.Append("static void* vs_jit_context=nullptr;static VE_ResolveFunctionState vs_jit_resolve=nullptr;\n"
                    "static void* vs_jit_storage(const char* name,size_t size,size_t alignment){"
                    "void* data=vs_jit_resolve?vs_jit_resolve(vs_jit_context,name,size,alignment):nullptr;"
                    "if(!data)throw \"JIT global layout mismatch\";return data;}\n");
    for (const auto& d : Module.Containers)
    {
        if (d.Kind == IContainer::ContainerKind::Library)
        {
            for (const auto& f : d.Fields)
            {
                if (Options.BorrowedNativeState)
                {
                    const Text alias = Text("ve_jit_global_") + Name(f.Name);
                    borrowedGlobals.Append("using " + alias + "=" + QualifiedType(f.Type, f.IsReadOnly) + ";\n");
                    if (Options.OptimizeStorageAccess)
                    {
                        const Text address = Text("ve_jit_address_") + Name(f.Name);
                        borrowedGlobals.Append("static " + alias + "* " + address + "=nullptr;\n");
                        borrowedGlobals.Append("#define " + Name(f.Name) + " (*" + address + ")\n");
                    }
                    else
                        borrowedGlobals.Append("#define " + Name(f.Name) + " (*static_cast<" + alias + "*>(vs_jit_storage(" +
                                    Quote(f.Name) + ",sizeof(" + alias + "),alignof(" + alias + "))))\n");
                    continue;
                }
                const bool deferred = (Options.EmitNativeModule || Options.EmitCookedModule) && f.Declaration && f.Declaration->Construct;
                if (deferred)
                {
                    const auto initializer = Initializer(f);
                    Text storage = Name(f.Name);
                    if (f.IsReadOnly)
                        storage.Append("__storage");
                    data.Append(QualifiedType(f.Type, false));
                    data.Append(" ");
                    data.Append(storage);
                    data.Append("{vs_null_graph};\n");
                    if (f.IsReadOnly)
                    {
                        data.Append("const ");
                        data.Append(Type(f.Type));
                        data.Append("& ");
                        data.Append(Name(f.Name));
                        data.Append("=");
                        data.Append(storage);
                        data.Append(";\n");
                    }
                    NativeGlobalInitializers.Append(storage);
                    NativeGlobalInitializers.Append(initializer);
                    NativeGlobalInitializers.Append(";\n");
                }
                else
                {
                    if (d.IsExported && f.IsReadOnly)
                        data.Append("extern ");
                    if (d.IsExported)
                        data.Append("VS_EXPORT ");
                    data.Append(QualifiedType(f.Type, f.IsReadOnly && !LiteralBaseStorage(d, f)));
                    data.Append(" ");
                    data.Append(Name(f.Name));
                    data.Append(Initializer(f));
                    data.Append(";\n");
                }
            }
            continue;
        }
        if (d.Kind != IContainer::ContainerKind::Graph && d.Kind != IContainer::ContainerKind::Struct)
            continue;
        if (NativeName(d.Declaration).Length())
            continue;
        TypeInfo builtin;
        if (TypeInfo::TryBuiltin(d.Name.CStr(), builtin))
            continue;
        // Full mode drops records whose functions and storage are unreachable.
        bool needed = d.Kind == IContainer::ContainerKind::Struct || !Options.FullyOptimize ||
                      (LibraryMode() && !HasExports()) || d.IsExported ||
                      (d.Declaration && d.Declaration->RuntimeTemplateFallback);
        for (size_t i = 0; i < Keep.Count(); ++i)
            if (Keep[i] && Programs[i].Owner.Equals(d.Name))
                needed = true;
        if (!needed)
            for (const auto& owner : Module.Containers)
                for (const auto& field : owner.Fields)
                    if (Resolve(field.Type).Name.Equals(d.Name))
                        needed = true;
        if (!needed)
            continue;
        if (!RecordDefinition(d))
            return false;
    }
    for (const auto& d : Module.Containers)
        if (d.Kind == IContainer::ContainerKind::Interface && NativeName(d.Declaration).IsEmpty())
        {
            if (Closed(d))
                FormatDefinitions.Append("template<> ");
            FormatDefinitions.Append("struct ");
            FormatDefinitions.Append(RecordName(d.Name));
            FormatDefinitions.Append(
                " { static const VE_TypeInfo& GetTypeInfo(); static const VE_VTable& GetVTable(){return *GetTypeInfo().VTable;} ");
            FormatDefinitions.Append(Closed(d) ? TemplateBase(d) : Name(d.Name));
            FormatDefinitions.Append("()=delete; };\n");
        }
    Text globalDeclarations = borrowedGlobals;

    for (const auto& key : DefinedFormats)
    {
        forwards.Append("struct ");
        forwards.Append(Name(TypeFormat::SyntheticName(key)));
        forwards.Append(";\n");
    }
    for (const auto& record : Module.Containers)
        if (record.Kind == IContainer::ContainerKind::Library)
            for (const auto& field : record.Fields)
            {
                if (Options.BorrowedNativeState) continue;
                globalDeclarations.Append("extern ");
                if (record.IsExported)
                    globalDeclarations.Append("VS_EXPORT ");
                globalDeclarations.Append(QualifiedType(field.Type, field.IsReadOnly));
                if ((Options.EmitNativeModule || Options.EmitCookedModule) && field.IsReadOnly && field.Declaration && field.Declaration->Construct)
                    globalDeclarations.Append("&");
                globalDeclarations.Append(" ");
                globalDeclarations.Append(Name(field.Name));
                globalDeclarations.Append(";\n");
            }
    if (Error.Length())
        return false;
    VS_CPP_PHASE("layouts");
    Text reflection;
    if (!EmitReflection(reflection))
        return false;
    output = Text("// Generated VoidScript C++. No VM dispatch or instruction budget.\n");
    output.Append(
        LibraryMode() ? "// Library compilation: all concrete callable functions are retained; no program main.\n"
        : Options.FullyOptimize ? "// Full optimization: runtime roots and reachable dependencies only.\n"
                                : "// Function optimization: all concrete source functions remain callable.\n");
    output.Append("#include <stdint.h>\n#include <stdlib.h>\n#include <string.h>\n#include <math.h>\n#include <new>\n");
    output.Append("#include \"Core/Reflection/VE_TypeInfo.h\"\n#include \"Core/Reflection/VE_VTable.h\"\n");
    output.Append(
        "#ifndef VS_EXPORT\n#if defined(_WIN32)\n#define VS_EXPORT __declspec(dllexport)\n#else\n#define VS_EXPORT __attribute__((visibility(\"default\")))\n#endif\n#endif\n");
    output.Append("#include \"Core/Runtime/Half.h\"\n");
    if (NeedsFormats)
        output.Append("#include \"Core/Runtime/FormatArray.h\"\n");
    if (NeedsWildcard)
        output.Append("#include \"Core/Runtime/WildcardValue.h\"\n");
    if (Options.EmitNativeModule)
        output.Append("#include \"Core/Runtime/NativeModule.h\"\n");
    if (Options.EmitCookedModule)
        output.Append("#include \"Core/Runtime/CookedProgram.h\"\n");
    if (NeedsMemory)
        output.Append("#include \"Core/Runtime/MemoryHeap.h\"\n");
    if (NeedsValueTemplates || NeedsFormats)
        output.Append("#include \"Core/Runtime/ValueEquality.h\"\n");
    if (NeedsGraphReferences)
        output.Append("#include \"Core/Runtime/GraphObjectStorage.h\"\n");
    if (NeedsCallbacks)
        output.Append("#include \"Core/Runtime/CompiledCallbacks.h\"\n");
    for (const auto& header : Symbols.CppIncludes)
    {
        output.Append("#include \"");
        for (size_t n = 0; n < header.Length(); ++n)
            output.Append(header[n] == '\\' ? "/" : header.CStr() + n, 1);
        output.Append("\"\n");
    }
    for (const auto& h : Headers)
        output.Append(h.CStr());
    output.Append(
        "#ifndef VS_DEBUGBREAK\n#if defined(_MSC_VER)\n#define VS_DEBUGBREAK() __debugbreak()\n#else\n#define VS_DEBUGBREAK() __builtin_trap()\n#endif\n#endif\n\nnamespace VoidScriptGenerated\n{\ntemplate<class To, class From> inline To vs_bitcast(const From& value)\n{ static_assert(sizeof(To)==sizeof(From), \"recast requires equal sizes\"); To result; memcpy(&result,&value,sizeof(result)); return result; }\n\n");
    output.Append(
        "template<class T> inline T vs_min(T a,T b) { return (isnan(a)||isnan(b)) ? a+b : a==b ? (signbit(a) ? a : b) : a<b ? a : b; }\ntemplate<class T> inline T vs_max(T a,T b) { return (isnan(a)||isnan(b)) ? a+b : a==b ? (signbit(a) ? b : a) : a>b ? a : b; }\ntemplate<class T> struct vs_native_slot\n{\n    union Storage { T Value; Storage() {} ~Storage() {} } Data;\n    bool Live=false;\n    ~vs_native_slot() { if(Live) Data.Value.~T(); }\n    template<class... A> T& Construct(A&&... args) { if(Live) Data.Value.~T(); new(&Data.Value) T(static_cast<A&&>(args)...); Live=true; return Data.Value; }\n    T& Get() { return Data.Value; }\n};\n\n");
    if (NeedsGraphReferences)
        output.Append(
            "struct vs_null_graph_t {};\nconstexpr vs_null_graph_t vs_null_graph{};\nstatic VoidScriptRuntime::GraphObjectStorage vs_graph_storage;\ntemplate<class T> const VE_TypeInfo& vs_graph_type();\ntemplate<class T> auto vs_graph_get(const T& object)->typename T::Data*{return VoidScriptRuntime::GraphObjectStorage::Get(object.__Object);}\ntemplate<class T> T vs_graph_retain(const T& source){T object(vs_null_graph);object.__Object=VoidScriptRuntime::GraphObjectStorage::Retain(source.__Object);return object;}\n");
    if (NeedsCallbacks)
        output.Append("static VoidScriptRuntime::CompiledCallbacks vs_callbacks;\n");
    if (NeedsCallbacks && NeedsGraphReferences)
        output.Append(
            "template<class T> struct vs_callback_view{T Value{vs_null_graph};template<class O> explicit vs_callback_view(O object){Value.__Object=object;}~vs_callback_view(){Value.__Object.__Data.__Sharded=nullptr;}};\n");
    output.Append(
        "template<class T> auto vs_default_value(int)->decltype(T::__ve_null()){return T::__ve_null();}\ntemplate<class T> T vs_default_value(...){return T{};}\ntemplate<class T, size_t N> using vs_array=T[N];\nstatic inline size_t vs_checked_index(uint64_t index,size_t count){if(index>=count)abort();return static_cast<size_t>(index);}\n");
    output.Append(
        "static inline uint64_t vs_update_word_bit(uint64_t word,size_t index,uint64_t value){uint64_t mask=UINT64_C(1)<<index;return (word&~mask)|((value&1)<<index);}\n"
        "template<class Word, size_t Width, bool Full=(Width==sizeof(Word)*8)> struct vs_bit_value;\n"
        "template<class Word, size_t Width> struct vs_bit_value<Word,Width,false> {"
        "Word Value:Width; Word Unused:sizeof(Word)*8-Width;"
        "constexpr vs_bit_value(Word value=0):Value(value),Unused(0){} "
        "vs_bit_value& operator=(Word value){Value=value;Unused=0;return *this;} "
        "constexpr operator Word() const {return Value;} };\n"
        "template<class Word, size_t Width> struct vs_bit_value<Word,Width,true> {"
        "Word Value:Width; constexpr vs_bit_value(Word value=0):Value(value){} "
        "vs_bit_value& operator=(Word value){Value=value;return *this;} "
        "constexpr operator Word() const {return Value;} };\n"
        "template<size_t Width> struct vs_packed_bits { static constexpr size_t Size=Width/8+(Width%8!=0); "
        "uint8_t Bytes[Size]{}; bool operator==(const vs_packed_bits& other) const {"
        "return memcmp(Bytes,other.Bytes,Size)==0;} "
        "struct Reference {uint8_t& Byte;uint8_t Mask;"
        "operator uint8_t() const {return (Byte&Mask)!=0;}"
        "Reference& operator=(uint8_t value){Byte=static_cast<uint8_t>((Byte&~Mask)|((value&1)?Mask:0));return *this;} };"
        "Reference operator[](size_t i){i=vs_checked_index(i,Width);return {Bytes[i/8],static_cast<uint8_t>(1u<<(i%8))};}"
        "uint8_t operator[](size_t i) const {i=vs_checked_index(i,Width);return uint8_t((Bytes[i/8]>>(i%8))&1u);} };\n");
    if (NeedsMemory)
        output.Append(
            "static VoidScriptRuntime::MemoryHeap vs_shared_memory_heap;\nvoid vs_bind_memory_heap(VoidScriptRuntime::MemoryHeap* heap) { if(heap) vs_shared_memory_heap=*heap; else vs_shared_memory_heap=VoidScriptRuntime::MemoryHeap(); }\nstatic inline VoidScriptRuntime::MemoryHeap& vs_memory_heap() { return vs_shared_memory_heap; }\n"
            "static inline size_t vs_memory_bytes(uint64_t count,size_t width) { if(!width || count>SIZE_MAX/width) abort(); return static_cast<size_t>(count)*width; }\n"
            "static inline void* vs_memory_span(void* base,size_t offset,size_t bytes) { uintptr_t address=reinterpret_cast<uintptr_t>(base); if((bytes && !base) || offset>UINTPTR_MAX-address || bytes>UINTPTR_MAX-(address+offset) || !vs_memory_heap().Check(base,offset,bytes)) abort(); return reinterpret_cast<void*>(address+offset); }\n");
    if (NeedsWildcard)
        output.Append(
            "template<class T> static VoidScriptRuntime::WildcardValue vs_make_wildcard(T value,const char* name) { auto identity=TypeInfo::FromName(name); VoidScriptRuntime::WildcardValue::RuntimeTypeInfo type;type.Identity=&identity;type.Size=sizeof(T);type.Alignment=alignof(T);type.TrivialCopy=true; VoidScriptRuntime::WildcardValue result;if(!result.Assign(type,&value,false))abort();return result; }\n");
    if (NeedsValueTemplates)
        output.Append(
            "template<class T> auto vs_default_construct(void* at,int)->decltype(T::__ve_null(),void()){new(at)T(T::__ve_null());}\n"
            "template<class T> void vs_default_construct(void* at,...){new(at)T{};}\n"
            "template<class T> auto vs_copy_construct(void* at,const T* source,int)->decltype(new(at)T(*source),void()){new(at)T(*source);}\n"
            "template<class T> auto vs_copy_construct(void* at,const T* source,...)->decltype(T::__ve_null(),void()){if(VoidScriptRuntime::GraphObjectStorage::Valid(source->__Object))abort();new(at)T(T::__ve_null());}\n"
            "template<class T> struct vs_source_equality {static void Equles(const T& A,const T& B,bool& value){value=VoidScriptRuntime::ValueEquals(A,B,0);}};\n"
            "template<class T> struct vs_source_copy {static void Copy(T& destination,const T& source){if(&destination==&source)return;alignas(T) unsigned char storage[sizeof(T)];vs_copy_construct<T>(storage,&source,0);auto* next=reinterpret_cast<T*>(storage);destination.~T();new(&destination)T(static_cast<T&&>(*next));next->~T();}};\n"
            "template<class T> struct vs_source_size {static void SizeOf(uint64_t& value){value=sizeof(T);}};\n"
            "template<class T> struct vs_type_lifecycle\n{\n"
            "    static void Make(T& value){value.~T();vs_default_construct<T>(&value,0);}\n    static void Copy(T& destination,const T& source){vs_source_copy<T>::Copy(destination,source);}\n"
            "    static void Destroy(T& value){value.~T();vs_default_construct<T>(&value,0);}\n"
            "    template<class Output> static void Equles(const T& A,const T& B,Output& value){bool result=false;vs_source_equality<T>::Equles(A,B,result);value=result;}\n"
            "    template<class Output> static void Equals(void* A,void* B,Output& value){value=VoidScriptRuntime::ValueEquals(*static_cast<const T*>(A),*static_cast<const T*>(B),0);}\n"
            "    static void SizeOf(uint64_t& value){vs_source_size<T>::SizeOf(value);}\n};\n");
    if (NeedsWildcard)
        output.Append("using Wildcard=VoidScriptRuntime::WildcardValue;\n");
    output.Append(forwards);
    output.Append(GraphTypeDeclarations);
    output.Append(FactoryDeclarations);
    output.Append(globalDeclarations);
    output.Append(declarations);
    output.Append(FormatDefinitions);
    if (NeedsValueTemplates)
        for (size_t n = 0; n < Programs.Count(); ++n)
        {
            const auto& function = Programs[n];
            if (!Keep[n] || function.CompilerValueOperation || !function.Name.Equals(Text("Equles")) ||
                function.ReceiverType.Length() || function.Parameters.Count() != 3)
                continue;
            const auto& A = function.Parameters[0];
            const auto& B = function.Parameters[1];
            const auto& result = function.Parameters[2];
            if (!A.IsReference || !B.IsReference || !A.IsReadOnly || !B.IsReadOnly || !result.IsOutput ||
                Resolve(result.Type).Type != K::Boolean || !Type(A.Type).Equals(Type(B.Type)))
                continue;
            output.Append("template<> struct vs_source_equality<");
            output.Append(Type(A.Type));
            output.Append("> {static void Equles(const ");
            output.Append(Type(A.Type));
            output.Append("& A,const ");
            output.Append(Type(A.Type));
            output.Append("& B,bool& value){");
            output.Append(Names[n]);
            output.Append("(A,B,value);}};\n");
        }
    if (NeedsGraphReferences)
    {
        output.Append("struct vs_graph_cleanup { ~vs_graph_cleanup(){");
        if (NeedsCallbacks)
            output.Append("vs_callbacks.Close();");
        output.Append("vs_graph_storage.Close();} };\nstatic vs_graph_cleanup vs_cleanup;\n");
    }
    output.Append(declarations.CStr());
    output.Append("\n");
    if (NeedsValueTemplates)
        for (size_t n = 0; n < Programs.Count(); ++n)
        {
            const auto& f = Programs[n];
            if (!Keep[n] || f.CompilerValueOperation || f.ReceiverType.Length())
                continue;
            if (f.Name.Equals(Text("Copy")) && f.Parameters.Count() == 2)
            {
                const auto& target = f.Parameters[0];
                const auto& source = f.Parameters[1];
                if (!target.IsReference || target.IsReadOnly || !source.IsReference || !source.IsReadOnly ||
                    !Type(target.Type).Equals(Type(source.Type)) || !f.Owner.Equals(Resolve(target.Type).Name))
                    continue;
                const auto type = Type(target.Type);
                output.Append("template<> struct vs_source_copy<");
                output.Append(type);
                output.Append("> {static void Copy(");
                output.Append(type);
                output.Append("& target,const ");
                output.Append(type);
                output.Append("& source){");
                output.Append(Names[n]);
                output.Append("(target,source);}};\n");
            }
            if (f.Name.Equals(Text("SizeOf")) && f.Parameters.Count() == 1 && f.Parameters[0].IsOutput &&
                Resolve(f.Parameters[0].Type).Type == K::UnsignedLong)
            {
                TypeInfo owner = TypeInfo::FromName(f.Owner.CStr());
                owner = Resolve(owner);
                if (owner.Type == K::Unresolved)
                    continue;
                output.Append("template<> struct vs_source_size<");
                output.Append(Type(owner));
                output.Append("> {static void SizeOf(uint64_t& value){");
                output.Append(Names[n]);
                output.Append("(value);}};\n");
            }
        }
    output.Append(bodies.CStr());
    for (const auto& d : Module.Containers)
        if (d.Kind == IContainer::ContainerKind::Graph)
        {
            if (NativeName(d.Declaration).Length())
                continue;
            bool emitted = false;
            for (const auto& name : DefinedRecords)
                if (name.Equals(d.Name))
                    emitted = true;
            if (!emitted)
                continue;
            output.Append(RecordName(d.Name));
            output.Append("::");
            output.Append(PayloadName(d));
            output.Append("::~");
            output.Append(PayloadName(d));
            output.Append("() { ");

            output.Append(" }\n");
        }
    output.Append(FactoryDefinitions);
    output.Append(reflection);
    output.Append(data);
    if (Options.EmitNativeModule && !EmitNativeModule(output))
        return false;
    if (Options.EmitCookedModule && !EmitCookedModule(output))
        return false;
    output.Append("}\n");
    if (Options.EmitProgramMain && !(Options.EmitNativeModule || Options.EmitCookedModule) && Module.ProgramEntryOwner.Length())
    {
        size_t main = None;
        for (size_t i = 0; i < Programs.Count(); ++i)
            if (Keep[i] && Programs[i].Owner.Equals(Module.ProgramEntryOwner) && Programs[i].Name.Equals(Text("main")))
                main = i;
        if (main == None)
            return Fail("Marked program main is missing from native output.");
        output.Append("\nint main()\n{\n    int32_t errorcode=0;\n    VoidScriptGenerated::");
        output.Append(Names[main].CStr());
        output.Append("(errorcode);\n    return static_cast<int>(errorcode);\n}\n");
    }
    return true;
}
