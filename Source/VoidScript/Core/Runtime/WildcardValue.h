#pragma once
#include "../Wildcard.h"
#include "GraphLifetime.h"
#include <string.h>

namespace VoidScriptRuntime
{
    // An owning erased value. Ordinary values own their storage; graphs own a
    // shared graph reference. Parameter '&' borrows this container, not its payload.
    struct WildcardValue
    {
        struct RuntimeTypeInfo
        {
            const ::TypeInfo* Identity = nullptr;
            size_t Size = 0, Alignment = 0;
            bool TrivialCopy = false;
            bool (*CopyConstruct)(void* destination, const void* source) = nullptr;
            void (*Destroy)(void* value) = nullptr;
            bool (*Equals)(const void* A, const void* B) = nullptr;
        };
        RuntimeTypeInfo Type;
        void** DataRef = nullptr;
        bool ReadOnly = true;

    public:
        // ABI storage stays at one access level so containing records are standard-layout.
        // Underscore members are runtime implementation storage, not source-language fields.
        void* _allocation = nullptr;
        void* _data = nullptr;
        GraphLifetime::Reference _graph;
        // Metadata and the nullable data slot stay at a stable heap address. The
        // owning wrapper may be relocated with its array without dangling pointers
        // back into the old wrapper (Type.Identity and DataRef are public views).
        struct Control
        {
            ::TypeInfo Identity;
            void* Data = nullptr;
        };
        Control* _control = nullptr;

    private:
        static bool GraphType(const ::TypeInfo& type)
        {
            return !type.IsArray() && type.Type == ::TypeInfo::Kind::Graph;
        }
        static bool ScalarCopy(const ::TypeInfo& type)
        {
            ::TypeInfo element = type;
            element.ArrayShape.Clear();
            return element.BitWidth() != 0 || element.Type == ::TypeInfo::Kind::Enum;
        }
        static bool ValidLayout(const ::TypeInfo& type, size_t size, size_t alignment)
        {
            if (type.IsWildcard() || type.Type == ::TypeInfo::Kind::Unresolved || type.IsGenericCategory() || !size ||
                !alignment || (alignment & (alignment - 1)))
                return false;
            ::TypeInfo element = type;
            element.ArrayShape.Clear();
            size_t expected = type.NativeSize ? type.NativeSize : element.BitWidth() / 8;
            if (type.IsArray())
            {
                const auto& shape = type.ArrayShape;
                size_t count = 0;
                bool fixed = shape.Length() > 2 && shape[0] == '[' && shape[shape.Length() - 1] == ']';
                for (size_t i = 1; fixed && i + 1 < shape.Length(); ++i)
                {
                    const char ch = shape[i];
                    if (ch < '0' || ch > '9' || count > (SIZE_MAX - static_cast<size_t>(ch - '0')) / 10)
                        fixed = false;
                    else
                        count = count * 10 + static_cast<size_t>(ch - '0');
                }
                if (fixed)
                {
                    if (expected && count > SIZE_MAX / expected)
                        return false;
                    expected *= count;
                }
                else
                    expected = 0;
            }
            return (!expected || size == expected) && (!type.NativeAlignment || alignment >= type.NativeAlignment);
        }
        bool HoldsGraph() const
        {
            return Type.Identity && GraphType(*Type.Identity);
        }
        void RefreshReference()
        {
            if (Type.Identity)
                Type.Identity = &_control->Identity;
            DataRef = HoldsGraph() ? _graph.DataRef() : Type.Identity ? &_control->Data : nullptr;
        }
        void Swap(WildcardValue& other) noexcept
        {
            auto type = Type;
            Type = other.Type;
            other.Type = type;
            auto* allocation = _allocation;
            _allocation = other._allocation;
            other._allocation = allocation;
            auto* data = _data;
            _data = other._data;
            other._data = data;
            auto* control = _control;
            _control = other._control;
            other._control = control;
            const bool readOnly = ReadOnly;
            ReadOnly = other.ReadOnly;
            other.ReadOnly = readOnly;
            auto reference = static_cast<GraphLifetime::Reference&&>(_graph);
            _graph = static_cast<GraphLifetime::Reference&&>(other._graph);
            other._graph = static_cast<GraphLifetime::Reference&&>(reference);
            RefreshReference();
            other.RefreshReference();
        }

