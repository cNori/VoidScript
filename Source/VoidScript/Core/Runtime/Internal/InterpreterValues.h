#pragma once
#include "../Interpreter.h"
#include "../../ASM/Register.h"
namespace VoidScriptRuntime
{
    namespace InterpreterDetail
    {

        using Text = AssemblyProgram::Text;
        using I = AssemblyInstruction;
        constexpr size_t None = static_cast<size_t>(-1);
        bool Floating(Scalar t);
        bool Signed(Scalar t);
        uint64_t Mask(Scalar t);
        int64_t Integer(const RegisterWord& v);
        // IEEE binary16 conversion, including round-to-nearest ties-to-even.
        float FromHalf(uint16_t h);
        uint16_t ToHalf(float f);
        double Number(const RegisterWord& v);
        RegisterWord Real(double value, Scalar type);
        bool Truth(const RegisterWord& v);
        void SyncNoOp();
        double Nearest(double n);
        Scalar NativeScalar(const CallParameter& p);
        // Literal syntax is parsed once. There is no expression evaluator in the VM.
        bool Literal(const char* text, RegisterWord& value);

    } // namespace InterpreterDetail
} // namespace VoidScriptRuntime
