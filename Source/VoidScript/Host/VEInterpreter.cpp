// Flax Script orchestration: source watching, compile jobs, backend selection and execution.
// The instruction engine is Core/Runtime/Interpreter.
#include "VEInterpreter.h"
#include "EngineBindings.h"
#include "ProjectConfiguration.h"
#include "NativeCompilation.h"
#include "CompilationScheduler.h"
#include "../Core/Graph/Lowering.h"
#include "../Core/Graph/Lookup.h"
#include "../Core/Graph/ProgramEntry.h"
#include "../Core/Graph/CppGenerator.h"
#include "../Core/Runtime/Interpreter.h"
#include "../Core/Runtime/ModuleInstance.h"
#include "../Core/Runtime/ReflectionServices.h"
#include "../Core/Runtime/StateArray.h"
#include "../Core/Runtime/WildcardValue.h"
#include "../Diagnostic.h"
#include "../Core/StandardLibrary.h"
#include "../Core/Text/SourceDiagnostics.h"
#include "Engine/Core/Log.h"
#include "Engine/Core/Collections/Array.h"
#include "Engine/Engine/Globals.h"
#include "Engine/Engine/Time.h"
#include "Engine/Platform/File.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Threading/Threading.h"
#include "Engine/Threading/Task.h"
#include "Engine/Threading/JobSystem.h"
#include <string.h>

namespace
{
    using Text = AssemblyProgram::Text;
    using namespace VoidScriptRuntime;
    using ProjectConfig = VoidScriptHost::ProjectConfiguration;
    String EngineText(const Text& value)
    {
        return String(StringAnsi(value.CStr(), static_cast<int32>(value.Length())));
    }
    Text LanguageText(const String& value)
    {
        const auto utf8 = value.ToStringAnsi();
        return Text(utf8.Get());
    }
    NodeLowerer::Module CompileModule(const ::Source& source, const ProjectConfig::Snapshot& config, bool deferred = false)
    {
        auto scheduler = VoidScriptHost::CompilationWorkers::Scheduler();
        auto module = NodeLowerer::LowerModule(source, !deferred, &scheduler, config.Executable, deferred);
        if (module.Success && config.Executable && module.ProgramEntryOwner.IsEmpty())
        {
            module.Success = false;
            module.Error = Text(
                "Executable project requires one [ProgramEnttry] global library with main(out int errorcode). Use Info = 0 for a library.");
        }
        return module;
    }
    template <class Files>
    bool ComposeApplication(::Source& source, const Files& files, const ProjectConfig::Snapshot& config, String& error)
    {
        // Parse snapshots separately: namespace/using directives never cross files.
        for (const auto& file : files)
        {
            ::Source parsed;
            const size_t diagnosticStart = Diagnostic::Count();
            parsed.Parshe(Text(file.Text.Get()));
            if (parsed.HasErrors())
            {
                error = EngineText(SourceDiagnostics::Format(
                    SourceDiagnostics::FirstError(diagnosticStart), LanguageText(file.Path), Text(file.Text.Get())));
                return false;
            }
            if (parsed.Imports.Count())
            {
                Array<String> imported;
                if (!ProjectConfig::LoadSource(
                        config, EngineText(Text(file.Text.Get())), file.Path, parsed, imported, error))
                    return false;
            }
            source = StandardLibrary::Compose(source, parsed, false);
        }
        return true;
    }
    void AppendInstruction(AssemblyProgram& program, const Text& text)
    {
        AssemblyInstruction instruction;
        auto source = text;
        if (instruction.TryParshe(source))
        {
            program.Code.Add(instruction);
            program.Origins.Add({});
        }
    }
} // namespace

struct VEInterpreter::Runtime
{
    struct Cell
    {
        Text Name;
        TypeInfo Type;
        uint64_t Bits = 0;
        StateArray Elements;
        WildcardValue Value;
        bool ReadOnly = false;
        const VariableDeclaration* Declaration = nullptr;
    };
    struct Method
    {
        const AssemblyProgram* Program = nullptr;
        CallBindings Calls;
        Interpreter VM;
    };
    MemoryHeap Memory;
    ::Source SourceFile;
    NodeLowerer::Module Module;
    NodeLowerer::FunctionVersion SourceVersion;
    ModuleInstance ProgramInstance;
    bool ManagedProgram = false;
    Array<Cell> Fields;
    Array<Method*> Methods;
    Method *Main = nullptr, *Tick = nullptr, *Destroy = nullptr;
    String Error, Graph, CompiledSource, CppSource, CppError, InputPath, RequestedGraph, LibraryKey;
    int64 InputStamp = 0;
    uint64 InputSize = 0;
    ProjectConfig::Snapshot Config;
    VoidScriptHost::NativeCompilation Native;
    struct NativeFunction
    {
        Text Owner, Name, Key;
        NodeLowerer::FunctionVersion Version;
        VoidScriptHost::NativeCompilation Code;
        String Source, Diagnostic;
        bool Attempted = false, Preserved = false;
    };
    struct DispatchRecord
    {
        const NodeDeclaration* Declaration = nullptr;
        Text Key;
        VEFunctionExecution Counts;
    };
    Array<DispatchRecord> Dispatches;
    DispatchRecord& DispatchFor(const AssemblyProgram& signature)
    {
        const Text key = NodeLowerer::FunctionVersion::CallableKey(signature);
        for (auto& record : Dispatches)
            if (record.Declaration == signature.Declaration && record.Key.Equals(key))
                return record;
        DispatchRecord record;
        record.Declaration = signature.Declaration;
        record.Key = key;
        record.Counts.Owner = EngineText(signature.Owner);
        record.Counts.Name = EngineText(signature.Name);
        Dispatches.Add(record);
        return Dispatches.Last();
    }
    Array<NativeFunction*> NativeFunctions;
    bool HasNativeFunctions() const
    {
        for (const auto* function : NativeFunctions)
            if (function->Code.Ready())
                return true;
        return false;
    }
    static void* ResolveCompiledState(void* context, const char* name, size_t size, size_t alignment)
    {
        auto& self = *static_cast<Runtime*>(context);
        auto state = self.ProgramInstance.Storage(name);
        if (!state.Address || state.Size != size || !alignment ||
            (reinterpret_cast<uintptr_t>(state.Address) & (alignment - 1)))
            return nullptr;
        return state.Address;
    }
    bool BindFunctionState(NativeFunction& function)
    {
        auto bind = reinterpret_cast<VE_BindFunctionState>(function.Code.Symbol("VE_BindFunctionState_v1"));
        if (!bind || !bind(this, ResolveCompiledState))
        {
            function.Diagnostic = TEXT("Native function storage layout does not match the running interpreter.");
            function.Code.Close();
            return false;
        }
        return true;
    }
    static bool DispatchCompiled(void* context,
                                 const AssemblyProgram& signature,
                                 uintptr_t receiver,
                                 void* const* args,
                                 size_t count,
                                 ExecutionState& state)
    {
        auto& self = *static_cast<Runtime*>(context);
        auto& record = self.DispatchFor(signature);
        if (!self.Config.PreferedCppCompile)
        {
            ++record.Counts.InterpreterEntries;
            return false;
        }
        for (auto* function : self.NativeFunctions)
            if (function->Key.Equals(record.Key) &&
                function->Code.CanInvoke(signature.Owner.CStr(), signature.Name.CStr(), count))
            {
                auto* control = receiver ? SharedGraphControl::FromSlot(reinterpret_cast<void**>(receiver)) : nullptr;
                auto object = control ? SharedGraphControl::View(control) : SharedGraphControl::Object{};
                const bool okay = function->Code.InvokeAt(receiver ? static_cast<void*>(&object) : nullptr,
                                                          signature.Owner.CStr(),
                                                          signature.Name.CStr(),
                                                          args,
                                                          count);
                // InvokeAt has completed: this records actual native execution, not availability.
                // Re-find after a reentrant callback, which may grow the dispatch array.
                auto& completed = self.DispatchFor(signature).Counts;
                ++completed.NativeCalls;
                if (!okay)
                    ++completed.FailedNativeCalls;
                state = okay ? ExecutionState::Completed : ExecutionState::Failed;
                return true; // Never execute the interpreter a second time after native side effects.
            }
        ++record.Counts.InterpreterEntries;
        return false;
    }
    void PreserveNativeFunctions(Runtime& previous)
    {
        if (Config.Revision != previous.Config.Revision || !Config.PreferedCppCompile)
            return;
        for (auto*& function : previous.NativeFunctions)
            if (function && function->Version.Matches(SourceVersion))
            {
                function->Code.BindMemory(&ProgramInstance.Memory());
                if (function->Code.Ready())
                    BindFunctionState(*function);
                if (!function->Code.Ready())
                    function->Attempted = false;
                function->Preserved = true;
                NativeFunctions.Add(function);
                function = nullptr;
            }
    }
    bool NativeAttempted = false;
    bool Running = false, Initializing = false, HasExitCode = false, LibraryMode = false, HasExecuted = false;
    int32 ExitCode = 0;