    public:
        struct LayoutField
        {
            const char* Name;
            size_t Offset, Size;
        };
        static const LayoutField* Layout(size_t& count)
        {
            static const struct Description
            {
                LayoutField Fields[7];
                Description()
                {
                    WildcardValue value;
                    const auto* base = reinterpret_cast<const unsigned char*>(&value);
                    Fields[0] = {
                        "Type", size_t(reinterpret_cast<const unsigned char*>(&value.Type) - base), sizeof(value.Type)};
                    Fields[1] = {"DataRef",
                                 size_t(reinterpret_cast<const unsigned char*>(&value.DataRef) - base),
                                 sizeof(value.DataRef)};
                    Fields[2] = {"ReadOnly",
                                 size_t(reinterpret_cast<const unsigned char*>(&value.ReadOnly) - base),
                                 sizeof(value.ReadOnly)};
                    Fields[3] = {"_allocation",
                                 size_t(reinterpret_cast<const unsigned char*>(&value._allocation) - base),
                                 sizeof(value._allocation)};
                    Fields[4] = {"_data",
                                 size_t(reinterpret_cast<const unsigned char*>(&value._data) - base),
                                 sizeof(value._data)};
                    Fields[5] = {"_graph",
                                 size_t(reinterpret_cast<const unsigned char*>(&value._graph) - base),
                                 sizeof(value._graph)};
                    Fields[6] = {"_control",
                                 size_t(reinterpret_cast<const unsigned char*>(&value._control) - base),
                                 sizeof(value._control)};
                }
            } description;
            count = 7;
            return description.Fields;
        }
        WildcardValue() = default;
        ~WildcardValue()
        {
            Clear();
        }
        WildcardValue(const WildcardValue& other)
        {
            if (!TryCopyFrom(other))
                abort();
        }
        WildcardValue(WildcardValue&& other) noexcept
        {
            Swap(other);
        }
        WildcardValue& operator=(const WildcardValue& other)
        {
            if (this != &other && !TryCopyFrom(other))
                abort();
            return *this;
        }
        WildcardValue& operator=(WildcardValue&& other) noexcept
        {
            if (this != &other)
            {
                WildcardValue next(static_cast<WildcardValue&&>(other));
                Swap(next);
            }
            return *this;
        }

    private:
        void Clear()
        {
            auto* allocation = _allocation;
            auto* control = _control;
            auto* data = _data;
            auto destroy = Type.Destroy;
            const bool object = !HoldsGraph() && Type.Identity;
            _allocation = nullptr;
            _control = nullptr;
            _data = nullptr;
            Type = {};
            DataRef = nullptr;
            ReadOnly = true;
            _graph.Reset();
            if (object && destroy)
                destroy(data);
            if (control)
                control->~Control();
            free(allocation);
        }

