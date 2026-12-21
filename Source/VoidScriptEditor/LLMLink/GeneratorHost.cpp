#include "../../VoidScript/Core/StandardLibrary.h"
#ifndef VOID_SCRIPT_LLMLINK_STANDALONE
#include "../../VoidScript/Host/EngineBindings.h"
#include "../../VoidScript/Host/ProjectConfiguration.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include "GeneratorHost.h"
#include "../../VoidScript/Core/Text/SourceReader.h"
#include "../../VoidScript/Core/Graph/Containers.h"
#include "../../VoidScript/Core/Graph/Lookup.h"
#include "../../VoidScript/Core/Graph/WildcardSpecializer.h"
#include "../../VoidScript/Core/Graph/Lowering.h"
#include "../../VoidScript/Core/Runtime/Interpreter.h"
#include "../../VoidScript/Diagnostic.h"
#include <stdlib.h>
#include <errno.h>
#include <math.h>

namespace
{
    StandardLibrary::Text ReadStandardLibrary(bool includeNative = true)
    {
        using Text = StandardLibrary::Text;
        (void)includeNative;
        Text path;
        if (const char* configured = getenv("VOID_SCRIPT_STANDARD_LIBRARY"))
            path = Text(configured);
        else
        {
            path = Text(__FILE__);
            size_t slash = path.Length();
            while (slash && path[slash - 1] != '/' && path[slash - 1] != '\\')
                --slash;
            path = path.Substring(0, slash);
            path.Append("../../../Content/Standard/Standard.VoidScript");
        }
        FILE* file = fopen(path.CStr(), "rb");
        Text text;
        if (!file)
            return Text();
        for (int c = fgetc(file); c != EOF; c = fgetc(file))
        {
            const char value = static_cast<char>(c);
            text.Append(&value, 1);
        }
        fclose(file);
#ifndef VOID_SCRIPT_LLMLINK_STANDALONE
        if (includeNative)
        {
            text.Append("\n");
            text.Append(VoidScriptHost::EngineBindings::Source());
        }
#endif
        return text;
    }
    bool ImportSource(Source& source, const StandardLibrary::Text& input, StandardLibrary::Text& error)
    {
        if (!source.Imports.Count())
            return true;
#ifndef VOID_SCRIPT_LLMLINK_STANDALONE
        const auto config = VoidScriptHost::ProjectConfiguration::Get();
        Array<String> files;
        String failure;
        if (VoidScriptHost::ProjectConfiguration::LoadSource(
                config, String(StringAnsi(input.CStr())), String::Empty, source, files, failure))
            return true;
        error = StandardLibrary::Text(failure.ToStringAnsi().Get());
#else
        (void)input;
        error = StandardLibrary::Text(
            "Source imports require the project host; standalone LLMLink only parses their source text.");
#endif
        return false;
    }

