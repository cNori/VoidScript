#pragma once
#include "Interpreter.h"
#include "../Graph/Variable.h"
#include <string.h>
#include <stdio.h>

namespace VoidScriptRuntime
{
    // Host-owned fixed scalar array. Arrays are passed by their real contiguous
    // address, not by a boxed pointer or by a scalar-sized register word.
    class StateArray
    {
        uint64_t* _words = nullptr;
        size_t _size = 0, _count = 0;
        TypeInfo _element;
        static bool Space(char ch)
        {
            return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
        }

    public:
        using Text = AssemblyProgram::Text;
        StateArray() = default;
        ~StateArray()
        {
            delete[] _words;
        }
        StateArray(const StateArray& other)
        {
            *this = other;
        }
        StateArray& operator=(const StateArray& other)
        {
            if (this == &other)
                return *this;
            auto* words = other._size ? new uint64_t[(other._size + 7) / 8]() : nullptr;
            if (other._size)
                memcpy(words, other._words, other._size);
            delete[] _words;
            _words = words;
            _size = other._size;
            _count = other._count;
            _element = other._element;
            return *this;
        }
        StateArray(StateArray&& other) noexcept
        {
            *this = static_cast<StateArray&&>(other);
        }
        StateArray& operator=(StateArray&& other) noexcept
        {
            if (this == &other)
                return *this;
            delete[] _words;
            _words = other._words;
            _size = other._size;
            _count = other._count;
            _element = static_cast<TypeInfo&&>(other._element);
            other._words = nullptr;
            other._size = other._count = 0;
            return *this;
        }
        void* Data() const
        {
            return _words;
        }
        size_t Size() const
        {
            return _size;
        }
        size_t Count() const
        {
            return _count;
        }
        bool Configure(const TypeInfo& type, Text& error)
        {
            TypeInfo element = type;
            if (type.PackedBitCount() > 64)
            {
                const size_t count = type.PackedBitCount();
                const size_t bytes = count / 8 + (count % 8 != 0);
                auto* words = new uint64_t[bytes / 8 + (bytes % 8 != 0)]();
                delete[] _words;
                _words = words;
                _size = bytes;
                _count = bytes;
                _element = TypeInfo::FromName("ubyte");
                return true;
            }
            element.ArrayShape.Assign("");
            const auto scalar = Interpreter::ScalarType(element);
            const size_t width = Interpreter::ScalarSize(scalar);
            if (!width || scalar == Scalar::Pointer || scalar == Scalar::Opaque)
            {
                error = Text("Fixed state arrays require scalar elements.");
                return false;
            }
            const char* at = type.ArrayShape.CStr();
            while (Space(*at))
                ++at;
            if (*at++ != '[')
            {
                error = Text("Expected a fixed array extent.");
                return false;
            }
            while (Space(*at))
                ++at;
            size_t count = 0;
            bool digit = false;
            for (; *at >= '0' && *at <= '9'; ++at)
            {
                digit = true;
                if (count > (SIZE_MAX - static_cast<size_t>(*at - '0')) / 10)
                {
                    error = Text("State array extent overflows addressable storage.");
                    return false;
                }
                count = count * 10 + static_cast<size_t>(*at - '0');
            }
            while (Space(*at))
                ++at;
            if (!digit || !count || *at != ']')
            {
                error = Text("State arrays require a positive compile-time extent.");
                return false;
            }
            ++at;
            while (Space(*at))
                ++at;
            if (*at)
            {
                error = Text("State arrays currently support one fixed dimension.");
                return false;
            }
            if (count > (SIZE_MAX - 7) / width)
            {
                error = Text("State array byte size overflows addressable storage.");
                return false;
            }
            const size_t size = count * width;
            auto* words = new uint64_t[(size + 7) / 8]();
            delete[] _words;
            _words = words;
            _size = size;
            _count = count;
            _element = element;
            return true;
        }
        bool Initialize(const VariableDeclaration::Value& value, Text& error)
        {
            if (!value.IsArray || value.Elements.Count() > _count)
            {
                error = Text("State array initializer must be an array with no more elements than its extent.");
                return false;
            }
            AssemblyProgram program;
            for (size_t i = 0; i < value.Elements.Count(); ++i)
            {
                if (!value.Elements[i] || value.Elements[i]->IsArray)
                {
                    error = Text("State array initializer requires scalar elements.");
                    return false;
                }
                char name[64];
                snprintf(name, sizeof(name), "__state_element_%zu", i);
                AssemblyProgram::Parameter parameter;
                parameter.Name = Text(name);
                parameter.Type = _element;
                parameter.IsOutput = true;
                program.Parameters.Add(parameter);
                Text instruction("move r0,");
                for (const auto& token : value.Elements[i]->Tokens)
                    instruction.Append(token.text.CStr());
                instruction.Append(";");
                AssemblyInstruction move;
                if (!move.TryParshe(instruction))
                {
                    error = Text("Invalid scalar array initializer.");
                    return false;
                }
                program.Code.Add(move);
                program.Origins.Add({});
                instruction = Text("store r0,");
                instruction.Append(name);
                instruction.Append(";");
                AssemblyInstruction store;
                if (!store.TryParshe(instruction))
                    return false;
                program.Code.Add(store);
                program.Origins.Add({});
            }
            AssemblyInstruction ret;
            Text text("ret;");
            ret.TryParshe(text);
            program.Code.Add(ret);
            program.Origins.Add({});
            InterpreterHost host;
            host.Context = this;
            host.Resolve = [](void* context, const char* name, const TypeInfo*, RuntimeStorage& storage) -> bool
            {
                auto& self = *static_cast<StateArray*>(context);
                const char prefix[] = "__state_element_";
                if (strncmp(name, prefix, sizeof(prefix) - 1))
                    return false;
                const char* at = name + sizeof(prefix) - 1;
                size_t index = 0;
                if (*at < '0' || *at > '9')
                    return false;
                for (; *at >= '0' && *at <= '9'; ++at)
                {
                    if (index > (SIZE_MAX - static_cast<size_t>(*at - '0')) / 10)
                        return false;
                    index = index * 10 + static_cast<size_t>(*at - '0');
                }
                if (*at || index >= self._count)
                    return false;
                const auto scalar = Interpreter::ScalarType(self._element);
                const size_t width = Interpreter::ScalarSize(scalar);
                storage = {static_cast<unsigned char*>(self.Data()) + index * width, width, scalar, false};
                return true;
            };
            Interpreter vm;
            ExecutionDiagnostic diagnostic;
            if (!vm.Bind(program, host, nullptr, diagnostic))
            {
                error = Text("Cannot bind state array initializer: ");
                error.Append(Interpreter::ErrorName(diagnostic.Error));
                return false;
            }
            if (vm.Begin() != ExecutionState::Completed)
            {
                error = Text("Cannot execute state array initializer: ");
                error.Append(Interpreter::ErrorName(vm.Diagnostic().Error));
                return false;
            }
            return true;
        }
    };
} // namespace VoidScriptRuntime
