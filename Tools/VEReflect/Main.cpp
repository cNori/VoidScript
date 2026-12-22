// Standalone libclang reflection tool: read project inputs and coordinate scan/emission.
#include "Projector.h"
#include "StaticValues.h"
#include "DelegateBindings.h"
#include "Specializations.h"
#include "FlaxBuildContext.h"
#include "FolderScan.h"
#include "../../Source/VoidScript/Core/Project/Settings.h"
#include "../../Source/VoidScript/Core/Text/SourceReader.h"
using namespace ReflectTool;
struct Options
{
    Text BuildContext;
    Json CompilerContext;
    Text Action = Text("bind"), Module, Output, IncludeSpelling, Namespace, Libclang, LifetimePolicy, LifetimeHeader,
         Project, Target, Engine, Executable, Registration, RegistrationNamespace = Text("VE_ReflectGenerated"),
         RegistrationApi;
    Array<Text> Headers, Roots, Flags, Classes, Instantiations, MetadataFields, IncludeRoots, Filters;
    Json ProjectFields, LifetimeHooks = Json::Arr();
    bool FullProjection = false, FolderScan = false, Instances = true, MetadataOnly = false, Force = false, PrintSettings = false;
};
static Text Argument(int& at, int argc, char** argv)
{
    if (++at >= argc)
        throw Text("Missing command-line argument value");
    return Text(argv[at]);
}
static bool Selected(const Text& path, const Array<Text>& filters)
{
    if (!filters.Count())
        return true;
    Text file = Normal(Absolute(path));
    for (const auto& item : filters)
    {
        Text filter = Normal(item);
#if defined(_WIN32)
        Text foldedFile = file, foldedFilter = filter;
        for (size_t n = 0; n < foldedFile.Length(); ++n)
            if (foldedFile[n] >= 'A' && foldedFile[n] <= 'Z')
                foldedFile[n] = char(foldedFile[n] - 'A' + 'a');
        for (size_t n = 0; n < foldedFilter.Length(); ++n)
            if (foldedFilter[n] >= 'A' && foldedFilter[n] <= 'Z')
                foldedFilter[n] = char(foldedFilter[n] - 'A' + 'a');
#else
        Text foldedFile = file, foldedFilter = filter;
#endif
        if (Pattern(foldedFilter.CStr(), foldedFile.CStr()) || Pattern(foldedFilter.CStr(), Base(foldedFile).CStr()))
            return true;
        if (!strchr(filter.CStr(), '*') && !strchr(filter.CStr(), '?'))
        {
            Text full = Absolute(filter);
            if (file.Equals(full) || Starts(file, (full + "/").CStr()))
                return true;
        }
    }
    return false;
}
static Text Portable(const Text& path, const Array<Text>& roots)
{
    Text normalized = Normal(path), best;
    for (const auto& root : roots)
    {
        Text prefix = Normal(root) + "/";
        if (Starts(normalized, prefix.CStr()) && root.Length() > best.Length())
            best = root;
    }
    return best.IsEmpty() ? normalized : normalized.Substring(best.Length() + 1);
}
static Text Expand(const Text& value, const Text& project, const Text& engine)
{
    if (engine.IsEmpty() && strstr(value.CStr(), "$(EnginePath)"))
        throw Text(
            "The selected compiler context has no engine root; rebuild the Flax target before resolving $(EnginePath)");
    Text out = Replace(value, Text("$(ProjectPath)"), project);
    out = Replace(out, Text("$(EnginePath)"), engine);
    if (strstr(out.CStr(), "$("))
        throw Text("Unknown settings path variable: ") + out;
    return out;
}
static void CompilerContext(Options& o)
{
    if (o.BuildContext.IsEmpty())
        return;
    o.BuildContext = Absolute(o.BuildContext);
    if (!Exists(o.BuildContext))
        throw Text("Missing Flax compiler context; build the selected Flax target first: ") + o.BuildContext;
    if (o.CompilerContext.Type == Json::Null)
        o.CompilerContext = Json::Parse(Read(o.BuildContext));
    auto inherited = FlaxParsingArguments(o.CompilerContext);
    for (const auto& flag : o.Flags)
        inherited.Add(flag);
    o.Flags = static_cast<Array<Text>&&>(inherited);
}
static bool SourceFile(const Text& path)
{
    Text name = Normal(path);
    for (size_t n = 0; n < name.Length(); ++n)
        if (name[n] >= 'A' && name[n] <= 'Z')
            name[n] = char(name[n] - 'A' + 'a');
    const char* excluded[] = {"/generated/", "/cache/", "/binaries/", "/.git/", "/obj/", "/bin/"};
    for (const auto* part : excluded)
        if (strstr(name.CStr(), part))
            return false;
    if (strstr(Base(name).CStr(), ".gen.") || strstr(Base(name).CStr(), ".generated."))
        return false;
    return Ends(name, ".h") || Ends(name, ".hpp") || Ends(name, ".hh") || Ends(name, ".cpp") || Ends(name, ".cc") ||
           Ends(name, ".cxx");
}
static void Settings(Options& o)
{
    const bool discoverHeaders = !o.Headers.Count();
    if (o.Project.IsEmpty())
        return;
    if (!o.Target.IsEmpty())
        throw Text("VoidProjectInfo has one settings library; --target is no longer used.");
    o.Project = Absolute(o.Project);
    VoidProjectSettings project;
    Text error;
    if (!project.Parse(Read(o.Project), error))
        throw o.Project + ": " + error;
    Text root = Parent(o.Project);
    const auto text = [&](const char* name)
    {
        auto* field = project.Find(name);
        return field ? field->String : Text();
    };
    if (!o.BuildContext.IsEmpty())
    {
        o.CompilerContext = Json::Parse(Read(o.BuildContext));
        if (o.Engine.IsEmpty())
            o.Engine = o.CompilerContext.S("engine_root");
        if (o.Module.IsEmpty())
            o.Module = o.CompilerContext.S("module");
    }
    // Flax exports its source include root with the flags, so no engine-path
    // setting is necessary. Use the actual selected build's engine headers.
    if (o.Engine.IsEmpty())
        if (auto* args = project.Find("CompilerArguments"))
        {
            for (size_t n = 0; n < args->Strings.Count(); ++n)
            {
                const auto& flag = args->Strings[n];
                Text include;
                if ((Eq(flag, "/I") || Eq(flag, "-I") || Eq(flag, "-isystem")) && n + 1 < args->Strings.Count())
                    include = args->Strings[++n];
                else if (Starts(flag, "/I") || Starts(flag, "-I"))
                    include = flag.Substring(2);
                if (!include.IsEmpty() && Directory(include + "/Engine"))
                {
                    o.Engine = Parent(Absolute(include));
                    break;
                }
            }
        }
    if (!o.Engine.IsEmpty())
        o.Engine = Absolute(o.Engine);
    const auto path = [&](const Text& value) { return Absolute(Expand(value, root, o.Engine), root); };
    if (o.Module.IsEmpty())
        o.Module = Replace(Base(o.Project), Text(".VoidProject"), Text());
    if (o.Output.IsEmpty() && !text("ReflectOutputFolder").IsEmpty())
        o.Output = path(text("ReflectOutputFolder"));
    if (o.Namespace.IsEmpty())
        o.Namespace = text("VEReflectGlobalNamespaceOverwrite");
    o.ProjectFields = Json::Obj();
    for (const auto& field : project.Fields)
    {
        switch (field.Type)
        {
        case VoidProjectSettings::Kind::String:
            o.ProjectFields[field.Name.CStr()] = Json::Str(field.String);
            break;
        case VoidProjectSettings::Kind::Boolean:
            o.ProjectFields[field.Name.CStr()] = Json::Bool(field.Boolean);
            break;
        case VoidProjectSettings::Kind::Unsigned:
            o.ProjectFields[field.Name.CStr()] = Json::UInt(field.Number);
            break;
        case VoidProjectSettings::Kind::Strings:
        {
            Json list = Json::Arr();
            for (const auto& entry : field.Strings)
                list.Add(Json::Str(entry));
            o.ProjectFields[field.Name.CStr()] = list;
            break;
        }
        case VoidProjectSettings::Kind::Defines:
        {
            Json pairs = Json::Obj();
            for (const auto& pair : field.Pairs)
                pairs[pair.Name.CStr()] = Json::Str(pair.Value);
            o.ProjectFields[field.Name.CStr()] = pairs;
            break;
        }
        }
        if (Eq(field.Name, "VEReflectSourceFolders"))
            for (const auto& directory : field.Strings)
            {
                Text folder = path(directory);
                if (!Directory(folder))
                    continue;
                o.Flags.Add("-I" + folder);
                if (!discoverHeaders) continue;
                o.FolderScan = true;
                AddUnique(o.Roots, folder);
                Array<Text> files;
                Files(folder, files, true);
                for (const auto& file : files)
                    if (SourceFile(file))
                        AddUnique(o.Headers, file);
            }
        if (Eq(field.Name, "Defines"))
            for (const auto& pair : field.Pairs)
                o.Flags.Add("-D" + pair.Name + "=" + pair.Value);
        if (Eq(field.Name, "CompilerArguments"))
            for (const auto& argument : field.Strings)
                o.Flags.Add(Expand(argument, root, o.Engine));
    }
    // Normal project reflection is complete; per-class filters/lifetime settings
    // are not consumed. Explicit standalone CLI operations remain available.
}
static Text FindProject(Text folder)
{
    folder = Absolute(folder);
    for (;;)
    {
        Array<Text> files;
        Files(folder, files, false);
        Text selected;
        for (const auto& file : files)
        {
            Text name = Base(file);
            for (size_t n = 0; n < name.Length(); ++n)
                if (name[n] >= 'A' && name[n] <= 'Z')
                    name[n] = char(name[n] - 'A' + 'a');
            if (!Ends(name, ".voidproject"))
                continue;
            if (!selected.IsEmpty())
                throw Text("Multiple .VoidProject files in ") + folder + "; select one with --project";
            selected = file;
        }
        if (!selected.IsEmpty())
            return selected;
        if (folder.Length() <= 3)
            break;
        Text parent = Parent(folder);
        if (parent.Equals(folder))
            break;
        folder = parent;
    }
    return {};
}
static void DefaultProject(Options& o)
{
    if (!o.Project.IsEmpty())
        return;
    o.Project = FindProject(Text("."));
    if (o.Project.IsEmpty())
        o.Project = FindProject(Parent(o.Executable));
    if (o.Project.IsEmpty())
        throw Text("No .VoidProject found; specify --project <file>");
}
static Json Configuration(const Options& o)
{
    Json j = Json::Obj();
    j["folder_scan"] = Json::Bool(o.FolderScan);
    j["flax_build_context"] = Json::Str(o.BuildContext);
    j["compiler_context"] = o.CompilerContext;
    j["settings"] = o.ProjectFields;
    j["project"] = Json::Str(o.Project);
    j["target"] = Json::Str(o.Target);
    j["registrations"] = Json::Str(o.Registration);
    j["registration_namespace"] = Json::Str(o.RegistrationNamespace);
    j["registration_api"] = Json::Str(o.RegistrationApi);
    j["action"] = Json::Str(o.Action);
    j["module"] = Json::Str(o.Module);
    j["output"] = Json::Str(o.Output);
    j["namespace"] = Json::Str(o.Namespace);
    j["include_spelling"] = Json::Str(o.IncludeSpelling);
    j["lifetime_policy"] = Json::Str(o.LifetimePolicy);
    j["lifetime_header"] = Json::Str(o.LifetimeHeader);
    j["lifetime_hooks"] = o.LifetimeHooks;
    j["instances"] = Json::Bool(o.Instances);
    j["metadata_only"] = Json::Bool(o.MetadataOnly);
    const auto array = [](const Array<Text>& list)
    {
        Json out = Json::Arr();
        for (const auto& item : list)
            out.Add(Json::Str(item));
        return out;
    };
    j["filters"] = array(o.Filters);
    j["full_projection"] = Json::Bool(o.FullProjection);
    j["headers"] = array(o.Headers);
    j["roots"] = array(o.Roots);
    j["flags"] = array(o.Flags);
    j["classes"] = array(o.Classes);
    j["instantiate"] = array(o.Instantiations);
    j["metadata_fields"] = array(o.MetadataFields);
    j["include_roots"] = array(o.IncludeRoots);
    j["cwd"] = Json::Str(Absolute(Text(".")));
    const char* envNames[] = {"INCLUDE", "CPATH", "CPLUS_INCLUDE_PATH", "C_INCLUDE_PATH", "SDKROOT"};
    for (const char* name : envNames)
    {
        const char* value = getenv(name);
        j[name] = Json::Str(Text(value ? value : ""));
    }
    return j;
}
static bool Cached(const Text& path, const Text& key)
{
    if (!Exists(path))
        return false;
    try
    {
        Json cache = Json::Parse(Read(path));
        if (!cache.S("key").Equals(key))
            return false;
        const char* groups[] = {"dependencies", "outputs"};
        for (const char* group : groups)
            for (size_t n = 0; n < cache[group].Keys.Count(); ++n)
            {
                const auto& file = cache[group].Keys[n];
                if (!Exists(file) || !Fingerprint(Read(file)).Equals(cache[group].Items[n].Value))
                    return false;
            }
        return true;
    }
    catch (...)
    {
        return false;
    }
}
static void SaveCache(const Text& path, const Text& key, const Array<Text>& deps, const Array<Text>& outputs)
{
    Json cache = Json::Obj();
    cache["key"] = Json::Str(key);
    cache["dependencies"] = Json::Obj();
    cache["outputs"] = Json::Obj();
    for (const auto& file : deps)
        if (Exists(file))
            cache["dependencies"][file.CStr()] = Json::Str(Fingerprint(Read(file)));
    for (const auto& file : outputs)
        cache["outputs"][file.CStr()] = Json::Str(Fingerprint(Read(file)));
    Write(path, cache.Dump() + "\n");
}
static void Registrations(const Options& o, const Json& data, Array<Text>& outputs)
{
    if (o.Registration.IsEmpty())
        return;
    if (!Ident(o.Registration) || !Ident(o.RegistrationNamespace) ||
        (!o.RegistrationApi.IsEmpty() && !Ident(o.RegistrationApi)))
        throw Text("Registration names must be C++ identifiers");
    Text api = o.RegistrationApi.IsEmpty() ? o.Registration + "_BINDINGS_API" : o.RegistrationApi;
    Text header =
        "// Generated by native VE_Reflect.\n#pragma once\n#include \"VoidScript/Core/Runtime/CallBindings.h\"\n#ifndef " +
        api + "\n#define " + api + "\n#endif\nextern \"C\" const VE_Reflect::Module* VE_Reflect_Get_" + o.Module +
        "();\nnamespace " + o.RegistrationNamespace + " {\n" + api + " VoidScriptRuntime::CallError Register" +
        o.Registration + "(VoidScriptRuntime::CallBindings& bindings);\n}\n";
    Text cpp = "// Generated by native VE_Reflect.\n#include " + Quote(o.Registration + ".bindings.h") +
               "\nnamespace " + o.RegistrationNamespace + " {\nVoidScriptRuntime::CallError Register" + o.Registration +
               "(VoidScriptRuntime::CallBindings& bindings){\nconst auto& module=*VE_Reflect_Get_" + o.Module +
               "();VoidScriptRuntime::CallError error;\n";
    Json totals = Json::Obj(), ordinals = Json::Obj();
    for (const auto& f : data["functions"].Items)
        totals[f.S("qualified").CStr()] = Json::Int(totals.I(f.S("qualified").CStr()) + 1);
    for (size_t n = 0; n < data["functions"].Items.Count(); ++n)
    {
        const auto& f = data["functions"].Items[n];
        Text name = f.S("qualified");
        int64_t ordinal = ordinals.I(name.CStr());
        ordinals[name.CStr()] = Json::Int(ordinal + 1);
        if (!f.S("reason").IsEmpty() || One(f.S("kind"), "Constructor|Destructor"))
            continue;
        Text symbol = Replace(name, Text("::"), Text("."));
        if (totals.I(name.CStr()) > 1)
            symbol.Append(".Overload" + Num(ordinal));
        cpp.Append("error=bindings.AddNative(" + Quote(symbol) + ",module.Functions[" + Num(n) +
                   "]);if(error!=VoidScriptRuntime::CallError::None)return error;\n");
    }
    cpp.Append("return VoidScriptRuntime::CallError::None;\n}\n}\n");
    Text h = o.Output + "/" + o.Registration + ".bindings.h", c = o.Output + "/" + o.Registration + ".bindings.cpp";
    Write(h, header);
    Write(c, cpp);
    outputs.Add(h);
    outputs.Add(c);
}
static void CaptureBuildContext(const Options& o)
{
    if (o.Project.IsEmpty() || o.BuildContext.IsEmpty())
        throw Text("capture-build-context requires --project and --flax-build-context");
    const auto context = Json::Parse(Read(o.BuildContext));
    auto arguments = FlaxProjectArguments(context);
    Json defines = Json::Obj();
    Text options("[");
    for (size_t n = 0; n < arguments.Count(); ++n)
    {
        const auto& argument = arguments[n];
        Text definition;
        if (Eq(argument, "/D") || Eq(argument, "-D"))
        {
            if (++n == arguments.Count())
                throw Text("Missing compiler definition");
            definition = arguments[n];
        }
        else if (Starts(argument, "/D") || Starts(argument, "-D"))
            definition = argument.Substring(2);
        else
        {
            if (options.Length() > 1)
                options.Append(", ");
            options.Append(Quote(argument));
            continue;
        }
        size_t equal = 0;
        while (equal < definition.Length() && definition[equal] != '=')
            ++equal;
        const auto name = definition.Substring(0, equal);
        if (!Ident(name))
            throw Text("Invalid compiler definition: ") + definition;
        defines[name.CStr()] = equal == definition.Length() ? Json() : Json::Str(definition.Substring(equal + 1));
    }
    options.Append("]");
    Text pairs("[");
    for (size_t n = 0; n < defines.Keys.Count(); ++n)
    {
        if (n)
            pairs.Append(", ");
        pairs.Append(Quote(defines.Keys[n] +
                           (defines.Items[n].Type == Json::Null ? Text() : Text(" ") + defines.Items[n].Value)));
    }
    pairs.Append("]");
    const Text original = Read(o.Project);
    VoidProjectSettings project;
    Text error;
    if (!project.Parse(original, error))
        throw o.Project + ": " + error;
    VE_SourceReflect reflection(project.Syntax);
    auto library = reflection.GetLibrary("VoidProjectInfo");
    const auto set = [&](const char* name, const Text& value)
    {
        auto field = library.GetField(name);
        if (!field)
        {
            if (!library.AddMember(Text("const char[,] ") + name + " = " + value + ";", error))
                throw error;
        }
        else if (!field.SetInitializer(value, error))
            throw error;
        SourceModel::ArrayFormat format(SourceModel::ArrayLayout::Force1ElementLayout);
        if (!library.GetField(name).FormatArray(format, error))
            throw error;
    };
    set("Defines", pairs);
    set("CompilerArguments", options);
    const auto generated = project.Syntax.Generate();
    VoidProjectSettings checked;
    if (!checked.Parse(generated, error))
        throw error;
    if (!Read(o.Project).Equals(original))
        throw Text("VoidProject changed during compiler capture; retry the build");
    Write(o.Project, generated);
}
static void Help()
{
    puts(
        "VE_Reflect native libclang tool\n  VE_Reflect.exe capture-build-context --project Project.VoidProject --flax-build-context Context.json\n  VE_Reflect.exe bind <headers...> --module Name --output Folder [--instance-methods]\n  VE_Reflect.exe reflect <header> --module Name --output Folder\n  VE_Reflect.exe project <metadata.reflect.json> --output Folder\n  VE_Reflect.exe emit <metadata.reflect.json> --output Folder [--metadata-only]\n  VE_Reflect.exe host-bindings [--project Project.VoidProject]\n  VE_Reflect.exe bind [--project Project.VoidProject]\nOptions: --libclang PATH --instantiate TYPE --native-class TYPE=ALIAS\n         --cpp-global-default-namespace NAME --lifetime-policy NAME --lifetime-header PATH\n         --lifetime-hook CPP_BASE=POLICY (exact type or nearest base)\n         --metadata-only-field PATTERN --include-root PATH --root PATH --full --metadata-only\n         --include PATTERN --registrations NAME --registration-namespace NAME --registration-api NAME\n         --flax-build-context PATH (resolved Flax.Build compiler task)\n         --print-settings --force\nWith no input headers, bind discovers the nearest .VoidProject from the working directory, then executable directory.\nNo arguments generates the project settings. Pass compiler arguments after --.");
}
int Run(int argc, char** argv)
{
    Options o;
    try
    {
#if defined(_WIN32)
        wchar_t modulePath[32768];
        DWORD moduleLength = GetModuleFileNameW(nullptr, modulePath, 32768);
        if (!moduleLength || moduleLength >= 32768)
            throw Text("Cannot locate VE_Reflect executable");
        o.Executable = Narrow(modulePath);
#else
        o.Executable = Absolute(Text(argv[0]));
#endif
        int first = 1;
        if (argc > 1 && argv[1][0] != '-')
        {
            o.Action = Text(argv[1]);
            first = 2;
        }
        for (int at = first; at < argc; ++at)
        {
            Text arg(argv[at]);
            if (Eq(arg, "--"))
            {
                for (++at; at < argc; ++at)
                    o.Flags.Add(Text(argv[at]));
                break;
            }
            if (Eq(arg, "--help") || Eq(arg, "-h"))
            {
                Help();
                return 0;
            }
            else if (Eq(arg, "--module"))
                o.Module = Argument(at, argc, argv);
            else if (Eq(arg, "--output"))
                o.Output = Absolute(Argument(at, argc, argv));
            else if (Eq(arg, "--include-spelling"))
                o.IncludeSpelling = Argument(at, argc, argv);
            else if (Eq(arg, "--cpp-global-default-namespace"))
                o.Namespace = Argument(at, argc, argv);
            else if (Eq(arg, "--flax-build-context"))
                o.BuildContext = Absolute(Argument(at, argc, argv));
            else if (Eq(arg, "--libclang"))
                o.Libclang = Argument(at, argc, argv);
            else if (Eq(arg, "--lifetime-policy"))
                o.LifetimePolicy = Argument(at, argc, argv);
            else if (Eq(arg, "--lifetime-hook"))
            {
                const auto entry = Argument(at, argc, argv);
                const auto* equal = strchr(entry.CStr(), '=');
                if (!equal)
                    throw Text("--lifetime-hook expects CPP_BASE=POLICY");
                auto base = Trim(entry.Substring(0, size_t(equal - entry.CStr())));
                if (Starts(base, "::"))
                    base = base.Substring(2);
                auto policy = Trim(Text(equal + 1));
                if (base.IsEmpty() || policy.IsEmpty())
                    throw Text("--lifetime-hook expects CPP_BASE=POLICY");
                if (Find(o.LifetimeHooks, "base", base) != SIZE_MAX)
                    throw Text("Duplicate lifetime hook for ") + base;
                auto hook = Json::Obj();
                hook["base"] = Json::Str(base);
                hook["policy"] = Json::Str(policy);
                o.LifetimeHooks.Add(hook);
            }
            else if (Eq(arg, "--lifetime-header"))
                o.LifetimeHeader = Absolute(Argument(at, argc, argv));
            else if (Eq(arg, "--root"))
                o.Roots.Add(Absolute(Argument(at, argc, argv)));
            else if (Eq(arg, "--include-root"))
            {
                Text root = Absolute(Argument(at, argc, argv));
                o.IncludeRoots.Add(root);
                o.Flags.Add("-I" + root);
            }
            else if (Eq(arg, "--native-class"))
                o.Classes.Add(Argument(at, argc, argv));
            else if (Eq(arg, "--instantiate"))
                o.Instantiations.Add(Argument(at, argc, argv));
            else if (Eq(arg, "--metadata-only-field"))
                o.MetadataFields.Add(Argument(at, argc, argv));
            else if (Eq(arg, "--include"))
                o.Filters.Add(Argument(at, argc, argv));
            else if (Eq(arg, "--registrations"))
                o.Registration = Argument(at, argc, argv);
            else if (Eq(arg, "--registration-namespace"))
                o.RegistrationNamespace = Argument(at, argc, argv);
            else if (Eq(arg, "--registration-api"))
                o.RegistrationApi = Argument(at, argc, argv);
            else if (Eq(arg, "--instance-methods"))
                o.Instances = true;
            else if (Eq(arg, "--full"))
                o.FullProjection = true;
            else if (Eq(arg, "--metadata-only"))
                o.MetadataOnly = true;
            else if (Eq(arg, "--force"))
                o.Force = true;
            else if (Eq(arg, "--print-settings"))
                o.PrintSettings = true;
            else if (Eq(arg, "--project"))
                o.Project = Argument(at, argc, argv);
            else if (Eq(arg, "--target"))
                o.Target = Argument(at, argc, argv);
            else if (Eq(arg, "--engine"))
                o.Engine = Argument(at, argc, argv);
            else if (Starts(arg, "--"))
                throw Text("Unknown option: ") + arg;
            else
                o.Headers.Add(Absolute(arg));
        }
        if (!One(o.Action, "bind|reflect|project|emit|host-bindings|capture-build-context"))
            throw Text("Unknown action: ") + o.Action;
        if (Eq(o.Action, "capture-build-context"))
        {
            CaptureBuildContext(o);
            return 0;
        }
        if (Eq(o.Action, "host-bindings"))
        {
            DefaultProject(o);
            o.Action = Text("bind");
        }
        else if (Eq(o.Action, "bind") && !o.Headers.Count())
            DefaultProject(o);
        auto explicitFlags = static_cast<Array<Text>&&>(o.Flags);
        o.Flags = Array<Text>();
        Settings(o);
        for (const auto& flag : explicitFlags)
            o.Flags.Add(flag);
        CompilerContext(o);
        if (o.PrintSettings)
        {
            puts(Configuration(o).Dump().CStr());
            return 0;
        }
        if (o.Module.IsEmpty() && !One(o.Action, "project|emit"))
            throw Text("--module is required");
        if (!o.Module.IsEmpty() && !Ident(o.Module))
            throw Text("Module name must be a C++ identifier");
        if (o.Output.IsEmpty())
            throw Text("--output is required");
        if (!o.Headers.Count())
            throw Text("At least one input header is required");
        for (const auto& h : o.Headers)
            if (!Exists(h))
                throw Text("Input does not exist: ") + h;
        MakeDir(o.Output);
        Array<Text> outputs;
        Json data;
        if (One(o.Action, "project|emit"))
        {
            data = Json::Parse(Read(o.Headers[0]));
            if (o.LifetimeHooks.Items.Count())
                data["lifetime_hooks"] = o.LifetimeHooks;
            if (!o.LifetimePolicy.IsEmpty())
                data["lifetime_policy"] = Json::Str(o.LifetimePolicy);
            if (!o.LifetimeHeader.IsEmpty())
                data["lifetime_header"] = Json::Str(Portable(o.LifetimeHeader, o.IncludeRoots));
            if (o.Module.IsEmpty())
                o.Module = data.S("module");
            DiscoverStaticValues(data);
        }
        else
        {
            Text umbrella = o.Headers[0];
            if (!o.FolderScan && !Eq(o.Action, "reflect"))
            {
                umbrella = o.Output + "/" + o.Module + ".includes.h";
                Text includes("// Generated native binding include roots.\n");
                for (const auto& h : o.Headers)
                    includes.Append("#include " + Quote(Portable(h, o.IncludeRoots)) + "\n");
                Write(umbrella, includes);
                AddUnique(outputs, umbrella);
                if (o.IncludeSpelling.IsEmpty())
                    o.IncludeSpelling = Base(umbrella);
            }
            if (!o.Roots.Count())
            {
                for (const auto& h : o.Headers)
                    if (Selected(h, o.Filters))
                        o.Roots.Add(h);
                if (!o.Roots.Count())
                    throw Text("The include filter selects no source headers");
            }
            Clang clang(o.Libclang);
            Text key = Fingerprint(Configuration(o).Dump() + clang.Version + Fingerprint(Read(o.Executable)));
            Text cache = o.Output + "/" + o.Module + ".cache.json";
            if (!o.Force && Cached(cache, key))
            {
                printf("VE_REFLECT_CACHE_HIT %s\n", o.Module.CStr());
                return 0;
            }
            Array<Text> flags;
            flags.Add(Text("-x"));
            flags.Add(Text("c++"));
            flags.Add(Text("-std=c++14"));
            for (const auto& f : o.Flags)
                flags.Add(f);
            Json diagnostics = Json::Arr(), types = Json::Arr(), functions = Json::Arr(), notes = Json::Arr(),
                 failed = Json::Arr();
            Array<Text> deps;
            Text triple;
            int bits = 0;
            if (o.FolderScan)
            {
                auto scan = ScanSourceFolders(clang, o.Headers, flags, o.Output);
                types = static_cast<Json&&>(scan.Types);
                functions = static_cast<Json&&>(scan.Functions);
                notes = static_cast<Json&&>(scan.Notes);
                diagnostics = static_cast<Json&&>(scan.Diagnostics);
                failed = static_cast<Json&&>(scan.Failed);
                deps = static_cast<Array<Text>&&>(scan.Dependencies);
                triple = scan.Target;
                bits = scan.Bits;
                umbrella = o.Output + "/" + o.Module + ".includes.h";
                Text includes("// Generated native reflection roots (non-generated, parsed headers).\n");
                for (const auto& header : scan.Headers)
                    includes.Append("#include " + Quote(header) + "\n");
                Write(umbrella, includes);
                outputs.Add(umbrella);
                if (o.IncludeSpelling.IsEmpty())
                    o.IncludeSpelling = Base(umbrella);
            }
            else
            {
                TranslationUnit tu(clang, umbrella, flags, &diagnostics);
                Scanner scanner(clang, tu.Handle, o.Roots);
                scanner.Walk(clang.getTranslationUnitCursor(tu.Handle));
                Text instanceFile = o.Output + "/" + o.Module + ".instantiations.h";
                Instantiate(scanner, o.Instantiations, umbrella, instanceFile, flags);
                Text lifecycleFile = o.Output + "/" + o.Module + ".lifecycle.h";
                scanner.CompleteStaticFieldTypes(umbrella, o.Output + "/" + o.Module + ".fieldtypes.h", flags);
                scanner.CaptureLayoutDependencies();
                scanner.Lifecycle(umbrella, lifecycleFile, flags);
                void* target = clang.getTranslationUnitTargetInfo(tu.Handle);
                triple = clang.String(clang.TargetInfo_getTriple(target));
                bits = clang.TargetInfo_getPointerWidth(target);
                clang.TargetInfo_dispose(target);
                for (auto& record : scanner.Types.Items)
                    for (auto& field : record["fields"].Items)
                        for (const auto& pattern : o.MetadataFields)
                            if (Pattern(pattern.CStr(), field.S("qualified").CStr()))
                            {
                                field["bridge_reason"] = Json::Str("Metadata-only field selected by " + pattern);
                                break;
                            }
                types = scanner.Types;
                functions = scanner.Functions;
                notes = scanner.Notes;
                deps = clang.Dependencies(tu.Handle);
            }
            data = Json::Obj();
            data["module"] = Json::Str(o.Module);
            data["header"] = Json::Str(umbrella);
            data["include_spelling"] =
                Json::Str(o.IncludeSpelling.IsEmpty() ? Portable(umbrella, o.IncludeRoots) : o.IncludeSpelling);
            data["compiler"] = Json::Str(clang.Version);
            data["target"] = Json::Str(triple);
            data["pointer_bits"] = Json::Int(bits);
            data["types"] = types;
            data["functions"] = functions;
            data["diagnostics"] = diagnostics;
            data["notes"] = notes;
            data["unavailable_sources"] = failed;
            data["lifetime_policy"] = Json::Str(o.LifetimePolicy);
            data["lifetime_hooks"] = o.LifetimeHooks;
            data["lifetime_header"] =
                Json::Str(o.LifetimeHeader.IsEmpty() ? Text() : Portable(o.LifetimeHeader, o.IncludeRoots));
            data["metadata_only"] = Json::Bool(o.MetadataOnly);
            data["arguments"] = Json::Arr();
            for (const auto& f : flags)
                data["arguments"].Add(Json::Str(f));
            AddUnique(deps, umbrella);
            if (!o.LifetimeHeader.IsEmpty())
                AddUnique(deps, o.LifetimeHeader);
            for (const auto& flag : flags)
                if (Starts(flag, "@") && Exists(Absolute(flag.Substring(1))))
                    AddUnique(deps, Absolute(flag.Substring(1)));
            if (!o.Project.IsEmpty())
                AddUnique(deps, o.Project);
            Text fingerprint = key;
            for (const auto& dep : deps)
                if (Exists(dep))
                    fingerprint.Append(Fingerprint(Read(dep)));
            data["fingerprint"] = Json::Str(Fingerprint(fingerprint));
            DiscoverDelegateBindings(data);
            DiscoverStaticValues(data);
            Text cpp = Emitter(data).Emit();
            Text cppPath = o.Output + "/" + o.Module + ".reflect.cpp",
                 indexPath = o.Output + "/" + o.Module + ".reflect.json";
            Write(cppPath, cpp);
            Write(indexPath, data.Dump() + "\n");
            outputs.Add(cppPath);
            outputs.Add(indexPath);
            if (!Eq(o.Action, "reflect"))
            {
                if (Eq(o.Action, "emit"))
                {
                    data["metadata_only"] = Json::Bool(o.MetadataOnly);
                    if (!o.Module.IsEmpty())
                        data["module"] = Json::Str(o.Module);
                    Write(o.Output + "/" + o.Module + ".reflect.cpp", Emitter(data).Emit());
                    return 0;
                }
                Projector projection(data, o.Namespace, o.Instances, o.FolderScan || o.FullProjection);
                projection.Emit();
                if (o.Classes.Count())
                {
                    Json summary;
                    Text bases = projection.NativeClasses(o.Classes, summary);
                    Text path = o.Output + "/" + o.Module + ".NativeBases.VoidScript";
                    Write(path, bases);
                    outputs.Add(path);
                    Text summaryPath = o.Output + "/" + o.Module + ".NativeBases.json";
                    Write(summaryPath, summary.Dump() + "\n");
                    outputs.Add(summaryPath);
                    projection.SourceText.Append(bases);
                    projection.Report["nativeClassBlueprints"] = summary;
                }
                for (const auto& root : o.IncludeRoots)
                    projection.SourceText = Replace(projection.SourceText, Normal(root) + "/", Text());
                Text src = o.Output + "/" + o.Module + ".VoidScript",
                     native = o.Output + "/" + o.Module + ".source.cpp",
                     report = o.Output + "/" + o.Module + ".projection.json";
                Write(src, projection.SourceText);
                Write(native,
                      Text("// Generated by native VE_Reflect.\nextern \"C\" const char* VE_VoidScript_Source_") +
                          o.Module + "(){return " + Quote(projection.SourceText) + ";}\n");
                Write(report, projection.Report.Dump() + "\n");
                outputs.Add(src);
                outputs.Add(native);
                outputs.Add(report);
                printf("NATIVE_PROJECTION %lld callables; %zu unsupported signatures with reasons\n",
                       static_cast<long long>(projection.Report.I("projected")),
                       projection.Report["unsupported"].Items.Count());
            }
            Registrations(o, data, outputs);
            SaveCache(cache, key, deps, outputs);
            printf("VE_REFLECT_GENERATED %zu types/scopes; %zu functions; %s\n",
                   data["types"].Items.Count(),
                   data["functions"].Items.Count(),
                   triple.CStr());
            return 0;
        }
        if (Eq(o.Action, "emit"))
        {
            data["metadata_only"] = Json::Bool(o.MetadataOnly);
            if (!o.Module.IsEmpty())
                data["module"] = Json::Str(o.Module);
            Write(o.Output + "/" + o.Module + ".reflect.cpp", Emitter(data).Emit());
            return 0;
        }
        Projector projection(data, o.Namespace, o.Instances, o.FolderScan || o.FullProjection);
        projection.Emit();
        if (o.Classes.Count())
        {
            Json summary;
            Text bases = projection.NativeClasses(o.Classes, summary);
            Write(o.Output + "/" + o.Module + ".NativeBases.VoidScript", bases);
            Write(o.Output + "/" + o.Module + ".NativeBases.json", summary.Dump() + "\n");
            projection.SourceText.Append(bases);
            projection.Report["nativeClassBlueprints"] = summary;
        }
        Write(o.Output + "/" + o.Module + ".VoidScript", projection.SourceText);
        Write(o.Output + "/" + o.Module + ".source.cpp",
              Text("extern \"C\" const char* VE_VoidScript_Source_") + o.Module + "(){return " +
                  Quote(projection.SourceText) + ";}\n");
        Write(o.Output + "/" + o.Module + ".projection.json", projection.Report.Dump() + "\n");
        return 0;
    }
    catch (const Text& error)
    {
        fprintf(stderr, "VE_Reflect: error: %s\n", error.CStr());
        return 1;
    }
    catch (...)
    {
        fputs("VE_Reflect: error: native tool failure\n", stderr);
        return 1;
    }
}
#if defined(_WIN32)
int wmain(int argc, wchar_t** argv)
{
    try
    {
        Array<Text> encoded;
        for (int n = 0; n < argc; ++n)
            encoded.Add(Narrow(argv[n]));
        Array<char*> args;
        for (auto& value : encoded)
            args.Add(const_cast<char*>(value.CStr()));
        return Run(argc, args.Data());
    }
    catch (const Text& error)
    {
        fprintf(stderr, "VE_Reflect: error: %s\n", error.CStr());
        return 1;
    }
}
#else
int main(int argc, char** argv)
{
    return Run(argc, argv);
}
#endif