    bool ProjectNative(Source& source, StandardLibrary::Text& error)
    {
#ifndef VOID_SCRIPT_LLMLINK_STANDALONE
        return VoidScriptHost::EngineBindings::Project(source, error);
#else
        (void)source;
        (void)error;
        return true; // No engine module in the standalone tool.
#endif
    }

} // namespace
namespace LLMLink
{
    namespace
    {
        void AssemblyView(const NodeDeclaration& declaration,
                          bool optimize,
                          const Text& selection,
                          Text& result,
                          const Source* source = nullptr,
                          const NodeLowerer::Specialization* specialization = nullptr)
        {
            const auto lowered =
                source ? (specialization ? NodeLowerer::Lower(*source, declaration, *specialization, optimize)
                                         : NodeLowerer::Lower(*source, declaration, optimize))
                       : (specialization ? NodeLowerer::Lower(declaration, *specialization, optimize)
                                         : NodeLowerer::Lower(declaration, optimize));
            if (!lowered.Success)
            {
                result = Text("{\"ok\":false,\"error\":");
                String(result, lowered.Error);
                result.Append("}");
                return;
            }
            result = Text("{\"ok\":true,\"rawAssembly\":");
            String(result, lowered.Raw.Generate());
            result.Append(",\"optimizedAssembly\":");
            String(result, lowered.Optimized.Generate());
            result.Append(",\"assembly\":");
            String(result, lowered.Optimized.GenerateStructured());
            result.Append(",\"rawLowered\":");
            String(result, lowered.Raw.GenerateStructured());
            result.Append(",\"readOnly\":");
            result.Append(declaration.IsReadOnlySource ? "true" : "false");
            result.Append(",\"owner\":");
            String(result, lowered.Raw.Owner);
            result.Append(",\"receiverType\":");
            String(result, lowered.Raw.ReceiverType);
            result.Append(",\"specializationKey\":");
            String(result, lowered.Raw.SpecializationKey);
            result.Append(",\"pure\":");
            result.Append(lowered.Raw.IsPure ? "true" : "false");
            result.Append(",\"pureInlines\":");
            Number(result, lowered.Raw.PureInlines);
            result.Append(",\"parameters\":[");
            for (size_t i = 0; i < lowered.Raw.Parameters.Count(); ++i)
            {
                if (i)
                    result.Append(",");
                const auto& parameter = lowered.Raw.Parameters[i];
                result.Append("{\"name\":");
                String(result, parameter.Name);
                result.Append(",\"direction\":");
                String(result, Text(parameter.IsOutput ? "out" : "in"));
                Text type = parameter.Type.Name;
                type.Append(parameter.Type.ArrayShape.CStr());
                result.Append(",\"type\":");
                String(result, type);
                result.Append(",\"reference\":");
                result.Append(parameter.IsReference ? "true" : "false");
                result.Append(",\"const\":");
                result.Append(parameter.IsReadOnly ? "true" : "false");
                result.Append("}");
            }
            result.Append("]");
            result.Append(",\"stats\":{\"before\":");
            Number(result, lowered.Optimization.Before);
            result.Append(",\"after\":");
            Number(result, lowered.Optimization.After);
            result.Append(",\"threaded\":");
            Number(result, lowered.Optimization.Threaded);
            result.Append(",\"blocksInlined\":");
            Number(result, lowered.Optimization.BlocksInlined);
            result.Append(",\"redundantJumps\":");
            Number(result, lowered.Optimization.RedundantJumps);
            result.Append(",\"unreachable\":");
            Number(result, lowered.Optimization.Unreachable);
            result.Append(",\"movesRemoved\":");
            Number(result, lowered.Optimization.MovesRemoved);
            result.Append(",\"constantsPropagated\":");
            Number(result, lowered.Optimization.ConstantsPropagated);
            result.Append(",\"unusedLabels\":");
            Number(result, lowered.Optimization.UnusedLabels);
            result.Append("}");
            const auto map = [&](const char* key, const AssemblyProgram& program)
            {
                result.Append(",\"");
                result.Append(key);
                result.Append("\":[");
                for (size_t i = 0; i < program.Origins.Count(); ++i)
                {
                    if (i)
                        result.Append(",");
                    result.Append("{\"instruction\":");
                    Number(result, i);
                    result.Append(",\"node\":");
                    String(result, program.Origins[i].Node);
                    result.Append(",\"instance\":");
                    String(result, program.Origins[i].Instance);
                    result.Append(",\"line\":");
                    Number(result, program.Origins[i].Line);
                    result.Append("}");
                }
                result.Append("]");
            };
            map("rawSourceMap", lowered.Raw);
            map("sourceMap", lowered.Optimized);
            result.Append(",\"slots\":[");
            for (size_t i = 0; i < lowered.Raw.Slots.Count(); ++i)
            {
                if (i)
                    result.Append(",");
                const auto& slot = lowered.Raw.Slots[i];
                result.Append("{\"name\":");
                String(result, slot.Name);
                result.Append(",\"sourceName\":");
                String(result, slot.SourceName);
                Text type = slot.Type.Name;
                type.Append(slot.Type.ArrayShape.CStr());
                result.Append(",\"type\":");
                String(result, type);
                result.Append(",\"input\":");
                result.Append(slot.IsInput ? "true" : "false");
                result.Append(",\"output\":");
                result.Append(slot.IsOutput ? "true" : "false");
                result.Append(",\"reference\":");
                result.Append(slot.IsReference ? "true" : "false");
                result.Append("}");
            }
            result.Append("],\"entries\":[");
            for (size_t i = 0; i < lowered.Raw.Entries.Count(); ++i)
            {
                if (i)
                    result.Append(",");
                String(result, lowered.Raw.Entries[i]);
            }
            result.Append("],\"execOutputs\":[");
            for (size_t i = 0; i < lowered.Raw.ExecOutputs.Count(); ++i)
            {
                if (i)
                    result.Append(",");
                String(result, lowered.Raw.ExecOutputs[i]);
            }
            result.Append("],\"callees\":[");
            for (size_t i = 0; i < lowered.Raw.Callees.Count(); ++i)
            {
                if (i)
                    result.Append(",");
                result.Append("{\"symbol\":");
                String(result, lowered.Raw.Callees[i].Symbol);
                result.Append(",\"displayName\":");
                String(result, lowered.Raw.Callees[i].DisplayName);
                result.Append("}");
            }
            result.Append("]");
            result.Append(",\"operandMetadata\":[");
            bool firstOperand = true;
            for (size_t i = 0; i < lowered.Optimized.Code.Count(); ++i)
                for (size_t p = 0; p < lowered.Optimized.Code[i].Paramiters.Count(); ++p)
                {
                    const auto& operand = lowered.Optimized.Code[i].Paramiters[p];
                    if (!firstOperand)
                        result.Append(",");
                    firstOperand = false;
                    result.Append("{\"instruction\":");
                    Number(result, i);
                    result.Append(",\"operand\":");
                    Number(result, p);
                    result.Append(",\"text\":");
                    String(result, operand.ParamiterText);
                    result.Append(",\"kind\":");
                    Number(result, unsigned(operand.Operand));
                    result.Append(",\"flow\":");
                    String(result, operand.DefincionFlow == AssemblyInstruction::Paramiter::Output ? "out" : "in");
                    result.Append(",\"type\":");
                    String(result, operand.DefincionType.Name);
                    result.Append(",\"readonly\":");
                    result.Append(operand.IsReadOnly ? "true" : "false");
                    result.Append(",\"runtimeType\":");
                    result.Append(operand.RuntimeType ? "true" : "false");
                    result.Append("}");
                }
            result.Append("]");
            if (selection.Length())
            {
                const auto selected = [&](const AssemblyProgram& program)
                {
                    Text text;
                    for (size_t i = 0; i < program.Code.Count(); ++i)
                        if (program.Origins[i].Instance.Equals(selection))
                        {
                            auto op = program.Code[i];
                            const auto line = op.Generate();
                            text.Append(line.CStr());
                            text.Append("\n");
                        }
                    return text;
                };
                result.Append(",\"selection\":{\"node\":");
                String(result, selection);
                result.Append(",\"rawAssembly\":");
                String(result, selected(lowered.Raw));
                result.Append(",\"optimizedAssembly\":");
                String(result, selected(lowered.Optimized));
                result.Append("}");
            }
            result.Append("}");
        }
        bool OptimizeFlag(Json& json, const Json::Range& root, bool& optimize)
        {
            optimize = true;
            Json::Range field;
            if (!json.Find(root, "optimize", field))
                return true;
            if (field.Type != Json::Kind::Boolean)
                return false;
            optimize = json.Raw(field).Equals(Text("true"));
            return true;
        }
        bool ReadConstants(Json& json,
                           const Json::Range& root,
                           const char* key,
                           AssemblyPreprocessor::Constants& constants,
                           Text& error)
        {
            Json::Range object, value;
            if (!json.Find(root, key, object))
                return true;
            if (object.Type != Json::Kind::Object)
            {
                error = Text("Compile-time constants must be an object.");
                return false;
            }
            Text name;
            for (size_t i = 0; json.MemberAt(object, i, name, value); ++i)
            {
                const auto text = json.Raw(value);
                size_t number = 0;
                if (value.Type != Json::Kind::Number || !text.Length())
                {
                    error = Text("Compile-time counts must be non-negative integers.");
                    return false;
                }
                for (size_t n = 0; n < text.Length(); ++n)
                {
                    if (!VEUtils::IsDigit(text[n]) || number > (SIZE_MAX - static_cast<size_t>(text[n] - '0')) / 10)
                    {
                        error = Text("Compile-time count is invalid or overflowing.");
                        return false;
                    }
                    number = number * 10 + static_cast<size_t>(text[n] - '0');
                }
                AssemblyPreprocessor::Constant constant;
                constant.Name = name;
                constant.Value = number;
                constants.Add(constant);
            }
            return true;
        }
        bool ReadSpecialization(Json& json,
                                const Json::Range& root,
                                NodeLowerer::Specialization& specialization,
                                Text& error)
        {
            AssemblyPreprocessor::Constants constants;
            if (!ReadConstants(json, root, "arrayCounts", constants, error))
                return false;
            for (const auto& value : constants)
            {
                NodeLowerer::ArrayCount count;
                count.Pin = value.Name;
                count.Count = value.Value;
                specialization.ArrayCounts.Add(count);
            }
            return true;
        }
        const char* LookupStatus(FunctionLookup::Status status)
        {
            using S = FunctionLookup::Status;
            return status == S::Found                ? "found"
                   : status == S::Ambiguous          ? "ambiguous"
                   : status == S::NoMatchingOverload ? "no_matching_overload"
                                                     : "not_found";
        }
        bool Arguments(Json& json, const Json::Range& root, FunctionLookup::Arguments& arguments, Text& error)
        {
            Json::Range array, item, field;
            if (!json.Find(root, "arguments", array))
                return true;
            if (array.Type != Json::Kind::Array)
            {
                error = Text("arguments must be an array of type names or typed argument objects.");
                return false;
            }
            for (size_t i = 0; json.ElementAt(array, i, item); ++i)
            {
                FunctionLookup::Argument argument;
                Text type;
                if (item.Type == Json::Kind::String)
                    json.GetString(item, type);
                else if (item.Type == Json::Kind::Object)
                {
                    if (!json.Find(item, "type", field) || !json.GetString(field, type))
                    {
                        error = Text("Typed arguments require a type string.");
                        return false;
                    }
                    if (json.Find(item, "lvalue", field))
                    {
                        if (field.Type != Json::Kind::Boolean)
                        {
                            error = Text("lvalue must be boolean.");
                            return false;
                        }
                        argument.IsLValue = json.Raw(field).Equals(Text("true"));
                    }
                    if (json.Find(item, "readonly", field))
                    {
                        if (field.Type != Json::Kind::Boolean)
                        {
                            error = Text("readonly must be boolean.");
                            return false;
                        }
                        argument.IsReadOnly = json.Raw(field).Equals(Text("true"));
                    }
                }
                else
                {
                    error = Text("Invalid typed argument.");
                    return false;
                }
                size_t shape = 0;
                while (shape < type.Length() && type[shape] != '[')
                    ++shape;
                if (!shape)
                {
                    error = Text("Argument type cannot be empty.");
                    return false;
                }
                const auto name = type.Substring(0, shape);
                argument.Type = TypeInfo::FromName(name.CStr());
                argument.Type.ArrayShape = type.Substring(shape);
                arguments.Add(static_cast<FunctionLookup::Argument&&>(argument));
            }
            return true;
        }
        FunctionLookup::Candidate ResolveNode(
            Source& source, const Text& target, Json& json, const Json::Range& root, Text& error)
        {
            FunctionLookup lookup(source);
            Json::Range field;
            if (json.Find(root, "arguments", field))
            {
                FunctionLookup::Arguments arguments;
                if (!Arguments(json, root, arguments, error))
                    return {};
                const auto result = lookup.Resolve(target.CStr(), arguments);
                if (result.State == FunctionLookup::Status::Found)
                    return result.Match;
                error = Text(LookupStatus(result.State));
                error.Append(": ");
                error.Append(target.CStr());
                for (const auto& candidate : result.Named)
                {
                    error.Append("\nCandidate: ");
                    error.Append(candidate.QualifiedName.CStr());
                }
                return {};
            }
            const auto candidates = lookup.Collect(target.CStr());
            if (candidates.Count() == 1)
                return candidates[0];
            error =
                Text(candidates.Count() ? "Ambiguous declaration name; supply typed arguments for overload resolution."
                                        : "Node declaration not found.");
            return {};
        }
        void Result(Text& result, bool ok, const Text& generated, const Text& error)
        {
            result = Text(ok ? "{\"ok\":true,\"source\":" : "{\"ok\":false,\"source\":");
            String(result, generated);
            result.Append(",\"error\":");
            String(result, error);
            result.Append(",\"diagnostics\":[");
            for (size_t i = 0; i < Diagnostic::Count(); ++i)
            {
                if (i)
                    result.Append(",");
                String(result, Diagnostic::Get(i));
            }
            result.Append("]}");
        }

