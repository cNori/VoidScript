// Own module globals, graph instances and callable bindings shared by the interpreter.
#include "ModuleInstance.h"
#include "StateArray.h"
#include "CompositeValue.h"
#include "WildcardValue.h"
#include "TypeRegistry.h"
#include "Callback.h"
#include "../Graph/Lookup.h"
#include "../Graph/ExternalSignature.h"
#include <stdio.h>
#include <string.h>
namespace VoidScriptRuntime
{
    struct ModuleInstance::Impl
    {
        using Text = ModuleInstance::Text;
        struct Cell
        {
            Text Name;
            TypeInfo Type;
            uint64_t Bits = 0;
            StateArray Array;
            WildcardValue Any;
            CompositeValue Composite;
            GraphLifetime::Reference GraphValue;
            RuntimeStorage Inline;
            const VariableDeclaration* Declaration = nullptr;
            bool ReadOnly = false;
        };
        struct Graph
        {
            Impl* Owner;
            const NodeLowerer::Data* Type;
            GraphLifetime::Handle Handle;
            VEUtils::Array<Cell> Fields;
            bool Initializing = false, SkipDestroy = false;
            SharedGraphControl::Object Object{};
            bool Proxy = false;
            void* NativeData = nullptr;
            const VE_Reflect::Type* NativeType = nullptr;
            void* NativeWatch = nullptr;
            bool Destroying = false;
        };
        struct NativeDispatch
        {
            AssemblyProgram Program;
            const VE_Reflect::Function* Function = nullptr;
        };
        struct LifecyclePlan
        {
            const AssemblyProgram* Program = nullptr;
            MemoryLayout::Info Layout;
            CompositeValue Defaults;
        };
        VEUtils::Array<LifecyclePlan> LifecyclePlans;
        struct CopyPlan
        {
            const TypeInfo* Type = nullptr;
            size_t Size = 0;
            bool Trivial = false;
        };
        struct Method
        {
            VEUtils::Array<CopyPlan> CopyPlans;
            Impl* Owner;
            Graph* Self;
            RuntimeStorage Receiver;
            const AssemblyProgram* Program;
            CallBindings Calls;
            Interpreter VM;
            VEUtils::Array<TypeInfo> ReceiverTypes;
            VEUtils::Array<NativeDispatch*> NativeCalls;
            ~Method()
            {
                for (auto* call : NativeCalls)
                    delete call;
            }
        };
        struct CallbackTarget
        {
            Impl* Owner;
            const AssemblyProgram* Program;
            void* Handle = nullptr;
            uintptr_t Receiver = 0;
        };
        VEUtils::Array<CallbackTarget*> CallbackTargets;
        const NodeLowerer::Module& Module;
        const Source& Symbols;
        NativeResolver Native;
        void* NativeContext;
        RuntimeTypeRegistry Types;
        MemoryHeap Heap;
        GraphLifetime Graphs;
        VEUtils::Array<Graph*> Proxies;
        VEUtils::Array<Graph*> RetiredGraphs;
        bool DrainingRetiredGraphs = false;
        VEUtils::Array<GraphLifetime::Handle> Handles;
        VEUtils::Array<Cell> Globals;
        VEUtils::Array<Method*> Methods;
        VEUtils::Array<GraphLifetime::Handle> NativeGone;
        struct FunctionBody
        {
            const AssemblyProgram* Signature;
            AssemblyProgram Body;
            bool OptimizationRequested = false;
        };
        VEUtils::Array<FunctionBody*> Bodies;
        VEUtils::Array<AssemblyProgram*> DynamicSignatures;
        CompiledDispatcher Compiled = nullptr;
        void* CompiledContext = nullptr;
        size_t ActiveRuns = 0;
        const AssemblyProgram* Materialize(const AssemblyProgram& signature)
        {
            if (!signature.IsDeferred) return &signature;
            for (const auto* body : Bodies)
                if (body->Signature == &signature) return &body->Body;
            auto result = NodeLowerer::CompileFunction(Symbols, signature, false);
            if (!result.Success)
            {
                Failure = signature.Owner; Failure.Append("."); Failure.Append(signature.Name);
                Failure.Append(": "); Failure.Append(result.Error);
                return nullptr;
            }
            auto* body = new FunctionBody{&signature, static_cast<AssemblyProgram&&>(result.Optimized)};
            Bodies.Add(body);
            return &body->Body;
        }
        Text Failure;
        bool Initializing = false, Closing = false;
        Impl(const NodeLowerer::Module& m, const Source& s, NativeResolver n, void* c)
            : Module(m), Symbols(m.Symbols(s)), Native(n), NativeContext(c), Types(m, s)
        {
        }
        ~Impl()
        {
            FunctionLookup::CompilationScope scope(Symbols);
            Closing = true;
            for (auto* callback : CallbackTargets)
            {
                VE_Reflect::Callback::Revoke(callback->Handle);
                if (callback->Receiver)
                    SharedGraphControl::Drop(
                        SharedGraphControl::FromSlot(reinterpret_cast<void**>(callback->Receiver)));
                delete callback;
            }
            while (Handles.Count())
            {
                auto handle = Handles[Handles.Count() - 1];
                Handles.RemoveAt(Handles.Count() - 1);
                Graphs.Destroy(handle);
            }
            DrainRetiredGraphs();
            for (auto* method : Methods)
                delete method;
            for (auto* graph : Proxies)
            {
                SharedGraphControl::Drop(
                    SharedGraphControl::FromSlot(reinterpret_cast<void**>(graph->Handle.Identity)));
                delete graph;
            }
            for (auto* body : Bodies) delete body;
            for (auto* signature : DynamicSignatures) delete signature;
        }
        bool Fail(const char* value)
        {
            Failure = Text(value);
            return false;
        }
#include "ModuleNativeObjects.inc"
        static size_t Size(const TypeInfo& type, const Source* symbols = nullptr, const IContainer* scope = nullptr)
        {
            if (symbols)
            {
                MemoryLayout::Info layout;
                if (MemoryLayout::Get(type, symbols, scope, layout))
                    return layout.Size;
            }
            if (type.Format)
            {
                if (type.NativeSize)
                    return type.NativeSize;
                MemoryLayout::Info layout;
                return MemoryLayout::Get(type, nullptr, nullptr, layout) ? layout.Size : 0;
            }
            if (type.IsArray())
            {
                StateArray array;
                Text error;
                return array.Configure(type, error) ? array.Size() : 0;
            }
            if (type.IsWildcard())
                return sizeof(WildcardValue);
            if (type.PackedBitCount() > 64)
            {
                const size_t count = type.PackedBitCount();
                return count / 8 + (count % 8 != 0);
            }
            return Interpreter::ScalarSize(Interpreter::ScalarType(type));
        }
        static RuntimeStorage View(Cell& field, bool initializing = false)
        {
            const bool readOnly = field.ReadOnly && !initializing;
            if (field.Inline.Address)
            {
                auto value = field.Inline;
                value.ReadOnly = readOnly;
                return value;
            }
            if (field.Type.Type == TypeInfo::Kind::Graph && !field.Type.IsArray() && !field.Type.Format)
                return {&field.GraphValue, sizeof(field.GraphValue), Scalar::Opaque, readOnly};
            if (field.Type.Format || field.Type.Type == TypeInfo::Kind::Struct)
                return {field.Composite.Data(), field.Composite.Size(), Scalar::Opaque, readOnly};
            if (field.Type.IsArray() || field.Type.PackedBitCount() > 64)
                return {field.Array.Data(), field.Array.Size(), Scalar::Opaque, readOnly};
            if (field.Type.IsWildcard())
                return {&field.Any, sizeof(WildcardValue), Scalar::Opaque, readOnly};
            return {&field.Bits, Size(field.Type), Interpreter::ScalarType(field.Type), readOnly,
                    0, static_cast<unsigned>(field.Type.PackedBitCount())};
        }
        static Cell* Find(VEUtils::Array<Cell>& fields, const char* name)
        {
            for (auto& cell : fields)
                if (!strcmp(cell.Name.CStr(), name))
                    return &cell;
            return nullptr;
        }
        Graph* Instance(uintptr_t identity)
        {
            if (!identity)
                return nullptr;
            if (auto* graph = static_cast<Graph*>(Graphs.Payload({identity})))
                return graph;
            for (auto* graph : Proxies)
                if (graph->Handle.Identity == identity)
                    return SharedGraphControl::Valid(SharedGraphControl::FromSlot(reinterpret_cast<void**>(identity)))
                               ? graph
                               : nullptr;
            auto* control = SharedGraphControl::FromSlot(reinterpret_cast<void**>(identity));
            if (!SharedGraphControl::Valid(control) || !control->Type.Name)
                return nullptr;
            const auto* declaration = GraphType(Text(control->Type.Name));
            if (!declaration)
                for (const auto& candidate : Module.Containers)
                    if (candidate.Kind == IContainer::ContainerKind::Graph &&
                        Types.Find(candidate.Name.CStr())->Id == control->Type.Id)
                    {
                        declaration = &candidate;
                        break;
                    }
            if (!declaration)
                return nullptr;
            const auto* expected = Types.Find(declaration->Name.CStr());
            if (!expected || expected->Size != control->Type.Size ||
                expected->PayloadSize != control->Type.PayloadSize ||
                expected->PayloadAlignment != control->Type.PayloadAlignment)
                return nullptr;
            for (const auto& field : expected->Fields)
            {
                const auto* actual = control->Type.FindField(field.Name);
                if (!actual || !actual->HasOffset || actual->Offset != field.Offset || !actual->Value.Type ||
                    actual->Value.Type->Id != field.Value.Type->Id)
                    return nullptr;
            }
            auto* graph = new Graph{this, declaration, {identity}, {}, false, false};
            graph->Object = SharedGraphControl::View(control);
            graph->Proxy = true;
            for (const auto& field : declaration->Fields)
                if (!Add(graph->Fields, field))
                {
                    delete graph;
                    return nullptr;
                }
            if (!Attach(*graph, false))
            {
                delete graph;
                return nullptr;
            }
            SharedGraphControl::Hold(control);
            Proxies.Add(graph);
            return graph;
        }
        const NodeLowerer::Data* GraphType(const Text& name) const
        {
            for (const auto& type : Module.Containers)
                if (type.Kind == IContainer::ContainerKind::Graph && type.Name.Equals(name))
                    return &type;
            return nullptr;
        }
        const AssemblyProgram* Function(const char* owner, const char* name) const
        {
            for (const auto& f : Module.Functions)
                if (!strcmp(f.Owner.CStr(), owner) && !strcmp(f.Name.CStr(), name))
                    return &f;
            return nullptr;
        }
        bool Add(VEUtils::Array<Cell>& fields, const AssemblyProgram::Field& source)
        {
            if (Find(fields, source.Name.CStr()))
                return true;
            const IContainer* scope = nullptr;
            for (const auto& type : Module.Containers)
                if (type.Name.Equals(source.Owner))
                {
                    scope = type.Declaration;
                    break;
                }
            Cell cell;
            cell.Name = source.Name;
            cell.Type = FunctionLookup(Symbols, scope).ResolveType(source.Type);
            cell.Declaration = source.Declaration;
            cell.ReadOnly = source.IsReadOnly;
            if (cell.Type.Type == TypeInfo::Kind::Graph && !cell.Type.Format && !cell.Type.IsArray())
                cell.GraphValue.SetType(*Types.Get(cell.Type, scope));
            if (cell.Type.Format || cell.Type.Type == TypeInfo::Kind::Struct)
            {
                Text error;
                if (!cell.Composite.Configure(
                        cell.Type,
                        &Symbols,
                        scope,
                        error,
                        cell.Declaration && cell.Declaration->HasDefault ? cell.Declaration->Default.Get() : nullptr,
                        &Types))
                {
                    Failure = error;
                    return false;
                }
            }
            else if (cell.Type.Type != TypeInfo::Kind::Graph && !Size(cell.Type))
                return Fail("Unsupported module field storage type.");
            if (!cell.Type.Format && (cell.Type.IsArray() || cell.Type.PackedBitCount() > 64))
            {
                Text error;
                if (!cell.Array.Configure(cell.Type, error))
                {
                    Failure = error;
                    return false;
                }
            }
            fields.Add(static_cast<Cell&&>(cell));
            return true;
        }
        static bool Resolve(void* data, const char* name, const TypeInfo*, RuntimeStorage& out)
        {
            auto& method = *static_cast<Method*>(data);
            auto& owner = *method.Owner;
            for (const auto& callback : method.Program->Callbacks)
                if (callback.Symbol.Equals(Text(name)))
                {
                    const auto* program = owner.Function(callback.Owner.CStr(), callback.Name.CStr());
                    if (!program)
                        return false;
                    const uintptr_t receiver =
                        callback.Receiver.Length() && method.Self ? method.Self->Handle.Identity : 0;
                    if (callback.Receiver.Length() && !receiver)
                        return false;
                    CallbackTarget* target = nullptr;
                    for (auto* existing : owner.CallbackTargets)
                        if (existing->Program == program && existing->Receiver == receiver)
                            target = existing;
                    if (!target)
                    {
                        target = new CallbackTarget{&owner, program};
                        target->Receiver = receiver;
                        if (receiver)
                            SharedGraphControl::Hold(SharedGraphControl::FromSlot(reinterpret_cast<void**>(receiver)));
                        target->Handle = VE_Reflect::Callback::Create(
                            [](void* context, void* const* args, size_t count)
                            {
                                auto& target = *static_cast<CallbackTarget*>(context);
                                if (target.Owner->Closing)
                                    return false;
                                Graph* self = target.Receiver ? target.Owner->Instance(target.Receiver) : nullptr;
                                if (target.Receiver && !self)
                                    return false;
                                return target.Owner->Run(*target.Program, self, args, count) ==
                                       ExecutionState::Completed;
                            },
                            target);
                        owner.CallbackTargets.Add(target);
                    }
                    out = {&target->Handle, sizeof(void*), Scalar::Pointer, true};
                    return true;
                }
            if (!strcmp(name, "this") && method.Self)
            {
                out = method.Receiver.Address ? method.Receiver
                                             : RuntimeStorage{&method.Self->Object, sizeof(method.Self->Object), Scalar::Opaque, false};
                return true;
            }
            if (method.Self && !strncmp(name, "this.", 5))
            {
                if (auto* field = Find(method.Self->Fields, name + 5))
                {
                    out = View(*field, method.Self->Initializing);
                    return true;
                }
            }
            if (auto* field = Find(owner.Globals, name))
            {
                out = View(*field, owner.Initializing);
                return true;
            }
            for (const auto& container : owner.Module.Containers)
                if (container.Kind == IContainer::ContainerKind::Library)
                    for (const auto& field : container.Fields)
                    {
                        Text qualified = container.Name;
                        qualified.Append(".");
                        qualified.Append(field.Declaration ? field.Declaration->Name : field.Name);
                        if (qualified.Equals(Text(name)))
                            if (auto* cell = Find(owner.Globals, field.Name.CStr()))
                            {
                                out = View(*cell, owner.Initializing);
                                return true;
                            }
                    }
            return false;
        }
        static bool ResolveMember(
            void* data, void* receiver, const char* name, const TypeInfo* expected, RuntimeStorage& out)
        {
            auto& method = *static_cast<Method*>(data);
            auto& owner = *method.Owner;
            if (!receiver)
            {
                if (!expected)
                    return false;
                out = {nullptr,
                       Size(*expected, &owner.Symbols, method.Program->Declaration),
                       expected->IsArray() || expected->IsWildcard() ? Scalar::Opaque
                                                                     : Interpreter::ScalarType(*expected),
                       false};
                return out.Size != 0;
            }
            auto* graph = owner.Instance(reinterpret_cast<uintptr_t>(receiver));
            // Final release invalidates external handles before running Destroy, but
            // that executing method still owns a valid borrowed self context.
            if (!graph && method.Self && method.Self->Destroying &&
                method.Self->Handle.Identity == reinterpret_cast<uintptr_t>(receiver))
                graph = method.Self;
            if (!graph)
                return false;
            if (auto* field = Find(graph->Fields, name))
            {
                out = View(*field, graph->Initializing);
                return true;
            }
            if (graph->NativeData && owner.NativeField(*graph, name, out))
                return true;
            return false;
        }
        InterpreterHost Host(Method& method)
        {
            InterpreterHost host;
            host.RuntimeTypes = &Types;
            host.Symbols = &Symbols;
            host.Memory = &Heap;
            host.Context = &method;
            if (method.Self)
            {
                if (!method.Receiver.Address)
                    method.Receiver = {&method.Self->Object, sizeof(method.Self->Object), Scalar::Opaque, false};
                host.Receiver = &method.Receiver;
            }
            host.Resolve = Resolve;
            host.ResolveMember = ResolveMember;
            host.AssemblyExecutor = Execute;
            host.CopyValue = [](void* data, const TypeInfo& type, void* to, const void* from)
            {
                auto& method = *static_cast<Method*>(data);
                CopyPlan* plan = nullptr;
                for (auto& old : method.CopyPlans)
                    if (old.Type == &type)
                    {
                        plan = &old;
                        break;
                    }
                if (!plan)
                {
                    MemoryLayout::Info layout;
                    CopyPlan item;
                    item.Type = &type;
                    if (MemoryLayout::Get(type, &method.Owner->Symbols, method.Program->Declaration, layout))
                    {
                        item.Size = layout.Size;
                        item.Trivial = layout.Trivial && !layout.Managed;
                    }
                    method.CopyPlans.Add(item);
                    plan = &method.CopyPlans[method.CopyPlans.Count() - 1];
                }
                if (plan->Trivial)
                {
                    memmove(to, from, plan->Size);
                    return true;
                }
                Text error;
                const bool okay = CompositeValue::CopyValue(type,
                                                            to,
                                                            from,
                                                            method.Owner->Symbols,
                                                            method.Program->Declaration,
                                                            error,
                                                            CopyGraphValue,
                                                            method.Owner);
                if (!okay)
                    method.Owner->Failure = error;
                return okay;
            };
            host.GraphRefCount = [](void*, uintptr_t identity, uint64_t& count)
            {
                count = SharedGraphControl::Count(SharedGraphControl::FromSlot(reinterpret_cast<void**>(identity)));
                return true;
            };
            host.GraphElementIdentity = [](void*, const void* address, uintptr_t& identity)
            {
                const auto& reference = *static_cast<const GraphLifetime::Reference*>(address);
                identity = reference.IsValid() ? reference.Identity() : 0;
                return true;
            };
            host.GraphElementRetain = [](void* data, uintptr_t identity)
            { return !identity || static_cast<Method*>(data)->Owner->Graphs.Retain({identity}); };
            host.GraphElementCommit = [](void* data, void* address, uintptr_t identity)
            {
                auto& owner = *static_cast<Method*>(data)->Owner;
                if (address)
                {
                    auto& reference = *static_cast<GraphLifetime::Reference*>(address);
                    if (identity)
                    {
                        if (!owner.Graphs.Acquire({identity}, reference))
                            return false;
                    }
                    else
                        reference.Reset();
                }
                if (identity)
                    owner.Graphs.Release({identity});
                return true;
            };
            host.InitializeLocal =
                [](void* data, const VariableDeclaration& declaration, const TypeInfo& type, RuntimeStorage& storage)
            {
                if (!storage.Address || storage.Size != sizeof(GraphLifetime::Reference))
                    return false;
                return static_cast<Method*>(data)->Owner->InitializeArray(
                    declaration, type, *static_cast<GraphLifetime::Reference*>(storage.Address));
            };
            host.ReleaseLocal = [](void*, const TypeInfo&, RuntimeStorage& storage)
            {
                if (storage.Address)
                    static_cast<GraphLifetime::Reference*>(storage.Address)->Reset();
            };
            return host;
        }
        bool InitializeArray(const VariableDeclaration& declaration,
                             const TypeInfo& type,
                             GraphLifetime::Reference& destination)
        {
            const auto& create = *declaration.Construct;
            destination.Reset();
            uintptr_t identity = 0;
            auto* graph = Construct(type.Name, identity);
            if (!graph)
                return false;
            destination.Adopt({identity});
            CompositeValue buffer;
            Text error;
            if (!buffer.Configure(create.BufferType, &Symbols, nullptr, error, create.Initializer.Get(), &Types))
            {
                Failure = Text("Array constructor buffer ");
                Failure.Append(declaration.Name);
                Failure.Append(": ");
                Failure.Append(error);
                destination.Reset();
                return false;
            }
            const auto& data = *static_cast<const FormatArrayData*>(buffer.Data());
            const auto* constructor = Function(type.Name.CStr(), create.ConstructorName.CStr());
            if (!constructor || constructor->Parameters.Count() != 1)
            {
                destination.Reset();
                return Fail("Cannot resolve captured array constructor.");
            }
            void* args[] = {constructor->Parameters[0].Type.Format ? buffer.Data() : data.Data};
            if (Run(*constructor, graph, args, 1) != ExecutionState::Completed)
            {
                destination.Reset();
                return false;
            }
            return true;
        }
        bool Initialize(VEUtils::Array<Cell>& fields, Graph* self)
        {
            AssemblyProgram initializer;
            initializer.Owner = self ? self->Type->Name : Text();
            if (self)
            {
                initializer.ReceiverType = initializer.Owner;
                initializer.ReceiverType.Append("Data");
            }
            const auto emit = [&](Text text)
            {
                AssemblyInstruction op;
                if (!op.TryParshe(text))
                    return false;
                initializer.Code.Add(op);
                initializer.Origins.Add({});
                return true;
            };
            for (auto& cell : fields)
            {
                if (cell.Declaration && cell.Declaration->Construct)
                {
                    if (!InitializeArray(*cell.Declaration,
                                         cell.Type,
                                         *static_cast<GraphLifetime::Reference*>(View(cell, true).Address)))
                        return false;
                    continue;
                }
                if (cell.Type.Format || cell.Type.Type == TypeInfo::Kind::Struct)
                    continue;
                if (!cell.Declaration || !cell.Declaration->HasDefault || !cell.Declaration->Default)
                    continue;
                if (cell.Type.Type == TypeInfo::Kind::Bit)
                {
                    CompositeInitializer::BitBytes bytes;
                    Text error;
                    if (!CompositeInitializer::PackBits(cell.Type, *cell.Declaration->Default, &bytes, error))
                    {
                        Failure = error;
                        return false;
                    }
                    const auto storage = View(cell, true);
                    memset(storage.Address, 0, storage.Size);
                    if (bytes.Count())
                        memcpy(storage.Address, &bytes[0], bytes.Count());
                    continue;
                }
                if (cell.Type.IsArray())
                {
                    Text error;
                    if (!cell.Array.Initialize(*cell.Declaration->Default, error))
                    {
                        Failure = error;
                        return false;
                    }
                    if (cell.Inline.Address)
                        memcpy(cell.Inline.Address, cell.Array.Data(), cell.Array.Size());
                    continue;
                }
                if (cell.Type.Type == TypeInfo::Kind::Graph || cell.Type.IsWildcard())
                    return Fail("Graph and Wildcard fields must be constructed explicitly.");
                Text operand = self ? Text("this.") : Text();
                operand.Append(cell.Name.CStr());
                AssemblyProgram::Field field;
                field.Name = cell.Name;
                field.Owner = initializer.Owner;
                field.Type = cell.Type;
                field.IsGlobal = !self;
                field.Declaration = cell.Declaration;
                initializer.Fields.Add(field);
                Text literal;
                for (const auto& token : cell.Declaration->Default->Tokens)
                    literal.Append(token.text.CStr());
                Text op("move r0,");
                op.Append(literal.CStr());
                op.Append(";");
                if (!emit(op))
                    return Fail("Invalid field initializer.");
                op = Text("store r0,");
                op.Append(operand.CStr());
                op.Append(";");
                if (!emit(op))
                    return false;
            }
            emit(Text("ret;"));
            AssemblyValidator::Context resolveContext;
            resolveContext.Symbols = &Symbols;
            resolveContext.Scope = self ? self->Type->Declaration : nullptr;
            const auto resolved = AssemblyValidator::Resolve(initializer, resolveContext);
            if (!resolved.Success)
            {
                Failure = resolved.Failure.Message;
                return false;
            }
            Method context;
            context.Owner = this;
            context.Self = self;
            context.Program = &initializer;
            Interpreter vm;
            ExecutionDiagnostic diagnostic;
            if (self)
                self->Initializing = true;
            else
                Initializing = true;
            const bool bound = vm.Bind(initializer, Host(context), nullptr, diagnostic);
            const bool okay = bound && vm.Begin() == ExecutionState::Completed;
            if (self)
                self->Initializing = false;
            else
                Initializing = false;
            return okay || Fail("Cannot execute module field initializers.");
        }
        const AssemblyProgram* Target(const AssemblyProgram::Callee& callee)
        {
            for (const auto& f : Module.Functions)
                if (f.Declaration == callee.Declaration)
                    return &f;
            for (const auto* f : DynamicSignatures)
                if (f->Declaration == callee.Declaration) return f;
            if (callee.Declaration && callee.Declaration->Type != NodeDeclaration::Event &&
                !ExternalSignature::IsCpp(*callee.Declaration))
            {
                auto prepared = NodeLowerer::PrepareFunction(Symbols, *callee.Declaration, callee.TargetDeclaration);
                if (!prepared.Success) { Failure = prepared.Error; return nullptr; }
                auto* signature = new AssemblyProgram(static_cast<AssemblyProgram&&>(prepared.Optimized));
                DynamicSignatures.Add(signature);
                return signature;
            }
            return nullptr;
        }
        Method* Bind(const AssemblyProgram& signature, Graph* self)
        {
            const auto* compiled = Materialize(signature);
            if (!compiled) return nullptr;
            const auto& program = *compiled;
            for (auto* old : Methods)
                if (old && old->Program == &program && old->Self == self)
                    return old;
            auto* method = new Method;
            method->Owner = this;
            method->Self = self;
            method->Program = &program;
            method->ReceiverTypes.Resize(program.Callees.Count());
            bool reused = false;
            for (auto*& vacant : Methods)
                if (!vacant)
                {
                    vacant = method;
                    reused = true;
                    break;
                }
            if (!reused)
                Methods.Add(method);
            struct PendingMethod
            {
                Impl& Owner;
                Method* Value;
                bool Linked = false;
                ~PendingMethod()
                {
                    if (Linked) return;
                    for (auto*& cached : Owner.Methods) if (cached == Value) cached = nullptr;
                    delete Value;
                }
            } pending{*this, method};
            for (size_t n = 0; n < program.Callees.Count(); ++n)
            {
                const auto& callee = program.Callees[n];
                const auto* target = Target(callee);
                if (target)
                {
                    VEUtils::Array<CallParameter> parameters;
                    if (callee.HasReceiver)
                    {
                        auto& type = method->ReceiverTypes[n];
                        type.Type = TypeInfo::Kind::Graph;
                        type.Name = callee.Owner;
                        type = FunctionLookup(Symbols).ResolveType(type);
                        CallParameter p;
                        p.AssemblyType = &type;
                        p.Size = sizeof(GraphLifetime::Reference);
                        p.Alignment = alignof(GraphLifetime::Reference);
                        p.Pass = Passing::Reference;
                        p.Writable = true;
                        parameters.Add(p);
                    }
                    for (const auto& parameter : target->Parameters)
                        if (!parameter.Type.Name.Equals(Text("exec")))
                        {
                            CallParameter p;
                            p.AssemblyType = &parameter.Type;
                            p.SourceParameter = parameter.Declaration;
                            p.Size = Size(parameter.Type, &Symbols, target->Declaration);
                            MemoryLayout::Info layout;
                            p.Alignment = MemoryLayout::Get(parameter.Type, &Symbols, target->Declaration, layout)
                                              ? layout.Alignment
                                              : (p.Size > 8 ? 8 : p.Size);
                            p.Pass = parameter.IsReference ? Passing::Reference
                                     : parameter.IsOutput  ? Passing::Result
                                                           : Passing::Value;
                            p.Writable = parameter.IsOutput || (!parameter.IsReadOnly && parameter.IsReference);
                            parameters.Add(p);
                        }
                    if (method->Calls.AddAssembly(callee.Symbol.CStr(),
                                                  *target,
                                                  nullptr,
                                                  parameters.Data(),
                                                  parameters.Count(),
                                                  nullptr,
                                                  callee.Declaration) != CallError::None)
                    {
                        Fail("Cannot bind graph/module call signature.");
                        return nullptr;
                    }
                }
                else
                {
                    Text error;
                    const auto* native = Native ? Native(NativeContext, callee, error) : nullptr;
                    if (!native)
                    {
                        Failure = error.Length() ? error : Text("Unbound native event.");
                        return nullptr;
                    }
                    if (callee.HasReceiver)
                    {
                        if (!BindNativeGraphCall(*method, n, callee, *native))
                            return nullptr;
                    }
                    else if (method->Calls.AddNative(callee.Symbol.CStr(), *native, callee.Declaration) !=
                             CallError::None)
                    {
                        Fail("Cannot bind native event.");
                        return nullptr;
                    }
                }
            }
            // Raw ASM calls are already declaration-resolved by the validator, but
            // do not pass through high-level node-call binding.
            for (const auto& op : program.Code)
                if (op.Kind == AssemblyInstruction::Call && op.Paramiters.Count())
                {
                    const auto& operand = op.Paramiters[0];
                    bool linked = false;
                    for (const auto& callee : program.Callees)
                        if (callee.Symbol.Equals(operand.ParamiterText) &&
                            callee.Declaration == operand.CallableDeclaration)
                        {
                            linked = true;
                            break;
                        }
                    if (linked)
                        continue;
                    const AssemblyProgram* target = nullptr;
                    for (const auto& candidate : Module.Functions)
                        if (candidate.Declaration == operand.CallableDeclaration)
                        {
                            target = &candidate;
                            break;
                        }
                    if (!target && operand.CallableDeclaration)
                    {
                        AssemblyProgram::Callee callee;
                        callee.Declaration = operand.CallableDeclaration;
                        target = Target(callee);
                    }
                    if (!target) continue;
                    VEUtils::Array<CallParameter> parameters;
                    if (target->ReceiverType.Length())
                    {
                        CallParameter p;
                        p.AssemblyType = &target->CompilerValueType;
                        p.Size = sizeof(GraphLifetime::Reference);
                        p.Alignment = alignof(GraphLifetime::Reference);
                        p.Pass = Passing::Reference;
                        p.Writable = true;
                        parameters.Add(p);
                    }
                    for (const auto& parameter : target->Parameters)
                        if (!parameter.Type.Name.Equals(Text("exec")))
                        {
                            CallParameter p;
                            p.AssemblyType = &parameter.Type;
                            p.SourceParameter = parameter.Declaration;
                            p.Size = Size(parameter.Type, &Symbols, target->Declaration);
                            MemoryLayout::Info layout;
                            p.Alignment = MemoryLayout::Get(parameter.Type, &Symbols, target->Declaration, layout)
                                              ? layout.Alignment
                                              : (p.Size > 8 ? 8 : p.Size);
                            p.Pass = parameter.IsReference ? Passing::Reference
                                     : parameter.IsOutput  ? Passing::Result
                                                           : Passing::Value;
                            p.Writable = parameter.IsOutput || (!parameter.IsReadOnly && parameter.IsReference);
                            parameters.Add(p);
                        }
                    const auto added = method->Calls.AddAssembly(operand.ParamiterText.CStr(),
                                                                 *target,
                                                                 nullptr,
                                                                 parameters.Data(),
                                                                 parameters.Count(),
                                                                 nullptr,
                                                                 operand.CallableDeclaration);
                    if (added != CallError::None && added != CallError::DuplicateTarget)
                    {
                        Fail("Cannot bind raw ASM callable.");
                        return nullptr;
                    }
                }
            ExecutionDiagnostic diagnostic;
            if (!method->VM.Bind(program, Host(*method), &method->Calls, diagnostic))
            {
                Describe(program, diagnostic);
                return nullptr;
            }
            pending.Linked = true;
            return method;
        }
        static bool IsGraphCopy(const AssemblyProgram& function)
        {
            return function.ReceiverType.Length() && function.Name.Equals(Text("Copy")) &&
                   function.Parameters.Count() == 1 && function.Parameters[0].IsReference &&
                   function.Parameters[0].IsReadOnly && function.Parameters[0].Type.Type == TypeInfo::Kind::Graph &&
                   function.Parameters[0].Type.Name.Equals(function.Owner);
        }
        static bool CopyGraphValue(void* context,
                                   const TypeInfo& type,
                                   GraphLifetime::Reference& to,
                                   const GraphLifetime::Reference& from,
                                   Text& error)
        {
            auto& owner = *static_cast<Impl*>(context);
            if (!from.IsValid())
            {
                to.Reset();
                return true;
            }
            auto* source = owner.Instance(from.Identity());
            const AssemblyProgram* copy = nullptr;
            for (const auto& candidate : owner.Module.Functions)
                if (candidate.Owner.Equals(type.Name) && IsGraphCopy(candidate))
                {
                    copy = &candidate;
                    break;
                }
            if (!source || !copy || copy->CompilerValueOperation || copy->Parameters.Count() != 1)
            {
                error = Text("Graph array elements require user Copy(in const Graph& source).");
                return false;
            }
            uintptr_t handle = 0;
            auto* target = owner.Construct(type.Name, handle);
            if (!target)
                return false;
            void* arguments[] = {const_cast<SharedGraphControl::Object*>(&from.__Object)};
            if (owner.Run(*copy, target, arguments, 1) != ExecutionState::Completed)
            {
                owner.Graphs.Release({handle});
                error = owner.Failure;
                return false;
            }
            if (!owner.Graphs.Acquire({handle}, to))
            {
                owner.Graphs.Release({handle});
                return false;
            }
            owner.Graphs.Release({handle});
            return true;
        }
        static bool CustomEquality(
            void* context, const TypeInfo& type, const void* a, const void* b, bool& result, bool& handled, Text& error)
        {
            auto& owner = *static_cast<Impl*>(context);
            const auto* function = owner.Function(type.Name.CStr(), "Equles");
            handled = false;
            if (!function || function->CompilerValueOperation || function->Parameters.Count() != 3 ||
                function->ReceiverType.Length())
                return true;
            uintptr_t first = 0, second = 0;
            if (type.Type == TypeInfo::Kind::Graph)
            {
                (void)first;
                (void)second;
            }
            void* args[] = {const_cast<void*>(a), const_cast<void*>(b), &result};
            handled = true;
            if (owner.Run(*function, nullptr, args, 3) == ExecutionState::Completed)
                return true;
            error = owner.Failure;
            return false;
        }
        bool ValueOperation(const AssemblyProgram& program, void* const* args, size_t count)
        {
            using Operation = IContainer::ValueOperation;
            const auto operation = static_cast<Operation>(program.CompilerValueOperation);
            if (count != program.Parameters.Count() || (count && !args))
                return Fail("Invalid value-operation arguments.");
            LifecyclePlan* plan = nullptr;
            for (auto& old : LifecyclePlans)
                if (old.Program == &program)
                {
                    plan = &old;
                    break;
                }
            if (!plan)
            {
                LifecyclePlan item;
                item.Program = &program;
                if (!MemoryLayout::Get(program.CompilerValueType, &Symbols, program.Declaration, item.Layout))
                {
                    if (!program.CompilerValueType.NativeSize)
                        return Fail("Cannot resolve element lifecycle layout.");
                    item.Layout.Size = program.CompilerValueType.NativeSize;
                    item.Layout.Alignment = program.CompilerValueType.NativeAlignment;
                    item.Layout.Managed = program.CompilerValueManaged;
                    item.Layout.Trivial = false;
                }
                LifecyclePlans.Add(static_cast<LifecyclePlan&&>(item));
                plan = &LifecyclePlans[LifecyclePlans.Count() - 1];
            }
            const auto layout = plan->Layout;
            if (layout.Trivial && !layout.Managed)
            {
                if (operation == Operation::Copy)
                {
                    memmove(args[0], args[1], layout.Size);
                    return true;
                }
                if (operation == Operation::Make || operation == Operation::Destroy)
                {
                    Text error;
                    if (!plan->Defaults.Data() &&
                        !plan->Defaults.Configure(
                            program.CompilerValueType, &Symbols, program.Declaration, error, nullptr, &Types))
                    {
                        Failure = error;
                        return false;
                    }
                    return plan->Defaults.CopyTo(args[0], error) || Fail(error.CStr());
                }
            }
            if (operation == Operation::Reflection)
            {
                *static_cast<const VE_TypeInfo**>(args[1]) = Types.Get(program.CompilerValueType);
                void* data = args[0];
                if (program.CompilerValueType.Type == TypeInfo::Kind::Graph && !program.CompilerValueType.IsArray() &&
                    !program.CompilerValueType.Format)
                {
                    data = static_cast<GraphLifetime::Reference*>(args[0])->Payload();
                }
                *static_cast<void**>(args[2]) = data;
                return true;
            }
            if (operation == Operation::SizeOf)
            {
                *static_cast<uint64_t*>(args[0]) = layout.Size;
                return true;
            }
            if (operation == Operation::Destroy || operation == Operation::Make)
            {
                CompositeValue::DestroyValue(program.CompilerValueType, args[0], Symbols, program.Declaration);
                Text error;
                return CompositeValue::ConstructValue(program.CompilerValueType,
                                                      args[0],
                                                      nullptr,
                                                      Symbols,
                                                      program.Declaration,
                                                      error,
                                                      nullptr,
                                                      nullptr,
                                                      &Types) ||
                       Fail(error.CStr());
            }
            if (operation == Operation::Copy)
            {
                if (args[0] == args[1])
                    return true;
                Text error;
                void* temporary = FormatAllocate(layout.Size, layout.Alignment);
                if (!temporary)
                    return Fail("Cannot allocate lifecycle copy temporary.");
                if (!CompositeValue::ConstructValue(program.CompilerValueType,
                                                    temporary,
                                                    args[1],
                                                    Symbols,
                                                    program.Declaration,
                                                    error,
                                                    CopyGraphValue,
                                                    this,
                                                    &Types))
                {
                    FormatFree(temporary);
                    Failure = error;
                    return false;
                }
                CompositeValue::DestroyValue(program.CompilerValueType, args[0], Symbols, program.Declaration);
                const bool okay = CompositeValue::MoveValue(
                    program.CompilerValueType, args[0], temporary, Symbols, program.Declaration, error);
                FormatFree(temporary);
                if (!okay)
                    Failure = error;
                return okay;
            }
            if (operation == Operation::Equals)
            {
                if (program.CompilerValueType.Type == TypeInfo::Kind::Graph)
                {
                    const auto a = static_cast<GraphLifetime::Reference*>(args[0])->Identity(),
                               b = static_cast<GraphLifetime::Reference*>(args[1])->Identity();
                    *static_cast<bool*>(args[2]) = a == b || (!Instance(a) && !Instance(b));
                    return true;
                }
                bool equal = false;
                Text error;
                if (!CompositeValue::EqualValue(program.CompilerValueType,
                                                args[0],
                                                args[1],
                                                Symbols,
                                                program.Declaration,
                                                equal,
                                                error,
                                                CustomEquality,
                                                this))
                {
                    Failure = error;
                    return false;
                }
                *static_cast<bool*>(args[2]) = equal;
                return true;
            }
            return Fail("Unknown generated type lifecycle operation.");
        }
        void Describe(const AssemblyProgram& program, const ExecutionDiagnostic& diagnostic)
        {
            Text cause = Failure;
            char position[64];
            snprintf(position,
                     sizeof(position),
                     " at instruction %zu operand %zu (call %u)",
                     diagnostic.Instruction,
                     diagnostic.Operand,
                     unsigned(diagnostic.Call.Error));
            Failure = program.Owner;
            Failure.Append(".");
            Failure.Append(program.Name);
            Failure.Append(": ");
            Failure.Append(Interpreter::ErrorName(diagnostic.Error));
            Failure.Append(position);
            if (diagnostic.Instruction < program.Code.Count())
            {
                auto instruction = program.Code[diagnostic.Instruction];
                Failure.Append(" [");
                Failure.Append(instruction.Generate());
                Failure.Append("]");
            }
            if (cause.Length())
            {
                Failure.Append(" -- ");
                Failure.Append(cause);
            }
        }
        ExecutionState Run(
            const AssemblyProgram& signature, Graph* self, void* const* args, size_t count,
            const char* entry = nullptr, GraphLifetime::Reference* receiver = nullptr)
        {
            FunctionLookup::CompilationScope scope(Symbols);
            struct ActiveRun
            {
                Impl& Owner;
                ~ActiveRun()
                {
                    if (--Owner.ActiveRuns == 0)
                    {
                        Owner.DrainNativeGone();
                        Owner.DrainRetiredGraphs();
                    }
                }
            };
            ++ActiveRuns;
            ActiveRun active{*this};
            ExecutionState nativeState = ExecutionState::Empty;
            if (!Closing && !entry && Compiled &&
                Compiled(CompiledContext, signature, self ? self->Handle.Identity : 0, args, count, nativeState))
            {
                if (nativeState == ExecutionState::Failed) Fail("Compiled function invocation failed.");
                return nativeState;
            }
            const auto* compiled = Materialize(signature);
            if (!compiled) return ExecutionState::Failed;
            const auto& program = *compiled;
            if (program.CompilerValueOperation)
                return ValueOperation(program, args, count) ? ExecutionState::Completed : ExecutionState::Failed;
            if (Marked(program, "NativeCppConstructor") || Marked(program, "NativeCppCopyConstructor"))
                return ConstructNative(program, self, args, count) ? ExecutionState::Completed : ExecutionState::Failed;
            if (Marked(program, "NativeCppDestructor"))
                return ExecutionState::Completed; // Final native delete follows the complete script destructor.
            if (count && program.Parameters.Count() && program.Parameters[0].Type.IsArray() &&
                (program.Name.Equals(Text("Make")) ||
                 (program.Declaration &&
                  (program.Declaration->CompilerArrayConstructor || !program.Declaration->LiteralBaseField.IsEmpty()))))
            {
                Text baseName = program.Declaration && !program.Declaration->LiteralBaseField.IsEmpty()
                                    ? program.Declaration->LiteralBaseField
                                    : Text("base");
                Cell* base = self ? Find(self->Fields, baseName.CStr())
                                  : Find(Globals, AssemblyProgram::GlobalName(program.Owner, baseName).CStr());
                if (base)
                {
                    const auto& input = program.Parameters[0].Type;
                    FormatArrayData buffer;
                    if (input.Format)
                        buffer = *static_cast<const FormatArrayData*>(args[0]);
                    else
                    {
                        MemoryRange range;
                        Text shape = input.Name;
                        shape.Append(input.ArrayShape);
                        if (!MemoryRange::Parse(shape, range))
                            return ExecutionState::Failed;
                        buffer = {args[0], size_t(range.End.Value)};
                    }
                    Text error;
                    CompositeValue value;
                    if (!value.Configure(base->Type,
                                         &Symbols,
                                         self ? self->Type->Declaration : program.Declaration,
                                         error,
                                         nullptr,
                                         &Types) ||
                        !value.AssignArray(buffer.Data, buffer.Count, error) ||
                        !value.CopyTo(View(*base, true).Address, error))
                    {
                        Failure = error;
                        return ExecutionState::Failed;
                    }
                }
            }
            if (entry)
            {
                bool declared = false;
                for (const auto& name : program.Entries)
                    if (name.Equals(Text(entry)))
                        declared = true;
                if (!declared)
                {
                    Fail("Requested exec entry is not declared by this node.");
                    return ExecutionState::Failed;
                }
            }
            else if (!program.HasImplicitEntry && program.Entries.Count())
            {
                if (program.Entries.Count() != 1)
                {
                    Fail("Multiple explicit exec entries require InvokeEntry/InvokeGraphEntry.");
                    return ExecutionState::Failed;
                }
                entry = program.Entries[0].CStr();
            }
            auto* method = Bind(program, self);
            if (!method)
                return ExecutionState::Failed;
            if (method->VM.State() == ExecutionState::Running || method->VM.State() == ExecutionState::Suspended)
            {
                Fail("Node instance is already executing or suspended.");
                return ExecutionState::Failed;
            }
            // Borrow the caller's wrapper, not the instance metadata's copied
            // view. Destroy/Make can replace this handle while parent calls run.
            if (self)
                method->Receiver = {receiver ? static_cast<void*>(receiver) : &self->Object,
                                    sizeof(GraphLifetime::Reference), Scalar::Opaque, false};
            const auto state = method->VM.Invoke(args, count, entry);
            if (self && state != ExecutionState::Suspended)
                method->Receiver = {&self->Object, sizeof(self->Object), Scalar::Opaque, false};
            if (state != ExecutionState::Completed)
                Describe(program, method->VM.Diagnostic());
            return state;
        }
        static void DeleteGraph(void* data)
        {
            auto* graph = static_cast<Graph*>(data);
            auto& owner = *graph->Owner;
            for (size_t n = 0; n < owner.Handles.Count(); ++n)
                if (owner.Handles[n].Identity == graph->Handle.Identity)
                {
                    owner.Handles.RemoveAt(n);
                    break;
                }
            graph->Destroying = true;
            if (!graph->SkipDestroy)
                if (const auto* destructor = owner.Function(graph->Type->Name.CStr(), "Destroy"))
                    owner.Run(*destructor, graph, nullptr, 0);
            for (size_t n = graph->Fields.Count(); n > 0; --n)
            {
                auto& cell = graph->Fields[n - 1];
                if (cell.Inline.Address)
                    CompositeValue::DestroyValue(
                        cell.Type, cell.Inline.Address, owner.Symbols, graph->Type->Declaration);
                cell.Inline = {};
            }
            graph->Destroying = false;
            DisposeNative(*graph);
            // Payload/fields are finalized now, as in C++. Only execution
            // metadata is retired until no invocation can still reference it.
            owner.RetiredGraphs.Add(graph);
            if (!owner.ActiveRuns)
                owner.DrainRetiredGraphs();
        }
        void DrainRetiredGraphs()
        {
            if (DrainingRetiredGraphs)
                return;
            struct DrainGuard
            {
                bool& Active;
                ~DrainGuard()
                {
                    Active = false;
                }
            } guard{DrainingRetiredGraphs};
            DrainingRetiredGraphs = true;
            for (size_t n = 0; n < RetiredGraphs.Count();)
            {
                auto* graph = RetiredGraphs[n];
                bool busy = false;
                for (const auto* method : Methods)
                    if (method && method->Self == graph &&
                        (method->VM.State() == ExecutionState::Running || method->VM.State() == ExecutionState::Suspended))
                        busy = true;
                if (busy && !Closing)
                {
                    ++n;
                    continue;
                }
                RetiredGraphs.RemoveAt(n);
                // Releasing VM locals can run another graph destructor and
                // grow/reuse the method table. Keep indices, never references
                // into that table, across deletion.
                for (size_t m = 0; m < Methods.Count(); ++m)
                    if (Methods[m] && Methods[m]->Self == graph)
                    {
                        auto* retired = Methods[m];
                        Methods[m] = nullptr;
                        delete retired;
                    }
                delete graph;
            }
        }
        Graph* Construct(const Text& type, uintptr_t& destination)
        {
            if (Closing)
                return nullptr;
            const auto* declaration = GraphType(type);
            if (!declaration)
            {
                Fail("Unknown graph type.");
                return nullptr;
            }
            const auto* runtimeType = Types.Find(type.CStr());
            if (!runtimeType || !(runtimeType->Flags & VE_TypeInfo::PayloadLayoutKnown))
            {
                Fail("Graph payload layout is not available.");
                return nullptr;
            }
            auto* graph = new Graph{this, declaration, {}, {}, false, true};
            for (const auto& field : declaration->Fields)
                if (!Add(graph->Fields, field))
                {
                    delete graph;
                    return nullptr;
                }
            graph->Handle = Graphs.CreateLayout(graph, *runtimeType, DeleteGraph);
            if (!graph->Handle.Identity)
            {
                delete graph;
                Fail("Cannot allocate graph control.");
                return nullptr;
            }
            graph->Object = SharedGraphControl::View(Graphs.Control(graph->Handle));
            Handles.Add(graph->Handle);
            if (!Attach(*graph, true) || !Initialize(graph->Fields, graph))
            {
                Graphs.Destroy(graph->Handle);
                return nullptr;
            }
            graph->SkipDestroy = false;
            auto previous = GraphLifetime::Handle{destination};
            destination = graph->Handle.Identity;
            Graphs.Release(previous);
            return graph;
        }
        bool Attach(Graph& graph, bool construct)
        {
            auto* control = SharedGraphControl::FromSlot(reinterpret_cast<void**>(graph.Handle.Identity));
            if (!control || !control->Payload)
                return false;
            for (auto& cell : graph.Fields)
            {
                const auto* field = control->Type.FindField(cell.Name.CStr());
                if (!field || !field->HasOffset || !field->Value.Type)
                    return Fail("Missing reflected payload field offset.");
                const auto old = View(cell, true);
                if (field->Offset > control->Type.PayloadSize || old.Size > control->Type.PayloadSize - field->Offset)
                    return Fail("Payload field exceeds reflected layout.");
                void* address = static_cast<unsigned char*>(control->Payload) + field->Offset;
                if (construct)
                {
                    Text error;
                    if (cell.Type.Format || cell.Type.Type == TypeInfo::Kind::Struct ||
                        cell.Type.Type == TypeInfo::Kind::Graph || cell.Type.IsWildcard())
                    {
                        if (!CompositeValue::MoveValue(
                                cell.Type, address, old.Address, Symbols, graph.Type->Declaration, error))
                        {
                            Failure = error;
                            return false;
                        }
                    }
                    else
                        memcpy(address, old.Address, old.Size);
                }
                cell.Inline = old;
                cell.Inline.Address = address;
            }
            return true;
        }
        bool MoveState(Impl& previous)
        {
            struct CallbackTransfer
            {
                CallbackTarget* Target;
                const AssemblyProgram* Program;
                uintptr_t Receiver;
            };
            VEUtils::Array<CallbackTransfer> callbackTransfers;
            struct Transfer
            {
                Graph* Old;
                Graph* New;
            };
            VEUtils::Array<Transfer> transfers;
            Heap = previous.Heap;
            const auto copy =
                [&](auto&& recurse, VEUtils::Array<Cell>& destination, VEUtils::Array<Cell>& source) -> bool
            {
                for (auto& cell : destination)
                    if (auto* old = Find(source, cell.Name.CStr()))
                    {
                        if (cell.Type.Type != old->Type.Type || !cell.Type.Name.Equals(old->Type.Name) ||
                            !cell.Type.ArrayShape.Equals(old->Type.ArrayShape) || cell.ReadOnly != old->ReadOnly)
                            return Fail("Live update changes a field type/access; reload the instance.");
                        if (cell.ReadOnly)
                            continue;
                        if (cell.Type.Format || cell.Type.Type == TypeInfo::Kind::Struct)
                        {
                            auto to = View(cell, true), from = View(*old, true);
                            if (CompositeValue::HasGraphValue(cell.Type, from.Address, previous.Symbols, nullptr))
                                return Fail("Reload graph-owned composite state after editing.");
                            Text error;
                            if (!CompositeValue::CopyValue(
                                    cell.Type, to.Address, from.Address, Symbols, nullptr, error))
                            {
                                Failure = error;
                                return false;
                            }
                        }
                        else if (cell.Type.Type == TypeInfo::Kind::Graph)
                        {
                            auto* to = static_cast<GraphLifetime::Reference*>(View(cell, true).Address);
                            auto* from = static_cast<GraphLifetime::Reference*>(View(*old, true).Address);
                            auto* original = previous.Instance(from->Identity());
                            if (!original)
                            {
                                to->Reset();
                                continue;
                            }
                            Graph* target = nullptr;
                            for (const auto& item : transfers)
                                if (item.Old == original)
                                {
                                    target = item.New;
                                    Graphs.Retain(target->Handle);
                                    break;
                                }
                            if (!target)
                            {
                                uintptr_t identity = 0;
                                target = Construct(cell.Type.Name, identity);
                                if (!target)
                                    return false;
                                target->SkipDestroy = true;
                                transfers.Add(Transfer{original, target});
                                if (!recurse(recurse, target->Fields, original->Fields))
                                    return false;
                            }
                            to->Adopt(target->Handle);
                        }
                        else if (cell.Type.IsArray())
                        {
                            auto to = View(cell, true), from = View(*old, true);
                            if (to.Size != from.Size)
                                return Fail("Live update changes array storage; reload the instance.");
                            memcpy(to.Address, from.Address, to.Size);
                        }
                        else if (cell.Type.IsWildcard())
                        {
                            auto* to = static_cast<WildcardValue*>(View(cell, true).Address);
                            auto* from = static_cast<const WildcardValue*>(View(*old, true).Address);
                            if (from->Type.Identity && from->Type.Identity->Type == TypeInfo::Kind::Graph)
                                return Fail("Reload graph-erased Wildcard state after editing.");
                            if (!to->TryCopyFrom(*from))
                                return Fail("Cannot preserve Wildcard state.");
                        }
                        else
                        {
                            auto to = View(cell, true), from = View(*old, true);
                            if (to.Size != from.Size)
                                return Fail("Live update changes field layout.");
                            memcpy(to.Address, from.Address, to.Size);
                        }
                    }
                return true;
            };
            if (!copy(copy, Globals, previous.Globals))
                return false;
            // Validate every surviving callback before transferring native ownership.
            // The native delegate keeps the same lease; only its program/receiver change.
            for (auto* target : previous.CallbackTargets)
            {
                uintptr_t receiver = 0;
                if (target->Receiver)
                {
                    for (const auto& item : transfers)
                        if (item.Old->Handle.Identity == target->Receiver)
                            receiver = item.New->Handle.Identity;
                    if (!receiver)
                        continue;
                }
                const auto* function = Function(target->Program->Owner.CStr(), target->Program->Name.CStr());
                if (!function || function->IsAsync != target->Program->IsAsync ||
                    function->Parameters.Count() != target->Program->Parameters.Count())
                    return Fail("Live update changes a native callback signature; reload the instance.");
                for (size_t n = 0; n < function->Parameters.Count(); ++n)
                {
                    const auto& a = function->Parameters[n];
                    const auto& b = target->Program->Parameters[n];
                    if (a.Type.Type != b.Type.Type || !a.Type.Name.Equals(b.Type.Name) ||
                        !a.Type.ArrayShape.Equals(b.Type.ArrayShape) || a.IsOutput != b.IsOutput ||
                        a.IsReference != b.IsReference || a.IsReadOnly != b.IsReadOnly)
                        return Fail("Live update changes a native callback signature; reload the instance.");
                }
                callbackTransfers.Add({target, function, receiver});
            }
            for (auto& item : transfers)
            {
                if (item.Old->NativeWatch && item.Old->NativeType && item.Old->NativeType->Unobserve)
                    item.Old->NativeType->Unobserve(item.Old->NativeWatch);
                item.Old->NativeWatch = nullptr;
                item.New->NativeData = item.Old->NativeData;
                item.New->NativeType = item.Old->NativeType;
                item.Old->NativeData = nullptr;
                item.Old->NativeType = nullptr;
                ObserveNative(*item.New);
                item.New->SkipDestroy = false;
                item.Old->SkipDestroy = true;
            }
            for (const auto& item : callbackTransfers)
            {
                auto* target = item.Target;
                if (item.Receiver)
                    SharedGraphControl::Hold(SharedGraphControl::FromSlot(reinterpret_cast<void**>(item.Receiver)));
                if (target->Receiver)
                    SharedGraphControl::Drop(SharedGraphControl::FromSlot(reinterpret_cast<void**>(target->Receiver)));
                target->Owner = this;
                target->Program = item.Program;
                target->Receiver = item.Receiver;
                CallbackTargets.Add(target);
                for (size_t n = 0; n < previous.CallbackTargets.Count(); ++n)
                    if (previous.CallbackTargets[n] == target)
                    {
                        previous.CallbackTargets.RemoveAt(n);
                        break;
                    }
            }
            return true;
        }
        static CallError Execute(void* data, const AssemblyCallTarget& target, void* const* args, size_t count)
        {
            auto& method = *static_cast<Method*>(data);
            auto& owner = *method.Owner;
            if (!target.Program)
                return CallError::InvalidTarget;
            Graph* self = nullptr;
            GraphLifetime::Reference* receiverAddress = nullptr;
            for (const auto* call : method.NativeCalls)
                if (&call->Program == target.Program)
                    return owner.InvokeNativeGraph(method, *call, args, count);
            if (target.Program->CompilerValueOperation)
                return owner.ValueOperation(*target.Program, args, count) ? CallError::None
                                                                          : CallError::InvalidSignature;
            if (target.Program->ReceiverType.Length())
            {
                if (!count || !args[0])
                    return CallError::MissingReceiver;
                auto& receiver = *static_cast<GraphLifetime::Reference*>(args[0]);
                receiverAddress = &receiver;
                auto identity = receiver.Identity();
                if (IsGraphCopy(*target.Program) && count == 2 &&
                    !static_cast<const GraphLifetime::Reference*>(args[1])->IsValid())
                {
                    receiver.Reset();
                    return CallError::None;
                }
                if (target.Program->Name.Equals(Text("Make")) ||
                    (IsGraphCopy(*target.Program) && !owner.Instance(identity)))
                {
                    receiver.Reset();
                    identity = 0;
                    self = owner.Construct(target.Program->Owner, identity);
                    if (self)
                        receiver.Adopt({identity});
                }
                else
                    self = owner.Instance(identity);
                if (target.Program->Name.Equals(Text("Destroy")))
                {
                    receiver.Reset();
                    return CallError::None;
                }
                if (!self)
                    return CallError::MissingReceiver;
                ++args;
                --count;
            }
            const char* entry = nullptr;
            if (target.Entry != AssemblyCallTarget::DefaultEntry && target.Entry < target.Program->Code.Count())
            {
                const auto& instruction = target.Program->Code[target.Entry];
                if (instruction.Kind == AssemblyInstruction::Label)
                    entry = instruction.Paramiters[0].ParamiterText.CStr();
            }
            return owner.Run(*target.Program, self, args, count, entry, receiverAddress) == ExecutionState::Completed
                       ? CallError::None
                       : CallError::InvalidSignature;
        }
    };
    ModuleInstance::~ModuleInstance()
    {
        delete _impl;
    }
    bool ModuleInstance::Bind(const NodeLowerer::Module& module,
                              const Source& symbols,
                              NativeResolver native,
                              void* context)
    {
        auto* next = new Impl(module, module.ExpandedSource ? *module.ExpandedSource : symbols, native, context);
        if (!module.Success)
        {
            next->Fail("Module has not compiled.");
            delete _impl;
            _impl = next;
            return false;
        }
        FunctionLookup::CompilationScope scope(next->Symbols);
        for (const auto& type : module.Containers)
            if (type.Kind == IContainer::ContainerKind::Library)
                for (const auto& field : type.Fields)
                    if (!next->Add(next->Globals, field))
                    {
                        delete _impl;
                        _impl = next;
                        return false;
                    }
        const bool success = next->Initialize(next->Globals, nullptr);
        delete _impl;
        _impl = next;
        return success;
    }
    ExecutionState ModuleInstance::Invoke(const char* owner, const char* name, void* const* args, size_t count)
    {
        if (!_impl)
            return ExecutionState::Empty;
        _impl->Failure.Clear();
        const auto* function = _impl->Function(owner, name);
        return function ? _impl->Run(*function, nullptr, args, count) : ExecutionState::Failed;
    }
    ExecutionState ModuleInstance::InvokeEntry(
        const char* owner, const char* name, const char* entry, void* const* args, size_t count)
    {
        if (!_impl)
            return ExecutionState::Empty;
        _impl->Failure.Clear();
        const auto* function = _impl->Function(owner, name);
        return function ? _impl->Run(*function, nullptr, args, count, entry) : ExecutionState::Failed;
    }
    ExecutionState ModuleInstance::InvokeGraphEntry(
        uintptr_t graph, const char* name, const char* entry, void* const* args, size_t count)
    {
        if (!_impl)
            return ExecutionState::Empty;
        _impl->Failure.Clear();
        auto* self = _impl->Instance(graph);
        if (!self)
            return ExecutionState::Failed;
        const auto* function = _impl->Function(self->Type->Name.CStr(), name);
        return function ? _impl->Run(*function, self, args, count, entry) : ExecutionState::Failed;
    }
    bool ModuleInstance::CanReplace() const
    {
        if (!_impl || _impl->ActiveRuns)
            return false;
        for (const auto* method : _impl->Methods)
            if (method && method->VM.State() == ExecutionState::Suspended)
                return false;
        return true;
    }
    bool ModuleInstance::PrepareReplacement(const NodeLowerer::Module& previous)
    {
        if (!CanReplace())
            return false;
        _impl->Failure.Clear();
        VEUtils::Array<const AssemblyProgram*> pending;
        const auto require = [&](const AssemblyProgram* function)
        {
            if (!function)
                return;
            for (const auto* queued : pending)
                if (queued == function)
                    return;
            pending.Add(function);
        };
        for (const auto& function : _impl->Module.Functions)
            for (const auto& old : previous.Functions)
                if (function.Owner.Equals(old.Owner) && function.Name.Equals(old.Name))
                {
                    require(&function);
                    break;
                }
        for (size_t n = 0; n < pending.Count(); ++n)
        {
            const auto* body = _impl->Materialize(*pending[n]);
            if (!body)
                return false;
            for (const auto& callee : body->Callees)
                require(_impl->Target(callee));
            for (const auto& instruction : body->Code)
                if (instruction.Kind == AssemblyInstruction::Call && instruction.Paramiters.Count())
                {
                    AssemblyProgram::Callee callee;
                    callee.Declaration = instruction.Paramiters[0].CallableDeclaration;
                    require(_impl->Target(callee));
                }
            for (const auto& callback : body->Callbacks)
            {
                AssemblyProgram::Callee callee;
                callee.Declaration = callback.Declaration;
                require(_impl->Target(callee));
            }
            if (!_impl->Failure.IsEmpty())
                return false;
        }
        return true;
    }
    bool ModuleInstance::TakeOptimizationRequest(AssemblyProgram& signature)
    {
        if (!_impl || _impl->ActiveRuns) return false;
        for (auto* body : _impl->Bodies)
            if (!body->Body.IsOptimized && !body->OptimizationRequested)
            {
                body->OptimizationRequested = true;
                signature = *body->Signature;
                return true;
            }
        return false;
    }
    bool ModuleInstance::InstallOptimized(const AssemblyProgram& signature, AssemblyProgram body)
    {
        if (!_impl || _impl->ActiveRuns || body.IsDeferred || !body.IsOptimized ||
            body.Declaration != signature.Declaration) return false;
        for (const auto* method : _impl->Methods)
            if (method && method->VM.State() == ExecutionState::Suspended) return false;
        for (auto* cached : _impl->Bodies)
            if (cached->Signature->Declaration == signature.Declaration)
            {
                // Bound call plans contain pointers into the old body, including parameter types.
                for (auto* method : _impl->Methods) delete method;
                _impl->Methods.Clear();
                _impl->LifecyclePlans.Clear();
                cached->Body = static_cast<AssemblyProgram&&>(body);
                return true;
            }
        return false;
    }
    size_t ModuleInstance::CompiledFunctionCount() const
    {
        return _impl ? _impl->Bodies.Count() : 0;
    }
    NodeLowerer::Module ModuleInstance::CompiledSnapshot() const
    {
        if (!_impl) return {};
        auto module = _impl->Module;
        for (auto* body : _impl->Bodies)
        {
            bool found = false;
            for (auto& signature : module.Functions)
                if (signature.Declaration == body->Signature->Declaration)
                { signature = body->Body; found = true; break; }
            if (!found) module.Functions.Add(body->Body);
        }
        VEUtils::Array<AssemblyProgram> compiled;
        module.IsOptimized = true;
        for (const auto& function : module.Functions)
            if (!function.IsDeferred)
            {
                compiled.Add(function);
                module.IsOptimized = module.IsOptimized && function.IsOptimized;
            }
        module.Functions = static_cast<decltype(compiled)&&>(compiled);
        module.HasDeferredBodies = false;
        return module;
    }
    void ModuleInstance::SetCompiledDispatcher(CompiledDispatcher dispatch, void* context)
    {
        if (_impl) { _impl->Compiled = dispatch; _impl->CompiledContext = context; }
    }
    bool ModuleInstance::Prepare(const char* owner, const char* name)
    {
        if (!_impl)
            return false;
        const auto* function = _impl->Function(owner, name);
        return function && _impl->Bind(*function, nullptr);
    }
    ExecutionState ModuleInstance::InvokeGraph(uintptr_t graph, const char* name, void* const* args, size_t count)
    {
        if (!_impl)
            return ExecutionState::Empty;
        _impl->Failure.Clear();
        auto* self = _impl->Instance(graph);
        if (!self)
            return ExecutionState::Failed;
        const auto* function = _impl->Function(self->Type->Name.CStr(), name);
        if (function && !strcmp(name, "Destroy") && !count)
        {
            _impl->Graphs.Destroy({graph});
            return ExecutionState::Completed;
        }
        return function ? _impl->Run(*function, self, args, count) : ExecutionState::Failed;
    }
    ExecutionState ModuleInstance::InvokeObject(GraphLifetime::Reference& object,
                                                const char* name,
                                                void* const* args,
                                                size_t count)
    {
        if (!_impl)
            return ExecutionState::Empty;
        _impl->Failure.Clear();
        if (!strcmp(name, "Destroy") && !count)
        {
            object.Reset();
            return ExecutionState::Completed;
        }
        auto* self = _impl->Instance(object.Identity());
        if (!self)
        {
            _impl->Fail("Graph object layout/type does not match the interpreted module.");
            return ExecutionState::Failed;
        }
        const auto* function = _impl->Function(self->Type->Name.CStr(), name);
        return function ? _impl->Run(*function, self, args, count, nullptr, &object) : ExecutionState::Failed;
    }
    GraphLifetime::Reference* ModuleInstance::Root() const
    {
        if (_impl)
            if (auto* cell = Impl::Find(_impl->Globals, "__runtime_root"))
                return static_cast<GraphLifetime::Reference*>(Impl::View(*cell).Address);
        return nullptr;
    }
    bool ModuleInstance::CreateRoot(const char* type)
    {
        if (!_impl || Root())
            return false;
        FunctionLookup::CompilationScope scope(_impl->Symbols);
        AssemblyProgram::Field field;
        field.Name = Impl::Text("__runtime_root");
        field.Type = TypeInfo::FromName(type);
        field.Owner = Impl::Text(type);
        if (!_impl->Add(_impl->Globals, field))
            return false;
        uintptr_t identity = 0;
        auto* graph = _impl->Construct(Impl::Text(type), identity);
        if (!graph)
            return false;
        Root()->Adopt({identity});
        return true;
    }
    bool ModuleInstance::PrepareObject(GraphLifetime::Reference& object, const char* method)
    {
        if (!_impl)
            return false;
        auto* graph = _impl->Instance(object.Identity());
        if (!graph)
            return false;
        const auto* function = _impl->Function(graph->Type->Name.CStr(), method);
        return function && _impl->Bind(*function, graph);
    }
    bool ModuleInstance::MoveStateFrom(ModuleInstance& previous)
    {
        if (!_impl || !previous._impl) return false;
        if (_impl->ActiveRuns || previous._impl->ActiveRuns)
            return _impl->Fail("Cannot replace function state during execution.");
        return _impl->MoveState(*previous._impl);
    }
    RuntimeStorage ModuleInstance::Storage(const char* name) const
    {
        if (_impl)
            if (auto* cell = Impl::Find(_impl->Globals, name))
                return Impl::View(*cell);
        return {};
    }
    RuntimeStorage ModuleInstance::Member(uintptr_t identity, const char* name) const
    {
        if (_impl)
            if (auto* graph = _impl->Instance(identity))
            {
                if (auto* cell = Impl::Find(graph->Fields, name))
                    return Impl::View(*cell);
                RuntimeStorage native;
                if (_impl->NativeField(*graph, name, native))
                    return native;
            }
        return {};
    }
    const VE_TypeInfo* ModuleInstance::FindType(const char* name) const
    {
        return _impl ? _impl->Types.Find(name) : nullptr;
    }
    const VE_TypeInfoModule& ModuleInstance::Types() const
    {
        static const VE_TypeInfoModule empty{};
        return _impl ? _impl->Types.Module() : empty;
    }
    bool ModuleInstance::AcquireGraphReference(uintptr_t graph, GraphLifetime::Reference& output)
    {
        return _impl && _impl->Graphs.Acquire({graph}, output);
    }
    MemoryHeap& ModuleInstance::Memory()
    {
        return _impl->Heap;
    }
    const ModuleInstance::Text& ModuleInstance::Error() const
    {
        static const Text empty;
        return _impl ? _impl->Failure : empty;
    }
} // namespace VoidScriptRuntime
