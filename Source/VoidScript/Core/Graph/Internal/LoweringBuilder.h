#pragma once
// Per-function lowering state; implementation is split by binding and flow responsibility.
#include "../Lowering.h"
#include "../Lookup.h"
#include "../../ASM/AssemblyIndex.h"
#include <stdio.h>

#include "LoweringSupport.h"
using namespace VoidScriptLoweringDetail;
class NodeLowerer::Builder
{
    friend class NodeLowerer;
    struct CachedBody
    {
        const NodeDeclaration* Declaration = nullptr;
        AssemblyProgram Body;
        VEUtils::Array<const NodeDeclaration*> Dependencies;
    };
    struct BodyCache
    {
        const Source* Symbols = nullptr;
        VEUtils::Array<CachedBody> Bodies;
    };
    static thread_local BodyCache* ActiveCache;
    class CacheScope
    {
        BodyCache _cache;
        BodyCache* _previous;

    public:
        explicit CacheScope(const Source& source) : _previous(ActiveCache)
        {
            _cache.Symbols = &source;
            ActiveCache = &_cache;
        }
        ~CacheScope()
        {
            ActiveCache = _previous;
        }
    };
    VEUtils::Array<const NodeDeclaration*> _dependencies;
    void Dependency(const NodeDeclaration* node);

    struct Binding
    {
        Text Name, Operand;
        TypeInfo Type;
        bool Writable = false, Constant = false;
    };
    struct Argument
    {
        Text Name, Operand;
        bool Output = false;
    };
    const NodeDeclaration& _root;
    const NodeDeclaration* _sourceRoot = nullptr;
    const Source* _symbols = nullptr;
    size_t _sourceInstance = 0;
    const IContainer* _owner = nullptr;
    const Specialization* _specialization = nullptr;
    AssemblyPreprocessor::Constants _constants;
    const Builder* _parent = nullptr;
    AssemblyProgram _program;
    AssemblyProgram _bodies; // Inlined ASM exec bodies, after the caller's ret.
    VEUtils::Array<Binding> _bindings;
    bool ImmediateValue(const Text& value) const;
    Text _error;
    bool _hasBlueprintMembers = false;
    ErrorPosition _cursorPosition, _failurePosition;

    bool Fail(const char* message, const Text& detail = Text());
    void Emit(const char* instruction, const AssemblyProgram::Origin& origin);
    void EmitLabel(const Text& label, const AssemblyProgram::Origin& origin);
    void CopyValue(const Text& source, const Text& target, const AssemblyProgram::Origin& origin);
    Text Slot(const VariableDeclaration& declaration,
              const Text& display,
              bool input,
              bool output,
              const IContainer* context = nullptr);
    bool AddBinding(const Text& name, const Text& operand, const TypeInfo& type, bool writable, bool constant = false);
    bool Operand(const Text& expression,
                 const VariableDeclaration& parameter,
                 Text& value,
                 const IContainer* parameterContext = nullptr);
    bool ReadAsm(const NodeDeclaration& node, const Text& instance, AssemblyProgram& output);
    bool CheckAsm(const NodeDeclaration& node, const AssemblyProgram& assembly);
    bool SetupSlots();
    bool InlineGraph(const NodeInstance& instance,
                     const Text& prefix,
                     const VEUtils::Array<Argument>& arguments,
                     bool& handled);
    bool Inline(const NodeInstance& instance, size_t index);
    bool BlueprintPath(Text& path);
    bool SourceValue(const Text& expression, Text& value, FunctionLookup::Argument& type);
    bool SourceCall(const Text& expression, const Text& requestedName, bool wantValue, Text& value);