        template <typename Sections> bool ReadAttributes(const Text& text, Sections& attributes)
        {
            Source source;
            Text wrapper = text;
            wrapper.Append(" node AttributeHolder() {}");
            source.Parshe(wrapper);
            if (source.HasErrors() || source.GlobalAttributes.Count())
                return false;
            NodeDeclaration* declaration = nullptr;
            for (const auto& anchor : source.Anchors)
            {
                auto* candidate = dynamic_cast<NodeDeclaration*>(anchor.Get());
                if (candidate)
                {
                    if (declaration || !candidate->Name.Equals(Text("AttributeHolder")))
                        return false;
                    declaration = candidate;
                }
                else if (dynamic_cast<IContainer*>(anchor.Get()))
                    return false;
            }
            if (!declaration)
                return false;
            attributes = declaration->Attributes;
            return true;
        }

        bool ValidName(const Text& name)
        {
            if (!name.Length())
                return false;
            for (size_t i = 0; i < name.Length(); ++i)
                if (!(VEUtils::IsLetter(name[i]) || name[i] == '_' || (i && VEUtils::IsDigit(name[i]))))
                    return false;
            return true;
        }

        bool Configure(Json& json, const Json::Range& root, NodeInstance& instance, Text& error)
        {
            Json::Range field, map;
            Text attributes;
            if (json.Find(root, "name", field) && (!json.GetString(field, instance.Name) || !ValidName(instance.Name)))
            {
                error = Text("name must be a valid instance identifier.");
                return false;
            }
            if (json.Find(root, "attributes", field) &&
                (!json.GetString(field, attributes) || !ReadAttributes(attributes, instance.Attributes)))
            {
                error = Text("Invalid instance attributes.");
                return false;
            }
            for (int kind = 0; kind < 2; ++kind)
            {
                if (!json.Find(root, kind ? "pinAttributes" : "inputs", map))
                    continue;
                if (map.Type != Json::Kind::Object)
                {
                    error = Text("inputs and pinAttributes must be objects keyed by pin name.");
                    return false;
                }
                Text name, value;
                for (size_t i = 0; json.MemberAt(map, i, name, field); ++i)
                {
                    PinInstance* match = nullptr;
                    for (auto& pin : instance.Pins)
                        if (pin.GetDeclaration() && pin.GetDeclaration()->Name.Equals(name))
                            match = &pin;
                    if (!match)
                    {
                        error = Text("Unknown pin: ");
                        error.Append(name.CStr());
                        return false;
                    }
                    if (!json.GetString(field, value))
                    {
                        error = Text("Input expressions and pin attributes must be strings.");
                        return false;
                    }
                    if (kind)
                    {
                        if (!ReadAttributes(value, match->Attributes))
                        {
                            error = Text("Invalid pin attributes.");
                            return false;
                        }
                    }
                    else
                    {
                        if (match->GetDeclaration()->Flow != VariableDeclaration::Direction::In)
                        {
                            error = Text("Cannot set an output pin as an input expression.");
                            return false;
                        }
                        match->Expression = value;
                    }
                }
            }
            return true;
        }

        Source::Anchor FindAnchor(Source& source, const Text& path)
        {
            Source::Anchor found;
            size_t matches = 0;
            // Look up an owning anchor as well as a pointer, so edited declarations stay
            // valid until the document session is replaced.
            const auto visit = [&](const auto& self, const Source::Anchor& anchor, const Text& prefix) -> void
            {
                auto* container = dynamic_cast<IContainer*>(anchor.Get());
                if (!container)
                    return;
                Text name = prefix;
                if (name.Length())
                    name.Append(".");
                name.Append(container->Name.CStr());
                if (name.Equals(path))
                {
                    found = anchor;
                    ++matches;
                }
                for (const auto& child : container->Declarations)
                    self(self, child, name);
                for (const auto& propertyAnchor : container->Properties)
                {
                    const auto* property = static_cast<const PropertyDeclaration*>(propertyAnchor.Get());
                    if (!property)
                        continue;
                    Text scope = name;
                    scope.Append(".");
                    scope.Append(property->Name.CStr());
                    if (property->Getter)
                        self(self, property->Getter, scope);
                    if (property->Setter)
                        self(self, property->Setter, scope);
                }
            };
            for (const auto& anchor : source.Anchors)
                visit(visit, anchor, Text());
            return matches == 1 ? found : Source::Anchor();
        }
    } // namespace

