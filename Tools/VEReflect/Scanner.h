#pragma once
#include "ClangApi.h"
#include "../../Source/VE_Reflect/VE_Reflect.h"
namespace ReflectTool
{
    namespace V = VE_Reflect;
    inline bool One(const Text& value, const char* options)
    {
        const char* start = options;
        for (const char* p = options;; ++p)
            if (*p == '|' || !*p)
            {
                if (value.Length() == size_t(p - start) && !strncmp(value.CStr(), start, size_t(p - start)))
                    return true;
                if (!*p)
                    return false;
                start = p + 1;
            }
    }
    inline Text JoinValues(const Json& a, const char* delimiter)
    {
        Array<Text> values;
        for (const auto& item : a.Items)
            values.Add(item.Value);
        return Join(values, delimiter);
    }
    struct Scanner
    {
        Clang& C;
        void* TU;
        Array<Text> Roots;
        Json Types = Json::Arr(), Functions = Json::Arr(), Notes = Json::Arr();
        struct Record
        {
            Text Name;
            CXCursor Cursor;
        };
        Array<Record> Records;
        Array<Text> Dependencies;
        Scanner(Clang& c, void* tu, const Array<Text>& roots) : C(c), TU(tu), Roots(roots) {}
        bool Included(CXCursor cursor)
        {
            Text file = C.At(cursor).S("file");
            if (file.IsEmpty())
                return false;
            file = Absolute(file);
            for (const auto& root : Roots)
                if (file.Equals(root) || (Directory(root) && Starts(file, (root + "/").CStr())))
                    return true;
            return false;
        }
        bool Accessible(CXCursor c)
        {
            for (size_t n = 0; c.kind && n < 256; ++n)
            {
                Text kind = C.Kind(c);
                if (Eq(kind, "TranslationUnit"))
                    break;
                if (c.kind >= 70 && c.kind <= 73)
                    break;
                unsigned access = C.getCXXAccessSpecifier(c);
                if (access == 2 || access == 3)
                    return false;
                CXCursor parent = C.getCursorSemanticParent(c);
                if (!memcmp(&c, &parent, sizeof(c)))
                    break;
                c = parent;
            }
            return true;
        }
        Text Qualified(CXCursor c)
        {
            Array<Text> names;
            for (size_t n = 0; c.kind && n < 256; ++n)
            {
                Text kind = C.Kind(c);
                if (Eq(kind, "TranslationUnit"))
                    break;
                Text name = C.Name(c);
                Text type = CppName(C.Spelling(C.getCursorType(c)));
                if (RecordKind(kind) && strchr(type.CStr(), '<'))
                {
                    Text suffix;
                    for (size_t i = names.Count(); i > 0; --i)
                    {
                        suffix.Append("::");
                        suffix.Append(names[i - 1]);
                    }
                    return type + suffix;
                }
                if (!name.IsEmpty())
                    names.Add(name);
                else if (Eq(kind, "Namespace"))
                    names.Add(Text("(anonymous@") + C.At(c).S("file") + ":" + Num(C.At(c).I("line")) + ")");
                CXCursor parent = C.getCursorSemanticParent(c);
                if (!memcmp(&c, &parent, sizeof(c)))
                    break;
                c = parent;
            }
            Text result;
            for (size_t n = names.Count(); n > 0; --n)
            {
                if (!result.IsEmpty())
                    result.Append("::");
                result.Append(names[n - 1]);
            }
            return result;
        }
        Text Namespace(CXCursor c)
        {
            Array<Text> names;
            for (size_t n = 0; c.kind && n < 256; ++n)
            {
                Text kind = C.Kind(c);
                if (Eq(kind, "TranslationUnit"))
                    break;
                if (Eq(kind, "Namespace") && !C.Name(c).IsEmpty())
                    names.Add(C.Name(c));
                CXCursor parent = C.getCursorSemanticParent(c);
                if (!memcmp(&c, &parent, sizeof(c)))
                    break;
                c = parent;
            }
            Text result;
            for (size_t n = names.Count(); n > 0; --n)
            {
                if (!result.IsEmpty())
                    result.Append("::");
                result.Append(names[n - 1]);
            }
            return result;
        }
        // Include enum signature dependencies even when their headers are outside the scan roots.
        void ReferencedEnum(CXCursor declaration)
        {
            if (!Eq(C.Kind(declaration), "EnumDecl"))
                return;
            CXCursor definition = C.isCursorDefinition(declaration) ? declaration : C.getCursorDefinition(declaration);
            if (!C.isCursorDefinition(definition) || !Accessible(definition) || C.Name(definition).IsEmpty())
                return;
            Text name = Qualified(definition);
            if (Find(Types, "name", name) != SIZE_MAX)
                return;
            CXType type = C.getCursorType(definition);
            Json item = EmptyType(name, Text("EnumDecl"), Text("Enum"), C.At(definition));
            item["cpp_namespace"] = Json::Str(Namespace(definition));
            item["flags"] = Json::Int(C.EnumDecl_isScoped(definition) ? V::ScopedEnum : 0);
            item["size"] = Json::Int(C.Type_getSizeOf(type));
            item["alignment"] = Json::Int(C.Type_getAlignOf(type));
            item["underlying"] = Ref(C.getEnumDeclIntegerType(definition));
            for (CXCursor member : C.Children(definition))
                if (Eq(C.Kind(member), "EnumConstantDecl"))
                {
                    Json value = Json::Obj();
                    value["name"] = Json::Str(C.Name(member));
                    value["bits"] = Json::UInt(C.getEnumConstantDeclUnsignedValue(member));
                    value["source"] = C.At(member);
                    item["values"].Add(value);
                }
            PutType(item);
        }
        Json Ref(CXType type)
        {
            CXType canonical = C.getCanonicalType(type), current = canonical;
            Json layers = Json::Arr();
            for (size_t depth = 0; depth < 128; ++depth)
            {
                Text kind = C.TypeKind(current), category;
                if (Eq(kind, "Void"))
                    category = Text("Void");
                else if (Eq(kind, "Bool"))
                    category = Text("Boolean");
                else if (One(kind, "Pointer|BlockPointer"))
                    category = Text("Pointer");
                else if (Eq(kind, "MemberPointer"))
                    category = Text("MemberPointer");
                else if (One(kind, "LValueReference|RValueReference"))
                    category = kind;
                else if (One(kind, "ConstantArray|IncompleteArray"))
                    category = Text("Array");
                else if (One(kind, "Record|Enum"))
                    category = kind;
                else if (One(kind, "FunctionProto|FunctionNoProto"))
                    category = Text("Function");
                else if (One(kind, "Float|Double|LongDouble|Half|Float16"))
                    category = Text("Float");
                else if (One(kind, "Char_U|UChar|Char16|Char32|UShort|UInt|ULong|ULongLong|UInt128"))
                    category = Text("Unsigned");
                else if (One(kind, "Char_S|SChar|WChar|Short|Int|Long|LongLong|Int128"))
                    category = Text("Signed");
                else
                    category = Text("Unknown");
                Json layer = Json::Obj();
                layer["kind"] = Json::Str(category);
                layer["qualifiers"] =
                    Json::Int((C.isConstQualifiedType(current) ? 1 : 0) | (C.isVolatileQualifiedType(current) ? 2 : 0) |
                              (C.isRestrictQualifiedType(current) ? 4 : 0));
                layer["count"] = Json::Int(Eq(category, "Array") ? C.getArraySize(current) : -1);
                layers.Add(layer);
                if (One(category, "Pointer|LValueReference|RValueReference"))
                    current = C.getCanonicalType(C.getPointeeType(current));
                else if (Eq(category, "Array"))
                    current = C.getCanonicalType(C.getArrayElementType(current));
                else
                    break;
            }
            Json out = Json::Obj();
            out["spelling"] = Json::Str(C.Spelling(type));
            out["canonical"] = Json::Str(C.Spelling(canonical));
            bool isVoid = layers.Items.Count() && Eq(layers.Items[0].S("kind"), "Void");
            out["size"] = Json::Int(isVoid ? 0 : C.Type_getSizeOf(canonical));
            out["alignment"] = Json::Int(isVoid ? 1 : C.Type_getAlignOf(canonical));
            out["layers"] = layers;
            out["pod"] = Json::Bool(C.isPODType(canonical) != 0);
            CXCursor declaration = C.getTypeDeclaration(current);
            ReferencedEnum(declaration);
            out["accessible"] = Json::Bool(!declaration.kind || Accessible(declaration));
            return out;
        }
        Json Variable(CXCursor cursor, bool isStatic = false)
        {
            bool bits = C.Cursor_isBitField(cursor) != 0;
            Json out = Json::Obj();
            const Text name = C.Name(cursor);
            const bool named = !name.IsEmpty() && !strstr(name.CStr(), "(anonymous ") && !strstr(name.CStr(), "(unnamed ");
            out["name"] = Json::Str(named ? name : Text());
            out["qualified"] = Json::Str(Qualified(cursor));
            out["type"] = Ref(C.getCursorType(cursor));
            out["access"] = Json::Int(C.getCXXAccessSpecifier(cursor));
            out["flags"] = Json::Int((isStatic ? V::Static : 0) | (bits ? V::BitField : 0) |
                                     (C.CXXField_isMutable && C.CXXField_isMutable(cursor) ? V::Mutable : 0));
            out["offset"] = Json::Int(isStatic ? -1 : C.Cursor_getOffsetOfField(cursor));
            out["width"] = Json::Int(bits ? C.getFieldDeclBitWidth(cursor) : -1);
            out["accessible"] = Json::Bool(Accessible(cursor) && named);
            out["source"] = C.At(cursor);
            if (!named)
                out["qualified"] = Json::Str(Qualified(cursor) + "::<unnamed-field@" +
                    Num(out["source"].I("line")) + ":" + Num(out["source"].I("column")) + ">");
            out["tokens"] = C.Tokens(TU, cursor);
            CXType canonical = C.getCanonicalType(C.getCursorType(cursor));
            Text spelling = CppName(C.Spelling(canonical));
            const char* angle = strchr(spelling.CStr(), '<');
            Text primary = angle ? spelling.Substring(0,size_t(angle-spelling.CStr())) : Text();
            const char* scope = strrchr(primary.CStr(), ':');
            if (Eq(scope ? Text(scope+1) : primary,"Delegate"))
            {
                int count = C.Type_getNumTemplateArguments(canonical);
                if (count >= 0)
                {
                    out["callback_params"] = Json::Arr();
                    for (int n = 0; n < count; ++n)
                        out["callback_params"].Add(Ref(C.Type_getTemplateArgumentAsType(canonical,unsigned(n))));
                }
            }
            return out;
        }
        void AddFunction(Json item)
        {
            size_t old = Find(Functions, "signature", item.S("signature"));
            if (old == SIZE_MAX)
                Functions.Add(item);
            else
            {
                auto& params = item["params"];
                const auto& previous = Functions.Items[old]["params"];
                for (size_t n = 0; n < params.Items.Count() && n < previous.Items.Count(); ++n)
                    if (params.Items[n].S("default").IsEmpty())
                        params.Items[n]["default"] = previous.Items[n]["default"];
                Functions.Items[old] = item;
            }
        }
        void Function(CXCursor cursor)
        {
            Text kind = C.Kind(cursor);
            CXCursor owner = C.getCursorSemanticParent(cursor);
            Text ownerKind = C.Kind(owner), ownerName = RecordKind(ownerKind) ? Qualified(owner) : Text();
            Text scope = RecordKind(ownerKind) || Eq(ownerKind, "Namespace") ? Qualified(owner) : Text("::");
            CXType type = C.getCursorType(cursor);
            Json tokens = C.Tokens(TU, cursor);
            Text tokenText = JoinValues(tokens, " ");
            uint32_t flags = 0;
            if (RecordKind(ownerKind) && C.CXXMethod_isStatic(cursor))
                flags |= V::Static;
            if (RecordKind(ownerKind) && C.CXXMethod_isVirtual(cursor))
                flags |= V::Virtual;
            if (RecordKind(ownerKind) && C.CXXMethod_isPureVirtual(cursor))
                flags |= V::PureVirtual;
            if (C.CXXMethod_isConst(cursor))
                flags |= V::ConstMethod;
            Text spelling = C.Spelling(type);
            const char* close = strrchr(spelling.CStr(), ')');
            if (close && strstr(close, "volatile"))
                flags |= V::VolatileMethod;
            if (C.isFunctionTypeVariadic(type))
                flags |= V::Variadic;
            if ((C.CXXMethod_isDeleted && C.CXXMethod_isDeleted(cursor)) || strstr(tokenText.CStr(), "= delete"))
                flags |= V::Deleted;
            if (Ends(spelling, "noexcept") || Ends(spelling, "noexcept(true)"))
                flags |= V::Noexcept;
            if (C.getCursorLinkage(cursor) == 2)
                flags |= V::Internal;
            if (Eq(kind, "Constructor"))
            {
                if (C.CXXConstructor_isCopyConstructor && C.CXXConstructor_isCopyConstructor(cursor))
                    flags |= V::CopyConstructor;
                if (C.CXXConstructor_isMoveConstructor && C.CXXConstructor_isMoveConstructor(cursor))
                    flags |= V::MoveConstructor;
                if (C.CXXConstructor_isDefaultConstructor && C.CXXConstructor_isDefaultConstructor(cursor))
                    flags |= V::DefaultConstructor;
                if (C.CXXConstructor_isConvertingConstructor && C.CXXConstructor_isConvertingConstructor(cursor))
                    flags |= V::ConvertingConstructor;
            }
            if (C.CXXMethod_isDefaulted && C.CXXMethod_isDefaulted(cursor))
                flags |= V::Defaulted;
            Json result = Ref(Eq(kind, "Constructor") ? C.getCursorType(owner) : C.getCursorResultType(cursor)),
                 params = Json::Arr();
            Array<Text> signatureTypes;
            for (int n = 0; n < C.Cursor_getNumArguments(cursor); ++n)
            {
                CXCursor param = C.Cursor_getArgument(cursor, unsigned(n));
                Json p = Json::Obj();
                p["name"] = Json::Str(C.Name(param));
                p["type"] = Ref(C.getCursorType(param));
                Json raw = C.Tokens(TU, param);
                Text def;
                bool capture = false;
                for (const auto& token : raw.Items)
                {
                    if (capture)
                    {
                        if (!def.IsEmpty())
                            def.Append(" ");
                        def.Append(token.Value);
                    }
                    if (Eq(token.Value, "="))
                        capture = true;
                }
                p["default"] = Json::Str(def);
                signatureTypes.Add(p["type"].S("canonical"));
                params.Add(p);
            }
            unsigned ref = C.Type_getCXXRefQualifier(type), cc = C.getFunctionTypeCallingConv(type);
            Text signature = Qualified(cursor) + "(" + Join(signatureTypes, ",") + ")";
            if (flags & V::ConstMethod)
                signature.Append(" const");
            if (flags & V::VolatileMethod)
                signature.Append(" volatile");
            if (ref == 1)
                signature.Append(" &");
            if (ref == 2)
                signature.Append(" &&");
            signature.Append(" -> ");
            signature.Append(result.S("canonical"));
            signature.Append(" [cc=");
            signature.Append(Num(cc));
            signature.Append("]");
            Text reason;
            if (!Accessible(cursor))
                reason = Text("C++ access is not public; explicit friend/adapter bridge required");
            else if (Eq(kind, "FunctionTemplate") || One(ownerKind, "ClassTemplate|ClassTemplatePartialSpecialization"))
                reason = Text("Dependent template needs a concrete specialization");
            else if (flags & V::Deleted)
                reason = Text("Deleted function");
            else if (flags & V::Variadic)
                reason = Text("Variadic function needs an explicit bridge");
            else if (flags & V::Internal)
                reason = Text("Internal linkage is translation-unit local");
            else if (cc != 0 && cc != 1 && cc != 4 && cc != 10 && cc != 11)
                reason = Text("Calling convention requires an explicit bridge");
            else if (Eq(kind, "Constructor") && C.CXXRecord_isAbstract(owner))
                reason = Text("Abstract class cannot be constructed");
            if (reason.IsEmpty())
                for (size_t n = 0; n < params.Items.Count() + (Eq(kind, "Constructor") ? 0 : 1); ++n)
                {
                    const Json& value = n < params.Items.Count() ? params.Items[n]["type"] : result;
                    Text category = value["layers"].Items[0].S("kind");
                    if (!value.B("accessible"))
                    {
                        reason = Text("Signature contains an inaccessible C++ type");
                        break;
                    }
                    if (One(category, "Unknown|Array|Function") ||
                        (!One(category, "Void|Pointer|MemberPointer|LValueReference|RValueReference") &&
                         value.I("size") < 0))
                    {
                        reason = Text("Dependent/incomplete by-value signature");
                        break;
                    }
                    if (Eq(category, "Record") && !value.B("pod"))
                    {
                        reason = Text("Non-POD by-value signature needs an explicit bridge");
                        break;
                    }
                }
            if (Eq(kind, "FunctionTemplate"))
                signature.Append(Text(" [template=") + tokenText + "]");
            Json item = Json::Obj();
            item["name"] = Json::Str(C.Name(cursor));
            item["qualified"] = Json::Str(Qualified(cursor));
            item["signature"] = Json::Str(signature);
            item["native_type"] = Json::Str(spelling);
            item["owner"] = Json::Str(ownerName);
            item["scope"] = Json::Str(scope);
            item["cpp_namespace"] = Json::Str(Namespace(cursor));
            item["kind"] = Json::Str(kind);
            item["flags"] = Json::Int(flags);
            item["access"] = Json::Int(C.getCXXAccessSpecifier(cursor));
            item["result"] = result;
            item["params"] = params;
            item["cc"] = Json::Int(cc);
            item["ref"] = Json::Int(ref);
            item["reason"] = Json::Str(reason);
            item["source"] = C.At(cursor);
            AddFunction(item);
        }
        void FunctionPointer(CXCursor cursor, bool isStatic = false)
        {
            CXType pointer = C.getCanonicalType(C.getCursorType(cursor));
            if (!Eq(C.TypeKind(pointer), "Pointer")) return;
            CXType type = C.getPointeeType(pointer);
            Text category = C.TypeKind(type);
            if (!One(category, "FunctionProto|FunctionNoProto")) return;
            CXCursor parent = C.getCursorSemanticParent(cursor);
            Text owner = RecordKind(C.Kind(parent)) ? Qualified(parent) : Text();
            Json item = Json::Obj(), params = Json::Arr();
            Array<Text> types;
            int count = C.getNumArgTypes(type);
            for (int n = 0; n < count; ++n)
            {
                Json p = Json::Obj();
                p["name"] = Json::Str("arg" + Num(n));
                p["type"] = Ref(C.getArgType(type, unsigned(n)));
                p["default"] = Json::Str(Text());
                types.Add(p["type"].S("canonical"));
                params.Add(p);
            }
            Json result = Ref(C.getResultType(type));
            unsigned cc = C.getFunctionTypeCallingConv(type);
            Text reason;
            if (!Accessible(cursor)) reason = Text("C++ access is not public; explicit friend/adapter bridge required");
            else if (count < 0 || C.isFunctionTypeVariadic(type)) reason = Text("Unprototyped/variadic function pointer needs an explicit bridge");
            else if (cc != 0 && cc != 1 && cc != 4 && cc != 10 && cc != 11) reason = Text("Calling convention requires an explicit bridge");
            else if (One(C.Kind(parent), "ClassTemplate|ClassTemplatePartialSpecialization")) reason = Text("Dependent template needs a concrete specialization");
            if (reason.IsEmpty())
                for (size_t n = 0; n <= params.Items.Count(); ++n)
                {
                    const auto& value = n < params.Items.Count() ? params.Items[n]["type"] : result;
                    if (!value.B("accessible") || (Eq(value["layers"].Items[0].S("kind"), "Record") && !value.B("pod")))
                    { reason = Text("Function pointer signature needs an explicit bridge"); break; }
                }
            item["name"] = Json::Str(C.Name(cursor));
            item["qualified"] = Json::Str(Qualified(cursor));
            item["signature"] = Json::Str(Qualified(cursor) + "(" + Join(types, ",") + ") -> " + result.S("canonical") + " [cc=" + Num(cc) + "]");
            item["native_type"] = Json::Str(C.Spelling(pointer));
            item["owner"] = Json::Str(owner);
            item["scope"] = Json::Str(owner.IsEmpty() ? Namespace(cursor) : owner);
            item["cpp_namespace"] = Json::Str(Namespace(cursor));
            item["kind"] = Json::Str(Text(owner.IsEmpty() ? "FunctionDecl" : "CXXMethod"));
            item["flags"] = Json::Int(isStatic ? V::Static : 0);
            item["access"] = Json::Int(owner.IsEmpty() ? 1 : C.getCXXAccessSpecifier(cursor));
            item["cc"] = Json::Int(cc); item["ref"] = Json::Int(0);
            item["result"] = result; item["params"] = params;
            item["reason"] = Json::Str(reason); item["source"] = C.At(cursor);
            item["function_pointer"] = Json::Bool(true);
            AddFunction(item);
        }
        Json EmptyType(const Text& name, const Text& declaration, const Text& kind, const Json& location)
        {
            Json out = Json::Obj();
            out["name"] = Json::Str(name);
            out["declaration"] = Json::Str(declaration);
            out["kind"] = Json::Str(kind);
            out["flags"] = Json::Int(0);
            out["size"] = Json::Int(0);
            out["alignment"] = Json::Int(0);
            out["fields"] = Json::Arr();
            out["bases"] = Json::Arr();
            out["values"] = Json::Arr();
            out["source"] = location;
            out["accessible"] = Json::Bool(!strstr(name.CStr(), "(anonymous@"));
            return out;
        }
        void PutType(Json type)
        {
            size_t n = Find(Types, "name", type.S("name"));
            if (n == SIZE_MAX)
                Types.Add(type);
            else
                Types.Items[n] = type;
        }
        Array<CXCursor> PhysicalFields(CXType type)
        {
            Array<CXCursor> fields;
            C.Type_visitFields(type, [](CXCursor field, void* context) -> unsigned
            {
                static_cast<Array<CXCursor>*>(context)->Add(field);
                return 1;
            }, &fields);
            return fields;
        }
        void AddMissingPhysicalFields(Json& record, CXType type)
        {
            for (const auto& cursor : PhysicalFields(type))
            {
                const auto location = C.At(cursor);
                const auto offset = C.Cursor_getOffsetOfField(cursor);
                const auto name = C.Name(cursor);
                bool seen = false;
                for (const auto& existing : record["fields"].Items)
                    if (!(existing.I("flags") & V::Static) && existing.I("offset") == offset &&
                        existing["source"].I("line") == location.I("line") &&
                        existing["source"].I("column") == location.I("column") &&
                        existing["source"].S("file").Equals(location.S("file")) &&
                        (existing.S("name").Equals(name) || (existing.S("name").IsEmpty() &&
                            (strstr(name.CStr(), "(anonymous ") || strstr(name.CStr(), "(unnamed ")))))
                    {
                        seen = true;
                        break;
                    }
                if (!seen)
                    record["fields"].Add(Variable(cursor));
            }
        }
        // Keep layout records for by-value fields and bases from included
        // headers. Do not turn those dependencies into additional API roots.
        void CaptureLayoutDependencies()
        {
            Array<CXType> pending;
            const auto collect = [&](CXCursor record, CXType type)
            {
                for (const auto& field : PhysicalFields(type))
                    pending.Add(C.getCursorType(field));
                for (const auto& member : C.Children(record))
                    if (One(C.Kind(member), "CXXBaseSpecifier|VarDecl"))
                        pending.Add(C.getCursorType(member));
            };
            for (const auto& record : Records)
                collect(record.Cursor, C.getCursorType(record.Cursor));
            for (size_t next = 0; next < pending.Count(); ++next)
            {
                auto type = C.getCanonicalType(pending[next]);
                while (Eq(C.TypeKind(type), "ConstantArray"))
                    type = C.getCanonicalType(C.getArrayElementType(type));
                if (!Eq(C.TypeKind(type), "Record") || C.Type_getSizeOf(type) < 0)
                    continue;
                auto cursor = C.getTypeDeclaration(type);
                if (!C.isCursorDefinition(cursor))
                    cursor = C.getCursorDefinition(cursor);
                if (!C.isCursorDefinition(cursor))
                    continue;
                Text name = Trim(C.Spelling(type));
                if (Starts(name, "const "))
                    name = name.Substring(6);
                if (Starts(name, "volatile "))
                    name = name.Substring(9);
                name = CppName(name);
                if (name.IsEmpty() || Find(Types, "name", name) != SIZE_MAX)
                    continue;
                auto record = EmptyType(name, C.Kind(cursor), Text("Record"), C.At(cursor));
                record["cpp_namespace"] = Json::Str(Namespace(cursor));
                record["size"] = Json::Int(C.Type_getSizeOf(type));
                record["alignment"] = Json::Int(C.Type_getAlignOf(type));
                record["accessible"] = Json::Bool(Accessible(cursor));
                record["bridge_reason"] = Json::Str(strstr(name.CStr(), "(anonymous ") || strstr(name.CStr(), "(unnamed ") ? Text("Anonymous native layout") : Text());
                AddMissingPhysicalFields(record, type);
                for (const auto& member : C.Children(cursor))
                    if (Eq(C.Kind(member), "CXXBaseSpecifier"))
                    {
                        Json base = Json::Obj();
                        const bool virtualBase = C.isVirtualBase(member) != 0;
                        base["name"] = Json::Str(CppName(C.Spelling(C.getCanonicalType(C.getCursorType(member)))));
                        base["access"] = Json::Int(C.getCXXAccessSpecifier(member));
                        base["virtual"] = Json::Bool(virtualBase);
                        base["offset"] = Json::Int(virtualBase || !C.getOffsetOfBase ? -1 : C.getOffsetOfBase(cursor, member));
                        base["accessible"] = Json::Bool(Accessible(member));
                        record["bases"].Add(base);
                    }
                PutType(record);
                collect(cursor, type);
            }
        }
        void Walk(CXCursor cursor)
        {
            for (CXCursor child : C.Children(cursor))
            {
                if (!Included(child))
                    continue;
                Text kind = C.Kind(child), name = Qualified(child);
                if (Eq(kind, "LinkageSpec"))
                    Walk(child);
                else if (Eq(kind, "Namespace"))
                {
                    if (Find(Types, "name", name) == SIZE_MAX)
                        PutType(EmptyType(name, kind, Text("Namespace"), C.At(child)));
                    Walk(child);
                }
                else if (RecordKind(kind) || Eq(kind, "EnumDecl"))
                {
                    if (!C.isCursorDefinition(child))
                        continue;
                    if (C.Name(child).IsEmpty() || strstr(name.CStr(), "(anonymous ") ||
                        strstr(name.CStr(), "(unnamed "))
                    {
                        Notes.Add(Json::Str(Text("Anonymous record not emitted: ") + C.At(child).Dump()));
                        continue;
                    }
                    Json ref = Ref(C.getCursorType(child));
                    Json item = EmptyType(name, kind, Text(Eq(kind, "EnumDecl") ? "Enum" : "Record"), C.At(child));
                    item["cpp_namespace"] = Json::Str(Namespace(child));
                    uint32_t flags = (RecordKind(kind) && C.CXXRecord_isAbstract(child) ? V::Abstract : 0) |
                                     (ref.I("size") < 0 ? V::Incomplete : 0);
                    if (Eq(kind, "EnumDecl") && C.EnumDecl_isScoped(child))
                        flags |= V::ScopedEnum;
                    item["flags"] = Json::Int(flags);
                    item["size"] = ref["size"];
                    item["alignment"] = ref["alignment"];
                    item["accessible"] = Json::Bool(Accessible(child) && !strstr(name.CStr(), "(anonymous@"));
                    if (Eq(kind, "EnumDecl"))
                        item["underlying"] = Ref(C.getEnumDeclIntegerType(child));
                    for (CXCursor member : C.Children(child))
                    {
                        Text mk = C.Kind(member);
                        if (One(mk, "TemplateTypeParameter|NonTypeTemplateParameter|TemplateTemplateParameter"))
                        {
                            Json p = Json::Obj();
                            p["name"] = Json::Str(C.Name(member));
                            p["kind"] = Json::Str(mk);
                            p["tokens"] = C.Tokens(TU, member);
                            p["pack"] = Json::Bool(strstr(JoinValues(p["tokens"], "").CStr(), "...") != nullptr);
                            if (!item.Has("template_parameters"))
                                item["template_parameters"] = Json::Arr();
                            item["template_parameters"].Add(p);
                        }
                        else if (Eq(mk, "FieldDecl"))
                        { item["fields"].Add(Variable(member)); FunctionPointer(member); }
                        else if (Eq(mk, "VarDecl"))
                        { item["fields"].Add(Variable(member, true)); FunctionPointer(member, true); }
                        else if (Eq(mk, "CXXBaseSpecifier"))
                        {
                            Json b = Json::Obj();
                            bool virt = C.isVirtualBase(member) != 0;
                            b["name"] = Json::Str(CppName(C.Spelling(C.getCanonicalType(C.getCursorType(member)))));
                            b["access"] = Json::Int(C.getCXXAccessSpecifier(member));
                            b["virtual"] = Json::Bool(virt);
                            b["offset"] = Json::Int(virt || !C.getOffsetOfBase ? -1 : C.getOffsetOfBase(child, member));
                            b["accessible"] = Json::Bool(Accessible(member));
                            item["bases"].Add(b);
                        }
                        else if (Eq(mk, "EnumConstantDecl"))
                        {
                            Json v = Json::Obj();
                            v["name"] = Json::Str(C.Name(member));
                            v["bits"] = Json::UInt(C.getEnumConstantDeclUnsignedValue(member));
                            v["source"] = C.At(member);
                            item["values"].Add(v);
                        }
                    }
                    if (RecordKind(kind))
                        AddMissingPhysicalFields(item, C.getCursorType(child));
                    PutType(item);
                    if (RecordKind(kind))
                    {
                        size_t existing = SIZE_MAX;
                        for (size_t n = 0; n < Records.Count(); ++n)
                            if (Records[n].Name.Equals(name))
                                existing = n;
                        if (existing == SIZE_MAX)
                            Records.Add(Record{name, child});
                        else
                            Records[existing].Cursor = child;
                    }
                    Walk(child);
                }
                else if (One(kind, "FunctionDecl|CXXMethod|Constructor|Destructor|ConversionFunction|FunctionTemplate"))
                    Function(child);
                else if (Eq(kind, "VarDecl"))
                {
                    CXCursor parent = C.getCursorSemanticParent(child);
                    Text pk = C.Kind(parent);
                    if (Eq(pk, "Namespace") || Eq(pk, "TranslationUnit"))
                    {
                        Text owner = Eq(pk, "Namespace") ? Qualified(parent) : Text("::");
                        size_t at = Find(Types, "name", owner);
                        if (at == SIZE_MAX)
                        {
                            PutType(EmptyType(owner, Text("Namespace"), Text("Namespace"), C.At(parent)));
                            at = Find(Types, "name", owner);
                        }
                        Json field = Variable(child, true);
                        FunctionPointer(child, true);
                        if (Find(Types.Items[at]["fields"], "qualified", field.S("qualified")) == SIZE_MAX)
                            Types.Items[at]["fields"].Add(field);
                    }
                }
                else if (One(kind, "TypedefDecl|TypeAliasDecl"))
                {
                    Json ref = Ref(C.getCursorType(child));
                    Json item = EmptyType(name, kind, Text("Alias"), C.At(child));
                    item["cpp_namespace"] = Json::Str(Namespace(child));
                    item["size"] = ref["size"];
                    item["alignment"] = ref["alignment"];
                    item["underlying"] = ref;
                    item["accessible"] = Json::Bool(Accessible(child));
                    PutType(item);
                }
            }
        }
        void CompleteStaticFieldTypes(const Text& umbrella, const Text& path, const Array<Text>& flags)
        {
            Text source = "#include " + Quote(umbrella) + "\n";
            size_t count = 0;
            for (const auto& owner : Types.Items)
                for (const auto& field : owner["fields"].Items)
                    if (owner.I("size") >= 0 && (field.I("flags") & V::Static) && field.B("accessible") &&
                        field["type"].I("size") < 0 && !field.S("name").IsEmpty())
                    {
                        source.Append("static_assert(sizeof(::" + field.S("qualified") +
                                      ")>0,\"Native field requires a complete type\");\n");
                        ++count;
                    }
            if (!count) return;
            Write(path, source);
            TranslationUnit probe(C, path, flags);
            Scanner complete(C, probe.Handle, Roots);
            complete.Walk(C.getTranslationUnitCursor(probe.Handle));
            complete.CaptureLayoutDependencies();
            for (const auto& type : complete.Types.Items) PutType(type);
            for (const auto& function : complete.Functions.Items) AddFunction(function);
            for (const auto& dependency : complete.Dependencies) AddUnique(Dependencies, dependency);
        }
        void Lifecycle(const Text& umbrella, const Text& path, const Array<Text>& flags)
        {
            struct Plan
            {
                size_t Record;
                Text Name;
                uint32_t Flag;
            };
            Array<Plan> plans;
            Text text("// Compiler-proven accessible native lifecycle.\n#include ");
            text.Append(Quote(umbrella));
            text.Append("\n");
            const char* names[] = {"defaultConstructible", "copyConstructible", "moveConstructible", "destructible"};
            const uint32_t bits[] = {
                V::DefaultConstructible, V::CopyConstructible, V::MoveConstructible, V::Destructible};
            for (size_t n = 0; n < Types.Items.Count(); ++n)
            {
                const auto& record = Types.Items[n];
                if (!Eq(record.S("kind"), "Record") || !record.B("accessible") || record.I("size") <= 0 ||
                    !record.S("bridge_reason").IsEmpty() ||
                    One(record.S("declaration"), "ClassTemplate|ClassTemplatePartialSpecialization"))
                    continue;
                Text t = "::" + record.S("name");
                Text expr[] = {Text("__is_constructible(") + t + ")",
                               Text("__is_constructible(") + t + ",const " + t + "&)",
                               Text("__is_constructible(") + t + "," + t + "&&)",
                               Text("__is_destructible(") + t + ")"};
                for (size_t k = 0; k < 4; ++k)
                {
                    Text var = "__VELifecycle_" + Num(plans.Count());
                    text.Append("constexpr bool " + var + "=" + expr[k] + ";\n");
                    plans.Add(Plan{n, Text(names[k]), bits[k]});
                }
            }
            Write(path, text);
            TranslationUnit probe(C, path, flags);
            for (CXCursor c : C.Children(C.getTranslationUnitCursor(probe.Handle)))
            {
                Text name = C.Name(c);
                if (!Starts(name, "__VELifecycle_"))
                    continue;
                size_t plan = size_t(strtoull(name.CStr() + 14, nullptr, 10));
                if (plan >= plans.Count())
                    throw Text("Invalid lifecycle probe index");
                void* value = C.Cursor_Evaluate(c);
                if (!value)
                    throw Text("Cannot evaluate lifecycle trait: ") + name;
                bool yes = C.EvalResult_getAsLongLong(value) != 0;
                C.EvalResult_dispose(value);
                auto& record = Types.Items[plans[plan].Record];
                if (!record.Has("lifecycle"))
                    record["lifecycle"] = Json::Obj();
                record["lifecycle"][plans[plan].Name.CStr()] = Json::Bool(yes);
                if (yes)
                    record["flags"] = Json::Int(record.I("flags") | plans[plan].Flag);
            }
            for (const auto& record : Types.Items)
            {
                if (!record["lifecycle"].B("destructible"))
                    continue;
                Text owner = record.S("name"), shortName = owner;
                const char* colon = strrchr(owner.CStr(), ':');
                if (colon)
                    shortName = Text(colon + 1);
                const char* angle = strchr(shortName.CStr(), '<');
                if (angle)
                    shortName = shortName.Substring(0, size_t(angle - shortName.CStr()));
                bool declared = false, copy = false, destroy = false;
                for (const auto& f : Functions.Items)
                    if (f.S("owner").Equals(owner))
                    {
                        if (Eq(f.S("kind"), "Constructor"))
                        {
                            declared = true;
                            if (f.I("flags") & V::CopyConstructor)
                                copy = true;
                        }
                        if (Eq(f.S("kind"), "Destructor"))
                            destroy = true;
                    }
                Json ref = Json::Obj();
                ref["spelling"] = Json::Str(owner);
                ref["canonical"] = Json::Str(owner);
                ref["size"] = record["size"];
                ref["alignment"] = record["alignment"];
                ref["layers"] = Json::Arr();
                Json layer = Json::Obj();
                layer["kind"] = Json::Str(Text("Record"));
                layer["qualifiers"] = Json::Int(0);
                layer["count"] = Json::Int(-1);
                ref["layers"].Add(layer);
                ref["pod"] = Json::Bool(false);
                ref["accessible"] = Json::Bool(true);
                const auto add = [&](const Text& name, Json params, Json result, uint32_t flag, const char* kind)
                {
                    Array<Text> types;
                    for (const auto& p : params.Items)
                        types.Add(p["type"].S("canonical"));
                    Json f = Json::Obj();
                    f["name"] = Json::Str(name);
                    f["qualified"] = Json::Str(owner + "::" + name);
                    f["signature"] = Json::Str(owner + "::" + name + "(" + Join(types, ",") + ") -> " +
                                               result.S("canonical") + " [cc=1]");
                    f["native_type"] = Json::Str(Text("compiler-supported implicit lifecycle"));
                    f["owner"] = Json::Str(owner);
                    f["scope"] = Json::Str(owner);
                    f["cpp_namespace"] = record["cpp_namespace"];
                    f["kind"] = Json::Str(Text(kind));
                    f["flags"] = Json::Int(flag | V::Implicit);
                    f["access"] = Json::Int(1);
                    f["result"] = result;
                    f["params"] = params;
                    f["cc"] = Json::Int(1);
                    f["ref"] = Json::Int(0);
                    f["reason"] = Json::Str(Text());
                    f["source"] = record["source"];
                    f["implicit"] = Json::Bool(true);
                    AddFunction(f);
                };
                if (!declared && record["lifecycle"].B("defaultConstructible"))
                    add(shortName, Json::Arr(), ref, V::DefaultConstructor, "Constructor");
                if (!copy && record["lifecycle"].B("copyConstructible"))
                {
                    Json arg = ref;
                    arg["spelling"] = Json::Str("const " + owner + " &");
                    arg["canonical"] = arg["spelling"];
                    arg["layers"].Items[0]["qualifiers"] = Json::Int(1);
                    Json outer = layer;
                    outer["kind"] = Json::Str(Text("LValueReference"));
                    Json layers = Json::Arr();
                    layers.Add(outer);
                    layers.Add(arg["layers"].Items[0]);
                    arg["layers"] = layers;
                    Json p = Json::Obj();
                    p["name"] = Json::Str(Text("source"));
                    p["type"] = arg;
                    p["default"] = Json::Str(Text());
                    Json params = Json::Arr();
                    params.Add(p);
                    add(shortName, params, ref, V::CopyConstructor, "Constructor");
                }
                if (!destroy)
                {
                    Json result = ref;
                    result["spelling"] = Json::Str(Text("void"));
                    result["canonical"] = result["spelling"];
                    result["size"] = Json::Int(0);
                    result["alignment"] = Json::Int(1);
                    result["layers"].Items[0]["kind"] = Json::Str(Text("Void"));
                    add("~" + shortName, Json::Arr(), result, 0, "Destructor");
                }
            }
        }
    };
} // namespace ReflectTool