    ~Runtime()
    {
        ProgramInstance.SetCompiledDispatcher(nullptr, nullptr);
        for (auto* function : NativeFunctions) delete function;
        // Generated field lifetime follows the runtime type, after the script's
        // Destroy body and while its methods/source metadata are still alive.
        for (auto& field : Fields)
            if (field.Type.IsWildcard())
                field.Value.Destroy();
        for (auto* method : Methods)
            delete method;
    }
    static bool Resolve(void* object, const char* name, const TypeInfo*, RuntimeStorage& storage)
    {
        auto& self = *static_cast<Runtime*>(object);
        for (auto& field : self.Fields)
            if (field.Name.Equals(Text(name)))
            {
                if (field.Type.IsArray())
                    storage = {field.Elements.Data(),
                               field.Elements.Size(),
                               Scalar::Opaque,
                               field.ReadOnly && !self.Initializing};
                else if (field.Type.IsWildcard())
                    storage = {
                        &field.Value, sizeof(WildcardValue), Scalar::Opaque, field.ReadOnly && !self.Initializing};
                else
                    storage = {&field.Bits,
                               Interpreter::ScalarSize(Interpreter::ScalarType(field.Type)),
                               Interpreter::ScalarType(field.Type),
                               field.ReadOnly && !self.Initializing};
                return true;
            }
        return false;
    }
    InterpreterHost Host()
    {
        InterpreterHost host;
        host.Memory = &Memory;
        host.Symbols = &SourceFile;
        host.Context = this;
        host.NativeReceiver = nullptr;
        host.Resolve = Resolve;
        return host;
    }
    bool Report(const Interpreter& vm)
    {
        const auto& diagnostic = vm.Diagnostic();
        Error = String::Format(TEXT("{0} at source line {1} (instruction {2})"),
                               String(StringAnsi(Interpreter::ErrorName(diagnostic.Error))),
                               diagnostic.Source.Line,
                               diagnostic.Instruction);
        Running = false;
        return false;
    }
    bool Run(Method* method, void* argument = nullptr)
    {
        if (!method)
            return true;
        HasExecuted = true;
        if (Native.Ready())
        {
            int32 code = 0;
            void* args[1] = {argument ? static_cast<void*>(argument) : static_cast<void*>(&code)};
            const bool status = ProgramEntry::IsStatusMain(*method->Program);
            if (!Native.Invoke(method->Program->Owner.CStr(),
                               method->Program->Name.CStr(),
                               method->Program->Parameters.Count() ? args : nullptr,
                               method->Program->Parameters.Count()))
            {
                Error = TEXT("Native node invocation failed.");
                Running = false;
                return false;
            }
            if (status)
            {
                ExitCode = code;
                HasExitCode = true;
            }
            return true;
        }
        ExecutionState state;
        int32 code = 0;
        const bool statusMain = ProgramEntry::IsStatusMain(*method->Program);
        if (ManagedProgram)
        {
            if (auto* root = ProgramInstance.Root())
            {
                void* args[] = {argument};
                state = ProgramInstance.InvokeObject(*root,
                                                     method->Program->Name.CStr(),
                                                     argument && method->Program->Parameters.Count() ? args : nullptr,
                                                     argument && method->Program->Parameters.Count() ? 1 : 0);
            }
            else if (statusMain)
            {
                void* args[] = {&code};
                state = ProgramInstance.Invoke(method->Program->Owner.CStr(), method->Program->Name.CStr(), args, 1);
            }
            else if (argument && method->Program->Parameters.Count())
            {
                void* args[] = {argument};
                state = ProgramInstance.Invoke(method->Program->Owner.CStr(), method->Program->Name.CStr(), args, 1);
            }
            else
                state = ProgramInstance.Invoke(method->Program->Owner.CStr(), method->Program->Name.CStr());
            if (state != ExecutionState::Completed)
            {
                Error = EngineText(ProgramInstance.Error());
                Running = false;
                return false;
            }
        }
        else if (statusMain)
        {
            void* args[] = {&code};
            state = method->VM.Invoke(args, 1);
        }
        else if (argument && method->Program->Parameters.Count())
        {
            void* args[] = {argument};
            state = method->VM.Invoke(args, 1);
        }
        else
            state = method->VM.Begin();
        if (state != ExecutionState::Completed)
            return Report(method->VM);
        if (statusMain)
        {
            ExitCode = code;
            HasExitCode = true;
        }
        return true;
    }
    void PrepareNative()
    {
        if (NativeAttempted || !Native.Compiled())
            return;
        NativeAttempted = true;
        Memory.Initialize();
        if (!Native.Load(&Memory, CppError))
            return;
        for (const auto* method : Methods)
            if (!Native.CanInvoke(
                    method->Program->Owner.CStr(), method->Program->Name.CStr(), method->Program->Parameters.Count()))
            {
                CppError =
                    TEXT("Generated native module cannot invoke every selected entry point; using the interpreter.");
                Native.Close();
                return;
            }
        CppError = String::Empty;
    }
    RuntimeStorage State(const char* name)
    {
        if (ManagedProgram)
        {
            if (auto* root = ProgramInstance.Root())
            {
                auto field = ProgramInstance.Member(root->Identity(), name);
                if (field.Address)
                    return field;
            }
            return ProgramInstance.Storage(name);
        }
        RuntimeStorage result;
        if (Resolve(this, name, nullptr, result))
            return result;
        Text member("this.");
        member.Append(name);
        Resolve(this, member.CStr(), nullptr, result);
        return result;
    }
    bool CopyNativeState(Runtime& previous, bool fromInterpreter = false)
    {
        const bool previousNative = !fromInterpreter && previous.Native.Ready();
        struct Transfer
        {
            void* To;
            const void* From;
            size_t Size;
        };
        Array<Transfer> transfers;
        auto& descriptor = previousNative ? previous.Native : Native;
        for (size_t n = 0; n < descriptor.StateCount(); ++n)
        {
            VE_NativeState field;
            if (!descriptor.State(n, field))
            {
                CppError = TEXT("Cannot enumerate native module state.");
                return false;
            }
            if (field.ReadOnly)
                continue;
            if (!VE_NativeModule::Plain(field.Type))
            {
                CppError = TEXT(
                    "Native state contains managed objects or pointers; Reload is required to switch this module.");
                return false;
            }
            VE_NativeState target;
            RuntimeStorage interpreted;
            void* to = nullptr;
            const void* from = nullptr;
            size_t size = field.Size;
            if (previousNative && Native.Ready())
            {
                bool found = false;
                for (size_t m = 0; m < Native.StateCount(); ++m)
                    if (Native.State(m, target) && VE_TypeInfo::Equal(target.Name, field.Name))
                    {
                        found = true;
                        break;
                    }
                if (!found)
                    continue;
                if (target.ReadOnly || target.Size != size ||
                    VE_NativeModule::Layout(target.Type) != VE_NativeModule::Layout(field.Type))
                {
                    CppError = TEXT("Native field layout changed; Reload is required.");
                    return false;
                }
                to = target.Address;
                from = field.Address;
            }
            else if (previousNative)
            {
                interpreted = State(field.Name);
                to = interpreted.Address;
                from = field.Address;
            }
            else
            {
                interpreted = previous.State(field.Name);
                to = field.Address;
                from = interpreted.Address;
            }
            TypeInfo nativeType;
            nativeType.Type = field.Type->Type;
            nativeType.Name = Text(field.Type->Name);
            const auto nativeScalar = Interpreter::ScalarType(nativeType);
            if ((previousNative != Native.Ready()) &&
                (!interpreted.Address || interpreted.Size != size || interpreted.ReadOnly ||
                 interpreted.Type == Scalar::Opaque || interpreted.Type != nativeScalar))
            {
                CppError = TEXT("Native and interpreter state layouts are not interchangeable; Reload is required.");
                return false;
            }
            if (!to || !from)
                return false;
            transfers.Add({to, from, size});
        }
        for (const auto& transfer : transfers)
            memcpy(transfer.To, transfer.From, transfer.Size);
        return true;
    }
    bool AddField(const AssemblyProgram::Field& source)
    {
        Text name = source.IsGlobal ? source.Name : Text("this.");
        if (!source.IsGlobal)
            name.Append(source.Name.CStr());
        for (const auto& existing : Fields)
            if (existing.Name.Equals(name))
                return true;
        const auto scalar = Interpreter::ScalarType(source.Type);
        if (!source.Type.IsArray() && !source.Type.IsWildcard() &&
            (!Interpreter::ScalarSize(scalar) ||
             (scalar == Scalar::Pointer && source.Type.Type != TypeInfo::Kind::Pointer) || scalar == Scalar::Opaque))
        {
            Error = String::Format(
                TEXT("VEInterpreter currently supports scalar, pointer, fixed-array and Wildcard state fields: {0}"),
                EngineText(name));
            return false;
        }
        Cell field;
        field.Name = name;
        field.Type = source.Type;
        field.ReadOnly = source.IsReadOnly;
        field.Declaration = source.Declaration;
        if (source.Type.IsArray())
        {
            Text error;
            if (!field.Elements.Configure(source.Type, error))
            {
                Error =
                    String::Format(TEXT("Cannot allocate state field {0}: {1}"), EngineText(name), EngineText(error));
                return false;
            }
        }
        Fields.Add(MoveTemp(field));
        return true;
    }
    bool InitializeFields(const Text& graph)
    {
        AssemblyProgram initializer;
        initializer.Owner = graph;
        initializer.ReceiverType = graph;
        initializer.ReceiverType.Append("Data");
        for (auto& cell : Fields)
        {
            if (cell.Type.IsArray())
            {
                if (cell.Declaration && cell.Declaration->HasDefault && cell.Declaration->Default)
                {
                    Text error;
                    if (!cell.Elements.Initialize(*cell.Declaration->Default, error))
                    {
                        Error = String::Format(
                            TEXT("Cannot initialize {0}: {1}"), EngineText(cell.Name), EngineText(error));
                        return false;
                    }
                }
                continue;
            }
            AssemblyProgram::Slot storage;
            storage.Name = storage.SourceName = cell.Name;
            storage.Type = cell.Type;
            storage.IsOutput = true;
            initializer.Slots.Add(storage);
            if (cell.Type.IsWildcard())
            {
                if (cell.Declaration && cell.Declaration->HasDefault)
                {
                    Error =
                        TEXT("Wildcard field initializers require typed construction; declare an unset field for now.");
                    return false;
                }
                continue;
            }
            if (!cell.Declaration || !cell.Declaration->HasDefault || !cell.Declaration->Default)
                continue;
            Text literal;
            for (const auto& token : cell.Declaration->Default->Tokens)
                literal.Append(token.text.CStr());
            Text instruction("move r0,");
            instruction.Append(literal.CStr());
            instruction.Append(";");
            AppendInstruction(initializer, instruction);
            instruction = Text("store r0,");
            instruction.Append(cell.Name.CStr());
            instruction.Append(";");
            AppendInstruction(initializer, instruction);
        }
        AppendInstruction(initializer, Text("ret;"));
        Initializing = true;
        Interpreter vm;
        ExecutionDiagnostic error;
        const bool bound = vm.Bind(initializer, Host(), nullptr, error);
        if (!bound)
        {
            Error = String::Format(TEXT("Cannot initialize graph fields: {0}"),
                                   String(StringAnsi(Interpreter::ErrorName(error.Error))));
            Initializing = false;
            return false;
        }
        const bool result = vm.Begin() == ExecutionState::Completed;
        if (!result)
            Report(vm);
        Initializing = false;
        return result;
    }
    static bool Supported(const AssemblyProgram& program)
    {
        return ProgramEntry::IsStatusMain(program) || program.Parameters.Count() == 0 ||
               (program.Parameters.Count() == 1 && !program.Parameters[0].IsOutput &&
                !program.Parameters[0].IsReference && !program.Parameters[0].Type.IsArray() &&
                (Interpreter::ScalarType(program.Parameters[0].Type) == Scalar::F32 ||
                 program.Parameters[0].Type.Type == TypeInfo::Kind::Pointer));
    }
    Method* Bind(const Text& graph, const char* name, bool required, int argumentCount = -1)
    {
        const AssemblyProgram* program = nullptr;
        bool named = false;
        for (const auto& function : Module.Functions)
        {
            if (!function.Owner.Equals(graph) || !function.Name.Equals(Text(name)))
                continue;
            named = true;
            if (!Supported(function) ||
                (argumentCount >= 0 && function.Parameters.Count() != static_cast<size_t>(argumentCount)))
                continue;
            if (program)
            {
                Error = TEXT("Ambiguous interpreter entry point overload.");
                return nullptr;
            }
            program = &function;
        }
        if (!program)
        {
            if (named)
                Error = String::Format(
                    TEXT(
                        "Entry {0} must take no parameters, one input float or one input pointer text handle; main may instead have one output int."),
                    String(StringAnsi(name)));
            else if (required)
                Error = String::Format(TEXT("No callable node or asm {0}.{1} matches this request."),
                                       EngineText(graph),
                                       String(StringAnsi(name)));
            return nullptr;
        }
        for (auto* method : Methods)
            if (method->Program == program)
                return method;
        auto* method = new Method;
        method->Program = program;
        if (ManagedProgram)
        {
            if (!program->IsDeferred && !(ProgramInstance.Root() ? ProgramInstance.PrepareObject(*ProgramInstance.Root(), program->Name.CStr())
                                         : ProgramInstance.Prepare(program->Owner.CStr(), program->Name.CStr())))
            {
                Error = EngineText(ProgramInstance.Error());
                delete method;
                return nullptr;
            }
            Methods.Add(method);
            return method;
        }
        Text bindingError;
        if (!VoidScriptHost::EngineBindings::Link(*program, method->Calls, bindingError))
        {
            delete method;
            Error = EngineText(bindingError);
            return nullptr;
        }
        ExecutionDiagnostic error;
        if (!method->VM.Bind(*program, Host(), &method->Calls, error))
        {
            delete method;
            Error = String::Format(TEXT("Cannot bind {0}: {1}"),
                                   String(StringAnsi(name)),
                                   String(StringAnsi(Interpreter::ErrorName(error.Error))));
            return nullptr;
        }
        Methods.Add(method);
        return method;
    }
    bool LoadSource(const StringAnsi& source,
                    const String& graphName,
                    const StringAnsi& library,
                    const SourceUnits& application,
                    const ProjectConfig::Snapshot& config,
                    const String& sourcePath)
    {
        const double compileStart = Platform::GetTimeSeconds();
        Config = config;
        Graph = graphName;
        RequestedGraph = graphName;
        Diagnostic::Clear();
        if (sourcePath.HasChars())
        {
            Array<String> importedFiles;
            if (!ProjectConfig::LoadSource(
                    config, EngineText(Text(source.Get())), sourcePath, SourceFile, importedFiles, Error))
                return false;
        }
        else
        {
            SourceFile.Parshe(Text(source.Get()));
            if (SourceFile.Imports.Count())
            {
                Array<String> imported;
                if (!ProjectConfig::LoadSource(
                        config, EngineText(Text(source.Get())), String::Empty, SourceFile, imported, Error))
                    return false;
            }
        }
        if (SourceFile.HasErrors())
        {
            Error = Diagnostic::Count() ? EngineText(Diagnostic::Get(0)) : TEXT("VoidScript source parse failed.");
            return false;
        }
        if (!ComposeApplication(SourceFile, application, config, Error))
            return false;
        Text nativeLibrary(library.Get());
        nativeLibrary.Append("\n");
        nativeLibrary.Append(VoidScriptHost::EngineBindings::Source());
        SourceFile = StandardLibrary::Compose(SourceFile, nativeLibrary);
        Text projectionError;
        if (!VoidScriptHost::EngineBindings::Project(SourceFile, projectionError))
        {
            Error = EngineText(projectionError);
            return false;
        }
        const double parseEnd = Platform::GetTimeSeconds();
        Module = CompileModule(SourceFile, config, config.Enabled && config.JustInTimeCompile);
        const double lowerEnd = Platform::GetTimeSeconds();
        if (!Module.Success)
        {
            Error = EngineText(Module.Error);
            return false;
        }
        // Runtime layout and member lookup must use the same specialized types as lowering.
        if (Module.ExpandedSource)
            SourceFile = *Module.ExpandedSource;
        if (Module.HasDeferredBodies && Config.PreferedCppCompile)
            SourceVersion = NodeLowerer::FunctionVersion::Describe(Module, SourceFile);
        if (!Config.Enabled)
        {
            // Code-only mode does not construct VM storage or invoke lifecycle nodes.
            CppGenerator::Options options;
            options.NativeLifetimePolicy = Text("VoidScriptHost::NativeLifetime");
            options.NativeLifetimeHeader = Text("Host/NativeLifetime.h");
            options.Graph = LanguageText(graphName);
            options.EmitProgramMain = Config.Executable;
            options.FullyOptimize = true;
            const Text owner = Module.ProgramEntryOwner.Length() ? Module.ProgramEntryOwner : LanguageText(graphName);
            for (const auto& function : Module.Functions)
                if (function.Owner.Equals(owner) && Supported(function))
                    options.Roots.Add(function.Name);
            options.Native =
                [](void*, const AssemblyProgram::Callee& callee, Text& diagnostic) -> const VE_Reflect::Function*
            { return VoidScriptHost::EngineBindings::ResolveNative(callee, diagnostic); };
            auto cpp = CppGenerator::Generate(Module, SourceFile, options);
            if (!cpp.Success)
            {
                Error = EngineText(cpp.Error);
                return false;
            }
            CompiledSource = EngineText(Module.Generate());
            CppSource = ProjectConfig::CppPreamble(Config) + EngineText(cpp.Source);
            return true;
        }
        ManagedProgram = Module.HasDeferredBodies;
        for (const auto& data : Module.Containers)
            if (data.Kind == IContainer::ContainerKind::Library)
                for (const auto& field : data.Fields)
                    if (field.Type.Format ||
                        FunctionLookup(SourceFile).ResolveType(field.Type).Type == TypeInfo::Kind::Graph ||
                        FunctionLookup(SourceFile).ResolveType(field.Type).Type == TypeInfo::Kind::Struct ||
                        field.Type.IsWildcard())
                        ManagedProgram = true;
        bool selectedGraph = false, selectedLibrary = false;
        if (Module.ProgramEntryOwner.IsEmpty() && !graphName.IsEmpty())
            for (const auto& type : Module.Containers)
                if (type.Name.Equals(LanguageText(graphName)))
                {
                    selectedGraph = type.Kind == IContainer::ContainerKind::Graph;
                    selectedLibrary = type.Kind == IContainer::ContainerKind::Library;
                }
        if (selectedGraph) ManagedProgram = true;
        if (ManagedProgram &&
            !ProgramInstance.Bind(Module,
                                  SourceFile,
                                  [](void*, const AssemblyProgram::Callee& callee, Text& error)
                                  { return VoidScriptHost::EngineBindings::ResolveNative(callee, error); }))
        {
            Error = EngineText(ProgramInstance.Error());
            return false;
        }
        if (ManagedProgram && selectedGraph && !ProgramInstance.CreateRoot(LanguageText(graphName).CStr()))
        {
            Error = EngineText(ProgramInstance.Error());
            return false;
        }
        if (ManagedProgram) ProgramInstance.SetCompiledDispatcher(DispatchCompiled, this);
        Text graph = Module.ProgramEntryOwner.Length() ? Module.ProgramEntryOwner : LanguageText(graphName);
        Graph = EngineText(graph);
        bool found = false;
        for (const auto& data : Module.Containers)
        {
            if (data.Name.Equals(graph) &&
                (data.Kind == IContainer::ContainerKind::Graph ||
                 (data.Kind == IContainer::ContainerKind::Library && (selectedLibrary || Module.ProgramEntryOwner.Length()))))
                found = true;
            if (data.Kind == IContainer::ContainerKind::Library ||
                (data.Kind == IContainer::ContainerKind::Graph && data.Name.Equals(graph)))
                for (const auto& field : data.Fields)
                    if (!ManagedProgram && !AddField(field))
                        return false;
        }
        LibraryMode = !found && Module.ProgramEntryOwner.IsEmpty();
        if (LibraryMode)
            Graph = String::Empty;
        if (LibraryMode)
            graph.Clear();
        if (!ManagedProgram && !InitializeFields(graph))
            return false;
        Main = Module.ProgramEntryOwner.Length() ? Bind(graph, "main", true)
                                                : selectedLibrary ? Bind(graph, "main", false) : nullptr;
        if (Main && Main->Program->Parameters.Count() && !ProgramEntry::IsStatusMain(*Main->Program))
        {
            Error = TEXT("Library main must take no parameters or one output int errorcode.");
            return false;
        }
        if (Error.HasChars())
            return false;
        Tick = LibraryMode ? nullptr : Bind(graph, "Tick", false);
        if (Error.HasChars())
            return false;
        if (Tick && Tick->Program->Parameters.Count() &&
            Interpreter::ScalarType(Tick->Program->Parameters[0].Type) != Scalar::F32)
        {
            Error = TEXT("Automatic Tick requires no parameters or one input float.");
            return false;
        }
        Destroy = LibraryMode ? nullptr : Bind(graph, "Destroy", false, 0);
        if (Error.HasChars())
            return false;
        // Link supported named entry points before installation, including any
        // host-driven events. A replacement is never published half-linked.
        for (const auto& function : Module.Functions)
            if (function.Owner.Equals(graph) && !function.IsExternal && Supported(function))
                if (!Bind(graph, function.Name.CStr(), true, static_cast<int>(function.Parameters.Count())))
                    return false;
        if (!Module.HasDeferredBodies) CompiledSource = EngineText(Module.Generate());
        if (Config.PreferedCppCompile && !Module.HasDeferredBodies)
        {
            CppGenerator::Options options;
            options.NativeLifetimePolicy = Text("VoidScriptHost::NativeLifetime");
            options.NativeLifetimeHeader = Text("Host/NativeLifetime.h");
            options.Graph = LanguageText(graphName);
            options.EmitProgramMain = false;
            options.EmitNativeModule = true;
            // Runtime modules retain every host-callable entry and its dependencies,
            // rather than emitting uninstantiated standard-library callback templates.
            options.FullyOptimize = true;
            for (const auto* method : Methods)
            {
                Text root = method->Program->Owner;
                root.Append(".");
                root.Append(method->Program->Name);
                options.Roots.Add(root);
            }
            if (LibraryMode)
                for (const auto& function : Module.Functions)
                    if (!function.IsExternal && function.Declaration &&
                        function.Declaration->GetExecutionKind() != NodeDeclaration::ExecutionKind::Explicit &&
                        Supported(function))
                        for (const auto& data : Module.Containers)
                            if (data.Kind == IContainer::ContainerKind::Library && data.Name.Equals(function.Owner) &&
                                data.Declaration && !data.Declaration->IsCompilerDefault)
                            {
                                Text root = function.Owner;
                                root.Append(".");
                                root.Append(function.Name);
                                options.Roots.Add(root);
                            }
            options.Native =
                [](void*, const AssemblyProgram::Callee& callee, Text& diagnostic) -> const VE_Reflect::Function*
            { return VoidScriptHost::EngineBindings::ResolveNative(callee, diagnostic); };
            auto cpp = CppGenerator::Generate(Module, SourceFile, options);
            if (cpp.Success)
            {
                CppSource = ProjectConfig::CppPreamble(Config) + EngineText(cpp.Source);
                Native.Build(Config, CppSource, CppError, Config.JustInTimeCompile);
            }
            else
                CppError = EngineText(cpp.Error);
        }
        const double compileEnd = Platform::GetTimeSeconds();
        LOG(Info,
            "VoidScript compiled {0} functions in {1} ms (parse/types {2}, nodes/lowering/validation {3}, link/snapshot {4}).",
            static_cast<int32>(Module.Functions.Count()),
            static_cast<int32>((compileEnd - compileStart) * 1000.0),
            static_cast<int32>((parseEnd - compileStart) * 1000.0),
            static_cast<int32>((lowerEnd - parseEnd) * 1000.0),
            static_cast<int32>((compileEnd - lowerEnd) * 1000.0));
        return true;
    }
};

