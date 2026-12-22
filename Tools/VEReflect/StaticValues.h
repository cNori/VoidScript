#pragma once
#include "Scanner.h"
namespace ReflectTool
{
    // Active compiler metadata supplies both readonly qualification and type.
    inline void DiscoverStaticValues(Json& data)
    {
        for (auto& owner : data["types"].Items)
            if (Eq(owner.S("kind"),"Record") && owner.B("accessible") && owner.I("size") > 0)
                for (auto& field : owner["fields"].Items)
                {
                    const auto& type = field["type"];
                    if (!(field.I("flags") & V::Static) || field.I("access") != 1 ||
                        !field.S("bridge_reason").IsEmpty() || !owner.S("bridge_reason").IsEmpty() ||
                        !field.B("accessible") || !type["layers"].Items.Count() ||
                        !One(type["layers"].Items[0].S("kind"),"Boolean|Signed|Unsigned|Float|Record|Enum|Pointer") || type.I("size") <= 0) continue;
                    bool borrowed = Eq(type["layers"].Items[0].S("kind"),"Record") &&
                        !(type["layers"].Items[0].I("qualifiers") & 1);
                    if (Eq(type["layers"].Items[0].S("kind"),"Record") && !type.B("pod"))
                    {
                        Text name = type.S("canonical"); if (Starts(name,"const ")) name = name.Substring(6);
                        bool copyable = false;
                        for (const auto& record : data["types"].Items)
                            if (record.S("name").Equals(name) && record["lifecycle"].B("copyConstructible") && record["lifecycle"].B("destructible")) copyable = true;
                        borrowed = borrowed || !copyable;
                    }
                    Text qualified = field.S("qualified"), signature = qualified + "() -> ";
                    Json result = type;
                    Text canonical = result.S("canonical");
                    if (Starts(canonical,"const ")) canonical = canonical.Substring(6);
                    result["canonical"] = result["spelling"] = Json::Str(canonical);
                    result["layers"].Items[0]["qualifiers"] = Json::Int(type["layers"].Items[0].I("qualifiers") & ~int64_t(1));
                    if (borrowed)
                    {
                        Json reference = type["layers"].Items[0];
                        reference["kind"] = Json::Str(Text("LValueReference"));
                        reference["qualifiers"] = Json::Int(0);
                        result["layers"] = Json::Arr();
                        result["layers"].Add(reference);
                        result["layers"].Add(type["layers"].Items[0]);
                        canonical = type.S("canonical") + " &";
                        result["canonical"] = result["spelling"] = Json::Str(canonical);
                    }
                    signature.Append(canonical + " [cc=1] [field-read]");
                    bool exists = false;
                    for (const auto& old : data["functions"].Items) if (old.S("signature").Equals(signature)) exists = true;
                    if (exists) continue;
                    Json f = Json::Obj();
                    f["name"] = field["name"]; f["qualified"] = field["qualified"];
                    f["signature"] = Json::Str(signature); f["native_type"] = type["canonical"];
                    f["owner"] = f["scope"] = owner["name"]; f["cpp_namespace"] = owner["cpp_namespace"];
                    f["kind"] = Json::Str(Text("CXXMethod")); f["flags"] = Json::Int(V::Static | V::StaticValueGetter);
                    f["access"] = Json::Int(1); f["cc"] = Json::Int(1); f["ref"] = Json::Int(0);
                    f["params"] = Json::Arr(); f["result"] = result; f["source"] = field["source"];
                    f["reason"] = Json::Str(Text()); f["static_value"] = Json::Bool(true);
                    f["static_reference"] = Json::Bool(borrowed);
                    data["functions"].Add(f);
                }
    }
}
