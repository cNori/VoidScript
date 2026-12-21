#pragma once

#include <stddef.h>
#include <string.h>
#include <new>
#include <stdlib.h>
#include <locale.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

/// <summary>
/// Private utilities shared explicitly with the VoidScript core.
/// </summary>
namespace VoidScriptRuntime
{
    class NativeBindings;
    class ModuleInstance;
    class AutomationProgram;
} // namespace VoidScriptRuntime
namespace VoidScriptRuntime
{
    class CompositeValue;
    class RuntimeTypeRegistry;
} // namespace VoidScriptRuntime

class VEUtils
{
    friend struct VEReflectTool;
    friend struct VoidProjectSettings;
    friend struct ProgramEntry;
    friend struct SourceModel;
    friend struct AssemblyInstruction;
    friend struct AssemblyVariable;
    friend class Diagnostic;
    friend class IContainer;
    friend class NodeDeclaration;
    friend class TagDeclaration;
    friend class AttributeValidation;
    friend struct InitializerValidation;
    friend struct DeclarationValidation;
    friend struct NodeInstance;
    friend struct PinInstance;
    friend class VariableDeclaration;
    friend class EnumDeclaration;
    friend class GraphDeclaration;
    friend class GraphInterfaceDeclaration;
    friend class StructDeclaration;
    friend class LibraryDeclaration;
    friend class FunctionLookup;
    friend class DeclarationNames;
    friend class VoidScriptRuntime::NativeBindings;
    friend class VoidScriptRuntime::ModuleInstance;
    friend class VoidScriptRuntime::AutomationProgram;
    friend struct AssemblyProgram;
    friend class AssemblyOptimizer;
    friend class AssemblyControlFlow;
    friend class AssemblyNameIndex;
    friend class NodeLowerer;
    friend class CppGenerator;
    friend class AssemblyPreprocessor;
    friend class Source;
    friend class Tokenizer;
    friend struct TypeInfo;
    friend struct TypeFormat;
    friend struct TemplateUse;
    friend class TemplateExpander;
    friend class SourceMetadata;
    friend class TypeFormatParser;
    friend class CompositeInitializer;
    friend class VoidScriptRuntime::CompositeValue;
    friend class VoidScriptRuntime::RuntimeTypeRegistry;
    friend struct WildcardBinding;
    friend class WildcardSpecializer;

public:
    // Language literals always use '.', independently of the host UI locale.
    static double ParseDouble(const char* text, char** end)
    {
#if defined(_WIN32)
        struct NumericLocale
        {
            _locale_t Value;
            NumericLocale() : Value(_create_locale(LC_NUMERIC, "C")) {}
            ~NumericLocale()
            {
                _free_locale(Value);
            }
        };
        static const NumericLocale locale;
        return _strtod_l(text, end, locale.Value);
#else
        struct NumericLocale
        {
            locale_t Value;
            NumericLocale() : Value(newlocale(LC_NUMERIC_MASK, "C", nullptr)) {}
            ~NumericLocale()
            {
                freelocale(Value);
            }
        };
        static const NumericLocale locale;
        return strtod_l(text, end, locale.Value);
#endif
    }
    // ASCII character classification. '_' is an identifier character, not a letter.
    static constexpr bool IsLetter(char value) noexcept
    {
        return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z');
    }
    static constexpr bool IsDigit(char value) noexcept
    {
        return value >= '0' && value <= '9';
    }
    static constexpr bool IsLetterOrDigit(char value) noexcept
    {
        return IsLetter(value) || IsDigit(value);
    }

private:
    /// <summary>Shared object handle. Delete clears the object for all handles; the control block lives until the last release.</summary>
    /// <remarks>Adopt each raw object only once. Distinct handles may copy/release concurrently. Object mutation and Delete require external synchronization.</remarks>
    template <typename T> class SharedObject
    {
        struct Data
        {
            T* Object;
            size_t References;
        };

        // Atomic lifetime accounting only; this does not synchronize the object.
        static size_t AddReference(size_t* value) noexcept
        {
#if defined(_MSC_VER) && defined(_WIN64)
            return static_cast<size_t>(_InterlockedIncrement64(reinterpret_cast<volatile __int64*>(value)));
#elif defined(_MSC_VER)
            return static_cast<size_t>(_InterlockedIncrement(reinterpret_cast<volatile long*>(value)));
#else
            return __atomic_add_fetch(value, size_t(1), __ATOMIC_RELAXED);
#endif
        }
        static size_t RemoveReference(size_t* value) noexcept
        {
#if defined(_MSC_VER) && defined(_WIN64)
            return static_cast<size_t>(_InterlockedDecrement64(reinterpret_cast<volatile __int64*>(value)));
#elif defined(_MSC_VER)
            return static_cast<size_t>(_InterlockedDecrement(reinterpret_cast<volatile long*>(value)));
#else
            return __atomic_sub_fetch(value, size_t(1), __ATOMIC_ACQ_REL);
#endif
        }
        static size_t ReadReferences(size_t* value) noexcept
        {
#if defined(_MSC_VER) && defined(_WIN64)
            return static_cast<size_t>(_InterlockedCompareExchange64(reinterpret_cast<volatile __int64*>(value), 0, 0));
#elif defined(_MSC_VER)
            return static_cast<size_t>(_InterlockedCompareExchange(reinterpret_cast<volatile long*>(value), 0, 0));
#else
            return __atomic_load_n(value, __ATOMIC_RELAXED);
#endif
        }
        Data* _data = nullptr;

        void Release() noexcept
        {
            Data* data = _data;
            _data = nullptr;
            if (data && RemoveReference(&data->References) == 0)
            {
                T* object = data->Object;
                data->Object = nullptr;
                delete object;
                delete data;
            }
        }

        void Swap(SharedObject& other) noexcept
        {
            Data* data = _data;
            _data = other._data;
            other._data = data;
        }

    public:
        SharedObject() noexcept = default;
        SharedObject(decltype(nullptr)) noexcept {}

        /// <summary>Takes ownership of an individually allocated object. Null needs no control block.</summary>
        explicit SharedObject(T* object)
        {
            if (object)
            {
                try
                {
                    _data = new Data{object, 1};
                }
                catch (...)
                {
                    delete object;
                    throw;
                }
            }
        }
        SharedObject(const SharedObject& other) noexcept : _data(other._data)
        {
            if (_data)
                AddReference(&_data->References);
        }
        SharedObject(SharedObject&& other) noexcept : _data(other._data)
        {
            other._data = nullptr;
        }
        ~SharedObject()
        {
            Release();
        }

        SharedObject& operator=(const SharedObject& other) noexcept
        {
            if (this != &other)
            {
                SharedObject copy(other);
                Swap(copy);
            }
            return *this;
        }
        SharedObject& operator=(SharedObject&& other) noexcept
        {
            if (this != &other)
            {
                SharedObject moved(static_cast<SharedObject&&>(other));
                Swap(moved);
            }
            return *this;
        }
        SharedObject& operator=(decltype(nullptr)) noexcept
        {
            Reset();
            return *this;
        }

        T* Get() const noexcept
        {
            return _data ? _data->Object : nullptr;
        }
        size_t ReferenceCount() const noexcept
        {
            return _data ? ReadReferences(&_data->References) : 0;
        }
        explicit operator bool() const noexcept
        {
            return Get() != nullptr;
        }
        // Dereferencing a null/deleted object is intentionally unchecked.
        T* operator->() const noexcept
        {
            return Get();
        }
        T& operator*() const noexcept
        {
            return *Get();
        }
        bool operator==(decltype(nullptr)) const noexcept
        {
            return Get() == nullptr;
        }
        bool operator!=(decltype(nullptr)) const noexcept
        {
            return Get() != nullptr;
        }
        friend bool operator==(decltype(nullptr), const SharedObject& value) noexcept
        {
            return value.Get() == nullptr;
        }
        friend bool operator!=(decltype(nullptr), const SharedObject& value) noexcept
        {
            return value.Get() != nullptr;
        }

        /// <summary>Releases only this handle. The last handle destroys the object and control block.</summary>
        void Reset() noexcept
        {
            Release();
        }
        void Reset(T* object)
        {
            if (object && object == Get())
                return;
            SharedObject replacement(object);
            Swap(replacement);
        }

        /// <summary>Deletes the object once and makes all shared handles observe null. Does not release the control block.</summary>
        void Delete() noexcept
        {
            if (_data)
            {
                T* object = _data->Object;
                _data->Object = nullptr;
                delete object;
            }
        }
    };