// A job owns its input snapshot and replacement. It never references the actor
// or the active VM. The actor joins it before teardown/module unloading.
struct VEInterpreter::LiveUpdate
{
    struct Job : Task
    {
        StringAnsi Source, Library;
        SourceUnits Application;
        String Graph;
        ProjectConfig::Snapshot Config;
        uint64 Generation = 0;
        NodeLowerer::Module Entered;
        Runtime* Result = nullptr;
        String SourcePath;
        Job(const StringAnsi& source,
            const StringAnsi& library,
            const SourceUnits& application,
            const String& graph,
            uint64 generation,
            const ProjectConfig::Snapshot& config,
            const String& sourcePath)
            : Source(source), Library(library), Application(application), Graph(graph), Config(config),
              Generation(generation), SourcePath(sourcePath)
        {
        }
        ~Job() override
        {
            delete Result;
        }
        String ToString() const override
        {
            return TEXT("VoidScript live compilation");
        }
        void Enqueue() override
        {
            Task::StartNew(Function<void()>([this]() { Execute(); }));
        }
        bool Run() override
        {
            Result = new Runtime;
            if (Result->LoadSource(Source, Graph, Library, Application, Config, SourcePath) &&
                Result->ManagedProgram && !Result->ProgramInstance.PrepareReplacement(Entered))
                Result->Error = EngineText(Result->ProgramInstance.Error());
            return false;
        }
        // Retained by LiveUpdate until the finished result is consumed.
        void OnEnd() override {}
    };
    struct NativeJob : Task
    {
        ProjectConfig::Snapshot Config;
        String Source, Diagnostic;
        VoidScriptHost::NativeCompilation Build;
        uint32 Revision = 0;
        uint64 Generation = 0;
        bool Success = false;
        Text Owner, Name, Key;
        bool PerFunction = false;
        NativeJob(const ProjectConfig::Snapshot& config, const String& source, uint32 revision, uint64 generation)
            : Config(config), Source(source), Revision(revision), Generation(generation)
        {
        }
        String ToString() const override
        {
            return TEXT("VoidScript background C++ compilation");
        }
        void Enqueue() override
        {
            Task::StartNew(Function<void()>([this]() { Execute(); }));
        }
        bool Run() override
        {
            Success = Build.Build(Config, Source, Diagnostic);
            return false;
        }
        void OnEnd() override {}
    };
    struct OptimizationJob : Task
    {
        ::Source Symbols;
        NodeLowerer::Module Prepared, Closure;
        NodeLowerer::FunctionVersion Version;
        AssemblyProgram Signature;
        NodeLowerer::Result Result;
        ProjectConfig::Snapshot Config;
        String CppSource, Diagnostic;
        uint64 Generation;
        OptimizationJob(Runtime& runtime, const AssemblyProgram& signature, uint64 generation)
            : Symbols(runtime.SourceFile), Prepared(runtime.Module), Signature(signature), Config(runtime.Config),
              Generation(generation)
        {
        }
        String ToString() const override
        {
            return TEXT("VoidScript function optimization");
        }
        void Enqueue() override
        {
            Task::StartNew(Function<void()>([this]() { Execute(); }));
        }
        bool Run() override
        {
            Result = NodeLowerer::CompileFunction(Symbols, Signature, true);
            if (!Result.Success || !Config.PreferedCppCompile)
                return false;
            if (Signature.IsAsync || !Runtime::Supported(Signature))
            {
                Diagnostic = TEXT("This function ABI remains interpreted; reflected C++ calls remain native.");
                return false;
            }
            // Compile one entry's dependency closure, never the entire project's bodies.
            Closure = NodeLowerer::CompileReachable(Prepared, Symbols, Result.Optimized);
            if (!Closure.Success)
            {
                Diagnostic = EngineText(Closure.Error);
                return false;
            }
            for (const auto& function : Closure.Functions)
                if (function.Callbacks.Count() ||
                    (function.ReceiverType.Length() &&
                     (function.Name.Equals(Text("Make")) || function.Name.Equals(Text("Copy")) ||
                      function.Name.Equals(Text("Destroy")))))
                {
                    Diagnostic = TEXT("Function retains interpreter dispatch for managed lifecycle or callbacks.");
                    return false;
                }
            CppGenerator::Options options;
            options.NativeLifetimePolicy = Text("VoidScriptHost::NativeLifetime");
            options.NativeLifetimeHeader = Text("Host/NativeLifetime.h");
            options.Graph = Signature.ReceiverType.Length() ? Signature.Owner : Text();
            options.EmitProgramMain = false;
            options.EmitNativeModule = true;
            options.BorrowedNativeState = true;
            options.FullyOptimize = true;
            Text root = Signature.Owner;
            if (root.Length())
                root.Append(".");
            root.Append(Signature.Name);
            options.Roots.Add(root);
            options.Native = [](void*, const AssemblyProgram::Callee& callee, Text& error)
            { return VoidScriptHost::EngineBindings::ResolveNative(callee, error); };
            auto cpp = CppGenerator::Generate(Closure, Symbols, options);
            if (cpp.Success)
            {
                CppSource = ProjectConfig::CppPreamble(Config) + EngineText(cpp.Source);
                Version = NodeLowerer::FunctionVersion::Capture(Closure, Symbols);
            }
            else
                Diagnostic = EngineText(cpp.Error);
            return false;
        }
        void OnEnd() override {}
    };
    OptimizationJob* OptimizationPending = nullptr;
    NativeJob* NativePending = nullptr;
    Job* Pending = nullptr;
    String Path, Graph, LibraryPath;
    StringAnsi Latest, LibraryLatest;
    SourceUnits ApplicationLatest;
    double NextPoll = 0, LastEdit = 0;
    int64 Stamp = -1, LibraryStamp = -1;
    uint64 Size = 0, LibrarySize = 0, Generation = 0;
    uint32 Revision = 0;
    uint64 ActiveGeneration = 0;
    bool Dirty = false, HasSubmittedSource = false;
    void Queue(const StringAnsi& source)
    {
        Latest = source;
        ++Generation;
        Dirty = true;
        LastEdit = Platform::GetTimeSeconds();
    }
};

