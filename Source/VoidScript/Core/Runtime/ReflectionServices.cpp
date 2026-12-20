#include "ReflectionServices.h"
#include "../Reflection/VE_TypeInfo.h"
#include "../Text/SourceModel.h"
#include "../Text/SourceBuilder.h"
#include "../ASM/Validator.h"
#include "FormatArray.h"
#include "CompositeInitializer.h"
#include <string>
#include <vector>
#include <memory>
#include <limits>
#include <cmath>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace VoidScriptRuntime
{
    namespace
    {
        using Text = SourceModel::Text;
        using Type = VE_TypeInfo;
        using Value = VariableDeclaration::Value;
        thread_local std::string Error;
        void Fail(const char* message)
        {
            Error = message;
        }
        const char* Chars(void* value)
        {
            return static_cast<const char*>(value);
        }
        const Type* Info(void* value)
        {
            return static_cast<const Type*>(value);
        }
        const Type::Field* Field(void* value)
        {
            return static_cast<const Type::Field*>(value);
        }
        struct TextBuffer
        {
            std::string Text;
            explicit TextBuffer(std::string text) : Text(static_cast<std::string&&>(text)) {}
        };
        void* Buffer(const std::string& value)
        {
            return new TextBuffer(value);
        }
        std::string Quote(const std::string& input)
        {
            std::string out = "u8\"";
            for (unsigned char ch : input)
            {
                if (ch == '\\' || ch == '"')
                {
                    out += '\\';
                    out += char(ch);
                }
                else if (ch == '\n')
                    out += "\\n";
                else if (ch == '\r')
                    out += "\\r";
                else if (ch == '\t')
                    out += "\\t";
                else if (ch < 32)
                {
                    char octal[5];
                    snprintf(octal, sizeof octal, "\\%03o", ch);
                    out += octal;
                }
                else
                    out += char(ch);
            }
            return out + '"';
        }
        const Type::Attribute* Attribute(Type::View<Type::Attribute> attributes, const char* name)
        {
            for (const auto& item : attributes)
                if (Type::Equal(item.Name, name))
                    return &item;
            return nullptr;
        }
        std::vector<std::string> Arguments(const char* text)
        {
            std::vector<std::string> result;
            if (!text)
                return result;
            auto tokens = Tokenizer::Tokenize(Text(text));
            std::string value;
            size_t round = 0, square = 0, brace = 0;
            for (const auto& token : tokens)
            {
                if (token.kind == Tokenizer::Token::EndOfFile)
                    break;
                const char* t = token.text.CStr();
                if (!strcmp(t, ",") && !round && !square && !brace)
                {
                    result.push_back(value);
                    value.clear();
                    continue;
                }
                if (!strcmp(t, "("))
                    ++round;
                else if (!strcmp(t, ")") && round)
                    --round;
                else if (!strcmp(t, "["))
                    ++square;
                else if (!strcmp(t, "]") && square)
                    --square;
                else if (!strcmp(t, "{"))
                    ++brace;
                else if (!strcmp(t, "}") && brace)
                    --brace;
                value += t;
            }
            if (!value.empty())
                result.push_back(value);
            return result;
        }
        bool Descriptor(const Type& type)
        {
            return type.Type == Type::Kind::Array && (type.Flags & Type::Managed) &&
                   type.Size == sizeof(FormatArrayData);
        }
        bool Supported(const Type& type, size_t depth = 0)
        {
            if (depth > 64)
            {
                Fail("Reflected value nesting exceeds 64 levels.");
                return false;
            }
            if (!(type.Flags & Type::LayoutKnown) || !type.Size)
            {
                Fail("Reflected value has no known layout.");
                return false;
            }
            if (type.Type == Type::Kind::Graph || type.Type == Type::Kind::Interface ||
                type.Type == Type::Kind::Wildcard || type.Type == Type::Kind::Pointer || type.Type == Type::Kind::Event)
            {
                Fail(
                    "This value requires an explicit persistent reference representation; runtime pointers and owning handles are not source literals.");
                return false;
            }
            if (type.Flags & Type::Union)
            {
                Fail("A union needs an explicit active-member representation before it can become a source literal.");
                return false;
            }
            if (type.Type == Type::Kind::Array)
            {
                if (!type.Element || !Supported(*type.Element, depth + 1))
                    return false;
                if (type.Element->Flags & Type::Managed)
                {
                    Fail("Managed array elements require typed reflection lifetime operations.");
                    return false;
                }
                return true;
            }
            if (type.Type == Type::Kind::Struct || type.Type == Type::Kind::Group)
            {
                if (!type.Fields.Count && type.Size > 1)
                {
                    Fail("Opaque native storage has no reflected fields.");
                    return false;
                }
                for (const auto& field : type.Fields)
                    if (!field.HasOffset || !field.Value.Type || !Supported(*field.Value.Type, depth + 1))
                        return false;
            }
            return true;
        }
        bool Emit(const Type& type, const void* data, std::string& out, size_t depth = 0)
        {
            if (!data || !Supported(type, depth))
                return false;
            char text[128];
            using K = Type::Kind;
            if (type.Type == K::Array)
            {
                const void* values = data;
                size_t count = type.Size / type.Element->Size;
                if (Descriptor(type))
                {
                    const auto& array = *static_cast<const FormatArrayData*>(data);
                    values = array.Data;
                    count = array.Count;
                }
                if (count && !values)
                {
                    Fail("Array data is null.");
                    return false;
                }
                out += '[';
                for (size_t n = 0; n < count; ++n)
                {
                    if (n)
                        out += ',';
                    if (!Emit(*type.Element, static_cast<const char*>(values) + n * type.Element->Size, out, depth + 1))
                        return false;
                }
                out += ']';
                return true;
            }
            if (type.Type == K::Struct || type.Type == K::Group)
            {
                out += '{';
                for (size_t n = 0; n < type.Fields.Count; ++n)
                {
                    if (n)
                        out += ',';
                    const auto& field = type.Fields[n];
                    if (!Emit(*field.Value.Type, static_cast<const char*>(data) + field.Offset, out, depth + 1))
                        return false;
                }
                out += '}';
                return true;
            }
            if (type.Type == K::Boolean)
            {
                out += *static_cast<const bool*>(data) ? "true" : "false";
                return true;
            }
            if (type.Type == K::Float || type.Type == K::Double)
            {
                const double value = type.Type == K::Float ? double(*static_cast<const float*>(data))
                                                           : *static_cast<const double*>(data);
                if (!std::isfinite(value))
                {
                    Fail("A non-finite value has no portable source literal.");
                    return false;
                }
                snprintf(text, sizeof text, type.Type == K::Float ? "%.9g" : "%.17g", value);
                out += text;
                if (!strchr(text, '.') && !strchr(text, 'e') && !strchr(text, 'E'))
                    out += ".0";
                out += type.Type == K::Float ? 'f' : 'd';
                return true;
            }
            if (type.Type == K::Half)
            {
                Fail("Half source conversion is not implemented by the generic value reader.");
                return false;
            }
            uint64_t bits = 0;
            memcpy(&bits, data, type.Size <= 8 ? type.Size : 0);
            const bool sign = type.Type == K::SignedByte || type.Type == K::SignedShort || type.Type == K::SignedInt ||
                              type.Type == K::SignedLong;
            if (sign)
            {
                int64_t value = type.Size == 1   ? int8_t(bits)
                                : type.Size == 2 ? int16_t(bits)
                                : type.Size == 4 ? int32_t(bits)
                                                 : int64_t(bits);
                snprintf(text, sizeof text, "%lld", static_cast<long long>(value));
            }
            else
                snprintf(text, sizeof text, "%llu", static_cast<unsigned long long>(bits));
            out += text;
            if (type.Type == K::SignedByte)
                out += "sb";
            else if (type.Type == K::UnsignedByte || type.Type == K::CharByte)
                out += "b";
            else if (type.Type == K::SignedShort)
                out += "s";
            else if (type.Type == K::UnsignedShort || type.Type == K::CharShort)
                out += "us";
            else if (type.Type == K::UnsignedInt)
                out += "u";
            else if (type.Type == K::SignedLong)
                out += "l";
            else if (type.Type == K::UnsignedLong)
                out += "ul";
            return true;
        }
        struct Record
        {
            Source Syntax;
            Source::Anchor Root;
            struct Member
            {
                std::string Group, Type, Name, Value;
            };
            std::vector<Member> Members;
            std::vector<std::pair<std::string, std::string>> TextFields;
        };
        VariableDeclaration* Find(Record& record, const char* name)
        {
            auto* root = dynamic_cast<IContainer*>(record.Root.Get());
            if (root)
                for (const auto& anchor : root->Fields)
                {
                    auto* field = static_cast<VariableDeclaration*>(anchor.Get());
                    if (field->Name.Equals(Text(name)))
                        return field;
                }
            return nullptr;
        }
        std::string Tokens(const Value& value)
        {
            std::string result;
            for (const auto& token : value.Tokens)
                if (token.kind != Tokenizer::Token::EndOfFile)
                    result += token.text.CStr();
            return result;
        }
        bool ParseValue(const Type& type, const std::string& source, Source::Anchor& field)
        {
            std::string declaration = "wildcard Value = " + source + ";";
            Text error;
            if (!SourceModel::CreateMember(Text(declaration.c_str()), field, error))
            {
                Error = error.CStr();
                return false;
            }
            (void)type;
            return true;
        }
        struct Plan
        {
            const Type* TypeInfo = nullptr;
            std::vector<unsigned char> Bytes;
            std::vector<std::unique_ptr<Plan>> Children;
            void* Array = nullptr;
            size_t Count = 0;
            ~Plan()
            {
                FormatFree(Array);
            }
        };
        bool Prepare(const Type& type, const Value* initial, Plan& plan, size_t depth = 0)
        {
            if (!initial || !Supported(type, depth))
                return false;
            plan.TypeInfo = &type;
            using K = Type::Kind;
            if (type.Type == K::Struct || type.Type == K::Group)
            {
                if (!initial->IsGroup || initial->Elements.Count() != type.Fields.Count)
                {
                    Fail("Source record does not match the reflected field count.");
                    return false;
                }
                for (size_t n = 0; n < type.Fields.Count; ++n)
                {
                    auto child = std::unique_ptr<Plan>(new Plan());
                    if (!Prepare(*type.Fields[n].Value.Type, initial->Elements[n].Get(), *child, depth + 1))
                        return false;
                    plan.Children.push_back(static_cast<std::unique_ptr<Plan>&&>(child));
                }
                return true;
            }
            if (type.Type == K::Array)
            {
                Value normalized;
                const Value* values = initial;
                if (!initial->IsArray && (type.Element->Type == K::CharByte || type.Element->Type == K::CharShort))
                {
                    TypeInfo textType = TypeInfo::FromName(type.Element->Type == K::CharShort ? "char16" : "char");
                    textType.ArrayShape = Text("[]");
                    Text error;
                    if (!CompositeInitializer::NormalizeText(textType, initial, normalized, values, error))
                    {
                        Error = error.CStr();
                        return false;
                    }
                }
                if (!values->IsArray)
                {
                    Fail("Array value requires [...].");
                    return false;
                }
                plan.Count = values->Elements.Count();
                if (!Descriptor(type) && plan.Count != type.Size / type.Element->Size)
                {
                    Fail("Array extent does not match the reflected type.");
                    return false;
                }
                if (type.Element->Size && plan.Count > SIZE_MAX / type.Element->Size)
                {
                    Fail("Array size overflow.");
                    return false;
                }
                for (size_t n = 0; n < plan.Count; ++n)
                {
                    auto child = std::unique_ptr<Plan>(new Plan());
                    if (!Prepare(*type.Element, values->Elements[n].Get(), *child, depth + 1))
                        return false;
                    plan.Children.push_back(static_cast<std::unique_ptr<Plan>&&>(child));
                }
                if (Descriptor(type))
                {
                    plan.Array = FormatAllocate(plan.Count * type.Element->Size, type.Element->Alignment);
                    if (plan.Count && !plan.Array)
                    {
                        Fail("Cannot allocate reflected array.");
                        return false;
                    }
                }
                return true;
            }
            std::string raw;
            for (const auto& token : initial->Tokens)
                if (!token.IsTrivia() && token.kind != Tokenizer::Token::EndOfFile)
                    raw += token.text.CStr();
            TypeInfo actual;
            if (!AssemblyValidator::TryLiteralType(Text(raw.c_str()), actual))
            {
                Fail("Expected a scalar source literal.");
                return false;
            }
            const bool character = (type.Type == K::CharByte && actual.Type == K::UnsignedByte) ||
                                   (type.Type == K::CharShort && actual.Type == K::UnsignedShort);
            if (type.Type != K::Enum && !character && type.Type != actual.Type)
            {
                Fail("Source literal type does not match the reflected value type.");
                return false;
            }
            plan.Bytes.resize(type.Size);
            if (type.Type == K::Boolean)
            {
                const bool value = raw == "true";
                memcpy(plan.Bytes.data(), &value, sizeof value);
                return true;
            }
            if (type.Type == K::Float || type.Type == K::Double)
            {
                char* end = nullptr;
                errno = 0;
                double value = VEUtils::ParseDouble(raw.c_str(), &end);
                if (errno || !std::isfinite(value))
                {
                    Fail("Invalid floating point value.");
                    return false;
                }
                if (type.Type == K::Float)
                {
                    float number = float(value);
                    if (!std::isfinite(number))
                    {
                        Fail("Float is out of range.");
                        return false;
                    }
                    memcpy(plan.Bytes.data(), &number, sizeof number);
                }
                else
                    memcpy(plan.Bytes.data(), &value, sizeof value);
                return true;
            }
            const bool sign = type.Type == K::SignedByte || type.Type == K::SignedShort || type.Type == K::SignedInt ||
                              type.Type == K::SignedLong;
            if (raw.find('\'') != std::string::npos)
            {
                Fail("Use an integer code-unit literal for a scalar character.");
                return false;
            }
            const bool negative = raw[0] == '-';
            const char* digits = raw.c_str() + ((raw[0] == '-' || raw[0] == '+') ? 1 : 0);
            int base = 10;
            if (digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X'))
            {
                base = 16;
                digits += 2;
            }
            else if (digits[0] == '0' && (digits[1] == 'b' || digits[1] == 'B') &&
                     (digits[2] == '0' || digits[2] == '1'))
            {
                base = 2;
                digits += 2;
            }
            char* end = nullptr;
            errno = 0;
            uint64_t magnitude = strtoull(digits, &end, base);
            if (end == digits || errno)
            {
                Fail("Integer value is out of range.");
                return false;
            }
            const uint64_t limit =
                sign ? (negative ? (UINT64_C(1) << (type.Size * 8 - 1)) : (UINT64_C(1) << (type.Size * 8 - 1)) - 1)
                     : (type.Size == 8 ? UINT64_MAX : (UINT64_C(1) << (type.Size * 8)) - 1);
            if ((negative && !sign) || magnitude > limit)
            {
                Fail("Integer value is out of range.");
                return false;
            }
            const uint64_t bits = negative ? UINT64_C(0) - magnitude : magnitude;
            memcpy(plan.Bytes.data(), &bits, type.Size);
            return true;
        }
        void Commit(Plan& plan, void* target)
        {
            const auto& type = *plan.TypeInfo;
            if (type.Type == Type::Kind::Struct || type.Type == Type::Kind::Group)
            {
                for (size_t n = 0; n < plan.Children.size(); ++n)
                    Commit(*plan.Children[n], static_cast<char*>(target) + type.Fields[n].Offset);
                return;
            }
            if (type.Type == Type::Kind::Array)
            {
                void* output = target;
                if (Descriptor(type))
                {
                    auto& array = *static_cast<FormatArrayData*>(target);
                    FormatFree(array.Data);
                    array.Data = plan.Array;
                    plan.Array = nullptr;
                    array.Count = plan.Count;
                    output = array.Data;
                }
                for (size_t n = 0; n < plan.Count; ++n)
                    Commit(*plan.Children[n], static_cast<char*>(output) + n * type.Element->Size);
                return;
            }
            memcpy(target, plan.Bytes.data(), type.Size);
        }
        bool Prepared(const Type& type, void* source, Plan& plan)
        {
            if (!source)
            {
                Fail("Source text is null.");
                return false;
            }
            Source::Anchor field;
            if (!ParseValue(type, static_cast<TextBuffer*>(source)->Text, field))
                return false;
            return Prepare(type, static_cast<VariableDeclaration*>(field.Get())->Default.Get(), plan);
        }
        struct PendingWrite
        {
            Plan Value;
            void* Target = nullptr;
        };
        struct GroupView
        {
            VariableDeclaration* Field = nullptr;
            const TypeFormat::Node* Node = nullptr;
        };
        GroupView Group(Record& record, const char* name)
        {
            auto* field = Find(record, name);
            if (!field || !field->DeclaredType.Format || !field->Default)
                return {};
            const auto& tree = *field->DeclaredType.Format;
            const auto& node = tree.Nodes[tree.Root];
            if (node.Form != TypeFormat::Kind::Group || !field->Default->IsGroup)
                return {};
            return {field, &node};
        }
    } // namespace
    uint64_t ReflectionServices::FieldCount(void* type)
    {
        return type ? Info(type)->Fields.Count : 0;
    }
    void* ReflectionServices::FieldAt(void* type, uint64_t index)
    {
        return type && index < Info(type)->Fields.Count ? const_cast<Type::Field*>(&Info(type)->Fields[size_t(index)])
                                                        : nullptr;
    }
    void* ReflectionServices::FindField(void* type, void* name)
    {
        return type && name ? const_cast<Type::Field*>(Info(type)->FindField(Chars(name))) : nullptr;
    }
    bool ReflectionServices::FieldWritable(void* field)
    {
        return field && Field(field)->HasOffset && !(Field(field)->Value.Qualifiers & (Type::Const | Type::Reference));
    }
    uint64_t ReflectionServices::CStringLength(void* text)
    {
        return text ? strlen(Chars(text)) : 0;
    }
    void* ReflectionServices::FieldType(void* field)
    {
        return field ? const_cast<Type*>(Field(field)->Value.Type) : nullptr;
    }
    void* ReflectionServices::FieldName(void* field)
    {
        return field ? const_cast<char*>(Field(field)->Name) : nullptr;
    }
    void* ReflectionServices::FieldAddress(void* field, void* data)
    {
        return field && data && Field(field)->HasOffset ? static_cast<char*>(data) + Field(field)->Offset : nullptr;
    }
    bool ReflectionServices::HasTypeAttribute(void* type, void* name)
    {
        return type && name && Attribute(Info(type)->Attributes, Chars(name));
    }
    bool ReflectionServices::HasFieldAttribute(void* field, void* name)
    {
        return field && name && Attribute(Field(field)->Attributes, Chars(name));
    }
    void* ReflectionServices::AttributeArgument(void* type, void* name, uint64_t index)
    {
        if (!type || !name)
            return nullptr;
        const auto* attribute = Attribute(Info(type)->Attributes, Chars(name));
        if (!attribute)
            return nullptr;
        const auto args = Arguments(attribute->Arguments);
        return index < args.size() ? Buffer(args[size_t(index)]) : nullptr;
    }
    bool ReflectionServices::AttributeBoolean(void* type, void* name, uint64_t index, bool& value)
    {
        std::unique_ptr<TextBuffer> text(static_cast<TextBuffer*>(AttributeArgument(type, name, index)));
        if (!text)
            return false;
        Text input(text->Text.c_str());
        Source::Anchor field;
        Text error;
        Text declaration("bool Value = ");
        declaration.Append(input);
        declaration.Append(";");
        if (!SourceModel::CreateMember(declaration, field, error))
            return false;
        auto* variable = static_cast<VariableDeclaration*>(field.Get());
        return variable->Default && SourceModel::ReadBoolean(*variable->Default, value, error);
    }
    void* ReflectionServices::TypeName(void* type)
    {
        return type ? const_cast<char*>(Info(type)->Name) : nullptr;
    }
    void* ReflectionServices::ReadValue(void* type, void* data)
    {
        Error.clear();
        if (!type || !data)
        {
            Fail("A reflected value is null.");
            return nullptr;
        }
        std::string source;
        if (!Emit(*Info(type), data, source))
            return nullptr;
        return Buffer(source);
    }
    bool ReflectionServices::ValidateValue(void* type, void* source)
    {
        Error.clear();
        if (!type)
            return false;
        Plan plan;
        return Prepared(*Info(type), source, plan);
    }
    bool ReflectionServices::WriteValue(void* type, void* data, void* source)
    {
        Error.clear();
        if (!type || !data)
            return false;
        Plan plan;
        if (!Prepared(*Info(type), source, plan))
            return false;
        Commit(plan, data);
        return true;
    }
    void* ReflectionServices::PrepareValue(void* type, void* data, void* source)
    {
        Error.clear();
        if (!type || !data)
            return nullptr;
        auto next = std::unique_ptr<PendingWrite>(new PendingWrite());
        next->Target = data;
        if (!Prepared(*Info(type), source, next->Value))
            return nullptr;
        return next.release();
    }
    void ReflectionServices::CommitValue(void* prepared)
    {
        if (prepared)
        {
            auto& value = *static_cast<PendingWrite*>(prepared);
            if (value.Target)
            {
                Commit(value.Value, value.Target);
                value.Target = nullptr;
            }
        }
    }
    void ReflectionServices::ReleasePrepared(void* prepared)
    {
        delete static_cast<PendingWrite*>(prepared);
    }
    void* ReflectionServices::CreateRecord()
    {
        return new Record();
    }
    void ReflectionServices::DestroyRecord(void* record)
    {
        delete static_cast<Record*>(record);
    }
    bool ReflectionServices::SetTextField(void* record, void* name, void* bytes, uint64_t count)
    {
        if (!record || !name || (!bytes && count) || count > SIZE_MAX)
            return false;
        auto& doc = *static_cast<Record*>(record);
        doc.TextFields.emplace_back(Chars(name), std::string(bytes ? Chars(bytes) : "", size_t(count)));
        return true;
    }
    bool ReflectionServices::AddGroupMember(void* record, void* group, void* type, void* name, void* value)
    {
        if (!record || !group || !type || !name || !value)
            return false;
        auto& doc = *static_cast<Record*>(record);
        doc.Members.push_back({Chars(group), Chars(type), Chars(name), static_cast<TextBuffer*>(value)->Text});
        return true;
    }
    void* ReflectionServices::BuildRecord(void* record, bool binary)
    {
        Error.clear();
        if (!record)
            return nullptr;
        auto& doc = *static_cast<Record*>(record);
        std::string source = "{\n";
        for (const auto& field : doc.TextFields)
            source += "    const char8[] " + field.first + " = " + Quote(field.second) + ";\n";
        std::vector<std::string> groups;
        for (const auto& member : doc.Members)
        {
            bool found = false;
            for (const auto& group : groups)
                if (group == member.Group)
                    found = true;
            if (!found)
                groups.push_back(member.Group);
        }
        for (const auto& group : groups)
        {
            source += "    const {";
            bool first = true;
            for (const auto& member : doc.Members)
                if (member.Group == group)
                {
                    if (!first)
                        source += ",";
                    first = false;
                    source += member.Type + " " + member.Name;
                }
            source += "} " + group + " = {";
            first = true;
            for (const auto& member : doc.Members)
                if (member.Group == group)
                {
                    if (!first)
                        source += ",";
                    first = false;
                    source += member.Value;
                }
            source += "};\n";
        }
        source += "}\n";
        if (!binary)
            return Buffer(source);
        std::string output("VSRC\1", 5);
        const uint64_t length = source.size();
        for (size_t n = 0; n < 8; ++n)
            output += char(length >> (n * 8));
        output += source;
        return Buffer(output);
    }
    void* ReflectionServices::ParseRecord(void* bytes, uint64_t count)
    {
        Error.clear();
        if (!bytes || count > SIZE_MAX)
        {
            Fail("Record text is null.");
            return nullptr;
        }
        std::string text(Chars(bytes), size_t(count));
        if (text.size() >= 5 && !memcmp(text.data(), "VSRC\1", 5))
        {
            if (text.size() < 13)
            {
                Fail("Truncated binary source record.");
                return nullptr;
            }
            uint64_t length = 0;
            for (size_t n = 0; n < 8; ++n)
                length |= uint64_t(static_cast<unsigned char>(text[5 + n])) << (n * 8);
            if (length != text.size() - 13)
            {
                Fail("Invalid binary source-record length.");
                return nullptr;
            }
            text = text.substr(13);
        }
        if (text.find('\0') != std::string::npos)
        {
            Fail("A source record contains an embedded NUL.");
            return nullptr;
        }
        const auto tokens = Tokenizer::Tokenize(Text(text.c_str()));
        size_t first = 0;
        while (first < tokens.Count() && tokens[first].IsTrivia())
            ++first;
        if (first >= tokens.Count() || !tokens[first].text.Equals(Text("{")))
        {
            Fail("A source record must start with '{'.");
            return nullptr;
        }
        auto doc = std::unique_ptr<Record>(new Record());
        Text source("struct Document ");
        source.Append(text.c_str());
        doc->Syntax.Parshe(source);
        size_t roots = 0;
        for (const auto& anchor : doc->Syntax.Anchors)
            if (dynamic_cast<IContainer*>(anchor.Get()))
            {
                doc->Root = anchor;
                ++roots;
            }
        if (doc->Syntax.HasErrors() || roots != 1 || !dynamic_cast<StructDeclaration*>(doc->Root.Get()))
        {
            Fail("Invalid anonymous source record.");
            return nullptr;
        }
        const auto* root = static_cast<const IContainer*>(doc->Root.Get());
        if (root->Declarations.Count() || root->Properties.Count())
        {
            Fail("A source record can contain data fields only.");
            return nullptr;
        }
        for (size_t n = 0; n < root->Fields.Count(); ++n)
        {
            const auto* field = static_cast<const VariableDeclaration*>(root->Fields[n].Get());
            for (size_t k = 0; k < n; ++k)
                if (field->Name.Equals(static_cast<const VariableDeclaration*>(root->Fields[k].Get())->Name))
                {
                    Fail("Duplicate source-record field.");
                    return nullptr;
                }
            if (field->DeclaredType.Format)
                for (const auto& node : field->DeclaredType.Format->Nodes)
                    for (size_t a = 0; a < node.Members.Count(); ++a)
                        for (size_t b = 0; b < a; ++b)
                            if (node.Members[a].Name.Equals(node.Members[b].Name))
                            {
                                Fail("Duplicate source-record member.");
                                return nullptr;
                            }
        }
        return doc.release();
    }
    void* ReflectionServices::PreserveRecordFields(void* updated, void* previous)
    {
        Error.clear();
        if (!updated)
        {
            Fail("Updated source record is null.");
            return nullptr;
        }
        auto& next = *static_cast<TextBuffer*>(updated);
        if (!previous)
        {
            std::unique_ptr<Record> parsed(
                static_cast<Record*>(ParseRecord(const_cast<char*>(next.Text.data()), next.Text.size())));
            return parsed ? Buffer(next.Text) : nullptr;
        }
        auto& before = *static_cast<TextBuffer*>(previous);
        std::unique_ptr<Record> newer(
            static_cast<Record*>(ParseRecord(const_cast<char*>(next.Text.data()), next.Text.size())));
        if (!newer)
            return nullptr;
        std::unique_ptr<Record> older(
            static_cast<Record*>(ParseRecord(const_cast<char*>(before.Text.data()), before.Text.size())));
        if (!older)
            return nullptr;
        auto* destination = static_cast<IContainer*>(newer->Root.Get());
        auto* source = static_cast<IContainer*>(older->Root.Get());
        const auto* oldTag = SourceModel::FindField(*source, Text("Tag"));
        const auto* newTag = SourceModel::FindField(*destination, Text("Tag"));
        if (oldTag && newTag && oldTag->Default && newTag->Default)
        {
            Text oldValue, newValue, detail;
            if (!SourceModel::ReadString(*oldTag->Default, oldValue, detail) ||
                !SourceModel::ReadString(*newTag->Default, newValue, detail) || !oldValue.Equals(newValue))
            {
                Fail("Cannot merge source records with different asset Tags.");
                return nullptr;
            }
        }
        bool changed = false;
        for (const auto& item : source->Fields)
        {
            const auto* field = static_cast<const VariableDeclaration*>(item.Get());
            if (SourceModel::FindField(*destination, field->Name))
                continue;
            Text error;
            if (!SourceModel::AddMember(*destination, field->Generate(), error))
            {
                Fail(error.CStr());
                return nullptr;
            }
            changed = true;
        }
        if (!changed)
            return Buffer(next.Text);
        const auto code = destination->Generate();
        std::string value(code.CStr(), code.Length());
        const auto body = value.find('{');
        if (body == std::string::npos)
        {
            Fail("Source record has no body.");
            return nullptr;
        }
        value = value.substr(body);
        if (next.Text.size() >= 5 && !memcmp(next.Text.data(), "VSRC\1", 5))
        {
            std::string bytes("VSRC\1", 5);
            const uint64_t count = value.size();
            for (size_t n = 0; n < 8; ++n)
                bytes += char(count >> (n * 8));
            bytes += value;
            return Buffer(bytes);
        }
        return Buffer(value);
    }
    void* ReflectionServices::ReadTextField(void* record, void* name)
    {
        if (!record || !name)
            return nullptr;
        auto* field = Find(*static_cast<Record*>(record), Chars(name));
        if (!field || !field->Default)
            return nullptr;
        Text value, error;
        if (!SourceModel::ReadString(*field->Default, value, error))
            return nullptr;
        return Buffer(std::string(value.CStr(), value.Length()));
    }
    bool ReflectionServices::TextFieldEquals(void* record, void* name, void* bytes, uint64_t count)
    {
        if (!record || !name || (!bytes && count))
            return false;
        auto* field = Find(*static_cast<Record*>(record), Chars(name));
        if (!field || !field->Default)
            return false;
        Text text, error;
        if (!SourceModel::ReadString(*field->Default, text, error))
            return false;
        return text.Length() == count && !memcmp(text.CStr(), bytes, size_t(count));
    }
    uint64_t ReflectionServices::GroupMemberCount(void* record, void* group)
    {
        if (!record || !group)
            return 0;
        auto view = Group(*static_cast<Record*>(record), Chars(group));
        return view.Node ? view.Node->Members.Count() : 0;
    }
    void* ReflectionServices::GroupMemberName(void* record, void* group, uint64_t index)
    {
        if (!record || !group)
            return nullptr;
        auto view = Group(*static_cast<Record*>(record), Chars(group));
        return view.Node && index < view.Node->Members.Count()
                   ? const_cast<char*>(view.Node->Members[size_t(index)].Name.CStr())
                   : nullptr;
    }
    bool ReflectionServices::GroupMemberTypeEquals(void* record, void* group, uint64_t index, void* type)
    {
        if (!record || !group || !type)
            return false;
        auto view = Group(*static_cast<Record*>(record), Chars(group));
        if (!view.Node || index >= view.Node->Members.Count())
            return false;
        const auto& tree = *view.Field->DeclaredType.Format;
        auto spelling = tree.Spelling(view.Node->Members[size_t(index)].Type);
        return spelling.Equals(Text(Info(type)->Name));
    }
    void* ReflectionServices::GroupMemberValue(void* record, void* group, uint64_t index)
    {
        if (!record || !group)
            return nullptr;
        auto view = Group(*static_cast<Record*>(record), Chars(group));
        if (!view.Node || index >= view.Field->Default->Elements.Count())
            return nullptr;
        return Buffer(Tokens(*view.Field->Default->Elements[size_t(index)]));
    }
    void* ReflectionServices::TextFromBytes(void* bytes, uint64_t count)
    {
        if ((!bytes && count) || count > SIZE_MAX)
            return nullptr;
        return Buffer(std::string(bytes ? Chars(bytes) : "", size_t(count)));
    }
    void* ReflectionServices::TextData(void* text)
    {
        return text ? const_cast<char*>(static_cast<TextBuffer*>(text)->Text.data()) : nullptr;
    }
    uint64_t ReflectionServices::TextLength(void* text)
    {
        return text ? static_cast<TextBuffer*>(text)->Text.size() : 0;
    }
    void ReflectionServices::ReleaseText(void* text)
    {
        delete static_cast<TextBuffer*>(text);
    }
    void* ReflectionServices::ReadFile(void* path, uint64_t count)
    {
        if (!path || count > SIZE_MAX)
            return nullptr;
        std::string name(Chars(path), size_t(count));
        FILE* file = fopen(name.c_str(), "rb");
        if (!file)
        {
            Fail("Cannot open source file.");
            return nullptr;
        }
        std::string data;
        char buffer[4096];
        size_t n;
        while ((n = fread(buffer, 1, sizeof buffer, file)))
            data.append(buffer, n);
        const bool okay = !ferror(file);
        fclose(file);
        if (!okay)
        {
            Fail("Cannot read source file.");
            return nullptr;
        }
        return Buffer(data);
    }
    bool ReflectionServices::WriteFile(void* path, uint64_t count, void* text)
    {
        if (!path || !text || count > SIZE_MAX)
            return false;
        std::string name(Chars(path), size_t(count));
        FILE* file = fopen(name.c_str(), "wb");
        if (!file)
        {
            Fail("Cannot open source file for writing.");
            return false;
        }
        const auto& data = static_cast<TextBuffer*>(text)->Text;
        const bool okay = fwrite(data.data(), 1, data.size(), file) == data.size();
        const bool closed = fclose(file) == 0;
        if (!okay || !closed)
        {
            Fail("Cannot write source file.");
            return false;
        }
        return true;
    }
    void* ReflectionServices::LastError()
    {
        return Buffer(Error);
    }
} // namespace VoidScriptRuntime
