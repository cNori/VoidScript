#pragma once
#include <stddef.h>
#include <stdint.h>
#include "../Reflection/VE_TypeInfo.h"

// C ABI between generated code and the host. Module metadata lives until unload.
struct VE_NativeState
{
    const char* Name = nullptr;
    const VE_TypeInfo* Type = nullptr;
    void* Address = nullptr;
    size_t Size = 0;
    bool ReadOnly = false;
};
struct VE_NativeModule
{
    static constexpr uint64_t Magic = UINT64_C(0x564f49444e415431);
    uint64_t Identity = Magic;
    static constexpr uint32_t ABI = 3;
    uint32_t Version = ABI, Bytes = sizeof(VE_NativeModule), PointerBytes = sizeof(void*);
    void* (*Create)() = nullptr;
    void (*Release)(void*) = nullptr;
    bool (*CanInvoke)(const char*, const char*, size_t) = nullptr;
    bool (*Invoke)(void*, const char*, const char*, void* const*, size_t) = nullptr;
    size_t (*StateCount)(void*) = nullptr;
    bool (*State)(void*, size_t, VE_NativeState*) = nullptr;
    void (*BindMemory)(void*) = nullptr;
    static bool Valid(const VE_NativeModule* module)
    {
        return module && module->Identity == Magic && module->Version == ABI &&
               module->Bytes == sizeof(VE_NativeModule) && module->PointerBytes == sizeof(void*) && module->Create &&
               module->Release && module->CanInvoke && module->Invoke && module->StateCount && module->State;
    }
    static bool Plain(const VE_TypeInfo* type, size_t depth = 0)
    {
        if (!type || depth > 64 || !type->Size || (type->Flags & VE_TypeInfo::Managed))
            return false;
        using K = VE_TypeInfo::Kind;
        if (type->Type > K::Unresolved && type->Type < K::__BuiltinCount)
            return type->Type != K::Pointer;
        if (type->Type == K::Enum || type->Type == K::Bit)
            return true;
        if (type->Type == K::Array)
            return Plain(type->Element, depth + 1);
        if (type->Type != K::Struct && type->Type != K::Group)
            return false;
        if (!type->Fields.Count)
            return false;
        for (const auto& field : type->Fields)
            if (!field.HasOffset || !Plain(field.Value.Type, depth + 1))
                return false;
        return true;
    }
    static uint64_t Layout(const VE_TypeInfo* type, size_t depth = 0)
    {
        if (!type || depth > 64)
            return 0;
        uint64_t hash = type->Id ^ uint64_t(type->Size) ^ (uint64_t(type->Alignment) << 32);
        for (const auto& field : type->Fields)
            hash = (hash ^ VE_TypeInfo::Hash(field.Name) ^ field.Offset ^ uint64_t(field.OffsetBits) ^ field.BitWidth ^
                    Layout(field.Value.Type, depth + 1)) *
                   UINT64_C(1099511628211);
        for (const auto& dimension : type->Dimensions)
            hash = (hash ^ dimension.Count) * UINT64_C(1099511628211);
        if (type->Element)
            hash = (hash ^ Layout(type->Element, depth + 1)) * UINT64_C(1099511628211);
        return hash;
    }
};
using VE_GetNativeModule = const VE_NativeModule* (*)();
// Optional function-JIT extension. The ordinary module ABI remains unchanged.
// Generated functions borrow host-owned storage; they do not initialize or destroy it.
using VE_ResolveFunctionState = void* (*)(void*, const char*, size_t, size_t);
using VE_BindFunctionState = bool (*)(void*, VE_ResolveFunctionState);