    struct GeneratorHost::ExecutionSession
    {
        Source SourceFile;
        AssemblyProgram Program;
        VoidScriptRuntime::Interpreter VM;
    };
    GeneratorHost::~GeneratorHost()
    {
        delete _execution;
    }
    namespace
    {
        using namespace VoidScriptRuntime;
        void RuntimeValue(Text& result, const RegisterWord& word)
        {
            char text[96];
            if (word.Type == Scalar::F32 || word.Type == Scalar::F64)
            {
                double value;
                if (word.Type == Scalar::F32)
                {
                    float f;
                    const uint32_t bits = uint32_t(word.Bits);
                    memcpy(&f, &bits, 4);
                    value = f;
                }
                else
                    memcpy(&value, &word.Bits, 8);
                if (!isfinite(value))
                    result.Append("null");
                else
                {
                    snprintf(text, sizeof(text), "%.17g", value);
                    result.Append(text);
                }
            }
            else if (word.Type == Scalar::Boolean)
                result.Append(word.Bits ? "true" : "false");
            else if (word.Type == Scalar::I8 || word.Type == Scalar::I16 || word.Type == Scalar::I32 ||
                     word.Type == Scalar::I64)
            {
                uint64_t bits = word.Bits;
                const size_t width = Interpreter::ScalarSize(word.Type) * 8;
                if (width < 64)
                {
                    const uint64_t mask = (uint64_t(1) << width) - 1;
                    bits &= mask;
                    if (bits & (uint64_t(1) << (width - 1)))
                        bits |= ~mask;
                }
                int64_t value;
                memcpy(&value, &bits, 8);
                snprintf(text, sizeof(text), "%lld", static_cast<long long>(value));
                result.Append(text);
            }
            else if (word.Type == Scalar::Unset || word.Type == Scalar::F16 || word.Type == Scalar::Opaque)
                result.Append("null");
            else
            {
                snprintf(text, sizeof(text), "%llu", static_cast<unsigned long long>(word.Bits));
                result.Append(text);
            }
        }
        void ExecutionView(Interpreter& vm, const AssemblyProgram& program, Text& result)
        {
            const auto state = vm.State();
            const auto& diagnostic = vm.Diagnostic();
            result = Text(state == ExecutionState::Failed      ? "{\"ok\":false,\"state\":\"failed\""
                          : state == ExecutionState::Suspended ? "{\"ok\":true,\"state\":\"suspended\""
                                                               : "{\"ok\":true,\"state\":\"completed\"");
            if (diagnostic.Error != ExecutionError::None)
            {
                result.Append(",\"error\":");
                String(result, Interpreter::ErrorName(diagnostic.Error));
                result.Append(",\"instruction\":");
                Number(result, diagnostic.Instruction);
                result.Append(",\"operand\":");
                Number(result, diagnostic.Operand);
                result.Append(",\"line\":");
                Number(result, diagnostic.Source.Line);
            }
            else if (state == ExecutionState::Suspended && diagnostic.Source.Line)
            {
                result.Append(",\"instruction\":");
                Number(result, diagnostic.Instruction);
                result.Append(",\"line\":");
                Number(result, diagnostic.Source.Line);
            }
            result.Append(",\"outputs\":{");
            bool comma = false;
            for (const auto& parameter : program.Parameters)
                if (parameter.IsOutput && !parameter.Type.Name.Equals(Text("exec")))
                {
                    const auto storage = vm.Storage(parameter.Name.CStr());
                    RegisterWord value;
                    value.Type = storage.Type;
                    if (storage.Address && storage.Size <= 8)
                        memcpy(&value.Bits, storage.Address, storage.Size);
                    if (comma)
                        result.Append(",");
                    comma = true;
                    String(result, parameter.Name);
                    result.Append(":");
                    RuntimeValue(result, value);
                }
            result.Append("},\"registers\":[");
            comma = false;
            auto* registers = vm.Registers();
            for (size_t i = 0; registers && i < 100; ++i)
                if (registers[i].Type != Scalar::Unset)
                {
                    if (comma)
                        result.Append(",");
                    comma = true;
                    result.Append("{\"index\":");
                    Number(result, i);
                    result.Append(",\"type\":");
                    Number(result, static_cast<unsigned>(registers[i].Type));
                    result.Append(",\"value\":");
                    RuntimeValue(result, registers[i]);
                    char bits[32];
                    snprintf(bits, sizeof(bits), "0x%016llx", static_cast<unsigned long long>(registers[i].Bits));
                    result.Append(",\"bits\":");
                    String(result, bits);
                    result.Append("}");
                }
            result.Append("]}");
        }
        bool RuntimeInput(const Text& text, RuntimeStorage storage)
        {
            if (!storage.Address || !storage.Size || storage.Size > 8 || storage.Type == Scalar::Opaque ||
                storage.Type == Scalar::Pointer || storage.Type == Scalar::F16)
                return false;
            if (storage.Type == Scalar::Boolean)
            {
                if (!text.Equals(Text("true")) && !text.Equals(Text("false")))
                    return false;
                const unsigned char value = text.Equals(Text("true"));
                memcpy(storage.Address, &value, 1);
                return true;
            }
            char* end = nullptr;
            errno = 0;
            uint64_t bits = 0;
            if (storage.Type == Scalar::F32 || storage.Type == Scalar::F64)
            {
                const double value = strtod(text.CStr(), &end);
                if (!isfinite(value))
                    return false;
                if (storage.Type == Scalar::F64)
                    memcpy(&bits, &value, 8);
                else
                {
                    const float f = static_cast<float>(value);
                    if (!isfinite(f))
                        return false;
                    memcpy(&bits, &f, 4);
                }
            }
            else
            {
                const bool sign = storage.Type == Scalar::I8 || storage.Type == Scalar::I16 ||
                                  storage.Type == Scalar::I32 || storage.Type == Scalar::I64;
                if (sign)
                {
                    const long long value = strtoll(text.CStr(), &end, 10);
                    const size_t width = storage.Size * 8;
                    if (width < 64 && (value < -(int64_t(1) << (width - 1)) || value >= (int64_t(1) << (width - 1))))
                        return false;
                    bits = uint64_t(value);
                }
                else
                {
                    if (text.Length() && text[0] == '-')
                        return false;
                    bits = strtoull(text.CStr(), &end, 10);
                    if (storage.Size < 8 && bits >= (uint64_t(1) << (storage.Size * 8)))
                        return false;
                }
            }
            if (errno == ERANGE || !end || end == text.CStr() || *end)
                return false;
            memcpy(storage.Address, &bits, storage.Size);
            return true;
        }
    } // namespace
    bool GeneratorHost::Execute(const Text& method, const Text& paramsJson, Text& result)
    {
        const bool run = method.Equals(Text("assembly.execute")), resume = method.Equals(Text("assembly.resume"));
        if (!run && !resume)
            return false;
        if (resume)
        {
            if (!_execution || _execution->VM.State() != ExecutionState::Suspended)
            {
                Result(result, false, Text(), Text("No suspended assembly execution."));
                return true;
            }
            _execution->VM.Resume();
            ExecutionView(_execution->VM, _execution->Program, result);
            return true;
        }
        Json json(paramsJson);
        Json::Range root, field;
        Text text, target, error;
        if (!json.Parse(root) || !json.Find(root, "source", field) || !json.GetString(field, text) ||
            !json.Find(root, "declaration", field) || !json.GetString(field, target))
        {
            Result(result, false, Text(), Text("Expected source and declaration strings."));
            return true;
        }
        auto* execution = new ExecutionSession;
        execution->SourceFile.Parshe(text);
        if (!ImportSource(execution->SourceFile, text, error))
        {
            delete execution;
            Result(result, false, Text(), error);
            return true;
        }
        execution->SourceFile = StandardLibrary::Compose(execution->SourceFile, ReadStandardLibrary());
        if (!ProjectNative(execution->SourceFile, error))
        {
            delete execution;
            Result(result, false, Text(), error);
            return true;
        }
        const auto selected = ResolveNode(execution->SourceFile, target, json, root, error);
        auto* declaration = selected.GetNode();
        if (execution->SourceFile.HasErrors() || !declaration)
        {
            delete execution;
            Result(result, false, Text(), error.Length() ? error : Text("Source has parse errors."));
            return true;
        }
        bool optimize;
        NodeLowerer::Specialization specialization;
        if (!OptimizeFlag(json, root, optimize) || !ReadSpecialization(json, root, specialization, error))
        {
            delete execution;
            Result(result, false, Text(), Text("Invalid optimize/arrayCounts options."));
            return true;
        }
        auto lowered = NodeLowerer::Lower(execution->SourceFile, *declaration, specialization, optimize);
        if (!lowered.Success)
        {
            delete execution;
            Result(result, false, Text(), lowered.Error);
            return true;
        }
        execution->Program = static_cast<AssemblyProgram&&>(lowered.Optimized);
        VoidScriptRuntime::ExecutionDiagnostic diagnostic;
        VoidScriptRuntime::InterpreterHost executionHost;
        executionHost.Symbols = &execution->SourceFile;
        executionHost.Yield = [](void*, bool async) -> bool { return async; };
        executionHost.DebugBreak = [](void*, const VoidScriptRuntime::ExecutionDiagnostic&) -> bool { return true; };
        if (!execution->VM.Bind(execution->Program, executionHost, nullptr, diagnostic))
        {
            delete execution;
            Result(result, false, Text(), Text(VoidScriptRuntime::Interpreter::ErrorName(diagnostic.Error)));
            return true;
        }
        Json::Range inputs, item;
        Text name;
        if (json.Find(root, "inputs", inputs))
        {
            if (inputs.Type != Json::Kind::Object)
            {
                delete execution;
                Result(result, false, Text(), Text("inputs must be an object."));
                return true;
            }
            for (size_t i = 0; json.MemberAt(inputs, i, name, item); ++i)
            {
                const auto storage = execution->VM.Storage(name.CStr());
                if (!RuntimeInput(json.Raw(item), storage))
                {
                    delete execution;
                    Result(result, false, Text(), Text("Input value/type is invalid."));
                    return true;
                }
            }
        }
        Text entry;
        if (json.Find(root, "entry", field) && !json.GetString(field, entry))
        {
            delete execution;
            Result(result, false, Text(), Text("entry must be a label string."));
            return true;
        }
        delete _execution;
        _execution = execution;
        execution->VM.Begin(entry.Length() ? entry.CStr() : nullptr);
        ExecutionView(execution->VM, execution->Program, result);
        return true;
    }

