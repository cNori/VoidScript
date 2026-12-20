#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <new>
namespace VoidScriptRuntime
{
    // Shared ABI for interpreted and native composite array storage.
    struct FormatArrayData
    {
        void* Data = nullptr;
        size_t Count = 0;
    };
    inline void* FormatAllocate(size_t size, size_t alignment)
    {
        if (!size)
            return nullptr;
        if (alignment < alignof(void*))
            alignment = alignof(void*);
        if (size > SIZE_MAX - alignment - sizeof(void*))
            return nullptr;
        void* raw = malloc(size + alignment + sizeof(void*));
        if (!raw)
            return nullptr;
        auto address = (reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + alignment - 1) & ~(uintptr_t(alignment) - 1);
        reinterpret_cast<void**>(address)[-1] = raw;
        return reinterpret_cast<void*>(address);
    }
    inline void FormatFree(void* data)
    {
        if (data)
            free(static_cast<void**>(data)[-1]);
    }
    // Graph buffers contain null handles by default, rather than invoking Make().
    template <class T> auto FormatDefault(void* at, int) -> decltype(T::__ve_null(), void())
    {
        new (at) T(T::__ve_null());
    }
    template <class T> void FormatDefault(void* at, ...)
    {
        new (at) T{};
    }
    // Fixed scalar rows retain their ordinary C-array ABI. Recursive helpers avoid
    // introducing a different row type just because it is stored inside an array.
    template <class T> struct FormatElement
    {
        static void Default(void* at)
        {
            FormatDefault<T>(at, 0);
        }
        static void Copy(void* at, const T& from)
        {
            new (at) T(from);
        }
        static void Assign(T& to, const T& from)
        {
            to = from;
        }
        static void Destroy(T& value)
        {
            value.~T();
        }
    };
    template <class T, size_t M> struct FormatElement<T[M]>
    {
        using Row = T[M];
        static void Default(void* at)
        {
            auto* row = static_cast<T*>(at);
            size_t made = 0;
            try
            {
                for (; made < M; ++made)
                    FormatElement<T>::Default(row + made);
            }
            catch (...)
            {
                while (made)
                    FormatElement<T>::Destroy(row[--made]);
                throw;
            }
        }
        static void Copy(void* at, const Row& from)
        {
            auto* row = static_cast<T*>(at);
            size_t made = 0;
            try
            {
                for (; made < M; ++made)
                    FormatElement<T>::Copy(row + made, from[made]);
            }
            catch (...)
            {
                while (made)
                    FormatElement<T>::Destroy(row[--made]);
                throw;
            }
        }
        static void Assign(Row& to, const Row& from)
        {
            for (size_t n = 0; n < M; ++n)
                FormatElement<T>::Assign(to[n], from[n]);
        }
        static void Destroy(Row& row)
        {
            for (size_t n = M; n > 0; --n)
                FormatElement<T>::Destroy(row[n - 1]);
        }
    };
    // N==0 denotes an unsized array. Nested FormatArray elements own their own buffers.
    template <class T, size_t N = 0> struct FormatArray
    {
        T* Data = nullptr;
        size_t Count = 0;

    private:
        template <class> friend struct BorrowedFormatArray;
        struct BorrowedTag
        {
        };
        FormatArray(BorrowedTag, T* data, size_t count) : Data(data), Count(count)
        {
            if (N && N != count)
                abort();
        }

    public:
        FormatArray()
        {
            if (N && !Resize(N))
                abort();
        }
        ~FormatArray()
        {
            Clear();
        }
        FormatArray(const FormatArray& other)
        {
            if (!Assign(other))
                abort();
        }
        template <size_t M> FormatArray(const FormatArray<T, M>& other)
        {
            if (!Initialize(other.Count, other.Data, other.Count))
                abort();
        }
        template <size_t M> FormatArray& operator=(const FormatArray<T, M>& other)
        {
            if (!Initialize(other.Count, other.Data, other.Count))
                abort();
            return *this;
        }
        FormatArray(FormatArray&& other) noexcept : Data(other.Data), Count(other.Count)
        {
            other.Data = nullptr;
            other.Count = 0;
        }
        FormatArray& operator=(const FormatArray& other)
        {
            if (this != &other)
            {
                FormatArray next(other);
                Swap(next);
            }
            return *this;
        }
        FormatArray& operator=(FormatArray&& other) noexcept
        {
            if (this != &other)
            {
                Clear();
                Data = other.Data;
                Count = other.Count;
                other.Data = nullptr;
                other.Count = 0;
            }
            return *this;
        }
        void Swap(FormatArray& other) noexcept
        {
            auto* data = Data;
            Data = other.Data;
            other.Data = data;
            auto count = Count;
            Count = other.Count;
            other.Count = count;
        }
        void Clear()
        {
            for (size_t n = Count; n > 0; --n)
                FormatElement<T>::Destroy(Data[n - 1]);
            FormatFree(Data);
            Data = nullptr;
            Count = 0;
        }
        bool Initialize(size_t count, const T* values = nullptr, size_t supplied = 0)
        {
            if ((N && count != N) || supplied > count || count > SIZE_MAX / sizeof(T))
                return false;
            auto* data = static_cast<T*>(FormatAllocate(count * sizeof(T), alignof(T)));
            if (count && !data)
                return false;
            size_t made = 0;
            try
            {
                for (; made < count; ++made)
                {
                    if (made < supplied)
                        FormatElement<T>::Copy(data + made, values[made]);
                    else
                        FormatElement<T>::Default(data + made);
                }
            }
            catch (...)
            {
                while (made)
                    FormatElement<T>::Destroy(data[--made]);
                FormatFree(data);
                throw;
            }
            Clear();
            Data = data;
            Count = count;
            return true;
        }
        bool Resize(size_t count)
        {
            return Initialize(count);
        }
        bool Assign(const FormatArray& other)
        {
            return Initialize(other.Count, other.Data, other.Count);
        }
        template <class... A> static FormatArray Values(const A&... values)
        {
            FormatArray result;
            const size_t supplied = sizeof...(A), count = N ? N : supplied;
            if (supplied > count || count > SIZE_MAX / sizeof(T))
                abort();
            result.Clear();
            result.Data = static_cast<T*>(FormatAllocate(count * sizeof(T), alignof(T)));
            if (count && !result.Data)
                abort();
            try
            {
                int made[] = {0, (FormatElement<T>::Copy(result.Data + result.Count, values), ++result.Count, 0)...};
                (void)made;
                while (result.Count < count)
                {
                    FormatElement<T>::Default(result.Data + result.Count);
                    ++result.Count;
                }
            }
            catch (...)
            {
                result.Clear();
                throw;
            }
            return result;
        }
        T& operator[](size_t index)
        {
            if (index >= Count)
                abort();
            return Data[index];
        }
        const T& operator[](size_t index) const
        {
            if (index >= Count)
                abort();
            return Data[index];
        }
    };
    // Call-scoped readonly descriptor over an existing fixed C array. No element
    // copies, graph Copy calls or frees of the caller's storage are performed.
    template <class Array> struct BorrowedFormatArray : Array
    {
        template <class T, size_t M>
        explicit BorrowedFormatArray(const T (&values)[M])
            : Array(typename Array::BorrowedTag{}, const_cast<T*>(values), M)
        {
        }
        BorrowedFormatArray(const BorrowedFormatArray&) = delete;
        BorrowedFormatArray& operator=(const BorrowedFormatArray&) = delete;
        ~BorrowedFormatArray()
        {
            this->Data = nullptr;
            this->Count = 0;
        }
    };
} // namespace VoidScriptRuntime