    /// <summary>
    /// Owned contiguous array of copy-constructible values; no default construction of spare capacity.
    /// </summary>
    template <typename T> class Array
    {
        T* _data = nullptr;
        size_t _count = 0;
        size_t _capacity = 0;

        static size_t Maximum() noexcept
        {
            static_assert(alignof(T) <= alignof(max_align_t), "Array requires fundamental alignment in C++14.");
            return static_cast<size_t>(-1) / sizeof(T);
        }
        static void Destroy(T* data, size_t count) noexcept
        {
            while (count != 0)
                data[--count].~T();
        }

        void Swap(Array& other) noexcept
        {
            T* data = _data;
            size_t count = _count, capacity = _capacity;
            _data = other._data;
            _count = other._count;
            _capacity = other._capacity;
            other._data = data;
            other._count = count;
            other._capacity = capacity;
        }

    public:
        Array() noexcept = default;
        Array(const Array& other)
        {
            if (other._count == 0)
                return;
            T* data = static_cast<T*>(::operator new(other._count * sizeof(T)));
            size_t constructed = 0;
            try
            {
                for (; constructed < other._count; ++constructed)
                    ::new (static_cast<void*>(data + constructed)) T(other._data[constructed]);
            }
            catch (...)
            {
                Destroy(data, constructed);
                ::operator delete(data);
                throw;
            }
            _data = data;
            _count = _capacity = other._count;
        }
        Array(Array&& other) noexcept
        {
            Swap(other);
        }
        ~Array()
        {
            Clear();
            ::operator delete(_data);
        }
        Array& operator=(const Array& other)
        {
            if (this != &other)
            {
                Array copy(other);
                Swap(copy);
            }
            return *this;
        }
        Array& operator=(Array&& other) noexcept
        {
            if (this != &other)
            {
                Array moved(static_cast<Array&&>(other));
                Swap(moved);
            }
            return *this;
        }

        size_t Count() const noexcept
        {
            return _count;
        }
        size_t Capacity() const noexcept
        {
            return _capacity;
        }
        bool IsEmpty() const noexcept
        {
            return _count == 0;
        }
        T* Data() noexcept
        {
            return _data;
        }
        const T* Data() const noexcept
        {
            return _data;
        }
        // Index access is intentionally unchecked.
        T& operator[](size_t index) noexcept
        {
            return _data[index];
        }
        const T& operator[](size_t index) const noexcept
        {
            return _data[index];
        }
        T* begin() noexcept
        {
            return _data;
        }
        const T* begin() const noexcept
        {
            return _data;
        }
        T* end() noexcept
        {
            return _count ? _data + _count : _data;
        }
        const T* end() const noexcept
        {
            return _count ? _data + _count : _data;
        }

        /// <summary>Geometric growth. False for size overflow; allocation/construction failures throw.</summary>
        /// <remarks>Growth invalidates pointers/references. Copies live values before replacing storage.</remarks>
        bool Reserve(size_t required)
        {
            if (required <= _capacity)
                return true;
            const size_t maximum = Maximum();
            if (required > maximum)
                return false;
            size_t capacity = _capacity ? _capacity : (maximum < 4 ? maximum : 4);
            while (capacity < required)
            {
                if (capacity > maximum / 2)
                {
                    capacity = required;
                    break;
                }
                capacity *= 2;
            }
            T* data = static_cast<T*>(::operator new(capacity * sizeof(T)));
            size_t constructed = 0;
            try
            {
                for (; constructed < _count; ++constructed)
                    ::new (static_cast<void*>(data + constructed)) T(_data[constructed]);
            }
            catch (...)
            {
                Destroy(data, constructed);
                ::operator delete(data);
                throw;
            }
            Destroy(_data, _count);
            ::operator delete(_data);
            _data = data;
            _capacity = capacity;
            return true;
        }

        // Copy before growth, since value may refer to an element of this array.
        bool Add(const T& value)
        {
            if (_count == Maximum())
                return false;
            if (_count == _capacity)
            {
                T copy(value);
                if (!Reserve(_count + 1))
                    return false;
                ::new (static_cast<void*>(_data + _count)) T(copy);
            }
            else
                ::new (static_cast<void*>(_data + _count)) T(value);
            ++_count;
            return true;
        }
        bool Add(T&& value)
        {
            if (_count == Maximum())
                return false;
            if (_count == _capacity)
            {
                T moved(static_cast<T&&>(value));
                if (!Reserve(_count + 1))
                    return false;
                ::new (static_cast<void*>(_data + _count)) T(static_cast<T&&>(moved));
            }
            else
                ::new (static_cast<void*>(_data + _count)) T(static_cast<T&&>(value));
            ++_count;
            return true;
        }

        /// <summary>New elements are value-initialized. Only Resize requires default construction.</summary>
        bool Resize(size_t count)
        {
            if (!Reserve(count))
                return false;
            if (count < _count)
            {
                Destroy(_data + count, _count - count);
                _count = count;
                return true;
            }
            const size_t previous = _count;
            try
            {
                while (_count < count)
                {
                    ::new (static_cast<void*>(_data + _count)) T();
                    ++_count;
                }
            }
            catch (...)
            {
                Destroy(_data + previous, _count - previous);
                _count = previous;
                throw;
            }
            return true;
        }

        /// <summary>Preserves element order; requires copy assignment. False for an invalid index.</summary>
        bool RemoveAt(size_t index)
        {
            if (index >= _count)
                return false;
            for (size_t i = index; i + 1 < _count; ++i)
                _data[i] = _data[i + 1];
            _data[--_count].~T();
            return true;
        }
        /// <summary>Destroys live elements while retaining allocated storage.</summary>
        void Clear() noexcept
        {
            Destroy(_data, _count);
            _count = 0;
        }
    };

