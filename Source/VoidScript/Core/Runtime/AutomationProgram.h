#pragma once
#include "ScalarArithmetic.h"
namespace VoidScriptRuntime
{
    // Parameter-only VASM. This API has no engine, reflection, heap, native-call or
    // source-module resolver. Bytecode never contains native addresses.
    class VOID_SCRIPT_CORE_API AutomationProgram
    {
    public:
        using Text = AssemblyProgram::Text;
        template <class T> using Array = VEUtils::Array<T>;
        using Bytes = Array<unsigned char>;
        struct Parameter
        {
            Text Name;
            Scalar Type = Scalar::Unset;
            bool Output = false, Reference = false, ReadOnly = false;
        };
        struct Argument
        {
            void* Address = nullptr;
            size_t Size = 0;
            Scalar Type = Scalar::Unset;
            bool Writable = false;
        };
        struct Limits
        {
            size_t Bytes = 4 * 1024 * 1024, Instructions = 65536, Parameters = 256;
        };
        enum class State
        {
            Empty,
            Ready,
            Yielded,
            BudgetExhausted,
            Completed,
            Failed
        };
        AutomationProgram();
        ~AutomationProgram();
        AutomationProgram(const AutomationProgram&) = delete;
        AutomationProgram& operator=(const AutomationProgram&) = delete;
        bool Assemble(const Text& source, Text& error);
        bool Assemble(const Text& source, const Limits&, Text& error);
        bool Decode(const void* bytes, size_t size, Text& error);
        bool Decode(const void* bytes, size_t size, const Limits&, Text& error);
        bool Encode(Bytes& out, Text& error) const;
        Text Disassemble() const;
        const Array<Parameter>& Parameters() const;
        bool Begin(const Argument* arguments, size_t count, Text& error);
        State Step(size_t instructionBudget, Text& error);
        State GetState() const;
        size_t ProgramCounter() const;

    private:
        struct Impl;
        Impl* _impl;
    };
} // namespace VoidScriptRuntime
