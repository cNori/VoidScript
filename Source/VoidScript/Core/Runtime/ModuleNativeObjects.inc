// Native base lifetime follows script execution. Merely declaring a constructor
// does not allocate or reject a module; the reflected new-expression runs only
// when its NativeCppConstructor declaration is actually called.
static bool Marked(const AssemblyProgram& program, const char* name)
{
    if (program.Declaration)
        for (const auto& section : program.Declaration->Attributes)
            for (const auto& attr : section.Attributes)
                if (attr.Name.Equals(Text(name)))
                    return true;
    return false;
}
const VE_Reflect::Type* NativeType(const char* name) const
{
    const VE_Reflect::Type* found = nullptr;
    const auto visit = [&](auto&& recurse, const Source::Anchor& anchor) -> void
    {
        const auto* container = dynamic_cast<const IContainer*>(anchor.Get());
        if (!container)
            return;
        const auto* type = static_cast<const VE_Reflect::Type*>(container->NativeDescriptor);
        if (type && !strcmp(type->Name, name))
            found = type;
        for (const auto& child : container->Declarations)
            recurse(recurse, child);
    };
    for (const auto& anchor : Symbols.Anchors)
        visit(visit, anchor);
    return found;
}
void* NativeCast(const VE_Reflect::Type& from, void* object, const char* target, size_t depth = 0) const
{
    if (!object || depth > 64)
        return nullptr;
    if (!strcmp(from.Name, target))
        return object;
    void* result = nullptr;
    for (const auto& base : from.Bases)
        if (base.Accessibility == VE_Reflect::Access::Public && base.MutableCast)
        {
            auto* adjusted = base.MutableCast(object);
            void* match = nullptr;
            if (!strcmp(base.Name, target))
                match = adjusted;
            else if (const auto* parent = NativeType(base.Name))
                match = NativeCast(*parent, adjusted, target, depth + 1);
            if (match)
            {
                if (result && result != match)
                    return nullptr;
                result = match;
            }
        }
    return result;
}
void DrainNativeGone()
{
    while (NativeGone.Count())
    {
        auto handle = NativeGone[NativeGone.Count() - 1];
        NativeGone.RemoveAt(NativeGone.Count() - 1);
        if (Instance(handle.Identity))
            Graphs.Destroy(handle);
    }
}
static void NativeDeleted(void* context)
{
    auto& graph = *static_cast<Graph*>(context);
    auto& owner = *graph.Owner;
    graph.NativeData = nullptr;
    graph.NativeType = nullptr;
    graph.NativeWatch = nullptr;
    owner.NativeGone.Add(graph.Handle);
    if (!owner.ActiveRuns)
        owner.DrainNativeGone();
}
static void ObserveNative(Graph& graph)
{
    if (graph.NativeData && graph.NativeType && graph.NativeType->Observe)
        graph.NativeWatch = graph.NativeType->Observe(graph.NativeData, &graph, NativeDeleted);
}
static void DisposeNative(Graph& graph)
{
    auto* data = graph.NativeData;
    const auto* type = graph.NativeType;
    void* watch = graph.NativeWatch;
    graph.NativeData = nullptr;
    graph.NativeType = nullptr;
    graph.NativeWatch = nullptr;
    if (watch && type && type->Unobserve)
        type->Unobserve(watch);
    if (data && type && type->Delete)
        type->Delete(data);
}
bool ConstructNative(const AssemblyProgram& program, Graph* graph, void* const* args, size_t count)
{
    if (!graph)
        return Fail("Native base construction requires a graph receiver.");
    if (count != program.Parameters.Count())
        return Fail("Native constructor arguments must be supplied explicitly.");
    if (count && !args)
        return Fail("Native constructor arguments are missing.");
    for (size_t n = 0; n < count; ++n)
        if (!args[n])
            return Fail("Native constructor argument storage is missing.");
    NodeDeclaration resolved;
    resolved.Name = program.Name;
    resolved.Attributes = program.Declaration->Attributes;
    resolved.SetLines(program.Declaration->GetLines());
    for (const auto& parameter : program.Parameters)
    {
        auto anchor = Source::MakeAnchor<VariableDeclaration>();
        auto* pin = static_cast<VariableDeclaration*>(anchor.Get());
        if (parameter.Declaration)
            *pin = *parameter.Declaration;
        pin->Name = parameter.Name;
        pin->DeclaredType = parameter.Type;
        pin->IsReference = parameter.IsReference;
        pin->IsConst = parameter.IsReadOnly;
        pin->Flow = parameter.IsOutput ? VariableDeclaration::Direction::Out : VariableDeclaration::Direction::In;
        resolved.Fields.Add(anchor);
        resolved.Pins.Add(anchor);
        if (parameter.IsOutput)
            resolved.OutputPins.Add(anchor);
        else
            resolved.InputPins.Add(anchor);
    }
    AssemblyProgram::Callee callee;
    callee.Declaration = &resolved;
    callee.TargetDeclaration = const_cast<NodeDeclaration*>(program.Declaration);
    callee.Owner = program.Owner;
    callee.DisplayName = program.Owner;
    callee.DisplayName.Append(".");
    callee.DisplayName.Append(program.Name);
    Text error;
    const auto* constructor = Native ? Native(NativeContext, callee, error) : nullptr;
    if (!constructor || constructor->Kind != VE_Reflect::FunctionKind::Constructor || !constructor->Construct)
    {
        Failure = error.Length() ? error : Text("No reflected native constructor allocation bridge is available.");
        return false;
    }
    const auto* type = NativeType(constructor->Owner);
    if (!type || !type->Delete)
        return Fail("Native constructor requires reflected type and native delete metadata.");
    const bool copy = Marked(program, "NativeCppCopyConstructor");
    void* source = nullptr;
    void* copyArgs[1] = {nullptr};
    if (copy)
    {
        if (count != 1 || !args || !args[0])
            return Fail("Native copy construction requires its source graph.");
        auto* other = Instance(static_cast<const GraphLifetime::Reference*>(args[0])->Identity());
        if (!other || !other->NativeData || !other->NativeType)
            return Fail("Native copy source base has not been constructed.");
        source = NativeCast(*other->NativeType, other->NativeData, constructor->Owner);
        if (!source)
            return Fail("Native copy source has an incompatible native base.");
        if (graph->NativeData == other->NativeData)
            return true;
        copyArgs[0] = source;
    }
    else if (graph->NativeData)
        return Fail("Native base has already been constructed.");
    void* object = nullptr;
    try
    {
        object = constructor->Construct(copy ? copyArgs : args);
    }
    catch (...)
    {
        return Fail("Native constructor threw an exception.");
    }
    if (!object)
        return Fail("Native constructor allocation failed.");
    DisposeNative(*graph);
    graph->NativeData = object;
    graph->NativeType = type;
    ObserveNative(*graph);
    return true;
}
bool BindNativeGraphCall(Method& method,
                         size_t index,
                         const AssemblyProgram::Callee& callee,
                         const VE_Reflect::Function& native)
{
    if (native.Kind != VE_Reflect::FunctionKind::Method || (native.Flags & VE_Reflect::Static) || !native.Invoke)
        return Fail("Graph native call requires a reflected instance method.");
    if (native.Result.Layers.Count && (native.Result.Layers[0].Type == VE_Reflect::Kind::LValueReference ||
                                       native.Result.Layers[0].Type == VE_Reflect::Kind::RValueReference))
        return Fail("Native graph reference returns require reference-result alias storage.");
    auto* call = new NativeDispatch;
    call->Program.Name = callee.Symbol;
    call->Function = &native;
    AssemblyInstruction terminal;
    Text ret("ret;");
    terminal.TryParshe(ret);
    call->Program.Code.Add(terminal);
    call->Program.Origins.Add({});
    method.NativeCalls.Add(call);
    VEUtils::Array<CallParameter> parameters;
    auto& receiver = method.ReceiverTypes[index];
    receiver = FunctionLookup(Symbols).ResolveType(TypeInfo::FromName(callee.Owner.CStr()));
    CallParameter self;
    self.AssemblyType = &receiver;
    self.Size = sizeof(GraphLifetime::Reference);
    self.Alignment = alignof(GraphLifetime::Reference);
    self.Pass = Passing::Reference;
    parameters.Add(self);
    for (size_t n = 0; n < callee.Declaration->Pins.Count(); ++n)
    {
        const auto* pin = callee.Declaration->GetPin(n);
        if (pin->DeclaredType.Name.Equals(Text("exec")))
            continue;
        CallParameter value;
        value.AssemblyType = &pin->DeclaredType;
        value.SourceParameter = pin;
        value.Size = Size(pin->DeclaredType, &Symbols, callee.Declaration);
        MemoryLayout::Info layout;
        value.Alignment =
            MemoryLayout::Get(pin->DeclaredType, &Symbols, callee.Declaration, layout) ? layout.Alignment : 1;
        value.Pass = pin->IsReference                                   ? Passing::Reference
                     : pin->Flow == VariableDeclaration::Direction::Out ? Passing::Result
                                                                        : Passing::Value;
        value.Writable = pin->Flow == VariableDeclaration::Direction::Out || (pin->IsReference && !pin->IsConst);
        value.Discardable = value.Pass == Passing::Result && value.Writable;
        parameters.Add(value);
    }
    if (method.Calls.AddAssembly(callee.Symbol.CStr(),
                                 call->Program,
                                 nullptr,
                                 parameters.Data(),
                                 parameters.Count(),
                                 nullptr,
                                 callee.Declaration) != CallError::None)
        return Fail("Cannot link graph native receiver signature.");
    return true;
}
CallError InvokeNativeGraph(Method& method, const NativeDispatch& call, void* const* args, size_t count)
{
    const auto& native = *call.Function;
    const bool result = native.Result.Layers.Count && native.Result.Layers[0].Type != VE_Reflect::Kind::Void;
    if (!count || !args || !args[0] || count != 1 + native.Parameters.Count + (result ? 1 : 0))
        return CallError::ArgumentCount;
    const auto identity = static_cast<const GraphLifetime::Reference*>(args[0])->Identity();
    auto* graph = Instance(identity);
    if (!graph && method.Self && method.Self->Handle.Identity == identity)
        graph = method.Self;
    if (!graph || !graph->NativeData || !graph->NativeType)
    {
        Fail("Native base has not been constructed; call base.Make with its explicit arguments first.");
        return CallError::MissingReceiver;
    }
    void* receiver = NativeCast(*graph->NativeType, graph->NativeData, native.Owner);
    if (!receiver)
    {
        Fail("Native method receiver does not inherit the reflected owner.");
        return CallError::MissingReceiver;
    }
    try
    {
        native.Invoke(receiver, args + 1, result ? args[count - 1] : nullptr);
    }
    catch (...)
    {
        Fail("Native method threw an exception.");
        return CallError::InvalidTarget;
    }
    return CallError::None;
}
bool NativeField(Graph& graph, const char* name, RuntimeStorage& out)
{
    if (!graph.NativeType || !graph.NativeData)
        return false;
    const auto find = [&](auto&& recurse, const VE_Reflect::Type& type, void* object, size_t depth) -> bool
    {
        if (depth > 64)
            return false;
        for (const auto& field : type.Fields)
            if (!strcmp(field.Name, name))
            {
                if (field.Accessibility != VE_Reflect::Access::Public)
                    return false;
                if (field.Flags & VE_Reflect::BitField)
                {
                    if (field.OffsetBits < 0 || field.BitWidth <= 0 || field.BitWidth > 64)
                        return false;
                    const auto offset = static_cast<size_t>(field.OffsetBits / 8);
                    const auto shift = static_cast<unsigned>(field.OffsetBits % 8);
                    const auto width = static_cast<unsigned>(field.BitWidth);
                    const size_t bytes = (shift + width + 7) / 8;
                    if (type.Size < 0 || offset > static_cast<size_t>(type.Size) ||
                        bytes > static_cast<size_t>(type.Size) - offset)
                        return false;
                    const bool readOnly = field.Type.Layers.Count &&
                        (field.Type.Layers[0].Qualifiers & VE_Reflect::Const);
                    const auto scalar = width <= 8 ? Scalar::U8 : width <= 16 ? Scalar::U16 :
                                        width <= 32 ? Scalar::U32 : Scalar::U64;
                    out = {static_cast<unsigned char*>(object) + offset, bytes, scalar, readOnly, shift, width, true};
                    return true;
                }
                if (!field.Address || field.Type.Size <= 0)
                    return false;
                void* address =
                    field.MutableAddress ? field.MutableAddress(object) : const_cast<void*>(field.Address(object));
                out = {address, static_cast<size_t>(field.Type.Size), Scalar::Opaque, !field.MutableAddress};
                return address != nullptr;
            }
        for (const auto& base : type.Bases)
            if (base.Accessibility == VE_Reflect::Access::Public && base.MutableCast)
                if (const auto* parent = NativeType(base.Name))
                    if (recurse(recurse, *parent, base.MutableCast(object), depth + 1))
                        return true;
        return false;
    };
    return find(find, *graph.NativeType, graph.NativeData, 0);
}
