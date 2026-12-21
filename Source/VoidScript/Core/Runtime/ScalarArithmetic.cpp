#include "ScalarArithmetic.h"
#include "Internal/InterpreterValues.h"
#include <math.h>
#include <limits.h>
namespace VoidScriptRuntime
{
    using namespace InterpreterDetail;
    ExecutionError EvaluateScalar(AssemblyInstruction::TypeKind kind,
                                  RegisterWord a,
                                  RegisterWord b,
                                  bool unary,
                                  RegisterWord& out,
                                  size_t& operand)
    {
        using I = AssemblyInstruction;
        const bool shift = kind == I::LeftShift || kind == I::RightShift;
        if (!unary && a.Type == Scalar::Pointer && (kind == I::Add || kind == I::Subtract) && !Floating(b.Type) &&
            b.Type != Scalar::Pointer)
        {
            if (Signed(b.Type) && Integer(b) < 0)
            {
                operand = 2;
                return ExecutionError::InvalidArguments;
            }
            if (kind == I::Add && b.Bits > UINTPTR_MAX - a.Bits)
                return ExecutionError::ArithmeticOverflow;
            if (kind == I::Subtract && b.Bits > a.Bits)
                return ExecutionError::ArithmeticOverflow;
            {
                out = {kind == I::Add ? a.Bits + b.Bits : a.Bits - b.Bits, Scalar::Pointer};
                return ExecutionError::None;
            }
        }
        if (!unary && a.Type != b.Type && !(shift && !Floating(b.Type) && Interpreter::ScalarSize(b.Type)))
        {
            operand = 2;
            return ExecutionError::TypeMismatch;
        }
        if (a.Type == Scalar::Pointer && !unary && (kind == I::Equal || kind == I::NotEqual))
        {
            out = {uint64_t(kind == I::Equal ? a.Bits == b.Bits : a.Bits != b.Bits), Scalar::I32};
            return ExecutionError::None;
        }
        if (a.Type == Scalar::Opaque || a.Type == Scalar::Pointer || a.Type == Scalar::Unset)
        {
            operand = 1;
            return ExecutionError::InvalidType;
        }
        RegisterWord result = a;
        if (Floating(a.Type))
        {
            const double x = Number(a), y = unary ? 0 : Number(b);
            double z = 0;
            bool compare = false, value = false;
            switch (kind)
            {
            case I::Add:
                z = x + y;
                break;
            case I::Subtract:
                z = x - y;
                break;
            case I::Multiply:
                z = x * y;
                break;
            case I::Divide:
                z = x / y;
                break;
            case I::Remainder:
                z = fmod(x, y);
                break;
            case I::Min:
                z = (isnan(x) || isnan(y)) ? x + y : x == y ? (signbit(x) ? x : y) : x < y ? x : y;
                break;
            case I::Max:
                z = (isnan(x) || isnan(y)) ? x + y : x == y ? (signbit(x) ? y : x) : x > y ? x : y;
                break;
            case I::Nearest:
                return ExecutionError::UnsupportedInstruction;
            case I::Ceil:
                z = ceil(x);
                break;
            case I::Floor:
                z = floor(x);
                break;
            case I::Truncate:
                z = trunc(x);
                break;
            case I::Absolute:
                z = fabs(x);
                break;
            case I::Negation:
                z = -x;
                break;
            case I::Sqrt:
                z = sqrt(x);
                break;
            case I::Copysign:
                z = copysign(x, y);
                break;
            case I::Equal:
                compare = true;
                value = x == y;
                break;
            case I::NotEqual:
                compare = true;
                value = x != y;
                break;
            case I::GreaterThan:
                compare = true;
                value = x > y;
                break;
            case I::LessThan:
                compare = true;
                value = x < y;
                break;
            case I::GreaterThanEqual:
                compare = true;
                value = x >= y;
                break;
            case I::LessThanEqual:
                compare = true;
                value = x <= y;
                break;
            default:
                return ExecutionError::InvalidType;
            }
            result = compare ? RegisterWord{uint64_t(value), Scalar::I32} : Real(z, a.Type);
        }
        else
        {
            const uint64_t x = a.Bits & Mask(a.Type), y = b.Bits & Mask(a.Type);
            const int64_t sx = Integer(a), sy = Integer(b);
            uint64_t z = 0;
            const bool sign = Signed(a.Type);
            bool comparison = false;
            switch (kind)
            {
            case I::Add:
                z = x + y;
                break;
            case I::Subtract:
                z = x - y;
                break;
            case I::Multiply:
                z = x * y;
                break;
            case I::Divide:
            case I::Remainder:
                if (!y)
                {
                    operand = 2;
                    return ExecutionError::DivideByZero;
                }
                if (sign && x == (uint64_t(1) << (Interpreter::ScalarSize(a.Type) * 8 - 1)) && sy == -1)
                {
                    if (kind == I::Remainder)
                        z = 0;
                    else
                        return ExecutionError::ArithmeticOverflow;
                }
                else
                    z = sign ? uint64_t(kind == I::Divide ? sx / sy : sx % sy) : kind == I::Divide ? x / y : x % y;
                break;
            case I::And:
                z = x & y;
                break;
            case I::Or:
                z = x | y;
                break;
            case I::XOr:
                z = x ^ y;
                break;
            case I::LeftShift:
            case I::RightShift:
            {
                const uint64_t amount = y % (Interpreter::ScalarSize(a.Type) * 8);
                if (kind == I::LeftShift)
                    z = x << amount;
                else
                {
                    z = x >> amount;
                    if (sign && sx < 0 && amount)
                        z |= Mask(a.Type) ^ (Mask(a.Type) >> amount);
                }
                break;
            }
            case I::Min:
                z = (sign ? sx < sy : x < y) ? x : y;
                break;
            case I::Max:
                z = (sign ? sx > sy : x > y) ? x : y;
                break;
            case I::Negation:
                z = uint64_t(0) - x;
                break;
            case I::Absolute:
                z = sign && sx < 0 ? uint64_t(0) - x : x;
                break;
            case I::Equal:
                z = x == y;
                comparison = true;
                break;
            case I::NotEqual:
                z = x != y;
                comparison = true;
                break;
            case I::GreaterThan:
                z = sign ? sx > sy : x > y;
                comparison = true;
                break;
            case I::LessThan:
                z = sign ? sx < sy : x < y;
                comparison = true;
                break;
            case I::GreaterThanEqual:
                z = sign ? sx >= sy : x >= y;
                comparison = true;
                break;
            case I::LessThanEqual:
                z = sign ? sx <= sy : x <= y;
                comparison = true;
                break;
            default:
                return ExecutionError::InvalidType;
            }
            result = {z & (comparison ? UINT32_MAX : Mask(a.Type)), comparison ? Scalar::I32 : a.Type};
        }
        out = result;
        return ExecutionError::None;
    }
} // namespace VoidScriptRuntime
