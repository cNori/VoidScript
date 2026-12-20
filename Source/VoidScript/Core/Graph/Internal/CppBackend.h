#pragma once
// Private backend state and contracts shared by the C++ emission units.
#include "CppSupport.h"
using namespace VoidScriptCppDetail;

struct CppGenerator::Backend
{
    const NodeLowerer::Module& Module;
    const Source& Symbols;
    const CppGenerator::Options& Options;
    Text Error, Includes;
    bool NeedsCallbacks = false;
    bool NeedsGraphReferences = false, NeedsMemory = false, NeedsFormats = false, NeedsWildcard = false;
    Text FormatDefinitions, FactoryDeclarations, FactoryDefinitions, NativeGlobalInitializers;
    VEUtils::Array<Text> DefinedFormats, DefinedRecords, ActiveRecords;
    VEUtils::Array<unsigned char> Keep;
    VEUtils::Array<Text> Names, MemberNames, Headers;
    const VEUtils::Array<AssemblyProgram>& Programs;
    const AssemblyProgram* Current = nullptr;
    bool EmitInstanceBody = false;
    VEUtils::Array<Text> GraphMemberBodies;
    size_t PC = 0, NativeEntryPC = 0;
    const AssemblyLabelIndex* LabelNames = nullptr;
    struct State
    {
        uint32_t Types[100] = {};
        bool Reachable = false;
    };
    VEUtils::Array<State> States;
    VEUtils::Array<size_t> OperandOffsets;
    bool Used[100][32] = {};
    Backend(const NodeLowerer::Module& module, const Source& symbols, const CppGenerator::Options& options)
        : Module(module), Symbols(module.Symbols(symbols)), Options(options), Programs(module.Functions)
    {
    }
    bool Fail(const char* message);
    const NodeLowerer::Data* Container(const Text& name) const;
    TypeInfo Resolve(const TypeInfo& t) const;
    K RegisterKind(const TypeInfo& t) const;

    // Native C++ names and generic-body lifting retain source template identity.
    VEUtils::Array<Text> DefinedPrimaryTemplates;
    bool NeedsValueTemplates = false, NamingTypes = false;
    const NodeLowerer::Data* PrimaryRecord = nullptr;
    static Text ReplaceText(const Text& input, const Text& from, const Text& to);
    bool Closed(const NodeLowerer::Data& d) const;
    Text TemplateBase(const NodeLowerer::Data& d) const;
    Text RecordName(const Text& name);
    Text TemplateHeader(const NodeLowerer::Data& d, bool defaults = false);
    bool GenericArray(const NodeLowerer::Data& d) const;
    Text GenericSelf(const NodeLowerer::Data& d) const;
    Text GenericBuffer(const NodeLowerer::Data& d) const;
    Text LiftArrayText(const NodeLowerer::Data& d, Text text);
    Text LiftArrayMember(const NodeLowerer::Data& d, size_t index);
    Text ValueName(const AssemblyProgram& f);

    Text Type(const TypeInfo& source);
    Text QualifiedType(const TypeInfo& type, bool readOnly);
    size_t FindCall(const AssemblyProgram& caller, const Text& symbol) const;
    bool HasExports() const;
    bool LibraryMode() const;
    bool Select();
    static Text GraphData(const Text& value);
    bool LiteralBaseStorage(const NodeLowerer::Data& owner, const AssemblyProgram::Field& field) const;
    Text LiteralBaseInitialization(const AssemblyProgram& function);
    Text GraphDestroy(const Text& owner);
    Text GraphPrepare(const Text& value, const Text& owner);
    bool GraphConstructor(const AssemblyProgram& function) const;
    bool GraphLifecycle(const AssemblyProgram& function) const;
    bool Marked(const AssemblyProgram& function, const char* name) const;
    bool NativeConstructors(const Text& owner) const;
    Text DirectNativeBase(const NodeLowerer::Data& d) const;
    bool NativeConstructor(const AssemblyProgram& function) const;
    bool NativeBase(const Text& owner, const char* native, size_t depth = 0) const;
    Text ReceiverFields() const;
    Text ReceiverObject() const;
    Text ParameterName(const AssemblyProgram::Parameter& p) const;
    Text Signature(size_t index, bool memberDeclaration = false, bool sourceBody = false);
    TypeInfo StorageType(const P& p) const;
    uint32_t ValueType(const P& p, const State& state) const;
    const AssemblyProgram::Callee* Callee(const Text& name) const;
    const NodeDeclaration* CallDeclaration(const I& op) const;
    K Destination(const I& op, size_t index) const;
    State Transfer(const I& op, State state) const;
    size_t Label(const Text& target) const;
    bool Analyze();
    Text Reg(size_t reg, K type);
    Text Literal(const P& p);
    Text CallbackOperand(const AssemblyProgram::Callback& callback);
    Text Operand(const P& p, const State& state, bool output = false, K written = K::Unresolved);

    Text MemoryBound(const MemoryRange::Bound& bound, const State& state, Text& body);
    bool MemorySpan(const P& range, const State& state, const Text& base, const char* prefix, Text& body);
    Text MemoryRegister(const P& p, const State& state);
    bool EmitMemory(const I& op, const State& state, const State& after, Text& body);

    bool EmitCall(const I& op, const State& state, Text& body);

    // Reuse instruction expressions already emitted by the typed C++ backend.
    // This pass changes only control syntax. Failed proofs leave the original text.
    size_t StructuredBranches = 0, StructuredLoops = 0, UnstructuredFunctions = 0;
    bool StructureBody(const Text& flat, const VEUtils::Array<size_t>& offsets, Text& structured);

    bool Body(Text& output);
    Text FormatInitializer(const TypeInfo& input, const VariableDeclaration::Value* value, bool typedArray = false);

    // C++ owning handles. Raw RuntimeObject copies remain borrowed runtime views.
    Text GraphCppLifecycle(const NodeLowerer::Data& d);

    static Text PayloadName(const NodeLowerer::Data& d);
    static bool UnionRecord(const NodeLowerer::Data& d);
    bool RecordDefinition(const NodeLowerer::Data& d);
    Text Initializer(const AssemblyProgram::Field& field);

    // Reflection emission mirrors the resolved module; no reparse.
    VEUtils::Array<TypeInfo> ReflectionTypes;
    VEUtils::Array<Text> ReflectionKeys;
    Text ReflectionStorage, GraphTypeDeclarations;
    size_t ReflectionSerial = 0;
    static Text Quote(const Text& value);
    static Text TokenText(const VEUtils::Array<Tokenizer::Token>& tokens);
    Text ReflectionName(size_t index) const;
    Text ReflectionPointer(size_t index) const;
    Text ReflectionView(const Text& name, size_t count) const;
    Text ReflectionKey(const TypeInfo& type) const;
    size_t ReflectType(const TypeInfo& input, const IContainer* scope = nullptr);
    Text ReflectAttributes(const VEUtils::Array<Source::AttributeSection>& sections);
    Text ReflectUse(const TypeInfo& type, bool readOnly, bool reference, const IContainer* scope = nullptr);

    // Native event targets use a checked thunk with a borrowed graph receiver.
    Text ReflectInvoker(size_t index);

    VEUtils::Array<Text> ReflectedNodeOwners, ReflectedNodeViews;
    Text ReflectNodes(const Text& owner);
    bool EmitReflection(Text& output);

    // Only host-supported scalar entry signatures are exposed;
    // generated functions still call one another directly with their normal types.
    bool EmitNativeModule(Text& output);

    bool Generate(Text& output);
};
