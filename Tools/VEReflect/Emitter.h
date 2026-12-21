#pragma once
#include "Scanner.h"
namespace ReflectTool
{
    inline void Sort(Json& values, const char* key)
    {
        for (size_t n = 1; n < values.Items.Count(); ++n)
        {
            size_t at = n;
            while (at && strcmp(values.Items[at - 1].S(key).CStr(), values.Items[at].S(key).CStr()) > 0)
            {
                Json temp = static_cast<Json&&>(values.Items[at]);
                values.Items[at] = static_cast<Json&&>(values.Items[at - 1]);
                values.Items[at - 1] = static_cast<Json&&>(temp);
                --at;
            }
        }
    }
    struct Emitter
    {
        Json& Data;
        Text Code;
        size_t Serial = 0;
        explicit Emitter(Json& data) : Data(data) {}
        void Add(const Text& line)
        {
            Code.Append(line);
            Code.Append("\n");
        }
        void Add(const char* line)
        {
            Add(Text(line));
        }
        Text Unique(const char* prefix)
        {
            return Text(prefix) + Num(++Serial);
        }
        Text View(const char* type, const Text& name, const Array<Text>& values)
        {
            if (!values.Count())
                return Text("{nullptr,0}");
            Add(Text("static ") + type + " const " + name + "[]={\n" + Join(values, ",\n") + "\n};");
            return Text("{") + name + "," + Num(values.Count()) + "}";
        }
        Text At(const Json& source)
        {
            return Text("{") + Quote(source.S("file")) + "," + Num(source.I("line")) + "," + Num(source.I("column")) +
                   "}";
        }
        Text Ref(const Json& type)
        {
            if (type.Type == Json::Null)
                return Text("{\"\",\"\",0,0,{nullptr,0}}");
            Array<Text> layers;
            for (const auto& l : type["layers"].Items)
                layers.Add(Text("{V::Kind::") + l.S("kind") + "," + Num(l.I("qualifiers")) + "," + Num(l.I("count")) +
                           "}");
            Text view = View("V::Layer", Unique("layers"), layers);
            return Text("{") + Quote(type.S("spelling")) + "," + Quote(type.S("canonical")) + "," +
                   Num(type.I("size")) + "," + Num(type.I("alignment")) + "," + view + "}";
        }
        Text Function(const Json& f, size_t index)
        {
            Text invoke("nullptr"), handle("nullptr"), construct("nullptr"), handleSize("0"), resultSize("0"),
                resultAlign("1"), kind = f.S("kind");
            kind = Eq(kind, "CXXMethod")                                      ? Text("Method")
                   : Eq(kind, "FunctionDecl") || Eq(kind, "FunctionTemplate") ? Text("Free")
                   : Eq(kind, "ConversionFunction")                           ? Text("Conversion")
                                                                              : kind;
            Text reason = f.S("reason");
            if (Data.B("metadata_only"))
                reason = Text("Inspection-only metadata; native dispatch disabled");
            const auto& result = f["result"];
            Text resultType = result.S("canonical");
            uint32_t flags = uint32_t(f.I("flags"));
            if (reason.IsEmpty())
            {
                Text name = "invoke" + Num(index), native = "native" + Num(index), declarations, body;
                Array<Text> arguments, paramTypes;
                for (size_t n = 0; n < f["params"].Items.Count(); ++n)
                {
                    const auto& p = f["params"].Items[n]["type"];
                    Text pn = "P" + Num(n), an = "A" + Num(n);
                    declarations.Append("using " + pn + "=" + p.S("canonical") + ";using " + an +
                                        "=typename V::RemoveReference<" + pn + ">::Type;");
                    Text expression = "*static_cast<" + an + "*>(arguments[" + Num(n) + "])";
                    if (Eq(p["layers"].Items[0].S("kind"), "RValueReference"))
                        expression = "static_cast<" + an + "&&>(" + expression + ")";
                    arguments.Add(expression);
                    paramTypes.Add(p.S("canonical"));
                }
                Text args = Join(arguments, ","), owner = f.S("owner").IsEmpty() ? Text() : "::" + f.S("owner"),
                     receiver = Text(flags & V::ConstMethod ? "const " : "") +
                                Text(flags & V::VolatileMethod ? "volatile " : "") + owner;
                if (f.B("static_value"))
                {
                    declarations.Append("using R=" + resultType + ";");
                    body = "::new(result) R(::" + f.S("qualified") + ");";
                    resultSize = "sizeof(" + resultType + ")"; resultAlign = "alignof(" + resultType + ")";
                }
                else if (Eq(kind, "Constructor"))
                {
                    body = "::new(result) " + owner + "(" + args + ");";
                    construct = "construct" + Num(index);
                    Text allocation = "new " + owner + "(" + args + ")";
                    if (!Data.S("lifetime_policy").IsEmpty())
                        allocation = "::" + Data.S("lifetime_policy") + "<" + owner + ">::Construct(" + args + ")";
                    Text factory = "static void* " + construct + "(void* const* arguments){(void)arguments;" +
                                   declarations + "return " + allocation + ";}";
                    if (Data.S("lifetime_policy").IsEmpty() &&
                        result.I("alignment") > (Data.I("pointer_bits") == 32 ? 8 : 16))
                        Add("#if defined(__cpp_aligned_new)\n" + factory + "\n#else\nstatic V::ConstructFn " +
                            construct + "=nullptr;\n#endif");
                    else
                        Add(factory);
                    resultSize = "sizeof(" + owner + ")";
                    resultAlign = "alignof(" + owner + ")";
                }
                else if (f.B("delegate_event"))
                    body = "static_cast<" + owner + "*>(object)->" + f.S("delegate_field") + "(" + args + ");";
                else if (f.Has("delegate_field"))
                {
                    Array<Text> pins, values;
                    for (size_t n = 0; n < f["callback_types"].Items.Count(); ++n)
                    {
                        pins.Add(f["callback_types"].Items[n].Value + " p" + Num(n));
                        values.Add("p" + Num(n));
                    }
                    body = "V::Callback callback(*static_cast<void**>(arguments[0]));static_cast<" + owner +
                           "*>(object)->" + f.S("delegate_field") + ".Bind([callback](" + Join(pins, ",") +
                           "){callback.InvokeValues(" + Join(values,",") + ");});";
                }
                else if (Eq(kind, "Destructor"))
                    body = "static_cast<" + owner + "*>(object)->~" + f.S("name").Substring(1) + "();";
                else
                {
                    Text alias = "Result" + Num(index), pointer, call;
                    Add("using " + alias + "=" + resultType + ";");
                    if (f.B("function_pointer"))
                    {
                        call = owner.IsEmpty() || (flags & V::Static) ? "::" + f.S("qualified")
                            : "static_cast<" + receiver + "*>(object)->" + f.S("name");
                        body = "if(!(" + call + ")) throw \"Null native function pointer\";";
                        call.Append("(" + args + ")");
                    }
                    else if (!owner.IsEmpty() && !(flags & V::Static))
                    {
                        Text suffix(flags & V::ConstMethod ? " const" : "");
                        if (flags & V::VolatileMethod)
                            suffix.Append(" volatile");
                        if (f.I("ref") == 1)
                            suffix.Append(" &");
                        if (f.I("ref") == 2)
                            suffix.Append(" &&");
                        pointer = alias + " (" + owner + "::*)(" + Join(paramTypes, ",") + ")" + suffix;
                        Text object = "*static_cast<" + receiver + "*>(object)";
                        if (f.I("ref") == 2)
                            object = "static_cast<" + receiver + "&&>(" + object + ")";
                        call = "((" + object + ").*" + native + ")(" + args + ")";
                    }
                    else
                    {
                        pointer = alias + " (*)(" + Join(paramTypes, ",") + ")";
                        call = native + "(" + args + ")";
                    }
                    if (!f.B("function_pointer"))
                    {
                    Text pointerAlias = "N" + Num(index);
                    if (flags & V::Noexcept)
                        Add("#if defined(__cpp_noexcept_function_type) && __cpp_noexcept_function_type>=201510L\nusing " +
                            pointerAlias + "=" + pointer + " noexcept;\n#else\nusing " + pointerAlias + "=" + pointer +
                            ";\n#endif");
                    else
                        Add("using " + pointerAlias + "=" + pointer + ";");
                    Add("static const " + pointerAlias + " " + native + "=static_cast<" + pointerAlias +
                        ">(&::" + f.S("qualified") + ");");
                    handle = "&" + native;
                    handleSize = "sizeof(" + native + ")";
                    }
                    Text category = result["layers"].Items[0].S("kind");
                    if (Eq(category, "Void"))
                        body.Append(call + ";");
                    else if (One(category, "LValueReference|RValueReference"))
                    {
                        declarations.Append("using Referent=typename V::RemoveReference<" + alias + ">::Type;");
                        body.Append("auto&& value=" + call + ";*static_cast<Referent**>(result)=V::AddressOf(value);");
                        resultSize = Text("sizeof(void*)");
                        resultAlign = Text("alignof(void*)");
                    }
                    else
                    {
                        declarations.Append("using R=" + resultType + ";");
                        body.Append("::new(result) R(" + call + ");");
                        resultSize = "sizeof(" + resultType + ")";
                        resultAlign = "alignof(" + resultType + ")";
                    }
                }
                Add("static void " + name +
                    "(void* object,void* const* arguments,void* result){(void)object;(void)arguments;(void)result;" +
                    declarations + body + "}");
                invoke = name;
            }
            else
            {
                Text category = result["layers"].Items[0].S("kind");
                if (One(category, "LValueReference|RValueReference"))
                {
                    resultSize = Num(Data.I("pointer_bits") / 8);
                    resultAlign = resultSize;
                }
                else if (!Eq(category, "Void") && result.I("size") >= 0)
                {
                    resultSize = Num(result.I("size"));
                    resultAlign = Num(result.I("alignment"));
                }
            }
            Text resultRef = Ref(result);
            Array<Text> params;
            for (const auto& p : f["params"].Items)
                params.Add(Text("{") + Quote(p.S("name")) + "," + Ref(p["type"]) + "," + Quote(p.S("default")) + "}");
            Text paramView = View("V::Parameter", Unique("params"), params);
            const char* access[] = {"None", "Public", "Protected", "Private"};
            return Text("{UINT64_C(") + UNum(Hash("function:" + f.S("signature"))) + ")," + Quote(f.S("name")) + "," +
                   Quote(f.S("qualified")) + "," + Quote(f.S("signature")) + "," + Quote(f.S("native_type")) + "," +
                   Quote(f.S("owner")) + ",V::FunctionKind::" + kind + ",V::Access::" + access[f.I("access")] + "," +
                   Num(flags) + "," + Num(f.I("cc")) + "," + Num(f.I("ref")) + "," + resultRef + "," + paramView + "," +
                   resultSize + "," + resultAlign + "," + invoke + "," + handle + "," + handleSize + "," +
                   Quote(reason) + "," + At(f["source"]) + "," + Quote(f.S("cpp_namespace")) + "," + construct + "}";
        }
        Text Emit()
        {
            Add("// Generated by native VE_Reflect/libclang. Do not edit.\n#include \"VE_Reflect.h\"\n#include <new>\n#include <stddef.h>\n#include \"Callback.h\"");
            if (!Data.B("metadata_only"))
                Add("#include " +
                    Quote(Data.S("include_spelling").IsEmpty() ? Data.S("header") : Data.S("include_spelling")));
            if (!Data.B("metadata_only") && !Data.S("lifetime_header").IsEmpty())
                Add("#include " + Quote(Data.S("lifetime_header")));
            Add("namespace {namespace V=VE_Reflect;\nstatic_assert(sizeof(void*)*8==" + Num(Data.I("pointer_bits")) +
                ",\"VE_Reflect target pointer width mismatch\");");
            Sort(Data["functions"], "signature");
            Sort(Data["types"], "name");
            Array<Text> functions;
            for (size_t n = 0; n < Data["functions"].Items.Count(); ++n)
                functions.Add(Function(Data["functions"].Items[n], n));
            Text functionView = View("V::Function", Text("functions"), functions);
            Array<Text> types, scopes;
            const char* access[] = {"None", "Public", "Protected", "Private"};
            for (const auto& t : Data["types"].Items)
            {
                Text owner = "::" + t.S("name");
                bool scope = Eq(t.S("kind"), "Namespace");
                if (!Data.B("metadata_only") && !scope && t.I("size") >= 0 && t.B("accessible") &&
                    t.S("bridge_reason").IsEmpty())
                    Add("static_assert(sizeof(" + owner + ")==" + Num(t.I("size")) + " && alignof(" + owner +
                        ")==" + Num(t.I("alignment")) + ",\"VE_Reflect layout mismatch: " + t.S("name") + "\");");
                Array<Text> fields;
                for (const auto& f : t["fields"].Items)
                {
                    Text address("nullptr"), mutableAddress("nullptr"), read("nullptr"), write("nullptr");
                    uint32_t flags = uint32_t(f.I("flags"));
                    bool bit = (flags & V::BitField) != 0, isStatic = (flags & V::Static) != 0;
                    const auto& type = f["type"];
                    uint32_t q = uint32_t(type["layers"].Items[0].I("qualifiers"));
                    bool constant = false;
                    for (const auto& token : f["tokens"].Items)
                        if (Eq(token.Value, "constexpr"))
                            constant = true;
                    if (!Data.B("metadata_only") && f.S("bridge_reason").IsEmpty() && t.S("bridge_reason").IsEmpty() &&
                        f.B("accessible") && t.B("accessible") && (scope || t.I("size") >= 0) && !(q & 2) && !constant)
                    {
                        Text expression =
                            isStatic ? "::" + f.S("qualified") : "static_cast<" + owner + "*>(object)->" + f.S("name");
                        Text constExpression = isStatic ? "::" + f.S("qualified")
                                                        : "static_cast<const " + owner + "*>(object)->" + f.S("name");
                        if (!bit)
                        {
                            address = Unique("address");
                            Add("static const void* " + address +
                                "(const void* object){(void)object;return V::AddressOf(" + constExpression + ");}");
                            if (!(q & 1))
                            {
                                mutableAddress = Unique("mutable_address");
                                Add("static void* " + mutableAddress +
                                    "(void* object){(void)object;return V::AddressOf(" + expression + ");}");
                            }
                            if (!isStatic && f.I("offset") >= 0)
                                Add("static_assert(offsetof(" + owner + "," + f.S("name") +
                                    ")*8==" + Num(f.I("offset")) + ",\"VE_Reflect field layout mismatch\");");
                        }
                        else
                        {
                            Text alias = Unique("B");
                            Add("using " + alias + "=" + type.S("canonical") + ";");
                            read = Unique("read_bit");
                            Add("static void " + read + "(const void* object,void* result){::new(result) " + alias +
                                "(" + constExpression + ");}");
                            if (!(q & 1))
                            {
                                write = Unique("write_bit");
                                Add("static void " + write + "(void* object,const void* value){" + expression +
                                    "=*static_cast<const " + alias + "*>(value);}");
                            }
                        }
                    }
                    fields.Add(Text("{UINT64_C(") + UNum(Hash("field:" + f.S("qualified"))) + ")," +
                               Quote(f.S("name")) + "," + Quote(f.S("qualified")) + "," + Ref(type) +
                               ",V::Access::" + access[f.I("access")] + "," + Num(flags) + "," + Num(f.I("offset")) +
                               "," + Num(f.I("width")) + "," + address + "," + mutableAddress + "," + read + "," +
                               write + "," + At(f["source"]) + "}");
                }
                Text fieldView = View("V::Field", Unique("fields"), fields);
                Array<Text> bases;
                for (const auto& b : t["bases"].Items)
                {
                    Text cast("nullptr"), mutableCast("nullptr");
                    if (!Data.B("metadata_only") && b.B("accessible") && t.B("accessible") && t.I("size") >= 0 &&
                        t.S("bridge_reason").IsEmpty())
                    {
                        cast = Unique("base_cast");
                        mutableCast = Unique("base_mutable");
                        Add("static const void* " + cast + "(const void* object){return static_cast<const ::" +
                            b.S("name") + "*>(static_cast<const " + owner + "*>(object));}");
                        Add("static void* " + mutableCast + "(void* object){return static_cast<::" + b.S("name") +
                            "*>(static_cast<" + owner + "*>(object));}");
                    }
                    bases.Add(Text("{") + Quote(b.S("name")) + ",V::Access::" + access[b.I("access")] + "," +
                              Text(b.B("virtual") ? "true" : "false") + "," + Num(b.I("offset")) + "," + cast + "," +
                              mutableCast + "}");
                }
                Text baseView = View("V::Base", Unique("bases"), bases);
                Array<Text> values;
                for (const auto& v : t["values"].Items)
                    values.Add(Text("{") + Quote(v.S("name")) + ",UINT64_C(" + v["bits"].Value + ")," +
                               At(v["source"]) + "}");
                Text valueView = View("V::EnumValue", Unique("values"), values);
                Array<Text> methods;
                for (size_t n = 0; n < Data["functions"].Items.Count(); ++n)
                    if (Data["functions"].Items[n].S("scope").Equals(t.S("name")))
                        methods.Add(Text("&functions[") + Num(n) + "]");
                Text methodView = View("const V::Function*", Unique("methods"), methods),
                     nativeFlags = Num(t.I("flags"));
                if (!Data.B("metadata_only") && !scope && Eq(t.S("kind"), "Record") && t.I("size") >= 0 &&
                    t.B("accessible") && t.S("bridge_reason").IsEmpty())
                    nativeFlags =
                        "(" + nativeFlags + "|(V::TrivialNativeStorage<" + owner + ">::Value?V::TrivialStorage:0))";
                Text destroy("nullptr"), observe("nullptr"), unobserve("nullptr");
                if (!Data.B("metadata_only") && Eq(t.S("kind"), "Record") && t.B("accessible") &&
                    t.S("bridge_reason").IsEmpty() && t["lifecycle"].B("destructible"))
                {
                    destroy = Unique("delete_object");
                    Text expression = "delete static_cast<" + owner + "*>(object)";
                    if (!Data.S("lifetime_policy").IsEmpty())
                        expression = "::" + Data.S("lifetime_policy") + "<" + owner + ">::Destroy(static_cast<" +
                                     owner + "*>(object))";
                    Add("static void " + destroy + "(void* object){" + expression + ";}");
                    if (!Data.S("lifetime_policy").IsEmpty())
                    {
                        Text policy = "::" + Data.S("lifetime_policy") + "<" + owner + ">";
                        observe = Unique("observe_object");
                        unobserve = Unique("unobserve_object");
                        Add("static void* " + observe + "(void* object,void* context,V::DeletedFn deleted){return " +
                            policy + "::Observe(static_cast<" + owner + "*>(object),context,deleted);}");
                        Add("static void " + unobserve + "(void* token){" + policy + "::Unobserve(token);}");
                    }
                }
                Text entry = Text("{UINT64_C(") + UNum(Hash("type:" + t.S("name"))) + ")," + Quote(t.S("name")) + "," +
                             Quote(t.S("declaration")) + ",V::Kind::" + t.S("kind") + "," + nativeFlags + "," +
                             Num(t.I("size")) + "," + Num(t.I("alignment")) + "," + Ref(t["underlying"]) + "," +
                             fieldView + "," + baseView + "," + valueView + "," + methodView + "," + At(t["source"]) +
                             "," + destroy + "," + observe + "," + unobserve + "}";
                if (scope)
                    scopes.Add(entry);
                else
                    types.Add(entry);
            }
            Text typeView = View("V::Type", Text("types"), types), scopeView = View("V::Type", Text("scopes"), scopes);
            Add("static const V::Module module={" + Quote(Data.S("module")) + "," + Quote(Data.S("compiler")) + "," +
                Quote(Data.S("target")) + "," + Quote(Data.S("fingerprint")) + "," + typeView + "," + functionView +
                "," + scopeView + "};\n}\nextern \"C\" const VE_Reflect::Module* VE_Reflect_Get_" + Data.S("module") +
                "(){return &module;}");
            return Code;
        }
    };
} // namespace ReflectTool