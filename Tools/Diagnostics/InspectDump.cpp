#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <stdlib.h>
#pragma comment(lib, "dbghelp.lib")
static unsigned char* dump;
static MINIDUMP_MEMORY_LIST* memory;
static MINIDUMP_MEMORY64_LIST* memory64;
static MINIDUMP_THREAD_LIST* threads;
struct Image
{
    DWORD64 Base;
    DWORD Size;
    unsigned char* Bytes;
    HANDLE File, Map;
};
static Image* images;
static ULONG imageCount;
static BOOL CALLBACK ReadDump(HANDLE, DWORD64 address, PVOID target, DWORD count, LPDWORD done)
{
    if (memory)
        for (ULONG n = 0; n < memory->NumberOfMemoryRanges; n++)
        {
            const auto& range = memory->MemoryRanges[n];
            if (address >= range.StartOfMemoryRange &&
                address - range.StartOfMemoryRange + count <= range.Memory.DataSize)
            {
                memcpy(target, dump + range.Memory.Rva + (address - range.StartOfMemoryRange), count);
                *done = count;
                return TRUE;
            }
        }
    if (memory64)
    {
        ULONG64 offset = memory64->BaseRva;
        for (ULONG64 n = 0; n < memory64->NumberOfMemoryRanges; n++)
        {
            const auto& range = memory64->MemoryRanges[n];
            if (address >= range.StartOfMemoryRange && address - range.StartOfMemoryRange + count <= range.DataSize)
            {
                memcpy(target, dump + offset + (address - range.StartOfMemoryRange), count);
                *done = count;
                return TRUE;
            }
            offset += range.DataSize;
        }
    }
    if (threads)
        for (ULONG n = 0; n < threads->NumberOfThreads; n++)
        {
            const auto& range = threads->Threads[n].Stack;
            if (address >= range.StartOfMemoryRange &&
                address - range.StartOfMemoryRange + count <= range.Memory.DataSize)
            {
                memcpy(target, dump + range.Memory.Rva + (address - range.StartOfMemoryRange), count);
                *done = count;
                return TRUE;
            }
        }
    for (ULONG n = 0; n < imageCount; n++)
        if (images[n].Bytes && address >= images[n].Base && address - images[n].Base + count <= images[n].Size)
        {
            auto* bytes = images[n].Bytes + (address - images[n].Base);
            MEMORY_BASIC_INFORMATION info{};
            if (!VirtualQuery(bytes, &info, sizeof(info)) || info.State != MEM_COMMIT ||
                (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
                continue;
            memcpy(target, bytes, count);
            *done = count;
            return TRUE;
        }
    *done = 0;
    return FALSE;
}
template <class T> static T* Stream(MINIDUMP_STREAM_TYPE kind)
{
    PMINIDUMP_DIRECTORY directory = nullptr;
    PVOID value = nullptr;
    ULONG size = 0;
    return MiniDumpReadDumpStream(dump, kind, &directory, &value, &size) ? static_cast<T*>(value) : nullptr;
}
int wmain(int argc, wchar_t** argv)
{
    if (argc < 2)
    {
        puts("InspectDump.exe dump.dmp [symbol directories]");
        return 2;
    }
    HANDLE file = CreateFileW(argv[1], GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        printf("Cannot open dump: %lu\n", GetLastError());
        return 2;
    }
    HANDLE map = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    dump = static_cast<unsigned char*>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0));
    if (!dump)
        return 2;
    auto* exception = Stream<MINIDUMP_EXCEPTION_STREAM>(ExceptionStream);
    auto* modules = Stream<MINIDUMP_MODULE_LIST>(ModuleListStream);
    memory = Stream<MINIDUMP_MEMORY_LIST>(MemoryListStream);
    memory64 = Stream<MINIDUMP_MEMORY64_LIST>(Memory64ListStream);
    threads = Stream<MINIDUMP_THREAD_LIST>(ThreadListStream);
    if (!exception || !modules)
    {
        puts("Dump has no exception/module stream.");
        return 2;
    }
    HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS |
                  SYMOPT_EXACT_SYMBOLS);
    if (!SymInitializeW(process, argc > 2 ? argv[2] : nullptr, FALSE))
    {
        printf("Symbols failed: %lu\n", GetLastError());
        return 2;
    }
    imageCount = modules->NumberOfModules;
    images = new Image[imageCount]{};
    for (ULONG n = 0; n < modules->NumberOfModules; n++)
    {
        auto& module = modules->Modules[n];
        auto* path = reinterpret_cast<MINIDUMP_STRING*>(dump + module.ModuleNameRva);
        wchar_t name[32768];
        size_t length = path->Length / sizeof(wchar_t);
        if (length >= 32768)
            continue;
        memcpy(name, path->Buffer, path->Length);
        name[length] = 0;
        if (GetFileAttributesW(name) != INVALID_FILE_ATTRIBUTES)
        {
            auto& image = images[n];
            image.Base = module.BaseOfImage;
            image.Size = module.SizeOfImage;
            image.File = CreateFileW(name,
                                     GENERIC_READ,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                     nullptr,
                                     OPEN_EXISTING,
                                     0,
                                     nullptr);
            if (image.File != INVALID_HANDLE_VALUE)
            {
                image.Map =
                    CreateFileMappingW(image.File, nullptr, PAGE_READONLY | SEC_IMAGE_NO_EXECUTE, 0, 0, nullptr);
                if (image.Map)
                    image.Bytes = static_cast<unsigned char*>(MapViewOfFile(image.Map, FILE_MAP_READ, 0, 0, 0));
            }
            if (image.Bytes)
            {
                const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image.Bytes);
                const auto* pe = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image.Bytes + dos->e_lfanew);
                if (pe->FileHeader.TimeDateStamp != module.TimeDateStamp ||
                    pe->OptionalHeader.SizeOfImage != module.SizeOfImage)
                {
                    printf("Skipped changed image (symbols would be misleading): %ls\n", name);
                    UnmapViewOfFile(image.Bytes);
                    image.Bytes = nullptr;
                }
                else
                    SymLoadModuleExW(
                        process, nullptr, name, nullptr, module.BaseOfImage, module.SizeOfImage, nullptr, 0);
            }
        }
    }
    const auto& fault = exception->ExceptionRecord;
    printf("Exception %08lx at 0x%llx; thread %lu", fault.ExceptionCode, fault.ExceptionAddress, exception->ThreadId);
    if (fault.NumberParameters > 1)
        printf("; operation %llu; address 0x%llx", fault.ExceptionInformation[0], fault.ExceptionInformation[1]);
    puts("");
    CONTEXT context{};
    memcpy(&context,
           dump + exception->ThreadContext.Rva,
           exception->ThreadContext.DataSize < sizeof(context) ? exception->ThreadContext.DataSize : sizeof(context));
    printf("RIP=%llx RSP=%llx RCX=%llx RDX=%llx R8=%llx R9=%llx\n",
           context.Rip,
           context.Rsp,
           context.Rcx,
           context.Rdx,
           context.R8,
           context.R9);
    printf("RAX=%llx RBX=%llx RSI=%llx RDI=%llx R10=%llx R11=%llx R12=%llx R13=%llx R14=%llx R15=%llx\n",
           context.Rax,
           context.Rbx,
           context.Rsi,
           context.Rdi,
           context.R10,
           context.R11,
           context.R12,
           context.R13,
           context.R14,
           context.R15);
    if (argc > 3 && threads)
    {
        DWORD selected = wcstoul(argv[3], nullptr, 0);
        for (ULONG n = 0; n < threads->NumberOfThreads; n++)
            if (threads->Threads[n].ThreadId == selected)
            {
                const auto& thread = threads->Threads[n];
                memcpy(&context,
                       dump + thread.ThreadContext.Rva,
                       (std::min)(size_t(thread.ThreadContext.DataSize), sizeof(context)));
                printf("Selected native thread %lu at %llx\n", selected, context.Rip);
                for (DWORD64 slot = context.Rsp;
                     slot + 8 <= thread.Stack.StartOfMemoryRange + thread.Stack.Memory.DataSize;
                     slot += 8)
                {
                    DWORD64 address = 0;
                    DWORD done = 0;
                    if (!ReadDump(process, slot, &address, 8, &done))
                        break;
                    alignas(SYMBOL_INFO) char storage[sizeof(SYMBOL_INFO) + 4096]{};
                    auto* symbol = reinterpret_cast<SYMBOL_INFO*>(storage);
                    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
                    symbol->MaxNameLen = 4095;
                    DWORD64 displacement = 0;
                    if (SymFromAddr(process, address, &displacement, symbol) && displacement < 0x2000)
                    {
                        printf("candidate %llx: %llx %s + %llx", slot, address, symbol->Name, displacement);
                        IMAGEHLP_LINE64 line{};
                        line.SizeOfStruct = sizeof(line);
                        DWORD offset = 0;
                        if (SymGetLineFromAddr64(process, address, &offset, &line))
                            printf(" %s:%lu", line.FileName, line.LineNumber);
                        puts("");
                    }
                }
            }
    }
    STACKFRAME64 frame{};
    frame.AddrPC.Offset = context.Rip;
    frame.AddrStack.Offset = context.Rsp;
    frame.AddrFrame.Offset = context.Rbp;
    frame.AddrPC.Mode = frame.AddrStack.Mode = frame.AddrFrame.Mode = AddrModeFlat;
    for (int n = 0; n < 64 && frame.AddrPC.Offset; n++)
    {
        DWORD64 address = frame.AddrPC.Offset;
        alignas(SYMBOL_INFO) char storage[sizeof(SYMBOL_INFO) + 4096]{};
        auto* symbol = reinterpret_cast<SYMBOL_INFO*>(storage);
        symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol->MaxNameLen = 4095;
        DWORD64 displacement = 0;
        printf("#%02d 0x%llx ", n, address);
        if (SymFromAddr(process, address, &displacement, symbol))
            printf("%s + 0x%llx", symbol->Name, displacement);
        else
        {
            bool found = false;
            for (ULONG i = 0; i < modules->NumberOfModules; i++)
            {
                const auto& module = modules->Modules[i];
                if (address < module.BaseOfImage || address >= module.BaseOfImage + module.SizeOfImage)
                    continue;
                auto* name = reinterpret_cast<MINIDUMP_STRING*>(dump + module.ModuleNameRva);
                printf(
                    "%.*ls + 0x%llx", int(name->Length / sizeof(wchar_t)), name->Buffer, address - module.BaseOfImage);
                found = true;
                break;
            }
            if (!found)
                printf("unknown");
        }
        IMAGEHLP_LINE64 line{};
        line.SizeOfStruct = sizeof(line);
        DWORD lineOffset = 0;
        if (SymGetLineFromAddr64(process, address, &lineOffset, &line))
            printf("\n     %s:%lu", line.FileName, line.LineNumber);
        puts("");
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64,
                         process,
                         reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(exception->ThreadId)),
                         &frame,
                         &context,
                         ReadDump,
                         SymFunctionTableAccess64,
                         SymGetModuleBase64,
                         nullptr))
            break;
        if (n > 0 && frame.AddrPC.Offset == address)
            break;
    }
    for (ULONG n = 0; n < imageCount; n++)
    {
        if (images[n].Bytes)
            UnmapViewOfFile(images[n].Bytes);
        if (images[n].Map)
            CloseHandle(images[n].Map);
        if (images[n].File && images[n].File != INVALID_HANDLE_VALUE)
            CloseHandle(images[n].File);
    }
    delete[] images;
    SymCleanup(process);
    UnmapViewOfFile(dump);
    CloseHandle(map);
    CloseHandle(file);
}