#pragma once
#include "Scanner.h"
namespace ReflectTool
{
    // Field discovery is reflection driven. No Window-specific names or host callbacks.
    inline Json CallbackRef(const Text& name, size_t pointerSize)
    {
        Json r = Json::Obj();
        r["spelling"] = Json::Str(name);
        r["canonical"] = Json::Str(name);
        r["size"] = Json::Int(Eq(name, "void") ? 0 : Eq(name, "float") ? 4 : pointerSize);
        r["alignment"] = Json::Int(Eq(name, "void") ? 1 : Eq(name, "float") ? 4 : pointerSize);
        r["layers"] = Json::Arr();
        Json l = Json::Obj();
        l["kind"] = Json::Str(Eq(name, "void") ? Text("Void") : Eq(name, "void *") ? Text("Pointer") : Text("Float"));
        l["qualifiers"] = Json::Int(0);
        l["count"] = Json::Int(-1);
        r["layers"].Add(l);
        if (Eq(name, "void *"))
        {
            l["kind"] = Json::Str(Text("Void"));
            r["layers"].Add(l);
        }
        return r;
    }
    inline void DiscoverDelegateBindings(Json& data)
    {
        for (const auto& record : data["types"].Items)
            if (record.B("accessible"))
                for (const auto& field : record["fields"].Items)
                {
                    if (field.I("access") != 1 || field.I("flags") & V::Static)
                        continue;
                    Text type = field["type"].S("canonical");
                    if (!Starts(type, "Delegate<") || !Ends(type, ">"))
                        continue;
                    Text args = Trim(type.Substring(9, type.Length() - 10));
                    if (!args.IsEmpty() && !Eq(args, "float"))
                        continue;
                    Json f = Json::Obj();
                    f["name"] = Json::Str("Bind" + field.S("name"));
                    f["qualified"] = Json::Str(record.S("name") + "::" + f.S("name"));
                    f["signature"] = Json::Str(f.S("qualified") + "(void *) -> void [cc=1]");
                    bool exists = false;
                    for (const auto& old : data["functions"].Items)
                        if (old.S("signature").Equals(f.S("signature")))
                            exists = true;
                    if (exists)
                        continue;
                    f["native_type"] = Json::Str(Text("generated delegate binding"));
                    f["owner"] = record["name"];
                    f["scope"] = record["name"];
                    f["cpp_namespace"] = record["cpp_namespace"];
                    f["kind"] = Json::Str(Text("CXXMethod"));
                    f["flags"] = Json::Int(V::DelegateBinding);
                    f["access"] = Json::Int(1);
                    f["cc"] = Json::Int(1);
                    f["ref"] = Json::Int(0);
                    f["reason"] = Json::Str(Text(""));
                    f["source"] = field["source"];
                    f["result"] = CallbackRef(Text("void"), size_t(data.I("pointer_bits") / 8));
                    f["params"] = Json::Arr();
                    Json p = Json::Obj();
                    p["name"] = Json::Str(Text("callback"));
                    p["type"] = CallbackRef(Text("void *"), size_t(data.I("pointer_bits") / 8));
                    p["default"] = Json::Str(Text(""));
                    f["params"].Add(p);
                    f["delegate_field"] = field["name"];
                    f["callback_types"] = Json::Arr();
                    if (!args.IsEmpty())
                        f["callback_types"].Add(Json::Str(args));
                    data["functions"].Add(f);
                }
    }
    inline Text CallbackAttribute(const Json& f)
    {
        return f.Has("delegate_field") ? "[NativeCallback(" + Quote(JoinValues(f["callback_types"], ",")) + ")]\n"
                                       : Text();
    }
} // namespace ReflectTool
