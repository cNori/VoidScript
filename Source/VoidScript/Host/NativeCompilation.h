#pragma once
#include "ProjectConfiguration.h"
#include "../Core/Runtime/NativeModule.h"
namespace VoidScriptHost
{
    class VOIDSCRIPT_API NativeCompilation
    {
        String _binary, _instance;
        void* _library = nullptr;
        void* _context = nullptr;
        const VE_NativeModule* _api = nullptr;

    public:
        NativeCompilation() = default;
        NativeCompilation(const NativeCompilation&) = delete;
        NativeCompilation& operator=(const NativeCompilation&) = delete;
        ~NativeCompilation();
        bool Build(const ProjectConfiguration::Snapshot&,
                   const String& source,
                   String& diagnostic,
                   bool cachedOnly = false);
        bool Load(void* heap, String& diagnostic);
        bool OpenLibrary(String& diagnostic);
        void* Symbol(const char* name) const;
        void TakeBuild(NativeCompilation& built)
        {
            Close();
            _binary = MoveTemp(built._binary);
        }
        void Close();
        bool Ready() const
        {
            return _api && _context;
        }
        bool Compiled() const
        {
            return _binary.HasChars();
        }
        bool CanInvoke(const char* owner, const char* name, size_t count) const
        {
            return Ready() && _api->CanInvoke(owner, name, count);
        }
        bool Invoke(const char* owner, const char* name, void* const* args, size_t count) const
        {
            return Ready() && _api->Invoke(_context, owner, name, args, count);
        }
        bool InvokeAt(void* receiver, const char* owner, const char* name, void* const* args, size_t count) const
        {
            return Ready() && _api->Invoke(receiver ? receiver : _context, owner, name, args, count);
        }
        size_t StateCount() const
        {
            return Ready() ? _api->StateCount(_context) : 0;
        }
        bool State(size_t index, VE_NativeState& out) const
        {
            return Ready() && _api->State(_context, index, &out);
        }
        void BindMemory(void* heap)
        {
            if (_api && _api->BindMemory)
                _api->BindMemory(heap);
        }
    };
} // namespace VoidScriptHost