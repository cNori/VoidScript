#pragma once
#include "Support.h"
namespace ReflectTool
{
    // Stable libclang C ABI subset. Loaded dynamically; no LLVM C++ ABI or Python package.
    struct CXString
    {
        const void* data;
        unsigned flags;
    };
    struct CXCursor
    {
        unsigned kind;
        int xdata;
        const void* data[3];
    };
    struct CXType
    {
        unsigned kind;
        void* data[2];
    };
    struct CXLocation
    {
        const void* ptr[2];
        unsigned data;
    };
    struct CXRange
    {
        const void* ptr[2];
        unsigned begin, end;
    };
    struct CXToken
    {
        unsigned data[4];
        void* ptr;
    };
    using Visitor = unsigned (*)(CXCursor, CXCursor, void*);
    using FieldVisitor = unsigned (*)(CXCursor, void*);
    using InclusionVisitor = void (*)(void*, CXLocation*, unsigned, void*);
#define CLANG_APIS(X) \
    X(void*, createIndex, (int, int)) \
    X(void, disposeIndex, (void*)) \
    X(void*, parseTranslationUnit, (void*, const char*, const char* const*, int, void*, unsigned, unsigned)) \
    X(void, disposeTranslationUnit, (void*)) \
    X(CXCursor, getTranslationUnitCursor, (void*)) \
    X(unsigned, visitChildren, (CXCursor, Visitor, void*)) \
    X(const char*, getCString, (CXString)) \
    X(void, disposeString, (CXString)) \
    X(CXString, getClangVersion, ()) \
    X(CXString, getCursorSpelling, (CXCursor)) \
    X(CXString, getCursorKindSpelling, (unsigned)) \
    X(CXCursor, getCursorSemanticParent, (CXCursor)) \
    X(unsigned, isCursorDefinition, (CXCursor)) \
    X(CXType, getCursorType, (CXCursor)) \
    X(CXString, getTypeSpelling, (CXType)) \
    X(CXType, getCanonicalType, (CXType)) \
    X(CXString, getTypeKindSpelling, (unsigned)) \
    X(CXType, getPointeeType, (CXType)) \
    X(CXType, getResultType, (CXType)) \
    X(int, getNumArgTypes, (CXType)) \
    X(CXType, getArgType, (CXType, unsigned)) \
    X(int, Type_getNumTemplateArguments, (CXType)) \
    X(CXType, Type_getTemplateArgumentAsType, (CXType, unsigned)) \
    X(void*, Cursor_Evaluate, (CXCursor)) \
    X(long long, EvalResult_getAsLongLong, (void*)) \
    X(void, EvalResult_dispose, (void*)) \
    X(CXCursor, getCursorReferenced, (CXCursor)) \
    X(unsigned, Type_visitFields, (CXType, FieldVisitor, void*)) \
    X(CXCursor, getTypeDeclaration, (CXType)) \
    X(CXCursor, getCursorDefinition, (CXCursor)) \
    X(unsigned, isPODType, (CXType)) \
    X(CXType, getArrayElementType, (CXType)) \
    X(long long, getArraySize, (CXType)) \
    X(unsigned, isConstQualifiedType, (CXType)) \
    X(unsigned, isVolatileQualifiedType, (CXType)) \
    X(unsigned, isRestrictQualifiedType, (CXType)) \
    X(long long, Type_getSizeOf, (CXType)) \
    X(long long, Type_getAlignOf, (CXType)) \
    X(long long, Cursor_getOffsetOfField, (CXCursor)) \
    X(unsigned, Cursor_isBitField, (CXCursor)) \
    X(int, getFieldDeclBitWidth, (CXCursor)) \
    X(unsigned, getCXXAccessSpecifier, (CXCursor)) \
    X(unsigned, isVirtualBase, (CXCursor)) \
    X(CXType, getEnumDeclIntegerType, (CXCursor)) \
    X(unsigned, EnumDecl_isScoped, (CXCursor)) \
    X(unsigned long long, getEnumConstantDeclUnsignedValue, (CXCursor)) \
    X(CXType, getCursorResultType, (CXCursor)) \
    X(int, Cursor_getNumArguments, (CXCursor)) \
    X(CXCursor, Cursor_getArgument, (CXCursor, unsigned)) \
    X(unsigned, isFunctionTypeVariadic, (CXType)) \
    X(unsigned, getFunctionTypeCallingConv, (CXType)) \
    X(unsigned, Type_getCXXRefQualifier, (CXType)) \
    X(unsigned, CXXMethod_isStatic, (CXCursor)) \
    X(unsigned, CXXMethod_isConst, (CXCursor)) \
    X(unsigned, CXXMethod_isVirtual, (CXCursor)) \
    X(unsigned, CXXMethod_isPureVirtual, (CXCursor)) \
    X(unsigned, CXXRecord_isAbstract, (CXCursor)) \
    X(unsigned, getCursorLinkage, (CXCursor)) \
    X(CXLocation, getCursorLocation, (CXCursor)) \
    X(void, getSpellingLocation, (CXLocation, void**, unsigned*, unsigned*, unsigned*)) \
    X(CXString, getFileName, (void*)) \
    X(CXRange, getCursorExtent, (CXCursor)) \
    X(void, tokenize, (void*, CXRange, CXToken**, unsigned*)) \
    X(CXString, getTokenSpelling, (void*, CXToken)) \
    X(void, disposeTokens, (void*, CXToken*, unsigned)) \
    X(unsigned, getNumDiagnostics, (void*)) \
    X(void*, getDiagnostic, (void*, unsigned)) \
    X(unsigned, getDiagnosticSeverity, (void*)) \
    X(CXString, formatDiagnostic, (void*, unsigned)) \
    X(void, disposeDiagnostic, (void*)) \
    X(void, getInclusions, (void*, InclusionVisitor, void*)) \
    X(void*, getTranslationUnitTargetInfo, (void*)) \
    X(CXString, TargetInfo_getTriple, (void*)) \
    X(int, TargetInfo_getPointerWidth, (void*)) \
    X(void, TargetInfo_dispose, (void*))
#define CLANG_OPTIONAL(X) \
    X(long long, getOffsetOfBase, (CXCursor, CXCursor)) \
    X(unsigned, CXXConstructor_isCopyConstructor, (CXCursor)) \
    X(unsigned, CXXConstructor_isMoveConstructor, (CXCursor)) \
    X(unsigned, CXXConstructor_isDefaultConstructor, (CXCursor)) \
    X(unsigned, CXXConstructor_isConvertingConstructor, (CXCursor)) \
    X(unsigned, CXXMethod_isDefaulted, (CXCursor)) \
    X(unsigned, CXXMethod_isDeleted, (CXCursor)) \
    X(unsigned, CXXField_isMutable, (CXCursor))
    struct Clang
    {
        void* Library = nullptr;
        void* Index = nullptr;
        Text Version, LibraryPath;
#define DECLARE_API(R, N, A) R(*N) A = nullptr;
        CLANG_APIS(DECLARE_API)
        CLANG_OPTIONAL(DECLARE_API)
#undef DECLARE_API
        void* Symbol(const char* name)
        {
#if defined(_WIN32)
            return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(Library), name));
#else
            return dlsym(Library, name);
#endif
        }
        bool Load(const Text& path)
        {
#if defined(_WIN32)
            Library = LoadLibraryExW(Wide(path).Data(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
#else
            Library = dlopen(path.CStr(), RTLD_NOW | RTLD_LOCAL);
#endif
            if (Library)
                LibraryPath = path;
            return Library != nullptr;
        }
        explicit Clang(const Text& explicitPath = Text())
        {
            if (!explicitPath.IsEmpty())
            {
                if (!Load(explicitPath))
                    throw Text("Cannot load libclang: ") + explicitPath;
            }
            else
            {
                const char* configured = getenv("VE_REFLECT_LIBCLANG");
                if (configured && *configured)
                    Load(Text(configured));
#if defined(_WIN32)
                if (!Library)
                    Load(Text("libclang.dll"));
                const char* pf = getenv("ProgramFiles");
                Text program(pf ? pf : "C:/Program Files");
                const char* versions[] = {"18", "2022", "2026", "2019"};
                const char* editions[] = {"Community", "Professional", "Enterprise", "BuildTools"};
                for (const char* version : versions)
                    for (const char* edition : editions)
                        if (!Library)
                            Load(program + "/Microsoft Visual Studio/" + Text(version) + "/" + Text(edition) +
                                 "/VC/Tools/Llvm/x64/bin/libclang.dll");
                if (!Library)
                    Load(program + "/LLVM/bin/libclang.dll");
#else
                if (!Library)
                    Load(Text("libclang.so"));
                if (!Library)
                    Load(Text("libclang.so.1"));
                if (!Library)
                    Load(Text("libclang.dylib"));
#endif
                if (!Library)
                    throw Text("libclang not found; supply --libclang or VE_REFLECT_LIBCLANG");
            }
#define LOAD_API(R, N, A)                                                                                              \
    N = reinterpret_cast<decltype(N)>(Symbol("clang_" #N));                                                            \
    if (!N)                                                                                                            \
        throw Text("libclang is missing clang_" #N);
            CLANG_APIS(LOAD_API)
#undef LOAD_API
#define LOAD_OPTIONAL(R, N, A) N = reinterpret_cast<decltype(N)>(Symbol("clang_" #N));
            CLANG_OPTIONAL(LOAD_OPTIONAL)
#undef LOAD_OPTIONAL
            Index = createIndex(0, 0);
            if (!Index)
                throw Text("Cannot create libclang index");
            Version = String(getClangVersion());
        }
        ~Clang()
        {
            if (Index)
                disposeIndex(Index);
#if defined(_WIN32)
            if (Library)
                FreeLibrary(static_cast<HMODULE>(Library));
#else
            if (Library)
                dlclose(Library);
#endif
        }
        Text String(CXString value)
        {
            Text result(getCString(value));
            disposeString(value);
            return result;
        }
        Text Kind(CXCursor c)
        {
            Text kind = String(getCursorKindSpelling(c.kind));
            if (Eq(kind, "CXXConstructor"))
                return Text("Constructor");
            if (Eq(kind, "CXXDestructor"))
                return Text("Destructor");
            if (Eq(kind, "CXXConversion"))
                return Text("ConversionFunction");
            if (Eq(kind, "C++ base class specifier"))
                return Text("CXXBaseSpecifier");
            return kind;
        }
        Text Name(CXCursor c)
        {
            return String(getCursorSpelling(c));
        }
        Text Spelling(CXType t)
        {
            return String(getTypeSpelling(t));
        }
        Text TypeKind(CXType t)
        {
            return String(getTypeKindSpelling(t.kind));
        }
        Array<CXCursor> Children(CXCursor c)
        {
            Array<CXCursor> list;
            visitChildren(
                c,
                [](CXCursor child, CXCursor, void* context) -> unsigned
                {
                    static_cast<Array<CXCursor>*>(context)->Add(child);
                    return 1;
                },
                &list);
            return list;
        }
        Array<CXCursor> Fields(CXType t)
        {
            Array<CXCursor> list;
            Type_visitFields(
                t,
                [](CXCursor field, void* context) -> unsigned
                {
                    static_cast<Array<CXCursor>*>(context)->Add(field);
                    return 1;
                },
                &list);
            return list;
        }
        Json At(CXCursor c)
        {
            void* file = nullptr;
            unsigned line = 0, column = 0, offset = 0;
            getSpellingLocation(getCursorLocation(c), &file, &line, &column, &offset);
            return Location(file ? Absolute(String(getFileName(file))) : Text(), line, column);
        }
        Json Tokens(void* tu, CXCursor c)
        {
            CXToken* tokens = nullptr;
            unsigned count = 0;
            tokenize(tu, getCursorExtent(c), &tokens, &count);
            Json result = Json::Arr();
            for (unsigned n = 0; n < count; ++n)
                result.Add(Json::Str(String(getTokenSpelling(tu, tokens[n]))));
            disposeTokens(tu, tokens, count);
            return result;
        }
        void* Parse(const Text& header, const Array<Text>& flags, Json* diagnostics = nullptr)
        {
            Array<const char*> args;
            for (const auto& flag : flags)
                args.Add(flag.CStr());
            void* tu = parseTranslationUnit(Index, header.CStr(), args.Data(), int(args.Count()), nullptr, 0, 0);
            if (!tu)
                throw Text("libclang could not parse: ") + header;
            Text errors;
            for (unsigned n = 0; n < getNumDiagnostics(tu); ++n)
            {
                void* diag = getDiagnostic(tu, n);
                Text message = String(formatDiagnostic(diag, 3));
                if (diagnostics)
                    diagnostics->Add(Json::Str(message));
                if (getDiagnosticSeverity(diag) >= 3)
                {
                    errors.Append(message);
                    errors.Append("\n");
                }
                disposeDiagnostic(diag);
            }
            if (!errors.IsEmpty())
            {
                disposeTranslationUnit(tu);
                throw errors;
            }
            return tu;
        }
        Array<Text> Dependencies(void* tu)
        {
            Array<Text> paths;
            void* context[] = {this, &paths};
            getInclusions(
                tu,
                [](void* file, CXLocation*, unsigned, void* ctx)
                {
                    auto** p = static_cast<void**>(ctx);
                    auto* self = static_cast<Clang*>(p[0]);
                    auto* out = static_cast<Array<Text>*>(p[1]);
                    AddUnique(*out, Absolute(self->String(self->getFileName(file))));
                },
                context);
            return paths;
        }
    };
    struct TranslationUnit
    {
        Clang& Api;
        void* Handle;
        TranslationUnit(Clang& api, const Text& path, const Array<Text>& flags, Json* diagnostics = nullptr)
            : Api(api), Handle(api.Parse(path, flags, diagnostics))
        {
        }
        ~TranslationUnit()
        {
            if (Handle)
                Api.disposeTranslationUnit(Handle);
        }
        TranslationUnit(const TranslationUnit&) = delete;
    };
    inline bool RecordKind(const Text& k)
    {
        return Eq(k, "StructDecl") || Eq(k, "ClassDecl") || Eq(k, "UnionDecl") || Eq(k, "ClassTemplate") ||
               Eq(k, "ClassTemplatePartialSpecialization");
    }
    inline Text CppName(Text name)
    {
        const char* prefixes[] = {"struct ", "class ", "enum ", "union "};
        for (const char* prefix : prefixes)
            if (Starts(name, prefix))
                return name.Substring(strlen(prefix));
        return name;
    }
} // namespace ReflectTool