#include "Internal/CppBackend.h"

auto CppGenerator::Backend::GraphCppLifecycle(const NodeLowerer::Data& d) -> Text
{
    const Text name = TemplateBase(d);
    Text code;
    bool genericBuffer = false;
    size_t copy = None;
    bool defaultMake = false;
    for (size_t n = 0; n < Programs.Count(); ++n)
        if (Keep[n] && Programs[n].Owner.Equals(d.Name))
        {
            const auto& f = Programs[n];
            if (f.Name.Equals(Text("Copy")) && f.Parameters.Count() == 1)
            {
                const auto& p = f.Parameters[0];
                if (!p.IsOutput && p.IsReference && p.IsReadOnly && Resolve(p.Type).Name.Equals(d.Name))
                    copy = n;
            }
            if (!GraphConstructor(f) || Marked(f, "BaseImplementation") || Marked(f, "NativeCppCopyConstructor"))
                continue;
            bool callable = true;
            for (const auto& p : f.Parameters)
                if (p.IsOutput || Exec(p.Type))
                    callable = false;
            if (!callable)
                continue;
            const bool buffer = PrimaryRecord && f.Parameters.Count() && f.Parameters[0].Type.IsArray();
            if (buffer)
            {
                if (genericBuffer)
                    continue;
                genericBuffer = true;
                code.Append("    template<size_t Count>\n");
            }
            if (!f.Parameters.Count())
                defaultMake = true;
            code.Append("    ");
            if (f.Parameters.Count())
                code.Append("explicit ");
            code.Append(name);
            code.Append("(");
            for (size_t p = 0; p < f.Parameters.Count(); ++p)
            {
                if (p)
                    code.Append(", ");
                const auto& pin = f.Parameters[p];
                if (buffer)
                {
                    if (pin.IsReadOnly)
                        code.Append("const ");
                    code.Append(GenericBuffer(d));
                }
                else
                    code.Append(QualifiedType(pin.Type, pin.IsReadOnly));
                if (pin.IsReference)
                    code.Append("&");
                code.Append(" ");
                code.Append(ParameterName(pin));
            }
            code.Append(") : ");
            code.Append(name);
            code.Append("(vs_null_graph)\n    {\n        try{ ");
            code.Append(MemberNames[n]);
            code.Append("(");
            for (size_t p = 0; p < f.Parameters.Count(); ++p)
            {
                if (p)
                    code.Append(", ");
                code.Append(ParameterName(f.Parameters[p]));
            }
            code.Append("); }catch(...){ __ve_reset();throw; }\n    }\n");
        }
    if (!defaultMake)
    {
        code.Append("    ");
        code.Append(name);
        code.Append("() noexcept = default;\n");
    }
    code.Append("    explicit ");
    code.Append(name);
    code.Append("(vs_null_graph_t) noexcept {}\n    ~");
    code.Append(name);
    code.Append("() noexcept { __ve_reset(); }\n");
    if (copy != None)
    {
        code.Append("    ");
        code.Append(name);
        code.Append("(const ");
        code.Append(name);
        code.Append("& source) : ");
        code.Append(name);
        code.Append(
            "(vs_null_graph)\n    {\n        if(!VoidScriptRuntime::GraphObjectStorage::Valid(source.__Object))return;\n        ");
        code.Append(GraphPrepare(Text("(*this)"), d.Name));
        code.Append(";\n");
        if (!NativeConstructors(d.Name))
            code.Append("        VoidScriptRuntime::GraphObjectStorage::Make(__Object);\n");
        code.Append("        try{ Copy(source); }catch(...){ __ve_reset();throw; }\n    }\n    ");
        code.Append(name);
        code.Append("& operator=(const ");
        code.Append(name);
        code.Append("& source)\n    {\n        if(this!=&source){ ");
        code.Append(name);
        code.Append(" next(source);*this=static_cast<");
        code.Append(name);
        code.Append("&&>(next); }\n        return *this;\n    }\n");
    }
    else
    {
        code.Append("    ");
        code.Append(name);
        code.Append("(const ");
        code.Append(name);
        code.Append("&) = delete;\n    ");
        code.Append(name);
        code.Append("& operator=(const ");
        code.Append(name);
        code.Append("&) = delete;\n");
    }
    code.Append("    ");
    code.Append(name);
    code.Append("(");
    code.Append(name);
    code.Append("&& source) noexcept : __Object(source.__Object) { source.__Object.__Data.__Sharded=nullptr; }\n    ");
    code.Append(name);
    code.Append("& operator=(");
    code.Append(name);
    code.Append(
        "&& source) noexcept\n    {\n        if(this!=&source){ __ve_reset();__Object=source.__Object;source.__Object.__Data.__Sharded=nullptr; }\n        return *this;\n    }\nprivate:\n    void __ve_reset() noexcept\n    {\n");
    if (!GraphDestroy(d.Name).Equals(Text("nullptr")))
        code.Append("        Destroy();\n");
    else
        code.Append(
            "        auto object=__Object;__Object.__Data.__Sharded=nullptr;\n        if(VoidScriptRuntime::GraphObjectStorage::BeginDestroy(object))vs_graph_storage.FinishDestroy(object);\n        VoidScriptRuntime::GraphObjectStorage::ReleaseOwner(object);\n");
    code.Append("    }\npublic:\n");
    return code;
}