    public:
        void Destroy()
        {
            Clear();
        }
        bool Assign(const RuntimeTypeInfo& type, const void* source, bool readOnly = false)
        {
            if (!type.Identity || GraphType(*type.Identity) || type.Identity->Type == ::TypeInfo::Kind::Interface ||
                !source || !ValidLayout(*type.Identity, type.Size, type.Alignment) ||
                (!type.TrivialCopy && !type.CopyConstruct) || type.Size > SIZE_MAX - type.Alignment ||
                sizeof(Control) > SIZE_MAX - type.Size - type.Alignment)
                return false;
            WildcardValue next;
            next._allocation = malloc(sizeof(Control) + type.Size + type.Alignment - 1);
            if (!next._allocation)
                return false;
            next._control = new (next._allocation) Control();
            next._data = reinterpret_cast<void*>(
                (reinterpret_cast<uintptr_t>(next._allocation) + sizeof(Control) + type.Alignment - 1) &
                ~(uintptr_t(type.Alignment) - 1));
            next._control->Data = next._data;
            if (type.CopyConstruct)
            {
                if (!type.CopyConstruct(next._data, source))
                    return false; // Hook cleans partial construction on failure.
            }
            else
                memcpy(next._data, source, type.Size);
            next._control->Identity = *type.Identity;
            next.Type = type;
            next.ReadOnly = readOnly;
            next.RefreshReference();
            Swap(next);
            return true;
        }
        bool Assign(const ::TypeInfo& type, const void* source, size_t size, size_t alignment, bool readOnly = false)
        {
            RuntimeTypeInfo layout;
            layout.Identity = &type;
            layout.Size = size;
            layout.Alignment = alignment;
            layout.TrivialCopy = ScalarCopy(type);
            return Assign(layout, source, readOnly);
        }
        bool AssignGraph(const ::TypeInfo& type,
                         GraphLifetime& lifetime,
                         GraphLifetime::Handle handle,
                         size_t size,
                         size_t alignment,
                         bool readOnly = false)
        {
            if (!GraphType(type) || !ValidLayout(type, size, alignment))
                return false;
            WildcardValue next;
            next._allocation = malloc(sizeof(Control));
            if (!next._allocation)
                return false;
            next._control = new (next._allocation) Control();
            if (!lifetime.Acquire(handle, next._graph) && lifetime.IsValid(handle))
                return false;
            next._control->Identity = type;
            next.Type.Identity = &next._control->Identity;
            next.Type.Size = size;
            next.Type.Alignment = alignment;
            next.ReadOnly = readOnly;
            next.RefreshReference();
            Swap(next);
            return true;
        }
        // Native and interpreted graph wrappers share this exact object ABI. Capture
        // the same control slot, retaining its payload without constructing a copy.
        template <class T>
        bool AssignGraph(const ::TypeInfo& type, const VE_RuntimeObject<VE_Graph<T>>& object, bool readOnly = false)
        {
            if (!GraphType(type) || !object.__TypeInfo.Name || !object.__TypeInfo.PayloadSize ||
                !object.__TypeInfo.PayloadAlignment)
                return false;
            if (!type.IsGenericCategory() && strcmp(type.Name.CStr(), object.__TypeInfo.Name))
                return false;
            SharedGraphControl::Object erased{};
            erased.__TypeInfo = object.__TypeInfo;
            erased.__Data.__Sharded = reinterpret_cast<VE_Graph<unsigned char>::Sharded**>(object.__Data.__Sharded);
            WildcardValue next;
            next._allocation = malloc(sizeof(Control));
            if (!next._allocation)
                return false;
            next._control = new (next._allocation) Control();
            next._control->Identity = type;
            next.Type.Identity = &next._control->Identity;
            next.Type.Size = object.__TypeInfo.PayloadSize;
            next.Type.Alignment = object.__TypeInfo.PayloadAlignment;
            next._graph = GraphLifetime::Reference::BorrowedView(erased);
            next.ReadOnly = readOnly;
            next.RefreshReference();
            Swap(next);
            return true;
        }
        bool TryCopyFrom(const WildcardValue& other)
        {
            if (this == &other)
                return true;
            if (!other.Type.Identity)
            {
                Clear();
                return true;
            }
            if (!other.HoldsGraph())
                return Assign(other.Type, other._data, other.ReadOnly);
            WildcardValue next;
            next._allocation = malloc(sizeof(Control));
            if (!next._allocation)
                return false;
            next._control = new (next._allocation) Control();
            next._control->Identity = *other.Type.Identity;
            next.Type = other.Type;
            next.ReadOnly = other.ReadOnly;
            next._graph = other._graph;
            next.RefreshReference();
            Swap(next);
            return true;
        }
        // Unset/destroyed values compare as null. Graph values compare shared identity.
        bool TryEquals(const WildcardValue& other, bool& result) const
        {
            result = false;
            if (!IsValid() || !other.IsValid())
            {
                result = IsValid() == other.IsValid();
                return true;
            }
            if (!WildcardBinding::SameType(*Type.Identity, *other.Type.Identity))
                return true;
            if (HoldsGraph())
            {
                result = DataRef == other.DataRef;
                return true;
            }
            if (Type.Equals)
            {
                result = Type.Equals(Data(), other.Data());
                return true;
            }
            if (!Type.TrivialCopy)
                return false;
            if (Type.Identity->Type == TypeInfo::Kind::Float)
            {
                float a, b;
                memcpy(&a, Data(), 4);
                memcpy(&b, other.Data(), 4);
                result = a == b;
            }
            else if (Type.Identity->Type == TypeInfo::Kind::Double)
            {
                double a, b;
                memcpy(&a, Data(), 8);
                memcpy(&b, other.Data(), 8);
                result = a == b;
            }
            else
                result = Type.Size == other.Type.Size && memcmp(Data(), other.Data(), Type.Size) == 0;
            return true;
        }
        bool IsValid() const
        {
            return Type.Identity && DataRef && (!HoldsGraph() || *DataRef != nullptr);
        }
        bool IsNull() const
        {
            return !IsValid();
        }
        const void* Data() const
        {
            return DataRef ? *DataRef : nullptr;
        }
        void* MutableData()
        {
            return ReadOnly ? nullptr : const_cast<void*>(Data());
        }
        const void* As(const ::TypeInfo& expected) const
        {
            return Type.Identity && WildcardBinding::SameType(*Type.Identity, expected) ? Data() : nullptr;
        }
    };
    static_assert(__is_standard_layout(WildcardValue), "Wildcard storage must have a C-compatible field layout.");
} // namespace VoidScriptRuntime