    // Source scopes are compiled in continuation
    // form; no callback opcode, indirect label selection, or execution stack is added.
    struct FlowSyntax
    {
        enum Kind
        {
            Scope,
            Call,
            Goto,
            Return,
            Entry,
            Local
        } Type = Scope;
        Text Name, Expression;
        VEUtils::Array<size_t> Children;
        size_t Line = 0, Column = 0;
        const NodeDeclaration* SourceNode = nullptr;
    };
    struct FlowExec
    {
        enum Kind
        {
            Input,
            Output,
            Signal
        } Type = Signal;
        Text Name, Pin, Label, Shape;
        bool Boundary = false;
        size_t Instance = SIZE_MAX;
    };
    struct FlowPure
    {
        Text Name, Expression;
        bool Evaluating = false;
        ErrorPosition Position;
    };
    struct FlowEnvironment
    {
        VEUtils::Array<Binding> Values;
        VEUtils::Array<FlowExec> Execs;
        VEUtils::Array<FlowPure> Pure;
        const NodeDeclaration* Scope = nullptr;
        VEUtils::Array<const NodeDeclaration*> Expansions;
        Text Return;
    };
    struct FlowPlacement
    {
        size_t Syntax = 0, Environment = 0;
        const NodeDeclaration* Declaration = nullptr;
        const NodeDeclaration* Original = nullptr;
        Text Name, After, RestAfter;
        size_t Rest = SIZE_MAX;
        bool RestScheduled = false;
        VEUtils::Array<Text> Arguments;
        VEUtils::Array<Argument> Values;
        size_t MacroEnvironment = SIZE_MAX, MacroSyntax = SIZE_MAX;
    };
    struct FlowTask
    {
        enum Kind
        {
            Invoke,
            Callback,
            Block
        } Type = Block;
        size_t Instance = SIZE_MAX, Environment = 0, Syntax = SIZE_MAX;
        Text Pin, Label, After;
    };
    VEUtils::Array<FlowSyntax> _flowSyntax;
    const NodeDeclaration* _flowParseNode = nullptr;
    VEUtils::Array<FlowEnvironment> _flowEnvironments;
    VEUtils::Array<FlowPlacement> _flowPlacements;
    VEUtils::Array<FlowTask> _flowTasks;
    size_t _flowSerial = 0, _flowActive = SIZE_MAX;
    Text FlowFresh();
    static bool FlowIsExec(const TypeInfo& type);
    void FlowActivate(size_t environment);
    void FlowSave(size_t environment);
    size_t FlowClone(size_t environment);
    void FlowValue(size_t environment, const Binding& value);
    void FlowExecValue(size_t environment, const FlowExec& value);
    void FlowJump(const Text& target, const AssemblyProgram::Origin& origin);
    size_t FlowParseScope(const decltype(Tokenizer::Tokenize(Text()))& tokens, size_t& cursor);
    size_t FlowParse(const NodeDeclaration& declaration);
    bool FlowSplit(const Text& expression, Text& name, VEUtils::Array<Text>& arguments);
    // Exec names are resolved from pins, never from a suffix or a partial match.
    bool FlowPinMatch(const Text& name, const Text& shape, const Text& target, Text& pin);
    bool FlowFindExec(size_t environment, const Text& target, FlowExec& result);
    bool FlowExecSource(size_t environment, const Text& expression);
    bool FlowValidateEntries(size_t syntax, const NodeDeclaration& declaration);
    const NodeDeclaration* FlowControl(size_t syntax, size_t environment);
    size_t FlowCallbackSyntax(size_t placement, const Text& pin) const;

    // Validate authored connections before continuations or
    // optimization can hide a missing edge or a read of an unexecuted node.
    struct FlowAccessNode
    {
        VEUtils::Array<size_t> Next, Previous;
        bool Reachable = false;
    };
    struct FlowAccessCall
    {
        size_t Syntax = SIZE_MAX;
        Text Name;
        const NodeDeclaration* Declaration = nullptr;
        bool Pure = false, Explicit = false;
    };
    bool FlowValidateAccess(size_t root, const NodeDeclaration& declaration);

    bool FlowRegister(size_t syntax, size_t environment, const Text& after);
    size_t FlowPlacementFor(size_t syntax, size_t environment) const;
    Text FlowInvoke(size_t instance, const Text& pin, const Text& after);
    Text FlowBlock(size_t syntax, size_t environment, const Text& after);
    Text FlowCallback(size_t instance, const Text& pin, const Text& after);
    void FlowScheduleRest(size_t instance);
    bool FlowTransfer(size_t environment, Text target, const Text& after, const AssemblyProgram::Origin& origin);
    bool FlowLocals(size_t syntax, size_t environment, const AssemblyProgram::Origin& origin);
    bool FlowPureValue(const Text& expression, Text& value, FunctionLookup::Argument& type, bool& handled);
    bool FlowDeferPure(size_t syntax, size_t environment);
    bool FlowScope(size_t syntax, size_t environment, const Text& after, bool definitionsOnly = false);
    bool FlowPrepareValues(size_t placement, size_t environment);
    bool FlowAsm(const FlowTask& task);
    bool FlowMacro(const FlowTask& task);
    bool BuildSourceFlow();

public:
    explicit Builder(const NodeDeclaration& node,
                     const IContainer* owner = nullptr,
                     const Specialization* specialization = nullptr,
                     const Builder* parent = nullptr,
                     const Source* symbols = nullptr,
                     const NodeDeclaration* sourceRoot = nullptr)
        : _root(node), _sourceRoot(sourceRoot ? sourceRoot : &node), _symbols(symbols), _owner(owner),
          _specialization(specialization), _parent(parent)
    {
        _program.Name = node.Name;
        _cursorPosition = {&node, 1, 1};
    }
    bool Build(AssemblyProgram& output, Text& error);
};