    /// <summary>
    /// Owned bytes. Length/capacity exclude the trailing null; UTF-8 bytes are preserved without conversion.
    /// </summary>
    class String
    {
    private:
        // The inline bytes and heap capacity share storage: 32 bytes total
        // on 64-bit targets, including a 15-byte small-string payload.
        union Storage
        {
            char Small[16];
            size_t HeapCapacity;
            Storage() noexcept : Small{} {}
        } _storage;
        char* _data = _storage.Small;
        size_t _length = 0;
        bool IsSmall() const noexcept
        {
            return _data == _storage.Small;
        }
        void ReleaseHeap() noexcept
        {
            if (!IsSmall())
                delete[] _data;
        }
        void MoveFrom(String& other) noexcept
        {
            _length = other._length;
            if (other.IsSmall())
            {
                _data = _storage.Small;
                memcpy(_storage.Small, other._data, _length + 1);
            }
            else
            {
                _data = other._data;
                _storage.HeapCapacity = other._storage.HeapCapacity;
            }
            other._data = other._storage.Small;
            other._length = 0;
            other._storage.Small[0] = '\0';
        }

        static size_t Count(const char* text) noexcept
        {
            return text ? strlen(text) : 0;
        }

        bool Grow(size_t required, const char* text, size_t count, bool append)
        {
            const size_t maximum = static_cast<size_t>(-1) - 1;
            if (required > maximum)
                return false;
            size_t capacity = Capacity();
            while (capacity < required)
            {
                if (capacity > maximum / 2)
                {
                    capacity = required;
                    break;
                }
                capacity *= 2;
            }
            // Allocate/copy before releasing the old buffer: text may alias this string.
            char* data = new char[capacity + 1];
            size_t offset = append ? _length : 0;
            if (append && _length)
                memcpy(data, _data, _length);
            if (count)
                memcpy(data + offset, text, count);
            size_t length = offset + count;
            data[length] = '\0';
            ReleaseHeap();
            _data = data;
            _length = length;
            _storage.HeapCapacity = capacity;
            return true;
        }

