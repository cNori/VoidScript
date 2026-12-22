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
                    if (field.I("access") != 1)
                        continue;
                    if (!field.Has("callback_params")) continue;
                    const auto& callbackParams = field["callback_params"];
                    Array<Text> cppTypes;
                    for (const auto& parameter : callbackParams.Items) cppTypes.Add(parameter.S("canonical"));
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
                    f["flags"] = Json::Int(V::DelegateBinding | (field.I("flags") & V::Static));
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
                    for (const auto& type : cppTypes) f["callback_types"].Add(Json::Str(type));
                    f["callback_params"] = callbackParams;
                    data["functions"].Add(f);
                    // The field's callable face is an event; binding remains an
                    // explicit operation on the actual native multicast delegate.
                    Json invoke = f;
                    invoke["name"] = field["name"]; invoke["qualified"] = field["qualified"];
                    invoke["signature"] = Json::Str(field.S("qualified") + "(" + Join(cppTypes,",") + ") -> void [cc=1] [delegate-invoke]");
                    invoke["flags"] = Json::Int(V::DelegateEvent | (field.I("flags") & V::Static));
                    invoke["delegate_event"] = Json::Bool(true);
                    invoke["params"] = Json::Arr();
                    for (size_t n = 0; n < callbackParams.Items.Count(); ++n)
                    {
                        Json param = Json::Obj(); param["name"] = Json::Str("arg"+Num(n));
                        param["type"] = callbackParams.Items[n]; param["default"] = Json::Str(Text());
                        invoke["params"].Add(param);
                    }
                    data["functions"].Add(invoke);
                }
    }
} // namespace ReflectTool