VEInterpreter::VEInterpreter(const SpawnParams& params) : Script(params)
{
    _tickUpdate = true;
}
VEInterpreter::~VEInterpreter()
{
    StopCompiler();
    delete _runtime;
    delete _live;
}
bool VEInterpreter::GetRunning() const
{
    ScopeLock lock(_mutex);
    return IsRunningLocked();
}
bool VEInterpreter::GetHasExitCode() const
{
    ScopeLock lock(_mutex);
    return _runtime && _runtime->HasExitCode;
}
int32 VEInterpreter::GetExitCode() const
{
    ScopeLock lock(_mutex);
    return _runtime ? _runtime->ExitCode : 0;
}
String VEInterpreter::GetLastError() const
{
    ScopeLock lock(_mutex);
    return _lastError;
}
uint32 VEInterpreter::GetRevision() const
{
    ScopeLock lock(_mutex);
    return _live ? _live->Revision : 0;
}
bool VEInterpreter::GetUsingNative() const
{
    ScopeLock lock(_mutex);
    return _runtime && _runtime->Running && (_runtime->Native.Ready() || _runtime->HasNativeFunctions());
}
Array<VEFunctionExecution> VEInterpreter::GetFunctionExecution() const
{
    ScopeLock lock(_mutex);
    Array<VEFunctionExecution> result;
    if (!_runtime)
        return result;
    for (const auto& record : _runtime->Dispatches)
    {
        auto value = record.Counts;
        for (const auto* function : _runtime->NativeFunctions)
            if (function->Key.Equals(record.Key))
            {
                value.NativeReady = function->Code.Ready();
                value.PreservedNative = function->Preserved;
                value.Diagnostic = function->Diagnostic;
                break;
            }
        result.Add(value);
    }
    return result;
}
String VEInterpreter::GetCompilingFunction() const
{
    ScopeLock lock(_mutex);
    if (!_live || !_live->NativePending)
        return String::Empty;
    return EngineText(_live->NativePending->Owner) + TEXT(".") + EngineText(_live->NativePending->Name);
}
String VEInterpreter::GetNativeDiagnostic() const
{
    ScopeLock lock(_mutex);
    return _runtime ? _runtime->CppError : String::Empty;
}
bool VEInterpreter::GetIsCompiling() const
{
    ScopeLock lock(_mutex);
    return _live && (_live->Pending || _live->NativePending || _live->OptimizationPending);
}
bool VEInterpreter::ExecuteLocked(const String& name, float* value)
{
    if (!ProjectConfig::IsEnabled())
    {
        _lastError = TEXT("VoidProjectInfo.Enabled is false or the project is not loaded.");
        return false;
    }
    if (!_runtime || !_runtime->Running)
    {
        _lastError = TEXT("No running VoidScript instance. Load a source file first.");
        return false;
    }
    _runtime->Error = String::Empty;
    Text owner = LanguageText(_runtime->Graph), symbol = LanguageText(name);
    if (_runtime->LibraryMode)
    {
        size_t dot = symbol.Length();
        while (dot && symbol[dot - 1] != '.')
            --dot;
        if (dot)
        {
            owner = symbol.Substring(0, dot - 1);
            symbol = symbol.Substring(dot);
        }
    }
    const auto entry = EngineText(symbol).ToStringAnsi();
    auto* method = _runtime->Bind(owner, entry.Get(), true, value ? 1 : (entry == StringAnsi("main") ? -1 : 0));
    if (method && value && ProgramEntry::IsStatusMain(*method->Program))
    {
        _lastError = TEXT("main takes an output int errorcode, not an input float.");
        return false;
    }
    if (method && value && Interpreter::ScalarType(method->Program->Parameters[0].Type) != Scalar::F32)
    {
        _lastError = TEXT("ExecuteFloat requires an input float; use ExecuteText for text entries.");
        return false;
    }
    if (!method || !_runtime->Run(method, value))
    {
        _lastError = _runtime->Error;
        LOG(Error, "VoidScript: {0}", _lastError);
        return false;
    }
    if (!_live || _live->ActiveGeneration == _live->Generation) _lastError = String::Empty;
    InstallReadyReplacementLocked();
    return true;
}
Array<String> VEInterpreter::GetExecutableFunctions() const
{
    ScopeLock lock(_mutex);
    Array<String> names;
    if (!_runtime)
        return names;
    for (const auto& function : _runtime->Module.Functions)
    {
        if (function.IsExternal || function.Parameters.Count() != 0)
            continue;
        bool library = false;
        for (const auto& container : _runtime->Module.Containers)
            if (container.Kind == IContainer::ContainerKind::Library && container.Name.Equals(function.Owner))
            {
                library = true;
                break;
            }
        if (!library || !function.Declaration || function.Declaration->IsCompilerDefault)
            continue;
        Text name(function.Owner);
        name.Append(".");
        name.Append(function.Name);
        String value = EngineText(name);
        if (!names.Contains(value))
            names.Add(value);
    }
    return names;
}
bool VEInterpreter::Execute(const String& name)
{
    ScopeLock lock(_mutex);
    return ExecuteLocked(name, nullptr);
}
bool VEInterpreter::ExecuteFloat(const String& name, float value)
{
    ScopeLock lock(_mutex);
    return ExecuteLocked(name, &value);
}
bool VEInterpreter::ExecuteText(const String& name, const String& value)
{
    ScopeLock lock(_mutex);
    if (!ProjectConfig::IsEnabled() || !_runtime || !_runtime->Running)
    {
        _lastError = TEXT("Load a running VoidScript instance before invoking a text entry.");
        return false;
    }
    _runtime->Error = String::Empty;
    Text owner = LanguageText(_runtime->Graph), symbol = LanguageText(name);
    if (_runtime->LibraryMode)
    {
        size_t dot = symbol.Length();
        while (dot && symbol[dot - 1] != '.')
            --dot;
        if (dot)
        {
            owner = symbol.Substring(0, dot - 1);
            symbol = symbol.Substring(dot);
        }
    }
    const auto entry = EngineText(symbol).ToStringAnsi();
    auto* method = _runtime->Bind(owner, entry.Get(), true, 1);
    if (!method || method->Program->Parameters.Count() != 1 || method->Program->Parameters[0].IsOutput ||
        method->Program->Parameters[0].IsReference || method->Program->Parameters[0].Type.IsArray() ||
        method->Program->Parameters[0].Type.Type != TypeInfo::Kind::Pointer)
    {
        _lastError =
            TEXT("Text entries require exactly one input pointer (a borrowed ReflectionServices text handle).");
        return false;
    }
    const auto utf8 = value.ToStringAnsi();
    void* text =
        VoidScriptRuntime::ReflectionServices::TextFromBytes(const_cast<char*>(utf8.Get()), uint64_t(utf8.Length()));
    const bool success = _runtime->Run(method, &text);
    VoidScriptRuntime::ReflectionServices::ReleaseText(text);
    if (!success) _lastError = _runtime->Error;
    else if (!_live || _live->ActiveGeneration == _live->Generation) _lastError = String::Empty;
    InstallReadyReplacementLocked();
    return success;
}
bool VEInterpreter::IsRunningLocked() const
{
    return ProjectConfig::IsEnabled() && _runtime && _runtime->Running;
}
bool VEInterpreter::HasEntryLocked(const char* name) const
{
    if (!_runtime)
        return false;
    for (const auto* method : _runtime->Methods)
        if (method->Program->Name.Equals(Text(name)) && !method->Program->Parameters.Count())
            return true;
    return false;
}
uint32 VEInterpreter::CountCallSitesLocked(const char* entry, const char* prefix) const
{
    if (!_runtime)
        return 0;
    const Text name(entry), starts(prefix);
    uint32 count = 0;
    for (const auto* method : _runtime->Methods)
        if (method->Program->Name.Equals(name) && !method->Program->Parameters.Count())
            for (const auto& callee : method->Program->Callees)
                if (callee.DisplayName.Length() >= starts.Length() &&
                    callee.DisplayName.Substring(0, starts.Length()).Equals(starts))
                    ++count;
    return count;
}
void VEInterpreter::StopCompiler()
{
    if (_live && _live->OptimizationPending)
    {
        _live->OptimizationPending->Wait();
        _live->OptimizationPending->DeleteObject();
        _live->OptimizationPending = nullptr;
    }
    if (_live && _live->NativePending)
    {
        _live->NativePending->Wait();
        _live->NativePending->DeleteObject();
        _live->NativePending = nullptr;
    }
    // Compilation has no dependency on the main/render thread. Do not hold the
    // runtime lock while waiting for the worker to release its source snapshot.
    if (_live && _live->Pending)
    {
        _live->Pending->Wait();
        _live->Pending->DeleteObject();
        _live->Pending = nullptr;
    }
}
bool VEInterpreter::Install(Runtime* replacement, bool preserveState)
{
    // Called with _mutex held, between complete Tick/Draw invocations. Every VM
    // instruction table, binding and source anchor changes as one revision.
    if (replacement->Error.HasChars())
    {
        _lastError = replacement->Error;
        LOG(Error, "VoidScript live compile: {0}", _lastError);
        delete replacement;
        return false;
    }
    if (replacement->Config.Revision != ProjectConfig::Revision())
    {
        _lastError = TEXT("Project settings changed during compilation; compile again.");
        delete replacement;
        return false;
    }
    String outputError;
    if (!ProjectConfig::SaveOutputs(replacement->Config,
                                    ProjectConfig::UnitName(SourcePath),
                                    replacement->CompiledSource,
                                    replacement->CppSource,
                                    false,
                                    outputError))
    {
        _lastError = outputError;
        delete replacement;
        return false;
    }
    if (!replacement->Config.Enabled)
    {
        if (_runtime && _runtime->Running)
            _runtime->Run(_runtime->Destroy);
        _compiledSource = replacement->CompiledSource;
        _cppSource = replacement->CppSource;
        _cppFullSource = String::Empty;
        delete _runtime;
        _runtime = replacement;
        _lastError = String::Empty;
        if (_live)
        {
            ++_live->Revision;
            _live->ActiveGeneration = _live->Generation;
        }
        LOG(Info, "VoidScript updated C++ output; interpreter disabled.");
        return true;
    }
    replacement->PrepareNative();
    if (replacement->CppError.HasChars())
        LOG(Info, "VoidScript native preference uses the interpreter for this module: {0}", replacement->CppError);
    const bool preserve = preserveState && _runtime && _runtime->Graph == replacement->Graph;
    if (preserve && (_runtime->Native.Ready() || replacement->Native.Ready()))
    {
        if (!replacement->CopyNativeState(*_runtime))
        {
            if (_runtime->Native.Ready())
            {
                _lastError = replacement->CppError;
                delete replacement;
                return false;
            }
            replacement->Native.Close();
            LOG(Info, "VoidScript keeps interpreter state for this live update: {0}", replacement->CppError);
        }
    }
    const bool nativeState = preserve && (_runtime->Native.Ready() || replacement->Native.Ready());
    if (preserve && !nativeState && replacement->ManagedProgram != _runtime->ManagedProgram)
    {
        _lastError = TEXT("Live update changes graph ownership/storage; use Reload to restart the instance.");
        delete replacement;
        return false;
    }
    if (preserve && !nativeState && replacement->ManagedProgram)
    {
        if (!_runtime->ManagedProgram || !replacement->ProgramInstance.MoveStateFrom(_runtime->ProgramInstance))
        {
            _lastError = EngineText(replacement->ProgramInstance.Error());
            delete replacement;
            return false;
        }
    }
    if (preserve && !nativeState)
    {
        for (auto& field : replacement->Fields)
            for (const auto& old : _runtime->Fields)
                if (field.Name.Equals(old.Name))
                {
                    if (field.Type.Type != old.Type.Type || !field.Type.Name.Equals(old.Type.Name) ||
                        !field.Type.ArrayShape.Equals(old.Type.ArrayShape) ||
                        field.Elements.Size() != old.Elements.Size() || field.ReadOnly != old.ReadOnly)
                    {
                        _lastError = String::Format(
                            TEXT("Live update changes the type/access of {0}; use Reload to restart the instance."),
                            EngineText(field.Name));
                        delete replacement;
                        return false;
                    }
                    // Constants use the new source initializer. Writable state survives.
                    if (!field.ReadOnly)
                    {
                        if (field.Type.IsArray())
                            memcpy(field.Elements.Data(), old.Elements.Data(), field.Elements.Size());
                        else if (field.Type.IsWildcard())
                        {
                            if (!field.Value.TryCopyFrom(old.Value))
                            {
                                _lastError = TEXT("Cannot copy Wildcard state into the replacement instance.");
                                delete replacement;
                                return false;
                            }
                        }
                        else
                            field.Bits = old.Bits;
                    }
                    break;
                }
    }
    if (preserve)
    {
        _runtime->Memory.Initialize();
        replacement->Memory = _runtime->Memory;
        replacement->HasExitCode = _runtime->HasExitCode;
        replacement->ExitCode = _runtime->ExitCode;
    }
    replacement->Native.BindMemory(&replacement->Memory);
    replacement->Running = true;
    if (!preserve && !replacement->Run(replacement->Main))
    {
        _lastError = replacement->Error;
        LOG(Error, "VoidScript: {0}", _lastError);
        delete replacement;
        return false;
    }
    if (_runtime && _runtime->Running && !preserve)
        _runtime->Run(_runtime->Destroy);
    _compiledSource = replacement->CompiledSource;
    _cppSource = replacement->CppSource;
    _cppFullSource = String::Empty;
    if (preserve) replacement->PreserveNativeFunctions(*_runtime);
    delete _runtime;
    _runtime = replacement;
    _lastError = String::Empty;
    if (_live)
    {
        ++_live->Revision;
        _live->ActiveGeneration = _live->Generation;
    }
    const auto* backend = _runtime->Native.Ready() ? TEXT("native C++")
                          : _runtime->HasNativeFunctions() ? TEXT("hybrid (per-function native C++ and interpreter)")
                                                           : TEXT("interpreter");
    LOG(Info, "VoidScript backend: {0}", backend);
    LOG(Info,
        "VoidScript {0} revision {1}: {2}",
        preserve ? TEXT("hot-swapped") : TEXT("started"),
        _live ? _live->Revision : 1,
        GraphName);
    return true;
}
String VEInterpreter::GetSourceText() const
{
    String path = ResolveSourcePath();
    {
        ScopeLock lock(_mutex);
        if (_live && (_live->Path.IsEmpty() || _live->Path == path) && _live->HasSubmittedSource)
            return String(_live->Latest);
    }
    StringAnsi source;
    if (path.IsEmpty())
    {
        StringAnsi libraries;
        SourceUnits application;
        String error;
        if (!ReadLibraries(libraries, application, error))
            return TEXT("// ") + error;
        String result;
        for (const auto& unit : application)
        {
            result += TEXT("\n// Project source: ") + unit.Path + TEXT("\n");
            result += String(unit.Text);
        }
        return result + String(libraries);
    }
    if (File::ReadAllText(path, source))
        return String::Format(TEXT("// Cannot read source: {0}"), path);
    return String(source);
}
String VEInterpreter::GetCompiledSource() const
{
    ScopeLock lock(_mutex);
    if (_runtime && _runtime->Module.HasDeferredBodies)
        return EngineText(_runtime->ProgramInstance.CompiledSnapshot().Generate());
    return _compiledSource;
}
String VEInterpreter::ResolveSourcePath() const
{
    return ProjectConfig::Resolve(ProjectConfig::Get(), SourcePath);
}
void VEInterpreter::LibraryState(String& key, int64& stamp, uint64& size) const
{
    const auto config = ProjectConfig::Get();
    Array<String> files;
    String error;
    key = String::Format(TEXT("{0}:{1}"), config.Path, config.Revision);
    stamp = 0;
    size = 0;
    if (!ProjectConfig::CollectSources(config, files, error))
    {
        key += error;
        return;
    }
    if (StandardLibraryPath.HasChars())
        files.Add(ProjectConfig::Resolve(config, StandardLibraryPath));
    if (ApplicationLibraryPath.HasChars())
        files.Add(ProjectConfig::Resolve(config, ApplicationLibraryPath));
    for (const auto& file : files)
    {
        auto modified = FileSystem::GetFileLastEditTime(file).Ticks;
        auto bytes = FileSystem::GetFileSize(file);
        key += String::Format(TEXT("\n{0}\n{1}:{2}"), file, modified, bytes);
        if (modified > stamp)
            stamp = modified;
        size += bytes;
    }
}
bool VEInterpreter::ReadLibraries(StringAnsi& text, SourceUnits& application, String& error) const
{
    text = StringAnsi::Empty;
    application.Clear();
    const auto config = ProjectConfig::Get();
    Array<String> files;
    bool explicitImports = false;
    if (SourcePath.HasChars())
    {
        StringAnsi root;
        if (!File::ReadAllText(ProjectConfig::Resolve(config, SourcePath), root))
        {
            ::Source parsed;
            parsed.Parshe(Text(root.Get()));
            explicitImports = parsed.Imports.Count() != 0;
        }
    }
    if (!explicitImports && !ProjectConfig::CollectSources(config, files, error))
        return false;
    String selected = ProjectConfig::Resolve(config, SourcePath),
           standard = ProjectConfig::Resolve(config, StandardLibraryPath),
           app = ProjectConfig::Resolve(config, ApplicationLibraryPath);
    if (standard.HasChars() && File::ReadAllText(standard, text))
    {
        error = TEXT("Cannot read library override: ") + standard;
        return false;
    }
    if (app.HasChars() && !files.Contains(app))
        files.Add(app);
    for (const auto& file : files)
    {
        if (file == selected || file == standard)
            continue;
        StringAnsi source;
        if (File::ReadAllText(file, source))
        {
            error = TEXT("Cannot read project source: ") + file;
            return false;
        }
        SourceUnit unit;
        unit.Path = file;
        unit.Text = source;
        application.Add(MoveTemp(unit));
    }
    if (!SourcePath.HasChars() && !application.HasItems() && !text.HasChars())
    {
        error = TEXT("VoidProjectInfo.SourceFolders contains no VoidScript sources.");
        return false;
    }
    return true;
}
bool VEInterpreter::Compile()
{
    StopCompiler();
    const auto config = ProjectConfig::Get();
    if (!config.Loaded)
    {
        ScopeLock lock(_mutex);
        _lastError = TEXT("VoidProjectInfo has not been loaded.");
        return false;
    }
    String path = ResolveSourcePath();
    String libraryPath;
    int64 libraryStamp;
    uint64 librarySize;
    LibraryState(libraryPath, libraryStamp, librarySize);
    StringAnsi source, library;
    SourceUnits application;
    bool submitted = false;
    {
        ScopeLock lock(_mutex);
        submitted = _live && (_live->Path.IsEmpty() || _live->Path == path) && _live->HasSubmittedSource;
        if (submitted)
            source = _live->Latest;
    }
    if (!submitted && path.HasChars() && File::ReadAllText(path, source))
    {
        ScopeLock lock(_mutex);
        _lastError = String::Format(TEXT("Cannot read {0}"), path);
        return false;
    }
    String libraryError;
    if (!ReadLibraries(library, application, libraryError))
    {
        ScopeLock lock(_mutex);
        _lastError = libraryError;
        return false;
    }
    if (submitted && SourcePath.IsEmpty())
        application.Clear();
    auto* replacement = new Runtime;
    replacement->LoadSource(source, GraphName, library, application, config, path);
    replacement->InputPath = path;
    replacement->LibraryKey = libraryPath;
    replacement->InputStamp = path.HasChars() ? FileSystem::GetFileLastEditTime(path).Ticks : 0;
    replacement->InputSize = path.HasChars() ? FileSystem::GetFileSize(path) : 0;
    ScopeLock lock(_mutex);
    if (replacement->Error.HasChars())
    {
        _lastError = replacement->Error;
        LOG(Error, "VoidScript compile: {0}", _lastError);
        delete replacement;
        return false;
    }
    if (_runtime && _runtime->Running)
    {
        if (!Install(replacement, true))
            return false;
        if (_live)
        {
            _live->Path = path;
            _live->Graph = GraphName;
            _live->Latest = source;
            _live->LibraryPath = libraryPath;
            _live->LibraryLatest = library;
            _live->ApplicationLatest = application;
            _live->Stamp = FileSystem::GetFileLastEditTime(path).Ticks;
            _live->Size = FileSystem::GetFileSize(path);
            _live->LibraryStamp = libraryStamp;
            _live->LibrarySize = librarySize;
            _live->Dirty = false;
            ++_live->Generation;
            _live->ActiveGeneration = _live->Generation;
        }
    }
    else
    {
        // Preview compilation owns no running instance and invokes no script lifecycle nodes.
        String outputError;
        if (!ProjectConfig::SaveOutputs(config,
                                        ProjectConfig::UnitName(SourcePath),
                                        replacement->CompiledSource,
                                        replacement->CppSource,
                                        false,
                                        outputError))
        {
            _lastError = outputError;
            delete replacement;
            return false;
        }
        // Keep preview compilation free of native module initialization; Install loads it.
        _compiledSource = replacement->CompiledSource;
        _cppSource = replacement->CppSource;
        _cppFullSource = String::Empty;
        delete _runtime;
        _runtime = replacement;
        _lastError = String::Empty;
        if (_live)
        {
            _live->Dirty = false;
            _live->Path = path;
            _live->Graph = GraphName;
        }
    }
    return true;
}
String VEInterpreter::GetCppSource(bool fullyOptimized) const
{
    ScopeLock lock(_mutex);
    return fullyOptimized ? _cppFullSource : _cppSource;
}
bool VEInterpreter::PrepareNative()
{
    StopCompiler();
    ScopeLock lock(_mutex);
    if (!_runtime || !_runtime->Running || !_runtime->Config.PreferedCppCompile)
        return false;
    auto& runtime = *_runtime;
    if (runtime.Module.HasDeferredBodies)
        return runtime.HasNativeFunctions(); // JIT promotes already-entered functions asynchronously.
    if (runtime.Native.Ready())
        return true;
    if (!runtime.CppSource.HasChars())
        return false;
    if (!runtime.Native.Build(runtime.Config, runtime.CppSource, runtime.CppError, false))
        return false;
    runtime.NativeAttempted = false;
    runtime.PrepareNative();
    if (!runtime.Native.Ready())
        return false;
    if (runtime.HasExecuted && !runtime.CopyNativeState(runtime, true))
    {
        runtime.Native.Close();
        return false;
    }
    LOG(Info, "VoidScript selected compiled C++ before explicit entry invocation.");
    return true;
}
bool VEInterpreter::CompileCpp(bool fullyOptimized)
{
    // Code generation does not initialize, restart or swap the running VM.
    StopCompiler();
    const auto config = ProjectConfig::Get();
    if (!config.Loaded)
    {
        ScopeLock lock(_mutex);
        _lastError = TEXT("VoidProjectInfo has not been loaded.");
        return false;
    }
    String path = ResolveSourcePath();
    String libraryPath;
    int64 libraryStamp;
    uint64 librarySize;
    LibraryState(libraryPath, libraryStamp, librarySize);
    StringAnsi source, library;
    SourceUnits application;
    bool submitted = false;
    {
        ScopeLock lock(_mutex);
        submitted = _live && (_live->Path.IsEmpty() || _live->Path == path) && _live->HasSubmittedSource;
        if (submitted)
            source = _live->Latest;
    }
    if (!submitted && path.HasChars() && File::ReadAllText(path, source))
    {
        ScopeLock lock(_mutex);
        _lastError = String::Format(TEXT("Cannot read {0}"), path);
        return false;
    }
    String libraryError;
    if (!ReadLibraries(library, application, libraryError))
    {
        ScopeLock lock(_mutex);
        _lastError = libraryError;
        return false;
    }
    if (submitted && SourcePath.IsEmpty())
        application.Clear();
    ::Source parsed;
    Diagnostic::Clear();
    if (path.HasChars())
    {
        Array<String> importedFiles;
        String importError;
        if (!ProjectConfig::LoadSource(
                config, EngineText(Text(source.Get())), path, parsed, importedFiles, importError))
        {
            ScopeLock lock(_mutex);
            _lastError = importError;
            return false;
        }
    }
    else
    {
        parsed.Parshe(Text(source.Get()));
        if (parsed.Imports.Count())
        {
            Array<String> imported;
            String failure;
            if (!ProjectConfig::LoadSource(
                    config, EngineText(Text(source.Get())), String::Empty, parsed, imported, failure))
            {
                ScopeLock lock(_mutex);
                _lastError = failure;
                return false;
            }
        }
    }
    if (parsed.HasErrors())
    {
        ScopeLock lock(_mutex);
        _lastError = Diagnostic::Count() ? EngineText(Diagnostic::Get(0)) : TEXT("VoidScript parse failed.");
        return false;
    }
    String applicationError;
    if (!ComposeApplication(parsed, application, config, applicationError))
    {
        ScopeLock lock(_mutex);
        _lastError = applicationError;
        return false;
    }
    Text nativeLibrary(library.Get());
    nativeLibrary.Append("\n");
    nativeLibrary.Append(VoidScriptHost::EngineBindings::Source());
    auto combined = StandardLibrary::Compose(parsed, nativeLibrary);
    Text error;
    if (!VoidScriptHost::EngineBindings::Project(combined, error))
    {
        ScopeLock lock(_mutex);
        _lastError = EngineText(error);
        return false;
    }
    const auto module = CompileModule(combined, config);
    if (!module.Success)
    {
        ScopeLock lock(_mutex);
        _lastError = EngineText(module.Error);
        return false;
    }
    CppGenerator::Options options;
    options.NativeLifetimePolicy = Text("VoidScriptHost::NativeLifetime");
    options.NativeLifetimeHeader = Text("Host/NativeLifetime.h");
    options.Graph = LanguageText(GraphName);
    options.EmitProgramMain = config.Executable;
    options.FinalCompile = fullyOptimized;
    options.FullyOptimize = fullyOptimized;
    options.Native = [](void*, const AssemblyProgram::Callee& callee, Text& diagnostic) -> const VE_Reflect::Function*
    { return VoidScriptHost::EngineBindings::ResolveNative(callee, diagnostic); };
    const auto generated = CppGenerator::Generate(module, combined, options);
    ScopeLock lock(_mutex);
    if (!generated.Success)
    {
        _lastError = EngineText(generated.Error);
        LOG(Error, "VoidScript C++: {0}", _lastError);
        return false;
    }
    String cpp = ProjectConfig::CppPreamble(config) + EngineText(generated.Source), outputError;
    if (!ProjectConfig::SaveOutputs(config,
                                    ProjectConfig::UnitName(SourcePath),
                                    EngineText(module.Generate()),
                                    cpp,
                                    fullyOptimized,
                                    outputError))
    {
        _lastError = outputError;
        return false;
    }
    if (fullyOptimized)
        _cppFullSource = cpp;
    else
        _cppSource = cpp;
    _lastError = String::Empty;
    LOG(Info,
        "VoidScript C++ generated {0} functions, removed {1}.",
        static_cast<uint32>(generated.Functions),
        static_cast<uint32>(generated.Removed));
    return true;
}
bool VEInterpreter::Reload()
{
    StopCompiler();
    const auto config = ProjectConfig::Get();
    if (!config.Loaded)
    {
        ScopeLock lock(_mutex);
        _lastError = TEXT("VoidProjectInfo has not been loaded.");
        return false;
    }
    String path = ResolveSourcePath();
    StringAnsi source;
    if (path.HasChars() && File::ReadAllText(path, source))
    {
        ScopeLock lock(_mutex);
        _lastError = String::Format(TEXT("Cannot read {0}"), path);
        return false;
    }
    String libraryPath;
    int64 libraryStamp;
    uint64 librarySize;
    LibraryState(libraryPath, libraryStamp, librarySize);
    StringAnsi library;
    SourceUnits application;
    String libraryError;
    if (!ReadLibraries(library, application, libraryError))
    {
        ScopeLock lock(_mutex);
        _lastError = libraryError;
        return false;
    }

    auto* replacement = new Runtime;
    replacement->LoadSource(source, GraphName, library, application, config, path);
    replacement->InputPath = path;
    replacement->LibraryKey = libraryPath;
    replacement->InputStamp = path.HasChars() ? FileSystem::GetFileLastEditTime(path).Ticks : 0;
    replacement->InputSize = path.HasChars() ? FileSystem::GetFileSize(path) : 0;
    ScopeLock lock(_mutex);
    if (!_live)
        _live = new LiveUpdate;
    _live->LibraryPath = libraryPath;
    _live->LibraryLatest = library;
    _live->ApplicationLatest = application;
    _live->LibraryStamp = libraryStamp;
    _live->LibrarySize = librarySize;
    _live->Path = path;
    _live->Graph = GraphName;
    _live->Latest = source;
    _live->HasSubmittedSource = false;
    _live->Dirty = false;
    ++_live->Generation;
    _live->ActiveGeneration = _live->Generation;
    _live->Stamp = FileSystem::GetFileLastEditTime(path).Ticks;
    _live->Size = FileSystem::GetFileSize(path);
    return Install(replacement, false);
}
void VEInterpreter::SubmitSourceText(const String& source)
{
    ScopeLock lock(_mutex);
    if (!_live)
        _live = new LiveUpdate;
    const auto text = source.ToStringAnsi();
    _live->HasSubmittedSource = true;
    if (_live->Latest != text)
        _live->Queue(text);
}
void VEInterpreter::UpdateNativeCompilation()
{
    ScopeLock lock(_mutex);
    if (!_live)
        return;
    auto& live = *_live;
    if (live.NativePending && live.NativePending->IsEnded())
    {
        auto* job = live.NativePending;
        live.NativePending = nullptr;
        if (_runtime && _runtime->Running && job->Revision == live.Revision && job->Generation == live.Generation &&
            job->Config.Revision == ProjectConfig::Revision())
        {
            if (job->PerFunction)
            {
                for (auto* function : _runtime->NativeFunctions)
                    if (function->Key.Equals(job->Key))
                    {
                        if (job->Success)
                        {
                            function->Code.TakeBuild(job->Build);
                            if (function->Code.Load(&_runtime->ProgramInstance.Memory(), function->Diagnostic))
                                _runtime->BindFunctionState(*function);
                        }
                        else
                            function->Diagnostic = job->Diagnostic;
                        _runtime->CppError = function->Diagnostic;
                        break;
                    }
                job->DeleteObject();
                job = nullptr;
            }
            if (job)
            {
                _runtime->NativeAttempted = false;
                if (job->Success)
                {
                    _runtime->Native.TakeBuild(job->Build);
                    _runtime->PrepareNative();
                    if (_runtime->Native.Ready() && !_runtime->CopyNativeState(*_runtime, true))
                        _runtime->Native.Close();
                    if (_runtime->Native.Ready())
                        LOG(Info, "VoidScript promoted revision {0} to native C++.", live.Revision);
                }
                else
                {
                    _runtime->NativeAttempted = true;
                    _runtime->CppError = job->Diagnostic;
                }
                if (!_runtime->Native.Ready())
                    LOG(Info, "VoidScript continues in the interpreter: {0}", _runtime->CppError);
            }
        }
        if (job)
            job->DeleteObject();
    }
    if (live.OptimizationPending && live.OptimizationPending->IsEnded())
    {
        auto* job = live.OptimizationPending;
        live.OptimizationPending = nullptr;
        if (_runtime && job->Generation == live.Generation && job->Config.Revision == ProjectConfig::Revision())
        {
            if (job->Result.Success)
            {
                _runtime->ProgramInstance.InstallOptimized(job->Signature,
                                                           static_cast<AssemblyProgram&&>(job->Result.Optimized));
                if (job->CppSource.HasChars())
                {
                    auto* function = new Runtime::NativeFunction;
                    function->Owner = job->Signature.Owner;
                    function->Name = job->Signature.Name;
                    function->Key = NodeLowerer::FunctionVersion::CallableKey(job->Signature);
                    function->Version = job->Version;
                    function->Source = job->CppSource;
                    bool exists = false;
                    for (const auto* old : _runtime->NativeFunctions)
                        if (old->Key.Equals(function->Key))
                            exists = true;
                    if (exists)
                        delete function;
                    else
                        _runtime->NativeFunctions.Add(function);
                    _runtime->CppSource = job->CppSource;
                    _cppSource = job->CppSource;
                }
                else if (job->Diagnostic.HasChars())
                {
                    _runtime->CppError = job->Diagnostic;
                    _runtime->DispatchFor(job->Signature).Counts.Diagnostic = job->Diagnostic;
                }
            }
            else
                _runtime->CppError = EngineText(job->Result.Error);
        }
        job->DeleteObject();
    }
    if (_runtime && _runtime->Running && _runtime->Module.HasDeferredBodies)
    {
        if (live.Pending || live.Dirty || live.ActiveGeneration != live.Generation ||
            _runtime->Config.Revision != ProjectConfig::Revision() || !ProjectConfig::IsEnabled())
            return;
        if (!live.OptimizationPending)
        {
            AssemblyProgram signature;
            if (_runtime->ProgramInstance.TakeOptimizationRequest(signature))
            {
                live.OptimizationPending = New<LiveUpdate::OptimizationJob>(*_runtime, signature, live.Generation);
                live.OptimizationPending->Start();
            }
        }
        if (!live.NativePending && _runtime->Config.PreferedCppCompile)
            for (auto* function : _runtime->NativeFunctions)
                if (!function->Attempted && !function->Source.IsEmpty())
                {
                    function->Attempted = true;
                    auto* job =
                        New<LiveUpdate::NativeJob>(_runtime->Config, function->Source, live.Revision, live.Generation);
                    job->PerFunction = true;
                    job->Owner = function->Owner;
                    job->Name = function->Name;
                    job->Key = function->Key;
                    live.NativePending = job;
                    job->Start();
                    break;
                }
        return;
    }
    if (live.NativePending || live.Pending || live.Dirty || live.ActiveGeneration != live.Generation ||
        !ProjectConfig::IsEnabled() || !ProjectConfig::UsesJit() || !_runtime || !_runtime->Running ||
        _runtime->Config.Revision != ProjectConfig::Revision() || !_runtime->Config.Enabled ||
        !_runtime->Config.PreferedCppCompile || !_runtime->Config.JustInTimeCompile || _runtime->Native.Ready() ||
        _runtime->NativeAttempted || _runtime->CppSource.IsEmpty())
        return;
    _runtime->CppError = TEXT("C++ compilation is pending; interpreter is active.");
    live.NativePending =
        New<LiveUpdate::NativeJob>(_runtime->Config, _runtime->CppSource, live.Revision, live.Generation);
    live.NativePending->Start();
    LOG(Info, "VoidScript started background C++ compilation for revision {0}.", live.Revision);
}
void VEInterpreter::UpdateCompilation()
{
    if (!ProjectConfig::Get().Loaded)
        return;
    {
        ScopeLock lock(_mutex);
        if (!ProjectConfig::IsEnabled() && _runtime && _runtime->Running)
        {
            _runtime->Run(_runtime->Destroy);
            _runtime->Running = false;
        }
    }
    UpdateSource();
    UpdateNativeCompilation();
}
void VEInterpreter::InstallReadyReplacementLocked()
{
    if (!_live || !_live->Pending || !_live->Pending->IsEnded())
        return;
    // Never replace a runtime underneath an outer call or suspended continuation.
    if (_runtime && _runtime->ManagedProgram && !_runtime->ProgramInstance.CanReplace())
        return;
    auto* job = _live->Pending;
    _live->Pending = nullptr;
    if (job->Generation == _live->Generation)
    {
        auto* result = job->Result;
        job->Result = nullptr;
        Install(result, true);
    }
    job->DeleteObject();
}
void VEInterpreter::UpdateSource()
{
    ScopeLock lock(_mutex);
    if (!_live)
        return;
    auto& live = *_live;
    const auto config = ProjectConfig::Get();
    if (config.Enabled && !config.JustInTimeCompile)
        return;
    const double now = Platform::GetTimeSeconds();
    if (AutoReload && now >= live.NextPoll)
    {
        live.NextPoll = now + 0.2;
        String path = ResolveSourcePath();
        String libraryPath;
        int64 libraryStamp;
        uint64 librarySize;
        LibraryState(libraryPath, libraryStamp, librarySize);
        const auto stamp = FileSystem::GetFileLastEditTime(path).Ticks;
        const auto size = FileSystem::GetFileSize(path);
        if (path != live.Path || GraphName != live.Graph || stamp != live.Stamp || size != live.Size ||
            libraryPath != live.LibraryPath || libraryStamp != live.LibraryStamp || librarySize != live.LibrarySize)
        {
            StringAnsi source, library;
            SourceUnits application;
            String libraryError;
            if ((path.IsEmpty() || !File::ReadAllText(path, source)) &&
                ReadLibraries(library, application, libraryError))
            {
                const bool changed = source != live.Latest || library != live.LibraryLatest ||
                                     application != live.ApplicationLatest || GraphName != live.Graph ||
                                     path != live.Path || libraryPath != live.LibraryPath;
                live.LibraryPath = libraryPath;
                live.LibraryLatest = library;
                live.ApplicationLatest = application;
                live.LibraryStamp = libraryStamp;
                live.LibrarySize = librarySize;
                live.Path = path;
                live.Graph = GraphName;
                live.Stamp = stamp;
                live.Size = size;
                if (changed)
                {
                    live.HasSubmittedSource = false;
                    live.Queue(source);
                }
            }
        }
    }
    InstallReadyReplacementLocked();
    if (!live.Pending && live.Dirty && now - live.LastEdit >= (ReloadDelay > 0 ? ReloadDelay : 0))
    {
        live.Dirty = false;
        live.Pending = New<LiveUpdate::Job>(live.Latest,
                                            live.LibraryLatest,
                                            live.ApplicationLatest,
                                            GraphName,
                                            live.Generation,
                                            ProjectConfig::Get(),
                                            live.Path);
        if (_runtime && _runtime->ManagedProgram)
        {
            const auto entered = _runtime->ProgramInstance.CompiledSnapshot();
            for (const auto& function : entered.Functions)
            {
                AssemblyProgram identity;
                identity.Owner = function.Owner;
                identity.Name = function.Name;
                live.Pending->Entered.Functions.Add(static_cast<AssemblyProgram&&>(identity));
            }
        }
        live.Pending->Start();
        LOG(Info, "VoidScript started background source compilation generation {0}.", live.Generation);
    }
}
void VEInterpreter::OnEnable()
{
    auto config = ProjectConfig::Get();
    _waitingForProject = !config.Loaded;
    if (!config.Loaded)
        return;
    if (!config.Enabled)
    {
        Reload();
        return;
    }
    if (config.JustInTimeCompile)
    {
        Reload();
        return;
    }
    ScopeLock lock(_mutex);
    String currentLibrary;
    int64 stamp;
    uint64 size;
    LibraryState(currentLibrary, stamp, size);
    String path = ResolveSourcePath();
    const bool ready = _runtime && !_runtime->Running && _runtime->Config.Revision == config.Revision &&
                       _runtime->InputPath == path && _runtime->RequestedGraph == GraphName &&
                       _runtime->LibraryKey == currentLibrary && (!_live || !_live->Dirty) &&
                       (!path.HasChars() || (_runtime->InputStamp == FileSystem::GetFileLastEditTime(path).Ticks &&
                                             _runtime->InputSize == FileSystem::GetFileSize(path)));
    if (ready)
    {
        auto* prepared = _runtime;
        _runtime = nullptr;
        if (!_live)
            _live = new LiveUpdate;
        Install(prepared, false);
    }
    else
        _lastError = TEXT("JustInTimeCompile is false; compile the script explicitly before starting.");
}
void VEInterpreter::OnDisable()
{
    StopCompiler();
    ScopeLock lock(_mutex);
    if (_runtime && _runtime->Running)
        _runtime->Run(_runtime->Destroy);
    delete _runtime;
    _runtime = nullptr;
    delete _live;
    _live = nullptr;
}
void VEInterpreter::OnDestroy()
{
    OnDisable();
}
void VEInterpreter::OnUpdate()
{
    if (_waitingForProject && ProjectConfig::Get().Loaded)
        OnEnable();

    UpdateCompilation();
    if (!ProjectConfig::IsEnabled())
        return;
    ScopeLock lock(_mutex);
    if (!_runtime || !_runtime->Running)
        return;
    float deltaTime = Time::GetDeltaTime();
    if (!_runtime->Run(_runtime->Tick, &deltaTime))
    {
        _lastError = _runtime->Error;
        LOG(Error, "VoidScript: {0}", _lastError);
    }
    InstallReadyReplacementLocked();
}