    public:
        String() noexcept = default;
        explicit String(char value)
        {
            Assign(&value, 1);
        }
        explicit String(const char* text)
        {
            Assign(text);
        }
        String(const String& other)
        {
            Assign(other.CStr(), other._length);
        }
        String(String&& other) noexcept
        {
            MoveFrom(other);
        }
        ~String()
        {
            ReleaseHeap();
        }

        String& operator=(const String& other)
        {
            if (this != &other)
                Assign(other.CStr(), other._length);
            return *this;
        }
        String& operator=(String&& other) noexcept
        {
            if (this != &other)
            {
                ReleaseHeap();
                MoveFrom(other);
            }
            return *this;
        }

        /// <summary>Borrowed, always null-terminated. Reallocation/moving/destruction can invalidate it.</summary>
        const char* CStr() const noexcept
        {
            return _data;
        }
        // Unchecked byte access; index must be less than Length().
        char& operator[](size_t index) noexcept
        {
            return _data[index];
        }
        const char& operator[](size_t index) const noexcept
        {
            return _data[index];
        }
        size_t Length() const noexcept
        {
            return _length;
        }
        size_t Capacity() const noexcept
        {
            return IsSmall() ? sizeof(_storage.Small) - 1 : _storage.HeapCapacity;
        }
        bool IsEmpty() const noexcept
        {
            return _length == 0;
        }
        void Clear() noexcept
        {
            _length = 0;
            if (_data)
                _data[0] = '\0';
        }