    bool GeneratorHost::Invoke(const Text& method, const Text& paramsJson, Text& result)
    {
        if (method.Equals(Text("standard.source")))
        {
            Result(result, true, ReadStandardLibrary(false), Text());
            return true;
        }
        if (Execute(method, paramsJson, result))
            return true;
        if (SourceTools(method, paramsJson, result))
            return true;
        if (Construct(method, paramsJson, result))
            return true;
        if (method.Equals(Text("echo")))
        {
            result = paramsJson;
            return true;
        }
        if (method.Equals(Text("assembly.preprocess")))
        {
            Json json(paramsJson);
            Json::Range root, field;
            Text source, error;
            if (!json.Parse(root) || !json.Find(root, "source", field) || !json.GetString(field, source))
            {
                Result(result, false, Text(), Text("Expected source string."));
                return true;
            }
            AssemblyPreprocessor::Constants constants;
            if (!ReadConstants(json, root, "constants", constants, error))
            {
                Result(result, false, Text(), error);
                return true;
            }
            const auto expanded = AssemblyPreprocessor::Expand(Tokenizer::Tokenize(source), constants);
            Text generated;
            if (expanded.Success)
                for (const auto& token : expanded.Expanded)
                    generated.Append(token.text.CStr());
            Result(result, expanded.Success, generated, expanded.Error);
            return true;
        }
        const bool roundtrip = method.Equals(Text("source.generate"));
        const bool lowerModule = method.Equals(Text("source.lower"));
        const bool build = method.Equals(Text("node.build"));
        const bool resolve = method.Equals(Text("node.resolve"));
        const bool specialize = method.Equals(Text("node.specialize"));
        const bool assembly = method.Equals(Text("node.assembly")) || method.Equals(Text("assembly.validate"));
        const bool inlineAccessors = method.Equals(Text("assembly.inlineAccessors"));
        const bool registers = method.Equals(Text("assembly.registers"));
        if (!roundtrip && !lowerModule && !build && !resolve && !specialize && !assembly && !registers &&
            !inlineAccessors && !method.Equals(Text("node.generate")))
            return false;
        Diagnostic::Clear();
        Json json(paramsJson);
        Json::Range root, field;
        Text input, error, generated;
        if (!json.Parse(root) || root.Type != Json::Kind::Object || !json.Find(root, "source", field) ||
            !json.GetString(field, input))
        {
            Result(result, false, generated, Text("Expected params.source string."));
            return true;
        }
        Source source;
        source.Parshe(input);
        if (roundtrip)
        {
            generated = source.Generate();
            Result(result,
                   !source.HasErrors(),
                   generated,
                   source.HasErrors() ? Text("Source has parse errors; original layout retained.") : Text());
            return true;
        }
        if (source.HasErrors())
        {
            Result(result, false, generated, Text("Declaration source has parse errors."));
            return true;
        }
        if (!ImportSource(source, input, error))
        {
            Result(result, false, Text(), error);
            return true;
        }
        source = StandardLibrary::Compose(source, ReadStandardLibrary());
        if (!ProjectNative(source, error))
        {
            Result(result, false, generated, error);
            return true;
        }
        if (lowerModule)
        {
            bool optimize;
            if (!OptimizeFlag(json, root, optimize))
            {
                Result(result, false, Text(), Text("optimize must be boolean."));
                return true;
            }
            const auto lowered = NodeLowerer::LowerModule(source, optimize, nullptr, true, false);
            Result(result, lowered.Success, lowered.Generate(), lowered.Error);
            return true;
        }
        Text target;
        if (!json.Find(root, "declaration", field) || !json.GetString(field, target))
        {
            Result(result, false, generated, Text("Expected params.declaration qualified name."));
            return true;
        }
        if (resolve || specialize)
        {
            FunctionLookup::Arguments arguments;
            if (!Arguments(json, root, arguments, error))
            {
                Result(result, false, generated, error);
                return true;
            }
            const auto match = FunctionLookup(source).Resolve(target.CStr(), arguments);
            if (specialize)
            {
                if (match.State != FunctionLookup::Status::Found)
                {
                    Result(result, false, Text(), Text("No unique typed specialization target."));
                    return true;
                }
                const auto concrete = WildcardSpecializer::Generate(*match.Match.GetNode(), match.Wildcards);
                if (!concrete.Success)
                {
                    Result(result, false, Text(), concrete.Error);
                    return true;
                }
                result = Text("{\"ok\":true,\"source\":");
                String(result, concrete.SourceText);
                result.Append(",\"specializationKey\":");
                String(result, concrete.Key);
                result.Append(",\"runtimeDispatch\":");
                result.Append(concrete.NeedsRuntimeDispatch ? "true}" : "false}");
                return true;
            }
            result = Text(match.State == FunctionLookup::Status::Found ? "{\"ok\":true," : "{\"ok\":false,");
            result.Append("\"status\":");
            String(result, LookupStatus(match.State));
            result.Append(",\"readOnly\":");
            result.Append(match.Match.GetNode() && match.Match.GetNode()->IsReadOnlySource ? "true" : "false");
            result.Append(",\"qualifiedName\":");
            String(result, match.Match.QualifiedName);
            result.Append(",\"candidates\":[");
            for (size_t i = 0; i < match.Named.Count(); ++i)
            {
                if (i)
                    result.Append(",");
                result.Append("{\"name\":");
                String(result, match.Named[i].QualifiedName);
                result.Append(",\"inputs\":[");
                const auto* node = match.Named[i].GetNode();
                // Counts describe declared pins, excluding default-mode virtual pins.
                bool first = true;
                for (size_t p = 0; p < node->InputPins.Count(); ++p)
                {
                    const auto* pin = node->GetInputPin(p);
                    if (pin->DeclaredType.Name.Equals(Text("exec")))
                        continue;
                    if (!first)
                        result.Append(",");
                    first = false;
                    result.Append("{\"name\":");
                    String(result, pin->Name);
                    Text type = pin->DeclaredType.Name;
                    type.Append(pin->DeclaredType.ArrayShape.CStr());
                    result.Append(",\"type\":");
                    String(result, type);
                    result.Append(",\"reference\":");
                    result.Append(pin->IsReference ? "true" : "false");
                    result.Append(",\"const\":");
                    result.Append(pin->IsConst ? "true" : "false");
                    result.Append(",\"default\":");
                    result.Append(pin->HasDefault ? "true" : "false");
                    result.Append("}");
                }
                result.Append("],\"execution\":");
                const auto mode = node->GetExecutionKind();
                String(result,
                       mode == NodeDeclaration::ExecutionKind::Explicit ? "explicit"
                       : mode == NodeDeclaration::ExecutionKind::Pure   ? "pure"
                                                                        : "implicit");
                result.Append(",\"execInputs\":");
                Number(result, node->GetExecPinCount(VariableDeclaration::Direction::In));
                result.Append(",\"execOutputs\":");
                Number(result, node->GetExecPinCount(VariableDeclaration::Direction::Out));
                result.Append("}");
            }
            result.Append("]}");
            return true;
        }
        const auto selected = ResolveNode(source, target, json, root, error);
        auto* declaration = selected.GetNode();
        if (!declaration)
        {
            Result(result, false, generated, error);
            return true;
        }
        if (registers)
        {
            auto lowered = NodeLowerer::Lower(source, *declaration, false);
            if (!lowered.Success)
            {
                Result(result, false, Text(), lowered.Error);
                return true;
            }
            Json::Range temporaries, item, name, type;
            if (!json.Find(root, "temporaries", temporaries) || temporaries.Type != Json::Kind::Array)
            {
                Result(result, false, Text(), Text("Expected typed temporaries array for register allocation."));
                return true;
            }
            for (size_t i = 0; json.ElementAt(temporaries, i, item); ++i)
            {
                AssemblyProgram::Slot slot;
                Text spelling;
                if (!json.Find(item, "name", name) || !json.GetString(name, slot.Name) ||
                    !json.Find(item, "type", type) || !json.GetString(type, spelling))
                {
                    Result(result, false, Text(), Text("Temporary needs name/type strings."));
                    return true;
                }
                for (const auto& existing : lowered.Raw.Slots)
                    if (existing.Name.Equals(slot.Name))
                    {
                        Result(result, false, Text(), Text("Duplicate temporary storage name."));
                        return true;
                    }
                slot.SourceName = slot.Name;
                slot.Type = TypeInfo::FromName(spelling.CStr());
                lowered.Raw.Slots.Add(slot);
            }
            bool optimize;
            if (!OptimizeFlag(json, root, optimize))
            {
                Result(result, false, Text(), Text("optimize must be boolean."));
                return true;
            }
            if (!NodeLowerer::AssignRegisters(lowered.Raw, error, optimize))
            {
                Result(result, false, Text(), error);
                return true;
            }
            size_t removed = 0, propagated = 0;
            if (optimize && !AssemblyOptimizer::OptimizeMoves(lowered.Raw, removed, propagated, error))
            {
                Result(result, false, Text(), error);
                return true;
            }
            NodeLowerer::BindOperands(lowered.Raw);
            result = Text("{\"ok\":true,\"assembly\":");
            String(result, lowered.Raw.Generate());
            result.Append(",\"movesRemoved\":");
            Number(result, removed);
            result.Append(",\"constantsPropagated\":");
            Number(result, propagated);
            result.Append(",\"registers\":[");
            for (size_t i = 0; i < lowered.Raw.RegisterValues.Count(); ++i)
            {
                if (i)
                    result.Append(",");
                const auto& value = lowered.Raw.RegisterValues[i];
                result.Append("{\"name\":");
                String(result, lowered.Raw.Slots[value.Slot].SourceName);
                result.Append(",\"register\":");
                Number(result, value.Register);
                result.Append("}");
            }
            result.Append("]}");
            return true;
        }
        if (inlineAccessors)
        {
            auto lowered = NodeLowerer::Lower(source, *declaration, false);
            const auto fail = [&](const Text& message)
            {
                Result(result, false, Text(), message);
                return true;
            };
            if (!lowered.Success)
                return fail(lowered.Error);
            if (!json.Find(root, "receiver", field) || !json.GetString(field, lowered.Raw.Receiver) ||
                !lowered.Raw.Receiver.Length())
                return fail(Text("Expected a bound receiver identity."));
            Json::Range candidates, item, member;
            if (!json.Find(root, "accessors", candidates) || candidates.Type != Json::Kind::Array)
                return fail(Text("Expected accessors array."));
            AssemblyOptimizer::Accessors accessors;
            for (size_t i = 0; json.ElementAt(candidates, i, item); ++i)
            {
                AssemblyOptimizer::Accessor accessor;
                const auto read = [&](const char* key, Text& value)
                { return json.Find(item, key, member) && json.GetString(member, value); };
                Text kind, bodySource, bodyName;
                if (!read("symbol", accessor.Symbol) || !read("receiver", accessor.Receiver) ||
                    !read("storage", accessor.Storage) || !read("kind", kind) || !read("source", bodySource) ||
                    !read("declaration", bodyName))
                    return fail(
                        Text("Accessor needs symbol, receiver, storage, kind, source and declaration strings."));
                if (!kind.Equals(Text("get")) && !kind.Equals(Text("set")))
                    return fail(Text("Accessor kind must be get or set."));
                accessor.Getter = kind.Equals(Text("get"));
                if (json.Find(item, "writable", member))
                {
                    if (member.Type != Json::Kind::Boolean)
                        return fail(Text("writable must be boolean."));
                    accessor.Writable = json.Raw(member).Equals(Text("true"));
                }
                Source parsed;
                parsed.Parshe(bodySource);
                if (parsed.HasErrors())
                    return fail(Text("Accessor assembly has parse errors."));
                NodeDeclaration* body = nullptr;
                for (const auto& anchor : parsed.Anchors)
                    if (auto* candidate = dynamic_cast<NodeDeclaration*>(anchor.Get()))
                        if (candidate->Name.Equals(bodyName))
                        {
                            if (body)
                                return fail(Text("Ambiguous accessor body."));
                            body = candidate;
                        }
                if (!body || body->Type != NodeDeclaration::Assembly)
                    return fail(Text("Expected a compiled ASM accessor body."));
                auto compiled = NodeLowerer::Lower(*body, false);
                if (!compiled.Success)
                    return fail(compiled.Error);
                accessor.Body = static_cast<AssemblyProgram&&>(compiled.Raw);
                accessors.Add(static_cast<AssemblyOptimizer::Accessor&&>(accessor));
            }
            const auto before = lowered.Raw.Generate();
            size_t inlined = 0;
            if (!AssemblyOptimizer::InlineAccessors(lowered.Raw, accessors, inlined, error))
                return fail(error);
            AssemblyOptimizer::Stats stats;
            if (!AssemblyOptimizer::Optimize(lowered.Raw, stats, error))
                return fail(error);
            result = Text("{\"ok\":true,\"rawAssembly\":");
            String(result, before);
            result.Append(",\"optimizedAssembly\":");
            String(result, lowered.Raw.Generate());
            result.Append(",\"inlined\":");
            Number(result, inlined);
            result.Append(",\"sourceMap\":[");
            for (size_t i = 0; i < lowered.Raw.Origins.Count(); ++i)
            {
                if (i)
                    result.Append(",");
                result.Append("{\"instruction\":");
                Number(result, i);
                result.Append(",\"node\":");
                String(result, lowered.Raw.Origins[i].Node);
                result.Append(",\"instance\":");
                String(result, lowered.Raw.Origins[i].Instance);
                result.Append(",\"line\":");
                Number(result, lowered.Raw.Origins[i].Line);
                result.Append("}");
            }
            result.Append("]}");
            return true;
        }
        if (assembly)
        {
            bool optimize;
            if (!OptimizeFlag(json, root, optimize))
            {
                Result(result, false, Text(), Text("optimize must be boolean."));
                return true;
            }
            NodeLowerer::Specialization specialization;
            if (!ReadSpecialization(json, root, specialization, error))
            {
                Result(result, false, Text(), error);
                return true;
            }
            AssemblyView(*declaration, optimize, Text(), result, &source, &specialization);
            return true;
        }
        if (build)
        {
            const auto before = Diagnostic::Count();
            declaration->Build();
            const bool ok = Diagnostic::Count() == before;
            if (ok)
                generated = declaration->Generate();
            Result(result, ok, generated, ok ? Text() : Text("Cannot build node declaration."));
            return true;
        }
        NodeInstance instance;
        instance.Bind(declaration);
        instance.CallName = target;
        if (json.Find(root, "name", field) && !json.GetString(field, instance.Name))
        {
            Result(result, false, generated, Text("name must be a string."));
            return true;
        }
        Text attributes;
        if (json.Find(root, "attributes", field) &&
            (!json.GetString(field, attributes) || !ReadAttributes(attributes, instance.Attributes)))
        {
            Result(result, false, generated, Text("Invalid instance attributes."));
            return true;
        }
        Json::Range inputs, pinAttributes;
        const bool hasInputs = json.Find(root, "inputs", inputs);
        const bool hasPinAttributes = json.Find(root, "pinAttributes", pinAttributes);
        if ((hasInputs && inputs.Type != Json::Kind::Object) ||
            (hasPinAttributes && pinAttributes.Type != Json::Kind::Object))
        {
            Result(result, false, generated, Text("inputs and pinAttributes must be objects keyed by pin name."));
            return true;
        }
        for (auto& pin : instance.Pins)
        {
            const char* name = pin.GetDeclaration()->Name.CStr();
            if (hasInputs && json.Find(inputs, name, field) && !json.GetString(field, pin.Expression))
            {
                Result(result, false, generated, Text("Input expressions must be strings."));
                return true;
            }
            if (hasPinAttributes && json.Find(pinAttributes, name, field) &&
                (!json.GetString(field, attributes) || !ReadAttributes(attributes, pin.Attributes)))
            {
                Result(result, false, generated, Text("Invalid pin attributes."));
                return true;
            }
        }
        const bool ok = instance.TryGenerate(generated, error);
        Result(result, ok, generated, error);
        return true;
    }

