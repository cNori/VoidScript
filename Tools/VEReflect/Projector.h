#pragma once
#include "Emitter.h"
#include "DelegateBindings.h"
namespace ReflectTool
{
    struct Projector
    {
        const Json& Data;
        Text DefaultNamespace;
        bool InstanceMethods = false, Full = false;
        Array<Text> Used, UsedEnums;
        struct Declaration
        {
            size_t Function;
            Text Name, Pins, Body, Receiverless, ConstructorPins;
        };
        Array<Declaration> Accepted;
        Json Report = Json::Obj();
        Text SourceText;
        Projector(const Json& data, const Text& ns, bool instances, bool full = false)
            : Data(data), DefaultNamespace(ns), InstanceMethods(instances), Full(full)
        {
            Report["projected"] = Json::Int(0);
            Report["unsupported"] = Json::Arr();
            Report["unprojectedFields"] = Json::Arr();
            Report["cppGlobalDefaultNamespaceOverride"] = Json::Str(ns);
            Report["instanceMethods"] = Json::Bool(instances);
            Report["discoveryNotes"] = data["notes"];
        }
        static Text OpenNamespace(const Text& name)
        {
            return name.IsEmpty() ? Text() : Text("namespace ") + name + "\n{\n";
        }
        static Text CloseNamespace(const Text& name)
        {
            return name.IsEmpty() ? Text() : Text("}\n\n");
        }
        const Json* Record(const Text& name) const
        {
            size_t n = Find(Data["types"], "name", name);
            return n == SIZE_MAX ? nullptr : &Data["types"].Items[n];
        }
        bool UsableRecord(const Text& name) const
        {
            const auto* record = Record(name);
            return record && Eq(record->S("kind"), "Record") && record->B("accessible") && record->I("size") > 0 &&
                   record->S("bridge_reason").IsEmpty();
        }
        bool UsableEnum(const Text& name) const
        {
            const auto* type = Record(name);
            return type && Eq(type->S("kind"), "Enum") && type->B("accessible") && type->I("size") > 0 &&
                   (*type)["underlying"]["layers"].Items.Count() &&
                   One((*type)["underlying"]["layers"].Items[0].S("kind"), "Signed|Unsigned") &&
                   !Scalar((*type)["underlying"]).IsEmpty();
        }
        const Json* ActiveAlias(const Text& native, bool last = false) const
        {
            const Json* result = nullptr;
            for (const auto& alias : Data["types"].Items)
                if (Eq(alias.S("kind"),"Alias") && alias.B("accessible") &&
                    BaseType(alias["underlying"]).Equals(native) && Ident(ShortName(Replace(alias.S("name"),Text("::"),Text(".")))))
                {
                    if (!result || last && alias["source"].I("line") > (*result)["source"].I("line")) result = &alias;
                }
            return result;
        }
        Text Logical(const Text& native, const Json& decl) const
        {
            Text ns = decl.S("cpp_namespace");
            if (!decl.Has("cpp_namespace"))
                for (const auto& type : Data["types"].Items)
                    if (Eq(type.S("kind"), "Namespace") && Starts(native, (type.S("name") + "::").CStr()) &&
                        type.S("name").Length() > ns.Length())
                        ns = type.S("name");
            Text suffix = decl.S("script_alias");
            if (suffix.IsEmpty())
            {
                const auto* concrete = Record(native);
                if (concrete)
                    suffix = concrete->S("script_alias");
            }
            if (suffix.IsEmpty() && strchr(native.CStr(), '<'))
                if (const auto* alias = ActiveAlias(native))
                    return Logical(alias->S("name"), *alias);
            if (suffix.IsEmpty())
                suffix = ns.IsEmpty() ? native : native.Substring(ns.Length() + 2);
            suffix = Replace(suffix, Text("::"), Text("."));
            if (strchr(suffix.CStr(), '<'))
            {
                Text clean;
                for (size_t n = 0; n < suffix.Length(); ++n)
                {
                    char c = suffix[n];
                    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
                        c == '.')
                        clean.Append(&c, 1);
                    else
                        clean.Append("_");
                }
                while (clean.Length() && clean[clean.Length() - 1] == '_')
                    clean = clean.Substring(0, clean.Length() - 1);
                suffix = clean;
            }
            Text prefix = ns.IsEmpty() ? DefaultNamespace : Replace(ns, Text("::"), Text("."));
            return prefix.IsEmpty() ? suffix : prefix + "." + suffix;
        }
        static Text BaseType(const Json& ref)
        {
            Text name = Trim(ref.S("canonical"));
            if (Ends(name, "&"))
                name = Trim(name.Substring(0, name.Length() - 1));
            if (Starts(name, "const "))
                name = name.Substring(6);
            return CppName(name);
        }
        static Text Scalar(const Json& ref)
        {
            if (!ref["layers"].Items.Count())
                return Text();
            Text kind = ref["layers"].Items[ref["layers"].Items.Count() - 1].S("kind");
            int64_t size = ref.I("size");
            if (Eq(kind, "Boolean"))
                return Text("bool");
            if (Eq(kind, "Float"))
                return Text(size == 2 ? "half" : size == 4 ? "float" : size == 8 ? "double" : "");
            if (One(kind, "Signed|Unsigned"))
            {
                Text result(size == 1 ? "byte" : size == 2 ? "short" : size == 4 ? "int" : size == 8 ? "long" : "");
                if (!result.IsEmpty() && Eq(kind, "Unsigned"))
                    result = "u" + result;
                return result;
            }
            return Text();
        }
        Text Type(const Json& ref, bool ignoreVolatile = false, bool useAlias = true) const
        {
            if (!ref["layers"].Items.Count())
                return Text();
            if (Eq(ref["layers"].Items[0].S("kind"), "Pointer"))
                return Text("pointer");
            for (const auto& layer : ref["layers"].Items)
                if (One(layer.S("kind"), "Pointer|MemberPointer|Array|Function|Unknown|RValueReference") ||
                    (!ignoreVolatile && (layer.I("qualifiers") & 2)))
                    return Text();
            Text native = BaseType(ref), name = Scalar(ref);
            if (name.IsEmpty() && (UsableRecord(native) || UsableEnum(native)))
            {
                const auto* alias = useAlias ? ActiveAlias(native, true) : nullptr;
                name = alias ? Logical(alias->S("name"),*alias) : Logical(native, *Record(native));
            }
            if (name.IsEmpty())
                return name;
            Text result =
                (ref["layers"].Items[ref["layers"].Items.Count() - 1].I("qualifiers") & 1) ? "const " + name : name;
            if (Eq(ref["layers"].Items[0].S("kind"), "LValueReference"))
                result.Append("&");
            return result;
        }
        static Text NamespaceOf(const Text& logical)
        {
            const char* p = strrchr(logical.CStr(), '.');
            return p ? logical.Substring(0, size_t(p - logical.CStr())) : Text();
        }
        static Text ShortName(const Text& logical)
        {
            const char* p = strrchr(logical.CStr(), '.');
            return p ? Text(p + 1) : logical;
        }
        Text CallbackType(const Json& type) const
        {
            if (type["layers"].Items.Count() && Eq(type["layers"].Items[0].S("kind"),"Pointer")) return Text("pointer");
            return Type(type);
        }
        Text CallbackAttribute(const Json& function) const
        {
            if (!function.Has("delegate_field") || function.B("delegate_event")) return Text();
            Array<Text> parameters;
            for (size_t n = 0; n < function["callback_params"].Items.Count(); ++n)
                parameters.Add("in " + CallbackType(function["callback_params"].Items[n]) + " arg" + Num(n));
            return "[NativeCallback(" + Quote(Join(parameters,",")) + ")]\n";
        }
        static bool IsEvent(const Json& function)
        {
            return (function.I("flags") & (V::Virtual | V::PureVirtual)) != 0 || function.B("function_pointer") || function.B("delegate_event");
        }
        static Text CallableKeyword(const Json& function)
        {
            return Text(IsEvent(function) ? "event " : "node ");
        }
        void Prepare()
        {
            for (size_t n = 0; n < Data["functions"].Items.Count(); ++n)
            {
                const auto& f = Data["functions"].Items[n];
                Text reason = f.S("reason"), kind = f.S("kind"), owner = f.S("owner");
                bool constructor = Eq(kind, "Constructor");
                uint32_t flags = uint32_t(f.I("flags"));
                if (Eq(kind, "Destructor") && reason.IsEmpty())
                    reason = Text("Destruction requires a lifetime binding");
                if (!owner.IsEmpty() && !(flags & V::Static) && !constructor && !InstanceMethods && reason.IsEmpty())
                    reason = Text("Instance receiver projection is not available");
                if (!owner.IsEmpty() && !UsableRecord(owner) && reason.IsEmpty())
                    reason = Text("Template owner projection unavailable");
                Array<Text> pins, receiverless, ctorPins;
                Array<Text> needed;
                if (InstanceMethods && Eq(kind, "CXXMethod") && !(flags & V::Static))
                {
                    pins.Add("in " + Text(flags & V::ConstMethod ? "const " : "") + Logical(owner, f) + "& nativeThis");
                    AddUnique(needed, owner);
                }
                for (size_t p = 0; p < f["params"].Items.Count(); ++p)
                {
                    const auto& parameter = f["params"].Items[p];
                    Text type = f.Has("delegate_field") && !f.B("delegate_event") ? Text("Event") : f.B("delegate_event") ? CallbackType(parameter["type"]) : Type(parameter["type"]),
                         name = parameter.S("name");
                    if (type.IsEmpty())
                    {
                        if (reason.IsEmpty())
                            reason = Text("Parameter native storage is not projected");
                        break;
                    }
                    if (name.IsEmpty())
                        name = "arg" + Num(p);
                    if (Eq(name, "value"))
                        name = Text("in_value");
                    Text pin = "in " + type + " " + name;
                    pins.Add(pin);
                    receiverless.Add(pin);
                    ctorPins.Add(pin);
                    Text base = BaseType(parameter["type"]);
                    if (UsableRecord(base) || UsableEnum(base))
                        AddUnique(needed, base);
                }
                if (!Eq(f["result"]["layers"].Items[0].S("kind"), "Void"))
                {
                    Text type = Type(f["result"]);
                    if (type.IsEmpty())
                    {
                        if (reason.IsEmpty())
                            reason = Text("Result native storage is not projected");
                    }
                    else
                    {
                        Text pin = "out " + type + " value";
                        pins.Add(pin);
                        receiverless.Add(pin);
                        Text base = BaseType(f["result"]);
                        if (UsableRecord(base) || UsableEnum(base))
                            AddUnique(needed, base);
                    }
                }
                if (f.Has("callback_params"))
                    for (const auto& type : f["callback_params"].Items)
                        if (CallbackType(type).IsEmpty() && reason.IsEmpty()) reason = Text("Callback parameter native storage is not projected");
                Text name = constructor ? Text("Make") : f.S("name");
                if (!Ident(name) && reason.IsEmpty())
                    reason = Text("Operator projection unavailable");
                if (!reason.IsEmpty())
                {
                    Json skipped = Json::Obj();
                    skipped["signature"] = f["signature"];
                    skipped["source"] = f["source"]["file"];
                    skipped["reason"] = Json::Str(reason);
                    Report["unsupported"].Add(skipped);
                    continue;
                }
                for (const auto& type : needed)
                {
                    if (UsableEnum(type))
                        AddUnique(UsedEnums, type);
                    else
                        AddUnique(Used, type);
                }
                if (!owner.IsEmpty()) AddUnique(Used, owner);
                Declaration item{n, name, Join(pins, ", "), Text(), Join(receiverless, ", "), Join(ctorPins, ", ")};
                item.Body = CallbackAttribute(f) + "[External(\"C++\", " + Quote(f.S("signature")) + ")]\n" + CallableKeyword(f) +
                            name + "(" + item.Pins + ")" + Text(f.B("static_value") ? " pure;" : ";");
                Accepted.Add(item);
            }
            Report["projected"] = Json::Int(Accepted.Count());
        }
        struct PropertyPair { size_t Get, Set; Text Name, Type; };
        Array<PropertyPair> Properties(const Text& owner) const
        {
            Array<PropertyPair> result;
            const auto* record = Record(owner);
            for (size_t s = 0; s < Accepted.Count(); ++s)
            {
                const auto& setter = Data["functions"].Items[Accepted[s].Function];
                Text name = setter.S("name");
                if (!setter.S("owner").Equals(owner) || IsEvent(setter) || (setter.I("flags") & V::Static) ||
                    !(Starts(name,"Set") || Starts(name,"set")) || name.Length() <= 3 ||
                    setter["params"].Items.Count() != 1 || !Eq(setter["result"]["layers"].Items[0].S("kind"),"Void")) continue;
                Text suffix = name.Substring(3), getterName = Text(Starts(name,"Set") ? "Get" : "get") + suffix;
                size_t match = SIZE_MAX, matches = 0, setters = 0;
                for (const auto& candidate : Accepted)
                {
                    const auto& other = Data["functions"].Items[candidate.Function];
                    if (other.S("owner").Equals(owner) && other.S("name").Equals(name)) ++setters;
                }
                for (size_t g = 0; g < Accepted.Count(); ++g)
                {
                    const auto& getter = Data["functions"].Items[Accepted[g].Function];
                    if (getter.S("owner").Equals(owner) && getter.S("name").Equals(getterName) &&
                        !IsEvent(getter) && (getter.I("flags") & V::ConstMethod) && !(getter.I("flags") & V::Static) && !getter["params"].Items.Count() &&
                        Type(getter["result"]).Equals(Type(setter["params"].Items[0]["type"])))
                    { match = g; ++matches; }
                }
                bool collision = false;
                if (record) for (const auto& field : (*record)["fields"].Items)
                    if (field.S("name").Equals(suffix)) collision = true;
                for (const auto& candidate : Accepted)
                {
                    const auto& other = Data["functions"].Items[candidate.Function];
                    if (other.S("owner").Equals(owner) && other.S("name").Equals(suffix)) collision = true;
                }
                if (matches == 1 && setters == 1 && !collision && Ident(suffix) && !strchr(Type(setter["params"].Items[0]["type"]).CStr(),'&'))
                    result.Add({match,s,suffix,Type(setter["params"].Items[0]["type"])});
            }
            return result;
        }
        Text CopyPropertyResult(const Json& type) const
        {
            const Text projected = Eq(type["layers"].Items[0].S("kind"),"Pointer") ? Text("Pointer") : Type(type);
            return projected + Text(One(type["layers"].Items[0].S("kind"),"Boolean|Signed|Unsigned|Float|Pointer") ? ".Assign" : ".Copy") + "(value,result.value);";
        }
        Text PropertyBody(const PropertyPair& pair) const
        {
            const auto& getter = Data["functions"].Items[Accepted[pair.Get].Function];
            const auto& setter = Data["functions"].Items[Accepted[pair.Set].Function];
            return pair.Type + " " + pair.Name + "\n{\n    [External(\"C++\", " + Quote(getter.S("signature")) + ")]\n    get\n    {\n        node result = " + getter.S("name") +
                "(this);\n        " + CopyPropertyResult(getter["result"]) + "\n    }\n    [External(\"C++\", " + Quote(setter.S("signature")) + ")]\n    set\n    {\n        " + setter.S("name") + "(this,value);\n    }\n}";
        }
        Text StaticReaderName(const Json& function) const
        {
            Text stem = "Get" + function.S("name"), name = stem;
            for (size_t suffix = 0;; ++suffix)
            {
                bool collision = false;
                for (const auto& declaration : Accepted)
                {
                    const auto& other = Data["functions"].Items[declaration.Function];
                    if (other.S("owner").Equals(function.S("owner")) && other.S("name").Equals(name)) collision = true;
                }
                const auto* owner = Record(function.S("owner"));
                if (owner) for (const auto& field : (*owner)["fields"].Items) if (field.S("name").Equals(name)) collision = true;
                if (!collision) return name;
                name = stem + "_" + Num(suffix + 1);
            }
        }
        Text StructFunctions(const Text& owner) const
        {
            Text out;
            const auto properties = Properties(owner);
            const auto append = [&](const Text& body) { out.Append("    " + Replace(body,Text("\n"),Text("\n    ")) + "\n\n"); };
            for (size_t n = 0; n < Accepted.Count(); ++n)
            {
                const auto& f = Data["functions"].Items[Accepted[n].Function];
                if (!f.S("owner").Equals(owner) ||
                    (f.I("flags") & (V::Virtual | V::PureVirtual))) continue;
                if (f.B("static_value"))
                {
                    const Text reader = StaticReaderName(f), type = Type(f["result"]);
                    append("[External(\"C++\", " + Quote(f.S("signature")) + ")]\nnode " + reader + "(out " + type + " value) pure;");
                    // Preserve the native reader for Flax string view constants.
                    // A property wrapper would require an unsupported record temporary.
                    if (!f.B("static_reference") && !One(BaseType(f["result"]), "StringAnsiView|StringView"))
                        append(type + " " + f.S("name") + "\n{\n    [External(\"C++\", " + Quote(f.S("signature")) + ")]\n    get\n    {\n        node result = " + reader + "();\n        " + CopyPropertyResult(f["result"]) + "\n    }\n}");
                }
                else append(Replace(Accepted[n].Body,Text("& nativeThis"),Text("& this")));
            }
            for (const auto& pair : properties) append(PropertyBody(pair));
            return out;
        }
        Text Fields(const Json& record, bool templated = false)
        {
            Text out, last;
            const char* accesses[] = {"public", "public", "protected", "private"};
            for (const auto& f : record["fields"].Items)
            {
                Text access(accesses[f.I("access")]);
                if (!access.Equals(last))
                {
                    out.Append(access + ":\n");
                    last = access;
                }
                bool callableField = false;
                for (const auto& function : Data["functions"].Items)
                    if ((function.B("function_pointer") || function.B("static_value") || function.B("delegate_event")) && function.S("qualified").Equals(f.S("qualified"))) callableField = true;
                if (callableField) continue;
                Text value = Type(f["type"], true), kind = f["type"]["layers"].Items[0].S("kind");
                if (Eq(kind, "Array"))
                {
                    Json element = f["type"];
                    element["layers"] = Json::Arr();
                    Text dimensions;
                    int64_t count = 1;
                    bool fixed = true;
                    for (const auto& layer : f["type"]["layers"].Items)
                    {
                        if (Eq(layer.S("kind"), "Array"))
                        {
                            if (layer.I("count") <= 0) fixed = false;
                            else count *= layer.I("count");
                            dimensions.Append("[" + Num(layer.I("count")) + "]");
                        }
                        else element["layers"].Add(layer);
                    }
                    Text native = element.S("canonical");
                    const char* bracket = strchr(native.CStr(), '[');
                    if (bracket) native = Trim(native.Substring(0, size_t(bracket - native.CStr())));
                    element["canonical"] = Json::Str(native);
                    if (fixed)
                    {
                        element["size"] = Json::Int(f["type"].I("size") / count);
                        Text scalar = Type(element, true);
                        if (!scalar.IsEmpty()) value = scalar + dimensions;
                    }
                }
                if (Eq(kind, "Pointer"))
                    value = Text("pointer");
                if (UsableEnum(BaseType(f["type"])))
                    AddUnique(UsedEnums, BaseType(f["type"]));
                if (templated)
                {
                    Text candidate = Trim(f["type"].S("spelling"));
                    if (Starts(candidate, "const "))
                        candidate = candidate.Substring(6);
                    while (Ends(candidate, "&"))
                        candidate = Trim(candidate.Substring(0, candidate.Length() - 1));
                    for (const auto& formal : record["template_parameters"].Items)
                        if (formal.S("name").Equals(candidate))
                            value = candidate;
                }
                out.Append("    // C++: " + f["type"].S("spelling") + "; offset " + Num(f.I("offset")) + " bits");
                if (f.I("flags") & V::Static)
                    out.Append("; static");
                if (f.I("flags") & V::BitField)
                {
                    const auto width = f.I("width");
                    out.Append("; bit width " + Num(width));
                    if (width > 0)
                    {
                        value = Text(f["type"]["layers"].Items[0].I("qualifiers") & V::Const ? "const bit" : "bit");
                        if (width != 1)
                            value.Append("[" + Num(width) + "]");
                    }
                }
                out.Append("\n");
                if (!value.IsEmpty() && Ident(f.S("name")) && !(f.I("flags") & V::Static))
                    out.Append("    " + value + " " + f.S("name") + ";\n");
                else
                {
                    out.Append("    // " + f["type"].S("spelling") + " " + f.S("name") + "; [native metadata only]\n");
                    Json item = Json::Obj();
                    item["field"] = f["qualified"];
                    item["type"] = f["type"]["canonical"];
                    item["reason"] = Json::Str(
                        Text("Field syntax/storage is not projected; retained in native reflection metadata"));
                    Report["unprojectedFields"].Add(item);
                }
            }
            return out;
        }
        Text FormalType(const Json& ref, const Json& record, bool field = false)
        {
            if (!ref["layers"].Items.Count())
                return Text();
            Text outer = ref["layers"].Items[0].S("kind");
            if (Eq(outer, "Pointer"))
                return field ? Text("pointer") : Text();
            if (One(outer, "RValueReference|MemberPointer|Array|Function"))
                return Text();
            Text base = Trim(ref.S("spelling"));
            if (Starts(base, "const "))
                base = base.Substring(6);
            if (Starts(base, "volatile "))
                base = base.Substring(9);
            while (Ends(base, "&"))
                base = Trim(base.Substring(0, base.Length() - 1));
            Text value = Scalar(ref);
            for (const auto& p : record["template_parameters"].Items)
                if (p.S("name").Equals(base))
                    value = base;
            if (value.IsEmpty())
                return value;
            for (const auto& l : ref["layers"].Items)
                if (!field && (l.I("qualifiers") & 2))
                    return Text();
            if (ref["layers"].Items[ref["layers"].Items.Count() - 1].I("qualifiers") & 1)
                value = "const " + value;
            if (Eq(outer, "LValueReference"))
                value.Append("&");
            return value;
        }
        Text TemplateBlueprints(Array<Text>& concreteOwners)
        {
            Text source;
            size_t methods = 0;
            for (const auto& record : Data["types"].Items)
            {
                if (!Eq(record.S("declaration"), "ClassTemplate") || !record["template_parameters"].Items.Count())
                    continue;
                bool okay = true;
                Array<Text> formals, parameters;
                for (const auto& p : record["template_parameters"].Items)
                {
                    if (!Eq(p.S("kind"), "TemplateTypeParameter"))
                        okay = false;
                    formals.Add(p.S("name") + Text(p.B("pack") ? "..." : ""));
                    parameters.Add(Text("Wildcard ") + Text(p.B("pack") ? "... " : "") + p.S("name"));
                }
                if (!okay)
                    continue;
                Array<Text> supported, concrete;
                for (const auto& declaration : Accepted)
                {
                    const auto& f = Data["functions"].Items[declaration.Function];
                    if (Starts(f.S("owner"), (record.S("name") + "<").CStr()))
                    {
                        AddUnique(concrete, f.S("owner"));
                        AddUnique(supported, f.S("name"));
                    }
                }
                if (!concrete.Count())
                    continue;
                Array<Text> declarations;
                Text cpp = record.S("name") + "<" + Join(formals, ", ") + ">";
                for (const auto& f : Data["functions"].Items)
                {
                    if (!f.S("owner").Equals(record.S("name")) || !Eq(f.S("kind"), "CXXMethod"))
                        continue;
                    bool found = false;
                    for (const auto& name : supported)
                        if (name.Equals(f.S("name")))
                            found = true;
                    if (!found)
                        continue;
                    Array<Text> pins;
                    if (!(f.I("flags") & V::Static))
                        pins.Add("in " + Text(f.I("flags") & V::ConstMethod ? "const " : "") + "Data& this");
                    bool valid = true;
                    for (size_t n = 0; n < f["params"].Items.Count(); ++n)
                    {
                        const auto& p = f["params"].Items[n];
                        Text value = FormalType(p["type"], record), name = p.S("name");
                        if (value.IsEmpty())
                        {
                            valid = false;
                            break;
                        }
                        if (name.IsEmpty())
                            name = "arg" + Num(n);
                        if (Eq(name, "value"))
                            name = Text("in_value");
                        pins.Add("in " + value + " " + name);
                    }
                    if (!Eq(f["result"]["layers"].Items[0].S("kind"), "Void"))
                    {
                        Text value = FormalType(f["result"], record);
                        if (value.IsEmpty())
                            valid = false;
                        else
                            pins.Add("out " + value + " value");
                    }
                    if (!valid)
                        continue;
                    declarations.Add("        [External(\"C++\", " + Quote(cpp + "::" + f.S("name")) +
                                     ")]\n        " + CallableKeyword(f) + f.S("name") + "(" + Join(pins, ", ") + ");");
                }
                if (!declarations.Count())
                    continue;
                Text logical = Logical(record.S("name"), record);
                source.Append(OpenNamespace(NamespaceOf(logical)) + "blueprint " + ShortName(logical) + "<" +
                              Join(parameters, ", ") + ">\n{\n    [NativeCppType(" + Quote(cpp) +
                              "), NativeCppHeader(" + Quote(record["source"].S("file")) +
                              ")]\n    struct Data\n    {\n" + Fields(record, true) +
                              "    }\n    library Data\n    {\n" + Join(declarations, "\n\n") + "\n    }\n}\n\n" +
                              CloseNamespace(NamespaceOf(logical)));
                for (const auto& owner : concrete)
                {
                    const auto* concreteType = Record(owner);
                    // A callable template blueprint does not itself declare the
                    // concrete native value type used in parameter signatures.
                    // Keep a concrete backing record whenever an active typedef names it.
                    if ((!concreteType || concreteType->S("script_alias").IsEmpty()) && !ActiveAlias(owner))
                        AddUnique(concreteOwners, owner);
                }
                methods += declarations.Count();
            }
            Report["blueprintMethods"] = Json::Int(methods);
            return source;
        }
        Text TypedefAliases() const
        {
            Text source;
            for (const auto& alias : Data["types"].Items)
            {
                if (!Eq(alias.S("kind"),"Alias") || !alias.B("accessible")) continue;
                Text target = Type(alias["underlying"],false,false);
                if (target.IsEmpty() || strchr(target.CStr(),'&')) continue;
                Text name = Logical(alias.S("name"),alias);
                if (name.Equals(target)) continue; // This typedef already names native storage.
                source.Append(OpenNamespace(NamespaceOf(name)) + "blueprint " + ShortName(name) + " : " + target + " {}\n" + CloseNamespace(NamespaceOf(name)));
            }
            return source;
        }
        void Emit()
        {
            Text remainder = DefaultNamespace;
            while (!remainder.IsEmpty())
            {
                const char* dot = strchr(remainder.CStr(), '.');
                Text part = dot ? remainder.Substring(0, size_t(dot - remainder.CStr())) : remainder;
                if (!Ident(part))
                    throw Text("CPPGlobalDefaultNamespaceOverride must be empty or a dotted namespace");
                if (!dot)
                    break;
                remainder = remainder.Substring(part.Length() + 1);
                if (remainder.IsEmpty())
                    throw Text("Namespace must not end with a dot");
            }
            Json names = Json::Obj();
            for (const auto& record : Data["types"].Items)
                if (UsableRecord(record.S("name")) || UsableEnum(record.S("name")))
                {
                    Text logical = Logical(record.S("name"), record);
                    if (names.Has(logical.CStr()) && !names[logical.CStr()].Value.Equals(record.S("name")))
                        throw Text("Projected type collision: ") + names[logical.CStr()].Value + " and " +
                            record.S("name") + " both map to " + logical;
                    names[logical.CStr()] = record["name"];
                }
            Prepare();
            if (Full)
                for (const auto& type : Data["types"].Items)
                    if (UsableRecord(type.S("name")))
                        AddUnique(Used, type.S("name"));
            SourceText = Text("// Generated by native VE_Reflect/libclang. Do not edit.\n");
            Array<Text> blueprintOwners;
            if (InstanceMethods)
                SourceText.Append(TemplateBlueprints(blueprintOwners));
            for (const auto& cpp : Used)
            {
                bool covered = false;
                for (const auto& owner : blueprintOwners)
                    if (owner.Equals(cpp))
                        covered = true;
                if (covered)
                    continue;
                const auto* record = Record(cpp);
                if (!record)
                    continue;
                Text logical = Logical(cpp, *record);
                SourceText.Append(OpenNamespace(NamespaceOf(logical)) + "[NativeCppType(" + Quote(cpp) + ")");
                if (InstanceMethods)
                    SourceText.Append(", NativeCppHeader(" + Quote((*record)["source"].S("file")) + ")");
                SourceText.Append("]\nstruct " + ShortName(logical) + "\n{\n");
                if (InstanceMethods)
                    SourceText.Append(Fields(*record));
                SourceText.Append("public:\n" + StructFunctions(cpp));
                SourceText.Append("}\n\n" + CloseNamespace(NamespaceOf(logical)));
            }
            if (Full)
                for (const auto& type : Data["types"].Items)
                    if (UsableEnum(type.S("name")))
                        AddUnique(UsedEnums, type.S("name"));
            for (const auto& cpp : UsedEnums)
            {
                const auto& type = *Record(cpp);
                const auto logical = Logical(type.S("name"), type);
                auto underlying = Scalar(type["underlying"]);
                if (underlying.IsEmpty())
                    continue;
                SourceText.Append(OpenNamespace(NamespaceOf(logical)) + "[NativeCppType(" + Quote(type.S("name")) +
                                  "), NativeCppHeader(" + Quote(type["source"].S("file")) + ")]\nenum " +
                                  ShortName(logical) + " : " + underlying + "\n{\n");
                for (size_t n = 0; n < type["values"].Items.Count(); ++n)
                {
                    const auto& value = type["values"].Items[n];
                    uint64_t bits = strtoull(value["bits"].Value.CStr(), nullptr, 10);
                    Text literal;
                    const auto& layer = type["underlying"]["layers"].Items[0];
                    if (Eq(layer.S("kind"), "Signed"))
                    {
                        const auto width = type["underlying"].I("size") * 8;
                        if (width < 64 && (bits & (UINT64_C(1) << (width - 1))))
                            bits |= (~UINT64_C(0)) << width;
                        literal = Num(static_cast<int64_t>(bits));
                    }
                    else
                        literal = UNum(bits) + Text(type["underlying"].I("size") == 8 ? "ul" : "u");
                    SourceText.Append("    " + value.S("name") + " = " + literal +
                                      (n + 1 < type["values"].Items.Count() ? "," : "") + "\n");
                }
                SourceText.Append("}\n\n" + CloseNamespace(NamespaceOf(logical)));
            }
            Json groups = Json::Obj();
            Array<Text> free;
            size_t projected = 0;
            for (const auto& declaration : Accepted)
            {
                const auto& f = Data["functions"].Items[declaration.Function];
                bool covered = false;
                for (const auto& owner : blueprintOwners)
                    if (owner.Equals(f.S("owner")))
                        covered = true;
                if (covered)
                    continue;
                if (!f.S("owner").IsEmpty() &&
                    !(f.I("flags") & (V::Virtual | V::PureVirtual)))
                { ++projected; continue; }
                if (f.S("owner").IsEmpty())
                {
                    Text ns = Replace(f.S("cpp_namespace"), Text("::"), Text("."));
                    if (ns.IsEmpty())
                        ns = DefaultNamespace;
                    free.Add(OpenNamespace(ns) + declaration.Body + "\n" + CloseNamespace(ns));
                }
                else
                {
                    Text logical = Logical(f.S("owner"), f);
                    if (!groups.Has(logical.CStr()))
                        groups[logical.CStr()] = Json::Arr();
                    groups[logical.CStr()].Add(Json::Str(declaration.Body));
                }
                ++projected;
            }
            for (size_t n = 0; n < groups.Keys.Count(); ++n)
            {
                const auto& logical = groups.Keys[n];
                SourceText.Append(OpenNamespace(NamespaceOf(logical)) + "library " + ShortName(logical) + "NativeCalls\n{\n");
                for (const auto& declaration : groups.Items[n].Items)
                    SourceText.Append("    " + Replace(declaration.Value, Text("\n"), Text("\n    ")) + "\n\n");
                SourceText.Append("}\n\n" + CloseNamespace(NamespaceOf(logical)));
            }
            SourceText.Append(Join(free, "\n"));
            SourceText.Append(TypedefAliases());
            Report["projected"] = Json::Int(projected + Report.I("blueprintMethods"));
        }
        void BaseChain(const Text& native, Array<Text>& chain, size_t depth = 0) const
        {
            if (depth > 128)
                throw Text("Native inheritance depth exceeds 128");
            for (const auto& old : chain)
                if (old.Equals(native))
                    return;
            const auto* record = Record(native);
            if (!record)
                return;
            for (const auto& base : (*record)["bases"].Items)
                if (base.I("access") == 1)
                    BaseChain(base.S("name"), chain, depth + 1);
            chain.Add(native);
        }
        Text NativeClasses(const Array<Text>& options, Json& summary)
        {
            Text source("// Generated native class blueprint bases. Do not edit.\n");
            summary = Json::Arr();
            for (const auto& option : options)
            {
                const char* equal = strchr(option.CStr(), '=');
                Text native = equal ? option.Substring(0, size_t(equal - option.CStr())) : option;
                Text alias = equal ? Text(equal + 1) : ShortName(Replace(native, Text("::"), Text(".")));
                const auto* record = Record(native);
                if (!record)
                    throw Text("Native class not found in reflection roots: ") + native;
                if (!Ident(alias))
                    throw Text("Invalid native blueprint alias: ") + alias;
                Array<Text> chain;
                BaseChain(native, chain);
                Array<Text> constructors, copies;
                Json events = Json::Obj(), lifecycle = Json::Arr();
                for (const auto& owner : chain)
                    for (const auto& f : Data["functions"].Items)
                        if (f.S("owner").Equals(owner) && One(f.S("kind"), "Constructor|Destructor"))
                        {
                            Json item = Json::Obj();
                            item["signature"] = f["signature"];
                            item["flags"] = f["flags"];
                            item["access"] = f["access"];
                            item["reason"] = f["reason"];
                            lifecycle.Add(item);
                        }
                for (const auto& owner : chain)
                    for (const auto& declaration : Accepted)
                    {
                        const auto& f = Data["functions"].Items[declaration.Function];
                        if (!f.S("owner").Equals(owner))
                            continue;
                        if (Eq(f.S("kind"), "Constructor"))
                        {
                            if (!owner.Equals(native))
                                continue;
                            if (f.I("flags") & V::CopyConstructor)
                            {
                                copies.Add("[NativeCppCopyConstructor(" + Quote(f.S("signature")) +
                                           ")]\nnode Copy(in const " + DefaultNamespace + ".__Native_" + alias +
                                           "& source) {}");
                                continue;
                            }
                            if (f.I("flags") & V::MoveConstructor)
                                continue;
                            constructors.Add("[NativeCppConstructor(" + Quote(f.S("signature")) + ")]\nnode Make(" +
                                             declaration.ConstructorPins + ") {}");
                        }
                        else if (Eq(f.S("kind"), "CXXMethod") && !(f.I("flags") & V::Static) &&
                                 !One(f["result"]["layers"].Items[0].S("kind"), "LValueReference|RValueReference"))
                        {
                            Text key = f.S("name") + "(";
                            for (const auto& p : f["params"].Items)
                                key.Append(p["type"].S("canonical") + ",");
                            key.Append(")");
                            events[key.CStr()] =
                                Json::Str(CallbackAttribute(f) + "[External(\"C++\", " + Quote(f.S("signature")) +
                                          ")]\n" + CallableKeyword(f) + declaration.Name + "(" + declaration.Receiverless + ");");
                        }
                    }
                if (!copies.Count() && (*record)["lifecycle"].B("copyConstructible"))
                    copies.Add("[NativeCppCopyConstructor(" + Quote(native) + ")]\nnode Copy(in const " +
                               DefaultNamespace + ".__Native_" + alias + "& source) {}");
                Text parent = "__Native_" + alias;
                source.Append(OpenNamespace(DefaultNamespace) + "[NativeCppType(" + Quote(native) +
                              "), NativeCppHeader(" + Quote((*record)["source"].S("file")) + ")]\ngraph " + parent +
                              " {}\n\nblueprint " + alias + " : " + DefaultNamespace + "." + parent + "\n{\n");
                const auto append = [&](const Text& declaration)
                { source.Append("    " + Replace(declaration, Text("\n"), Text("\n    ")) + "\n\n"); };
                for (const auto& c : constructors)
                    append(c);
                for (const auto& c : copies)
                    append(c);
                for (const auto& event : events.Items)
                    append(event.Value);
                append(Text("[NativeCppDestructor]\nnode Destroy() {}"));
                source.Append("}\n\n" + CloseNamespace(DefaultNamespace));
                Json item = Json::Obj();
                item["native"] = Json::Str(native);
                item["blueprint"] = Json::Str(DefaultNamespace + "." + alias);
                item["nativeBases"] = Json::Arr();
                for (const auto& base : chain)
                    item["nativeBases"].Add(Json::Str(base));
                item["methods"] = Json::Int(events.Items.Count());
                item["constructors"] = Json::Int(constructors.Count());
                item["lifecycle"] = lifecycle;
                item["availability"] = (*record)["lifecycle"];
                summary.Add(item);
            }
            return source;
        }
    };
} // namespace ReflectTool