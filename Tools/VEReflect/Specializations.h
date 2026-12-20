#pragma once
#include "Scanner.h"
namespace ReflectTool
{
    inline void Instantiate(
        Scanner& scan, const Array<Text>& requested, const Text& umbrella, const Text& path, const Array<Text>& flags)
    {
        if (!requested.Count())
            return;
        struct Plan
        {
            Text Alias, Native, Requested;
        };
        Array<Plan> plans;
        Text text("// Compiler-resolved concrete specializations.\n#include ");
        text.Append(Quote(umbrella));
        text.Append("\n");
        for (size_t n = 0; n < requested.Count(); ++n)
        {
            Text name = requested[n];
            for (size_t k = 0; k < name.Length(); ++k)
                if (!((name[k] >= 'A' && name[k] <= 'Z') || (name[k] >= 'a' && name[k] <= 'z') ||
                      (name[k] >= '0' && name[k] <= '9') || strchr("_:<>, *&", name[k])))
                    throw Text("Invalid concrete C++ type: ") + name;
            size_t alias = Find(scan.Types, "name", name);
            if (alias != SIZE_MAX && Eq(scan.Types.Items[alias].S("kind"), "Alias"))
                name = scan.Types.Items[alias]["underlying"].S("canonical");
            Text primary = name;
            const char* angle = strchr(name.CStr(), '<');
            if (angle)
                primary = Trim(name.Substring(0, size_t(angle - name.CStr())));
            CXCursor record{};
            for (const auto& item : scan.Records)
                if (item.Name.Equals(primary))
                    record = item.Cursor;
            if (!record.kind)
                throw Text("Native type definition is outside reflection roots: ") + primary;
            Text local = "__VEReflectType" + Num(n);
            text.Append("using " + local + "=::" + name + ";\n");
            Array<Text> methods;
            auto children = scan.C.Children(record);
            for (CXCursor child : children)
            {
                Text kind = scan.C.Kind(child), method = scan.C.Name(child);
                if (!One(kind, "CXXMethod|FunctionTemplate|ConversionFunction"))
                    continue;
                bool done = false;
                for (const auto& previous : methods)
                    if (previous.Equals(method))
                        done = true;
                if (done)
                    continue;
                methods.Add(method);
                size_t candidates = 0;
                bool ordinary = false;
                for (CXCursor other : children)
                    if (scan.C.Name(other).Equals(method) &&
                        One(scan.C.Kind(other), "CXXMethod|FunctionTemplate|ConversionFunction"))
                    {
                        ++candidates;
                        ordinary = Eq(scan.C.Kind(other), "CXXMethod") && scan.Accessible(other);
                    }
                if (candidates != 1 || !ordinary)
                {
                    scan.Notes.Add(
                        Json::Str("Concrete " + name + "::" + method +
                                  ": overloaded/member-template discovery requires an explicit concrete signature"));
                    continue;
                }
                if (Starts(method, "operator") && !Eq(method, "operator()"))
                    continue;
                text.Append("auto __VEReflectMember" + Num(n) + "_" + Num(methods.Count()) + "=&" + local +
                            "::" + method + ";\n");
            }
            plans.Add(Plan{local, name, requested[n]});
        }
        Write(path, text);
        TranslationUnit probe(scan.C, path, flags);
        void* previous = scan.TU;
        scan.TU = probe.Handle;
        try
        {
            const auto references = [&](auto&& self, CXCursor cursor) -> void
            {
                if (Eq(scan.C.Kind(cursor), "DeclRefExpr"))
                {
                    CXCursor target = scan.C.getCursorReferenced(cursor);
                    if (Eq(scan.C.Kind(target), "CXXMethod"))
                        scan.Function(target);
                }
                for (CXCursor child : scan.C.Children(cursor))
                    self(self, child);
            };
            for (CXCursor cursor : scan.C.Children(scan.C.getTranslationUnitCursor(probe.Handle)))
            {
                if (!Absolute(scan.C.At(cursor).S("file")).Equals(Absolute(path)))
                    continue;
                Text kind = scan.C.Kind(cursor), name = scan.C.Name(cursor);
                if (Eq(kind, "TypeAliasDecl"))
                {
                    for (const auto& plan : plans)
                        if (name.Equals(plan.Alias))
                        {
                            CXType concrete = scan.C.getCanonicalType(scan.C.getCursorType(cursor));
                            CXCursor declaration = scan.C.getTypeDeclaration(concrete);
                            Json ref = scan.Ref(concrete);
                            if (ref.I("size") <= 0)
                                throw Text("Native type has no concrete layout: ") + plan.Native;
                            Text cpp = scan.Qualified(declaration);
                            Json record =
                                scan.EmptyType(cpp, Text("ClassDecl"), Text("Record"), scan.C.At(declaration));
                            record["cpp_namespace"] = Json::Str(scan.Namespace(declaration));
                            record["size"] = ref["size"];
                            record["alignment"] = ref["alignment"];
                            record["accessible"] = Json::Bool(scan.Accessible(declaration));
                            if (!strchr(plan.Requested.CStr(), '<') && Ident(plan.Requested))
                                record["script_alias"] = Json::Str(plan.Requested);
                            // Anonymous unions/structs promote their named fields into the owning record.
                            // Query the concrete type so template field types and offsets are substituted.
                            const auto fields = [&](auto&& self, CXType type, int64_t base, size_t depth) -> void
                            {
                                if (depth > 16)
                                    throw Text("Anonymous native field nesting exceeds limit: ") + cpp;
                                for (CXCursor field : scan.C.Fields(type))
                                {
                                    Json member = scan.Variable(field);
                                    Text fieldName = member.S("name");
                                    const int64_t offset = member.I("offset");
                                    if (fieldName.IsEmpty() || strstr(fieldName.CStr(), "(anonymous") ||
                                        strstr(fieldName.CStr(), "(unnamed"))
                                    {
                                        if (offset >= 0 && member.B("accessible"))
                                            self(self,
                                                 scan.C.getCanonicalType(scan.C.getCursorType(field)),
                                                 base + offset,
                                                 depth + 1);
                                    }
                                    else
                                    {
                                        member["qualified"] = Json::Str(cpp + "::" + fieldName);
                                        if (offset >= 0)
                                            member["offset"] = Json::Int(base + offset);
                                        record["fields"].Add(member);
                                    }
                                }
                            };
                            fields(fields, concrete, 0, 0);
                            scan.PutType(record);
                        }
                }
                else if (Eq(kind, "VarDecl") && Starts(name, "__VEReflectMember"))
                    references(references, cursor);
            }
        }
        catch (...)
        {
            scan.TU = previous;
            throw;
        }
        scan.TU = previous;
    }
} // namespace ReflectTool