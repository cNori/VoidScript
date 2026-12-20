#pragma once
#include <stdint.h>
#include <stdlib.h>
#include "../Export.h"

namespace VoidScriptRuntime
{
    // Program-owned raw buffers, shared by node VMs and replacement runtimes.
    // Like Interpreter, access is serialized by the host. This is not a GC: explicit
    // free removes a buffer immediately; final owner teardown releases leftovers.
    class VOID_SCRIPT_CORE_API MemoryHeap
    {
        struct Block
        {
            void* Allocation = nullptr;
            void* Address = nullptr;
            size_t Size = 0;
        };
        struct State
        {
            size_t Owners = 1, Count = 0, Capacity = 0;
            Block* Blocks = nullptr;
            ~State()
            {
                for (size_t i = 0; i < Count; ++i)
                    free(Blocks[i].Allocation);
                free(Blocks);
            }
        };
        mutable State* _state = nullptr;
        void Release()
        {
            if (_state && !--_state->Owners)
                delete _state;
            _state = nullptr;
        }

    public:
        MemoryHeap() = default;
        MemoryHeap(const MemoryHeap& other)
        {
            other.Initialize();
            _state = other._state;
            ++_state->Owners;
        }
        MemoryHeap& operator=(const MemoryHeap& other)
        {
            if (this != &other)
            {
                Release();
                other.Initialize();
                _state = other._state;
                ++_state->Owners;
            }
            return *this;
        }
        ~MemoryHeap()
        {
            Release();
        }
        // Sharing an empty heap also needs a stable state before the first allocation.
        void Initialize() const
        {
            if (!_state)
                _state = new State;
        }
        size_t Count() const
        {
            return _state ? _state->Count : 0;
        }
        bool Allocate(size_t size, size_t alignment, void*& address)
        {
            if (!alignment || (alignment & (alignment - 1)) || size > SIZE_MAX - alignment)
                return false;
            Initialize();
            if (_state->Count == _state->Capacity)
            {
                const size_t capacity = _state->Capacity ? _state->Capacity * 2 : 16;
                if (capacity < _state->Capacity || capacity > SIZE_MAX / sizeof(Block))
                    return false;
                void* blocks = realloc(_state->Blocks, capacity * sizeof(Block));
                if (!blocks)
                    return false;
                _state->Blocks = static_cast<Block*>(blocks);
                _state->Capacity = capacity;
            }
            void* allocation = malloc((size ? size : 1) + alignment - 1);
            if (!allocation)
                return false;
            const uintptr_t aligned =
                (reinterpret_cast<uintptr_t>(allocation) + alignment - 1) & ~(uintptr_t(alignment) - 1);
            Block block;
            block.Allocation = allocation;
            block.Address = reinterpret_cast<void*>(aligned);
            block.Size = size;
            _state->Blocks[_state->Count++] = block;
            address = block.Address;
            return true;
        }
        bool Free(void* address)
        {
            if (!address)
                return true;
            if (_state)
                for (size_t i = 0; i < _state->Count; ++i)
                    if (_state->Blocks[i].Address == address)
                    {
                        free(_state->Blocks[i].Allocation);
                        _state->Blocks[i] = _state->Blocks[--_state->Count];
                        return true;
                    }
            return false;
        }
        // Unknown addresses may be host/native storage. Their declared ranges remain
        // the caller's contract; tracked heap buffers additionally enforce capacity.
        bool Check(const void* base, size_t offset, size_t size) const
        {
            const uintptr_t pointer = reinterpret_cast<uintptr_t>(base);
            if (_state)
                for (size_t i = 0; i < _state->Count; ++i)
                {
                    const auto& block = _state->Blocks[i];
                    const uintptr_t start = reinterpret_cast<uintptr_t>(block.Address);
                    if (pointer >= start && pointer - start <= block.Size)
                    {
                        const size_t remaining = block.Size - static_cast<size_t>(pointer - start);
                        return offset <= remaining && size <= remaining - offset;
                    }
                }
            return true;
        }
        size_t Size(const void* address) const
        {
            if (_state)
                for (size_t i = 0; i < _state->Count; ++i)
                    if (_state->Blocks[i].Address == address)
                        return _state->Blocks[i].Size;
            return 0;
        }
    };
} // namespace VoidScriptRuntime
