#pragma once
// Bound instruction/storage state. Only interpreter implementation units include this file.
#include "../WildcardValue.h"
#include "../Interpreter.h"
#include "../CompositeValue.h"
#include "../../ASM/MemoryLayout.h"
#include "../../Graph/Variable.h"
#include "../../Graph/Containers.h"
#include "../../ASM/Validator.h"
#include "../../ASM/Optimizer.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <errno.h>
#include <limits.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

#include "InterpreterValues.h"
namespace VoidScriptRuntime
{
    using namespace InterpreterDetail;
    struct Interpreter::Impl
    {
        enum class OperandKind : unsigned char
        {
            Invalid,
            Reg,
            Cell,
            Literal,
            Label,
            Exec,
            Discard,
            Range,
            Address,
            Indirect
        };
        struct Operand
        {
            OperandKind Kind = OperandKind::Invalid;
            size_t Index = 0;
            Scalar Hint = Scalar::Unset;
            MemoryRange Range;
            FormatArrayData CallArrayView;
            RegisterWord Constant;
            void* Bytes = nullptr;
            size_t Size = 0;
            size_t Alignment = 1;
            void* Allocation = nullptr;
            bool GraphView = false, GraphViewOwner = false, GraphViewWritable = false;
            uintptr_t GraphIdentity = 0;
            void* IndirectAddress = nullptr;
            ~Operand()
            {
                free(Allocation ? Allocation : Bytes);
            }
        };
        struct Cell
        {
            bool IsGraphRefCount = false;
            bool IsSourceMember = false, IsArrayElement = false, InlineArray = false;
            size_t MemberOffset = 0;
            Operand ElementIndex;
            Text GraphArrayField, GraphArrayCountField;
            TypeInfo GraphArrayType;
            FormatArrayData GraphArrayView;
            bool IsValidity = false, IsWildcardValidity = false, Validity = false, WildcardCopy = false;
            uint64_t GraphCount = 0;
            uintptr_t GraphElementHandle = 0;
            Text Name;
            RuntimeStorage Storage;
            size_t Receiver = None;
            Text Member;
            TypeInfo MemberType, ValueType;
            CompositeValue Composite, CompositeCopy;
            void* Copy = nullptr;
            size_t CopySize = 0;
            void* Owned = nullptr;
            void* CopyAllocation = nullptr;
            ~Cell()
            {
                if (WildcardCopy && Copy)
                    static_cast<WildcardValue*>(Copy)->~WildcardValue();
                free(Owned);
                free(CopyAllocation);
            }
            VE_Reflect::InvokeFn NativeDestroy = nullptr;
            bool NativeLive = false;
            bool Parameter = false, Output = false, Reference = false;
            const VariableDeclaration* Initializer = nullptr;
            TypeInfo InitializerType;
            bool InitializerLive = false;
            const VariableDeclaration* Construction = nullptr;
            TypeInfo LocalType;
            bool LocalLive = false;
            void* Argument = nullptr;
            void* RootAddress = nullptr;
        };
        struct Op
        {
            I::TypeKind Kind = I::Invalid;
            Operand* Args = nullptr;
            size_t Count = 0;
            BoundCall Call;
            CallParameter* Signature = nullptr;
            void** Addresses = nullptr;
            Interpreter* Waiting = nullptr;
            ~Op()
            {
                delete[] Args;
                delete[] Signature;
                delete[] Addresses;
            }
        };
        const AssemblyProgram* Program = nullptr;
        InterpreterHost Host;
        const CallBindings* Bindings = nullptr;
        Op* Code = nullptr;
        size_t Count = 0;
        Cell* Cells = nullptr;
        size_t CellCount = 0, CellCapacity = 0;
        size_t* Parameters = nullptr;
        size_t ParameterCount = 0;
        AssemblyProgram Executable;
        const AssemblyProgram* SourceProgram = nullptr;
        size_t PC = 0;
        RegisterWord Regs[100];
        ExecutionState Status = ExecutionState::Ready;
        ExecutionDiagnostic Error;
        bool Invoked = false, Active = false;
        size_t LinkingCall = 0, LinkingArgument = 0;
        Interpreter* Owner = nullptr;
        ~Impl();
        void ClearLocals();
        bool InitializeLocals();
        bool Fail(ExecutionError error, size_t operand = 0);
        size_t Label(const Text& text) const;
        size_t FindCell(const Text& text) const;
        const TypeInfo* Type(const Text& name) const;
        size_t AddCell(const Text& name,
                       bool parameter = false,
                       bool output = false,
                       bool reference = false,
                       bool readOnly = false,
                       const TypeInfo* operandType = nullptr);
        RuntimeStorage Storage(Operand& p);
        RuntimeStorage Payload(Operand& p);
        bool ParseOperand(Operand& out, const I::Paramiter& p);
        bool Read(Operand& p, RegisterWord& value);
        bool Write(Operand& p, const RegisterWord& value);
        // Fixed scalar arrays retain inline storage. Specialized array parameters
        // use descriptors; borrow the same elements for the duration of a readonly call.
        bool ArrayArgument(Operand& arg, const CallParameter& expected, RuntimeStorage& storage);
        static bool ResolveCall(void* context, const char*, const CallParameter& expected, CallStorage& out);
        static TypeInfo ValueType(Scalar type);
        static bool ResolveSchemaSymbol(void* context, const Text& name, I::Paramiter& out);
        static bool ResolveSchemaSignature(
            void* context, const Text& name, size_t& count, size_t index, AssemblyValidator::CallParameter& out);
        bool Link(const AssemblyProgram& program, const InterpreterHost& host, const CallBindings* bindings);
        bool Finish();
        bool Transfer(Operand& target, size_t targetOperand, bool inlineBody);
        bool Arithmetic(Op& op);
        bool BoundValue(const MemoryRange::Bound& bound, uint64_t& value);
        bool Extent(Operand& range, size_t& offset, size_t& bytes);
        bool Span(Operand& base, Operand& range, void*& pointer, size_t& bytes);
        bool Cast(Op& op);
        bool Call(Op& op);
        ExecutionState Run();
    };

} // namespace VoidScriptRuntime