    bool GeneratorHost::SourceTools(const Text& method, const Text& paramsJson, Text& result)
    {
        const bool open = method.Equals(Text("source.open")), inspect = method.Equals(Text("source.inspect")),
                   add = method.Equals(Text("source.addDeclaration")), member = method.Equals(Text("source.addMember")),
                   set = method.Equals(Text("source.setField")), readField = method.Equals(Text("source.readField"));
        if (!open && !inspect && !add && !member && !set && !readField)
            return false;
        Json json(paramsJson);
        Json::Range root, range;
        Text error, value, name;
        const auto fail = [&](const Text& why)
        {
            Result(result, false, Text(), why);
            return true;
        };
        if (!json.Parse(root) || root.Type != Json::Kind::Object)
            return fail(Text("Expected params object."));
        const auto read = [&](const char* key, Text& out)
        { return json.Find(root, key, range) && json.GetString(range, out); };
        if (open)
        {
            if (!read("source", value))
                return fail(Text("Expected source string."));
            Source candidate;
            candidate.Parshe(value);
            if (candidate.HasErrors())
                return fail(Text("Source has parse errors; current document unchanged."));
            _document = static_cast<Source&&>(candidate);
            _opened = true;
            _edited.Clear();
            Result(result, true, _document.Generate(), Text());
            return true;
        }
        if (!_opened)
            return fail(Text("Open a document with source.open or graph.open first."));
        if (_edited.Count())
            return fail(Text("Generate pending graph edits with graph.generate before source-tree edits."));
        if (add)
        {
            if (!read("declaration", value))
                return fail(Text("Expected declaration string."));
            if (!SourceModel::AddRoot(_document, value, error))
                return fail(error);
            Result(result, true, _document.Generate(), Text());
            return true;
        }
        VE_SourceReflect reflection(_document);
        VE_container container;
        if (read("container", name))
        {
            container = reflection.GetContainer(name.CStr());
            if (!container)
                return fail(Text("Container not found."));
        }
        if (member || set || readField)
        {
            if (!container)
                return fail(Text("Expected container name."));
            if (member)
            {
                if (!read("declaration", value))
                    return fail(Text("Expected member declaration."));
                if (!container.AddMember(value, error))
                    return fail(error);
            }
            else
            {
                if (!read("field", name))
                    return fail(Text("Expected field name."));
                auto field = container.GetField(name.CStr());
                if (!field)
                    return fail(Text("Field not found."));
                if (set)
                {
                    if (!read("initializer", value))
                        return fail(Text("Expected initializer source."));
                    if (!field.SetInitializer(value, error))
                        return fail(error);
                }
                else
                {
                    result = Text("{\"ok\":true,\"name\":");
                    String(result, field.GetName());
                    result.Append(",\"type\":");
                    auto type = field.GetType();
                    Text spelling = type.Name;
                    spelling.Append(type.ArrayShape);
                    String(result, spelling);
                    result.Append(",\"const\":");
                    result.Append(field.IsConst() ? "true" : "false");
                    result.Append(",\"initializer\":");
                    Text initializer;
                    if (auto* initial = field.GetValue())
                        for (const auto& token : initial->Tokens)
                            initializer.Append(token.text);
                    String(result, initializer);
                    result.Append("}");
                    return true;
                }
            }
            Result(result, true, _document.Generate(), Text());
            return true;
        }
        result = Text("{\"ok\":true,\"containers\":[");
        bool comma = false;
        for (const auto& anchor : _document.Anchors)
            if (auto* current = dynamic_cast<IContainer*>(anchor.Get()))
            {
                if (container && container.Declaration() != current)
                    continue;
                if (comma)
                    result.Append(",");
                comma = true;
                result.Append("{\"name\":");
                String(result, current->Name);
                result.Append(",\"kind\":");
                Number(result, static_cast<size_t>(current->GetKind()));
                result.Append(",\"fields\":[");
                for (size_t n = 0; n < current->Fields.Count(); ++n)
                {
                    if (n)
                        result.Append(",");
                    auto* field = current->GetField(n);
                    result.Append("{\"name\":");
                    String(result, field->Name);
                    result.Append(",\"type\":");
                    Text type = field->DeclaredType.Name;
                    type.Append(field->DeclaredType.ArrayShape);
                    String(result, type);
                    result.Append(",\"const\":");
                    result.Append(field->IsConst ? "true" : "false");
                    result.Append("}");
                }
                result.Append("],\"declarations\":[");
                bool childComma = false;
                for (const auto& child : current->Declarations)
                    if (auto* node = dynamic_cast<IContainer*>(child.Get()))
                    {
                        if (childComma)
                            result.Append(",");
                        childComma = true;
                        String(result, node->Name);
                    }
                result.Append("]}");
            }
        result.Append("]}");
        return true;
    }
    bool GeneratorHost::Construct(const Text& method, const Text& paramsJson, Text& result)
    {
        const bool open = method.Equals(Text("graph.open"));
        const bool declare = method.Equals(Text("graph.declare"));
        const bool add = method.Equals(Text("graph.addNode"));
        const bool inspect = method.Equals(Text("graph.inspect"));
        const bool generate = method.Equals(Text("graph.generate"));
        const bool setInput = method.Equals(Text("graph.setInput"));
        const bool setAttributes = method.Equals(Text("graph.setAttributes"));
        const bool remove = method.Equals(Text("graph.removeNode"));
        const bool members = method.Equals(Text("graph.members"));
        const bool assembly = method.Equals(Text("graph.assembly"));
        if (!open && !declare && !add && !inspect && !generate && !setInput && !setAttributes && !remove && !members &&
            !assembly)
            return false;
        Diagnostic::Clear();
        Json json(paramsJson);
        Json::Range root, field;
        Text error, value;
        const auto fail = [&](const char* message)
        {
            Result(result, false, Text(), Text(message));
            return true;
        };
        if (!json.Parse(root) || root.Type != Json::Kind::Object)
            return fail("Expected a params object.");
        const auto read = [&](const char* key, Text& out)
        { return json.Find(root, key, field) && json.GetString(field, out); };
        if (open || declare)
        {
            if (!read("source", value))
                return fail("Expected source string.");
            Source parsed;
            parsed.Parshe(value);
            if (parsed.HasErrors())
                return fail("Source has parse errors; current session unchanged.");
            if (open)
            {
                _edited.Clear();
                _document = static_cast<Source&&>(parsed);
                _opened = true;
                _nextName = 1;
                Result(result, true, _document.Generate(), Text());
                return true;
            }
            if (!_opened)
                return fail("Open a document with graph.open first.");
            NodeDeclaration* declaration = nullptr;
            for (const auto& anchor : parsed.Anchors)
                if (auto* container = dynamic_cast<IContainer*>(anchor.Get()))
                {
                    auto* node = dynamic_cast<NodeDeclaration*>(container);
                    if (!node || declaration)
                        return fail("graph.declare expects exactly one node/asm/macro/event definition.");
                    declaration = node;
                }
            if (!declaration)
                return fail("No node declaration supplied.");
            if (FindAnchor(_document, declaration->Name))
                return fail("Declaration name already exists.");
            auto separator = Source::MakeAnchor<Source::FileSegment>();
            Source::Line newline;
            newline.Raw = Text("\n");
            separator->GetLines().Add(newline);
            _document.Anchors.Add(separator);
            for (const auto& anchor : parsed.Anchors)
                _document.Anchors.Add(anchor);
            Result(result, true, value, Text());
            return true;
        }
        if (!_opened)
            return fail("Open a document with graph.open first.");
        if (generate)
        {
            // Check all required call inputs before changing any declaration's lines.
            for (const auto& anchor : _edited)
                for (const auto& instance : static_cast<NodeDeclaration*>(anchor.Get())->Instances)
                    if (instance && !instance->TryGenerate(value, error))
                    {
                        Result(result, false, Text(), error);
                        return true;
                    }
            for (const auto& anchor : _edited)
            {
                static_cast<NodeDeclaration*>(anchor.Get())->Build();
                if (Diagnostic::Count())
                    return fail("Cannot build edited declaration.");
            }
            Result(result, true, _document.Generate(), Text());
            return true;
        }
        Text ownerName;
        if (!read("owner", ownerName))
            return fail("Expected owner qualified declaration name.");
        const auto ownerAnchor = FindAnchor(_document, ownerName);
        if (members)
        {
            auto* owner = dynamic_cast<IContainer*>(ownerAnchor.Get());
            if (!owner)
                return fail("Owner declaration not found or ambiguous.");
            const auto accessName = [](VariableDeclaration::Access access)
            {
                using A = VariableDeclaration::Access;
                return access == A::Public      ? "public"
                       : access == A::Private   ? "private"
                       : access == A::Protected ? "protected"
                       : access == A::Internal  ? "internal"
                                                : "default";
            };
            result = Text("{\"ok\":true,\"members\":[");
            bool first = true;
            for (const auto& anchor : owner->Members)
            {
                if (!anchor)
                    continue;
                if (!first)
                    result.Append(",");
                first = false;
                result.Append("{\"name\":");
                if (const auto* variable = dynamic_cast<const VariableDeclaration*>(anchor.Get()))
                {
                    const auto* property = dynamic_cast<const PropertyDeclaration*>(variable);
                    String(result, variable->Name);
                    result.Append(",\"kind\":");
                    String(result, property ? "property" : "variable");
                    result.Append(",\"access\":");
                    String(result, accessName(variable->Accessibility));
                    result.Append(",\"type\":");
                    String(result, variable->DeclaredType.Name);
                    if (property)
                    {
                        result.Append(",\"reference\":");
                        result.Append(property->IsReference ? "true" : "false");
                        result.Append(",\"const\":");
                        result.Append(property->IsConst ? "true" : "false");
                        result.Append(",\"arrayShape\":");
                        String(result, property->DeclaredType.ArrayShape);
                        result.Append(",\"get\":");
                        result.Append(property->Getter ? "true" : "false");
                        result.Append(",\"set\":");
                        result.Append(property->Setter ? "true" : "false");
                    }
                }
                else if (const auto* declaration = dynamic_cast<const IContainer*>(anchor.Get()))
                {
                    String(result, declaration->Name);
                    const auto* node = dynamic_cast<const NodeDeclaration*>(declaration);
                    result.Append(",\"kind\":");
                    String(result, node ? (node->Type == NodeDeclaration::Event ? "event" : "node") : "container");
                    result.Append(",\"access\":");
                    String(result, accessName(declaration->Accessibility));
                }
                result.Append("}");
            }
            result.Append("]}");
            return true;
        }
        auto* owner = dynamic_cast<NodeDeclaration*>(ownerAnchor.Get());
        if (!owner)
            return fail("Owner node declaration not found or ambiguous.");
        if (assembly)
        {
            bool optimize;
            Text selection;
            if (!OptimizeFlag(json, root, optimize))
                return fail("optimize must be boolean.");
            if (json.Find(root, "node", field))
            {
                if (!json.GetString(field, selection))
                    return fail("node must be an instance name.");
                bool found = false;
                for (const auto& instance : owner->Instances)
                    if (instance && instance->Name.Equals(selection))
                        found = true;
                if (!found)
                    return fail("Selected node instance not found.");
            }
            NodeLowerer::Specialization specialization;
            if (!ReadSpecialization(json, root, specialization, error))
                return fail(error.CStr());
            AssemblyView(*owner, optimize, selection, result, &_document, &specialization);
            return true;
        }
        if (inspect)
        {
            result = Text("{\"ok\":true,\"nodes\":[");
            bool first = true;
            for (const auto& instance : owner->Instances)
            {
                if (!instance)
                    continue;
                if (!first)
                    result.Append(",");
                first = false;
                result.Append("{\"name\":");
                String(result, instance->Name);
                result.Append(",\"declaration\":");
                String(result, instance->CallName);
                result.Append(",\"attributesCount\":");
                Number(result, instance->Attributes.Count());
                result.Append(",\"pins\":[");
                for (size_t i = 0; i < instance->Pins.Count(); ++i)
                {
                    if (i)
                        result.Append(",");
                    const auto& pin = instance->Pins[i];
                    result.Append("{\"name\":");
                    String(result, pin.GetDeclaration()->Name);
                    result.Append(",\"direction\":");
                    String(result, pin.GetDeclaration()->Flow == VariableDeclaration::Direction::In ? "in" : "out");
                    result.Append(",\"expression\":");
                    String(result, pin.Expression);
                    result.Append(",\"attributesCount\":");
                    Number(result, pin.Attributes.Count());
                    result.Append("}");
                }
                result.Append("]}");
            }
            result.Append("]}");
            return true;
        }
        if (owner->Type != NodeDeclaration::Node && owner->Type != NodeDeclaration::Macro)
            return fail("Only node and macro bodies support high-level call instances.");
        if (owner->IsAutomaticAccessor)
            return fail("Automatic accessors have no editable node body.");
        NodeInstance* instance = nullptr;
        size_t instanceIndex = 0;
        if (add)
        {
            Text target;
            if (!read("declaration", target))
                return fail("Expected callee declaration name.");
            const auto selected = ResolveNode(_document, target, json, root, error);
            auto* callee = selected.GetNode();
            if (!callee)
            {
                Result(result, false, Text(), error);
                return true;
            }
            NodeInstance candidate;
            candidate.Bind(callee);
            candidate.CallName = target;
            // Auto names are deterministic within this document session.
            do
            {
                candidate.Name = Text("node");
                Number(candidate.Name, _nextName++);
                bool used = false;
                for (const auto& existing : owner->Instances)
                    if (existing && existing->Name.Equals(candidate.Name))
                        used = true;
                if (!used)
                    break;
            } while (true);
            if (!Configure(json, root, candidate, error))
            {
                Result(result, false, Text(), error);
                return true;
            }
            for (const auto& existing : owner->Instances)
                if (existing && existing->Name.Equals(candidate.Name))
                    return fail("Instance name already exists in this owner.");
            auto added = owner->AddInstance(*callee);
            *added = static_cast<NodeInstance&&>(candidate);
            instance = added.Get();
        }
        else
        {
            Text name;
            if (!read("node", name))
                return fail("Expected node instance name.");
            for (size_t i = 0; i < owner->Instances.Count(); ++i)
                if (owner->Instances[i] && owner->Instances[i]->Name.Equals(name))
                {
                    instance = owner->Instances[i].Get();
                    instanceIndex = i;
                    break;
                }
            if (!instance)
                return fail("Node instance not found.");
            if (remove)
                owner->Instances.RemoveAt(instanceIndex);
            else
            {
                Text pinName;
                PinInstance* pin = nullptr;
                const bool hasPin = read("pin", pinName);
                if (hasPin)
                {
                    for (auto& candidate : instance->Pins)
                        if (candidate.GetDeclaration()->Name.Equals(pinName))
                            pin = &candidate;
                    if (!pin)
                        return fail("Pin not found.");
                }
                else if (json.Find(root, "pin", field))
                    return fail("pin must be a string.");
                if (setInput)
                {
                    if (!pin || pin->GetDeclaration()->Flow != VariableDeclaration::Direction::In)
                        return fail("Expected an input pin.");
                    if (!read("expression", value))
                        return fail("Expected expression string.");
                    pin->Expression = value;
                }
                else if (setAttributes)
                {
                    if (!read("attributes", value))
                        return fail("Expected attributes string.");
                    // Parse into a temporary array before changing the model.
                    decltype(instance->Attributes) attributes;
                    if (!ReadAttributes(value, attributes))
                        return fail("Invalid attributes.");
                    if (pin)
                        pin->Attributes = static_cast<decltype(attributes)&&>(attributes);
                    else
                        instance->Attributes = static_cast<decltype(attributes)&&>(attributes);
                }
            }
        }
        bool tracked = false;
        for (const auto& anchor : _edited)
            if (anchor.Get() == owner)
                tracked = true;
        if (!tracked)
            _edited.Add(ownerAnchor);
        if (remove)
            Result(result, true, Text(), Text());
        else
        {
            result = Text("{\"ok\":true,\"name\":");
            String(result, instance->Name);
            result.Append("}");
        }
        return true;
    }
} // namespace LLMLink