        /// <summary>False for an impossible size. Allocation follows ordinary new[] failure semantics.</summary>
        bool Reserve(size_t capacity)
        {
            if (capacity <= Capacity())
                return true;
            return Grow(capacity, CStr(), _length, false);
        }
        bool Assign(const char* text)
        {
            return Assign(text, Count(text));
        }
        /// <summary>Copies a valid byte range, including slices of this string. Null is valid only for zero bytes.</summary>
        bool Assign(const char* text, size_t length)
        {
            if ((!text && length != 0) || length == static_cast<size_t>(-1))
                return false;
            if (length > Capacity())
                return Grow(length, text, length, false);
            if (length != 0)
                memmove(_data, text, length);
            _length = length;
            if (_data)
                _data[length] = '\0';
            return true;
        }
        bool Append(const String& text)
        {
            return Append(text.CStr(), text.Length());
        }
        bool Append(char value)
        {
            return Append(&value, 1);
        }
        bool Append(const char* text)
        {
            return Append(text, Count(text));
        }
        /// <summary>Appends a valid byte range; self-append and substring append are supported.</summary>
        bool Append(const char* text, size_t length)
        {
            if ((!text && length != 0) || length > (static_cast<size_t>(-1) - 1) - _length)
                return false;
            if (length == 0)
                return true;
            size_t required = _length + length;
            if (required > Capacity())
                return Grow(required, text, length, true);
            memmove(_data + _length, text, length);
            _length = required;
            _data[_length] = '\0';
            return true;
        }
        /// <summary>Invalid substring range. No standard-library exception dependency.</summary>
        struct SubstringOutOfRange
        {
            size_t StartIndex;
            size_t Length;
            size_t SourceLength;
        };

        /// <summary>Returns an owned substring from startIndex to the end. Indices count bytes.</summary>
        String Substring(size_t startIndex) const
        {
            if (startIndex > _length)
                throw SubstringOutOfRange{startIndex, 0, _length};
            return Substring(startIndex, _length - startIndex);
        }

        /// <summary>Returns an owned byte substring; invalid ranges throw SubstringOutOfRange.</summary>
        String Substring(size_t startIndex, size_t length) const
        {
            if (startIndex > _length || length > _length - startIndex)
                throw SubstringOutOfRange{startIndex, length, _length};
            String result;
            result.Assign(CStr() + startIndex, length);
            return result;
        }

        bool Equals(const String& other) const noexcept
        {
            if (_length != other._length)
                return false;
            return !_length || memcmp(_data, other._data, _length) == 0;
        }
    };
};
