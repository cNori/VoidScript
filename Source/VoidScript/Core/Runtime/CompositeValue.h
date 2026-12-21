#pragma once
#include "StateArray.h"
#include "CompositeInitializer.h"
#include "WildcardValue.h"
#include "TypeRegistry.h"
#include "ValueEquality.h"
#include "../ASM/MemoryLayout.h"
#include "../ASM/Validator.h"
namespace VoidScriptRuntime
{
    // Owning instance of an immutable resolved format. VM bytes follow the same
    // group field offsets and array descriptor ABI as generated native structs.
    class CompositeValue
    {
        using Text = AssemblyProgram::Text;
        using Value = VariableDeclaration::Value;
        RuntimeTypeRegistry* _runtimeTypes = nullptr;
        TypeInfo _type;
        const Source* _source = nullptr;
        const IContainer* _scope = nullptr;
        void* _data = nullptr;
        void* _defaults = nullptr;
        bool _trivial = false;
        size_t _size = 0;
        using GraphCopy =
            bool (*)(void*, const TypeInfo&, GraphLifetime::Reference&, const GraphLifetime::Reference&, Text&);
        using Equality = bool (*)(void*, const TypeInfo&, const void*, const void*, bool&, bool&, Text&);
        Equality _equality = nullptr;
        void* _equalityContext = nullptr;
        GraphCopy _graphCopy = nullptr;
        void* _graphContext = nullptr;
        static bool Fail(Text& error, const char* text)
        {
            error = Text(text);
            return false;
        }
        bool Layout(const TypeInfo& type, MemoryLayout::Info& out) const
        {
            return MemoryLayout::Get(type, _source, _scope, out);
        }
        bool Union(const TypeInfo& type) const
        {
            const auto* record = dynamic_cast<const StructDeclaration*>(MemoryLayout::Find(_source, type.Name));
            return !type.Format && !type.IsArray() && record && record->IsUnion;
        }
        template <class Action> bool Fields(const TypeInfo& type, Action action) const
        {
            if (!type.Format)
            {
                const auto* record = dynamic_cast<const StructDeclaration*>(MemoryLayout::Find(_source, type.Name));
                if (!record)
                    return false;
                size_t ordinal = 0;
                const auto visit = [&](auto&& self, const StructDeclaration& structure, size_t depth) -> bool
                {
                    if (depth > 64)
                        return false;
                    for (const auto& anchor : structure.Fields)
                    {
                        const auto* field = static_cast<const VariableDeclaration*>(anchor.Get());
                        TypeInfo child;
                        size_t offset = 0;
                        if (field->UnionGroup)
                        {
                            bool first = true;
                            for (const auto& earlier : structure.Fields)
                            {
                                const auto* other = static_cast<const VariableDeclaration*>(earlier.Get());
                                if (other == field)
                                    break;
                                if (other->UnionGroup == field->UnionGroup)
                                    first = false;
                            }
                            if (!first)
                                continue;
                        }
                        if (!MemoryLayout::Member(type, field->Name, _source, _scope, child, offset) ||
                            !action(ordinal++, child, offset, field))
                            return false;
                    }
                    for (const auto& base : structure.BaseTypes)
                    {
                        const auto resolved = FunctionLookup(*_source, &structure).ResolveType(base);
                        const auto* parent =
                            dynamic_cast<const StructDeclaration*>(MemoryLayout::Find(_source, resolved.Name));
                        if (!parent || !self(self, *parent, depth + 1))
                            return false;
                    }
                    return true;
                };
                return visit(visit, *record, 0);
            }
            const auto& tree = *type.Format;
            const auto& node = tree.Nodes[tree.Root];
            size_t offset = 0;
            for (const auto& member : node.Members)
            {
                auto child = tree.SubType(member.Type);
                MemoryLayout::Info item;
                if (!Layout(child, item))
                    return false;
                offset += (item.Alignment - offset % item.Alignment) % item.Alignment;
                if (!action(member.Ordinal, child, offset, nullptr))
                    return false;
                offset += item.Size;
            }
            return true;
        }
        void Destroy(const TypeInfo& input, void* data) const
        {
            const auto type = _source ? FunctionLookup(*_source, _scope).ResolveType(input) : input;
            if (type.Format)
            {
                const auto& tree = *type.Format;
                const auto& node = tree.Nodes[tree.Root];
                if (node.Form == TypeFormat::Kind::Array)
                {
                    auto& array = *static_cast<FormatArrayData*>(data);
                    const auto element = tree.SubType(node.Element);
                    MemoryLayout::Info item;
                    if (Layout(element, item))
                        for (size_t n = array.Count; n > 0; --n)
                            Destroy(element, static_cast<char*>(array.Data) + (n - 1) * item.Size);
                    FormatFree(array.Data);
                    array = {};
                    return;
                }
                Fields(type,
                       [&](size_t, const TypeInfo& child, size_t offset, const VariableDeclaration*)
                       {
                           Destroy(child, static_cast<char*>(data) + offset);
                           return true;
                       });
                return;
            }
            if (Union(type))
                return;
            if (type.Type == TypeInfo::Kind::Struct)
            {
                Fields(type,
                       [&](size_t, const TypeInfo& child, size_t offset, const VariableDeclaration*)
                       {
                           Destroy(child, static_cast<char*>(data) + offset);
                           return true;
                       });
                return;
            }
            if (type.IsWildcard())
                static_cast<WildcardValue*>(data)->~WildcardValue();
            else if (type.Type == TypeInfo::Kind::Graph)
                static_cast<GraphLifetime::Reference*>(data)->~Reference();
        }
        bool Construct(const TypeInfo& input, void* data, const Value* initial, Text& error) const
        {
            const auto type = _source ? FunctionLookup(*_source, _scope).ResolveType(input) : input;
            Value textInitializer;
            if (!CompositeInitializer::NormalizeText(type, initial, textInitializer, initial, error))
                return false;
            if (type.NativeRequiresLifetime)
                return Fail(
                    error,
                    "Native object lifetime requires native construction; pass the existing object by reference.");
            MemoryLayout::Info layout;
            if (!Layout(type, layout))
                return Fail(error, "Composite element layout is unavailable.");
            memset(data, 0, layout.Size);
            if (type.Type == TypeInfo::Kind::Bit && initial)
            {
                CompositeInitializer::BitBytes bytes;
                if (!CompositeInitializer::PackBits(type, *initial, &bytes, error))
                    return false;
                if (bytes.Count())
                    memcpy(data, &bytes[0], bytes.Count());
                return true;
            }
            if (type.Format)
            {
                const auto& tree = *type.Format;
                const auto& node = tree.Nodes[tree.Root];
                if (node.Form == TypeFormat::Kind::Array)
                {
                    if (initial && !initial->IsArray &&
                        !(initial->IsGroup && CompositeInitializer::SingleFieldArray(tree, tree.Root)))
                        return Fail(error, "Array initializer must use [...].");
                    CompositeInitializer::Values values;
                    if (initial && !CompositeInitializer::Expand(tree, tree.Root, *initial, values, error))
                        return false;
                    size_t count = 0;
                    if (!tree.FixedCount(tree.Root, count))
                        return Fail(error, "Array extents must be resolved before execution.");
                    if (!node.Dimensions.Count())
                        count = values.Count();
                    if (values.Count() > count)
                        return Fail(error, "Too many array initializer elements.");
                    auto element = tree.SubType(node.Element);
                    MemoryLayout::Info item;
                    if (!Layout(element, item) || !item.Size || count > SIZE_MAX / item.Size)
                        return Fail(error, "Composite array size overflows storage.");
                    auto& array = *new (data) FormatArrayData();
                    array.Data = FormatAllocate(count * item.Size, item.Alignment);
                    if (count && !array.Data)
                        return Fail(error, "Cannot allocate composite array.");
                    for (size_t n = 0; n < count; ++n)
                    {
                        if (!Construct(element,
                                       static_cast<char*>(array.Data) + n * item.Size,
                                       n < values.Count() ? values[n] : nullptr,
                                       error))
                        {
                            Destroy(type, data);
                            return false;
                        }
                        ++array.Count;
                    }
                    return true;
                }
                if (initial && ((!initial->IsGroup && node.Members.Count() != 1) ||
                                (initial->IsGroup && initial->Elements.Count() > node.Members.Count())))
                    return Fail(error, "Group initializer must use {...} in member order.");
                size_t made = 0;
                bool okay = Fields(type,
                                   [&](size_t ordinal, const TypeInfo& child, size_t offset, const VariableDeclaration*)
                                   {
                                       if (!Construct(child,
                                                      static_cast<char*>(data) + offset,
                                                      CompositeInitializer::MemberValue(node, initial, ordinal),
                                                      error))
                                           return false;
                                       ++made;
                                       return true;
                                   });
                if (!okay)
                    Fields(type,
                           [&](size_t ordinal, const TypeInfo& child, size_t offset, const VariableDeclaration*)
                           {
                               if (ordinal < made)
                                   Destroy(child, static_cast<char*>(data) + offset);
                               return true;
                           });
                return okay;
            }
            if (type.IsArray())
            {
                StateArray array;
                if (!array.Configure(type, error) || (initial && !array.Initialize(*initial, error)))
                    return false;
                memcpy(data, array.Data(), array.Size());
                return true;
            }
            if (type.Type == TypeInfo::Kind::Struct && !layout.Primitive.IsBuiltin())
            {
                if (initial && !initial->IsGroup)
                    return Fail(error, "Struct initializer must use {...}.");
                size_t made = 0;
                const bool okay = Fields(
                    type,
                    [&](size_t ordinal, const TypeInfo& child, size_t offset, const VariableDeclaration* declaration)
                    {
                        const Value* value = initial && ordinal < initial->Elements.Count()
                                                 ? initial->Elements[ordinal].Get()
                                             : declaration && declaration->HasDefault ? declaration->Default.Get()
                                                                                      : nullptr;
                        if (!Construct(child, static_cast<char*>(data) + offset, value, error))
                            return false;
                        ++made;
                        return true;
                    });
                if (!okay)
                    Fields(type,
                           [&](size_t ordinal, const TypeInfo& child, size_t offset, const VariableDeclaration*)
                           {
                               if (ordinal < made)
                                   Destroy(child, static_cast<char*>(data) + offset);
                               return true;
                           });
                return okay;
            }
            if (type.IsWildcard())
            {
                auto& any = *new (data) WildcardValue();
                if (!initial)
                    return true;
                Text literal;
                for (const auto& token : initial->Tokens)
                    if (!token.IsTrivia())
                        literal.Append(token.text);
                TypeInfo actual;
                if (!AssemblyValidator::TryLiteralType(literal, actual))
                    return Fail(error, "Wildcard initializer requires a scalar literal or explicit construction.");
                MemoryLayout::Info scalar;
                if (!Layout(actual, scalar) || scalar.Size > 8)
                    return Fail(error, "Unsupported Wildcard literal.");
                uint64_t bits = 0;
                if (!Construct(actual, &bits, initial, error))
                    return false;
                WildcardValue::RuntimeTypeInfo info;
                info.Identity = &actual;
                info.Size = scalar.Size;
                info.Alignment = scalar.Alignment;
                info.TrivialCopy = true;
                return any.Assign(info, &bits, false) || Fail(error, "Cannot initialize Wildcard value.");
            }
            if (type.Type == TypeInfo::Kind::Graph)
            {
                auto* value = new (data) GraphLifetime::Reference();
                if (_runtimeTypes)
                    value->SetType(*_runtimeTypes->Get(type, _scope));
                if (!initial)
                    return true;
                Text literal;
                for (const auto& token : initial->Tokens)
                    if (!token.IsTrivia())
                        literal.Append(token.text);
                return literal.Equals(Text("null")) || Fail(error, "Graphs require explicit Make construction.");
            }
            if (!initial)
                return true;
            auto primitive = layout.Primitive;
            if (!primitive.IsBuiltin())
                return Fail(error, "Named aggregate initializers require a composite format.");
            TypeInfo single = primitive;
            single.ArrayShape = Text("[1]");
            StateArray array;
            if (!array.Configure(single, error))
                return false;
            Value values;
            values.IsArray = true;
            values.Elements.Add(VEUtils::SharedObject<Value>(new Value(*initial)));
            if (!array.Initialize(values, error))
                return false;
            memcpy(data, array.Data(), layout.Size);
            return true;
        }
        bool Copy(const TypeInfo& input, void* to, const void* from, Text& error) const
        {
            const auto type = _source ? FunctionLookup(*_source, _scope).ResolveType(input) : input;
            if (type.NativeRequiresLifetime)
                return Fail(
                    error,
                    "Native object lifetime requires native construction; pass the existing object by reference.");
            if (Union(type))
            {
                MemoryLayout::Info item;
                if (!Layout(type, item))
                    return false;
                memcpy(to, from, item.Size);
                return true;
            }
            if (type.Format)
            {
                const auto& tree = *type.Format;
                const auto& node = tree.Nodes[tree.Root];
                if (node.Form == TypeFormat::Kind::Array)
                {
                    auto& dest = *static_cast<FormatArrayData*>(to);
                    const auto& src = *static_cast<const FormatArrayData*>(from);
                    auto element = tree.SubType(node.Element);
                    MemoryLayout::Info item;
                    if (!Layout(element, item) || src.Count > SIZE_MAX / item.Size)
                        return false;
                    Destroy(type, to);
                    dest.Data = FormatAllocate(src.Count * item.Size, item.Alignment);
                    if (src.Count && !dest.Data)
                        return Fail(error, "Cannot copy composite array.");
                    for (size_t n = 0; n < src.Count; ++n)
                    {
                        auto* target = static_cast<char*>(dest.Data) + n * item.Size;
                        if (!Construct(element, target, nullptr, error))
                            return false;
                        ++dest.Count;
                        if (!Copy(element, target, static_cast<const char*>(src.Data) + n * item.Size, error))
                            return false;
                    }
                    return true;
                }
                return Fields(type,
                              [&](size_t, const TypeInfo& child, size_t offset, const VariableDeclaration*)
                              {
                                  return Copy(child,
                                              static_cast<char*>(to) + offset,
                                              static_cast<const char*>(from) + offset,
                                              error);
                              });
            }
            if (type.Type == TypeInfo::Kind::Struct)
                return Fields(type,
                              [&](size_t, const TypeInfo& child, size_t offset, const VariableDeclaration*)
                              {
                                  return Copy(child,
                                              static_cast<char*>(to) + offset,
                                              static_cast<const char*>(from) + offset,
                                              error);
                              });
            if (type.IsWildcard())
                return static_cast<WildcardValue*>(to)->TryCopyFrom(*static_cast<const WildcardValue*>(from)) ||
                       Fail(error, "Cannot copy Wildcard field.");
            if (type.Type == TypeInfo::Kind::Graph)
            {
                if (_graphCopy)
                    return _graphCopy(_graphContext,
                                      type,
                                      *static_cast<GraphLifetime::Reference*>(to),
                                      *static_cast<const GraphLifetime::Reference*>(from),
                                      error);
                *static_cast<GraphLifetime::Reference*>(to) = *static_cast<const GraphLifetime::Reference*>(from);
                return true;
            }
            MemoryLayout::Info item;
            if (!Layout(type, item))
                return false;
            memcpy(to, from, item.Size);
            return true;
        }
        bool ContainsGraph(const TypeInfo& input, const void* data) const
        {
            const auto type = _source ? FunctionLookup(*_source, _scope).ResolveType(input) : input;
            if (type.Format && type.Format->Nodes[type.Format->Root].Form == TypeFormat::Kind::Array)
            {
                const auto& tree = *type.Format;
                auto element = tree.SubType(tree.Nodes[tree.Root].Element);
                MemoryLayout::Info item;
                if (!Layout(element, item))
                    return true;
                const auto& array = *static_cast<const FormatArrayData*>(data);
                for (size_t n = 0; n < array.Count; ++n)
                    if (ContainsGraph(element, static_cast<const char*>(array.Data) + n * item.Size))
                        return true;
                return false;
            }
            if (type.Format || type.Type == TypeInfo::Kind::Struct)
            {
                bool found = false;
                Fields(type,
                       [&](size_t, const TypeInfo& child, size_t offset, const VariableDeclaration*)
                       {
                           found = found || ContainsGraph(child, static_cast<const char*>(data) + offset);
                           return true;
                       });
                return found;
            }
            if (type.IsWildcard())
            {
                const auto& value = *static_cast<const WildcardValue*>(data);
                return value.Type.Identity && value.Type.Identity->Type == TypeInfo::Kind::Graph;
            }
            return type.Type == TypeInfo::Kind::Graph && static_cast<const GraphLifetime::Reference*>(data)->IsValid();
        }
        bool Move(const TypeInfo& input, void* to, void* from, Text& error) const
        {
            const auto type = FunctionLookup(*_source, _scope).ResolveType(input);
            MemoryLayout::Info layout;
            if (!Layout(type, layout))
                return Fail(error, "Cannot resolve moved value layout.");
            if (type.Format && type.Format->Nodes[type.Format->Root].Form == TypeFormat::Kind::Array)
            {
                new (to) FormatArrayData(*static_cast<FormatArrayData*>(from));
                *static_cast<FormatArrayData*>(from) = {};
                return true;
            }
            if (type.IsWildcard())
            {
                new (to) WildcardValue(static_cast<WildcardValue&&>(*static_cast<WildcardValue*>(from)));
                return true;
            }
            if (type.Type == TypeInfo::Kind::Graph)
            {
                new (to) GraphLifetime::Reference(
                    static_cast<GraphLifetime::Reference&&>(*static_cast<GraphLifetime::Reference*>(from)));
                return true;
            }
            if (Union(type))
            {
                memcpy(to, from, layout.Size);
                return true;
            }
            if (type.Format || (type.Type == TypeInfo::Kind::Struct && !layout.Primitive.IsBuiltin()))
                return Fields(
                    type,
                    [&](size_t, const TypeInfo& child, size_t offset, const VariableDeclaration*)
                    { return Move(child, static_cast<char*>(to) + offset, static_cast<char*>(from) + offset, error); });
            memcpy(to, from, layout.Size);
            return true;
        }
        bool Equals(const TypeInfo& input, const void* a, const void* b, bool& result, Text& error) const
        {
            const auto type = FunctionLookup(*_source, _scope).ResolveType(input);
            MemoryLayout::Info layout;
            if (!Layout(type, layout))
                return Fail(error, "Cannot resolve compared value layout.");
            result = true;
            bool handled = false;
            if (_equality)
            {
                if (!_equality(_equalityContext, type, a, b, result, handled, error))
                    return false;
                if (handled)
                    return true;
            }
            if (type.Format && type.Format->Nodes[type.Format->Root].Form == TypeFormat::Kind::Array)
            {
                const auto& x = *static_cast<const FormatArrayData*>(a);
                const auto& y = *static_cast<const FormatArrayData*>(b);
                if (x.Count != y.Count)
                {
                    result = false;
                    return true;
                }
                const auto element = type.Format->SubType(type.Format->Nodes[type.Format->Root].Element);
                MemoryLayout::Info item;
                if (!Layout(element, item))
                    return false;
                for (size_t n = 0; n < x.Count; ++n)
                {
                    bool same;
                    if (!Equals(element,
                                static_cast<const char*>(x.Data) + n * item.Size,
                                static_cast<const char*>(y.Data) + n * item.Size,
                                same,
                                error))
                        return false;
                    if (!same)
                    {
                        result = false;
                        break;
                    }
                }
                return true;
            }
            if (type.IsWildcard())
                return static_cast<const WildcardValue*>(a)->TryEquals(*static_cast<const WildcardValue*>(b), result) ||
                       Fail(error, "Runtime Wildcard type requires an equality hook.");
            if (type.Type == TypeInfo::Kind::Graph)
            {
                const auto& x = *static_cast<const GraphLifetime::Reference*>(a);
                const auto& y = *static_cast<const GraphLifetime::Reference*>(b);
                result = x.IsValid() && y.IsValid() ? x.DataRef() == y.DataRef() : x.IsValid() == y.IsValid();
                return true;
            }
            if (Union(type))
            {
                result = memcmp(a, b, layout.Size) == 0;
                return true;
            }
            if (type.Format || (type.Type == TypeInfo::Kind::Struct && !layout.Primitive.IsBuiltin()))
                return Fields(type,
                              [&](size_t, const TypeInfo& child, size_t offset, const VariableDeclaration*)
                              {
                                  bool same;
                                  if (!Equals(child,
                                              static_cast<const char*>(a) + offset,
                                              static_cast<const char*>(b) + offset,
                                              same,
                                              error))
                                      return false;
                                  result = result && same;
                                  return true;
                              });
            result = ScalarEquals(layout.Primitive.Type, layout.Size, a, b);
            return true;
        }

    public:
        static bool HasGraphValue(const TypeInfo& type,
                                  const void* data,
                                  const Source& symbols,
                                  const IContainer* scope)
        {
            CompositeValue value;
            value._source = &symbols;
            value._scope = scope;
            return value.ContainsGraph(type, data);
        }
        static bool CopyValue(const TypeInfo& type,
                              void* to,
                              const void* from,
                              const Source& symbols,
                              const IContainer* scope,
                              Text& error,
                              GraphCopy copier = nullptr,
                              void* context = nullptr)
        {
            CompositeValue value;
            value._source = &symbols;
            value._scope = scope;
            value._graphCopy = copier;
            value._graphContext = context;
            return value.Copy(type, to, from, error);
        }
        static bool EqualValue(const TypeInfo& type,
                               const void* a,
                               const void* b,
                               const Source& symbols,
                               const IContainer* scope,
                               bool& result,
                               Text& error,
                               Equality equality = nullptr,
                               void* context = nullptr)
        {
            CompositeValue value;
            value._source = &symbols;
            value._scope = scope;
            value._equality = equality;
            value._equalityContext = context;
            return value.Equals(type, a, b, result, error);
        }
        static bool MoveValue(
            const TypeInfo& type, void* to, void* from, const Source& symbols, const IContainer* scope, Text& error)
        {
            CompositeValue value;
            value._source = &symbols;
            value._scope = scope;
            if (!value.Move(type, to, from, error))
                return false;
            value.Destroy(type, from);
            return true;
        }
        static bool ConstructValue(const TypeInfo& type,
                                   void* to,
                                   const void* from,
                                   const Source& symbols,
                                   const IContainer* scope,
                                   Text& error,
                                   GraphCopy copier = nullptr,
                                   void* context = nullptr,
                                   RuntimeTypeRegistry* types = nullptr)
        {
            CompositeValue value;
            value._source = &symbols;
            value._scope = scope;
            value._graphCopy = copier;
            value._graphContext = context;
            value._runtimeTypes = types;
            if (!value.Construct(type, to, nullptr, error))
                return false;
            if (!from || value.Copy(type, to, from, error))
                return true;
            value.Destroy(type, to);
            return false;
        }
        static void DestroyValue(const TypeInfo& type, void* address, const Source& symbols, const IContainer* scope)
        {
            CompositeValue value;
            value._source = &symbols;
            value._scope = scope;
            value.Destroy(type, address);
        }
        CompositeValue() = default;
        ~CompositeValue()
        {
            Clear();
        }
        CompositeValue(const CompositeValue& other)
        {
            Text error;
            if (other._data &&
                (!Configure(other._type, other._source, other._scope, error, nullptr, other._runtimeTypes) ||
                 !Assign(other._data, error)))
                abort();
        }
        CompositeValue& operator=(const CompositeValue& other)
        {
            if (this != &other)
            {
                CompositeValue next(other);
                *this = static_cast<CompositeValue&&>(next);
            }
            return *this;
        }
        CompositeValue(CompositeValue&& other) noexcept
        {
            *this = static_cast<CompositeValue&&>(other);
        }
        CompositeValue& operator=(CompositeValue&& other) noexcept
        {
            if (this != &other)
            {
                Clear();
                _runtimeTypes = other._runtimeTypes;
                _type = static_cast<TypeInfo&&>(other._type);
                _source = other._source;
                _scope = other._scope;
                _data = other._data;
                _defaults = other._defaults;
                _trivial = other._trivial;
                _size = other._size;
                other._data = nullptr;
                other._defaults = nullptr;
                other._size = 0;
            }
            return *this;
        }
        void Clear()
        {
            if (_data)
            {
                if (!_trivial)
                    Destroy(_type, _data);
                FormatFree(_data);
            }
            FormatFree(_defaults);
            _defaults = nullptr;
            _data = nullptr;
            _size = 0;
            _trivial = false;
        }
        bool Reset(Text& error)
        {
            if (!_data)
                return true;
            if (_trivial && _defaults)
            {
                memcpy(_data, _defaults, _size);
                return true;
            }
            Destroy(_type, _data);
            return Construct(_type, _data, nullptr, error);
        }
        bool HasGraphValues() const
        {
            return _data && ContainsGraph(_type, _data);
        }
        void* Data() const
        {
            return _data;
        }
        size_t Size() const
        {
            return _size;
        }
        bool Configure(const TypeInfo& type,
                       const Source* source,
                       const IContainer* scope,
                       Text& error,
                       const Value* initial = nullptr,
                       RuntimeTypeRegistry* types = nullptr)
        {
            CompositeValue next;
            next._runtimeTypes = types;
            next._type = type;
            next._source = source;
            next._scope = scope;
            MemoryLayout::Info layout;
            if (!next.Layout(type, layout))
                return Fail(error, "Cannot resolve composite storage layout.");
            auto* data = FormatAllocate(layout.Size, layout.Alignment);
            if (!data)
                return Fail(error, "Cannot allocate composite value.");
            if (!next.Construct(type, data, initial, error))
            {
                FormatFree(data);
                return false;
            }
            next._data = data;
            next._size = layout.Size;
            next._trivial = layout.Trivial && !layout.Managed;
            if (next._trivial)
            {
                next._defaults = FormatAllocate(layout.Size, layout.Alignment);
                if (!next._defaults)
                    return Fail(error, "Cannot allocate value defaults.");
                if (initial)
                {
                    if (!next.Construct(type, next._defaults, nullptr, error))
                        return false;
                }
                else
                    memcpy(next._defaults, data, layout.Size);
            }
            *this = static_cast<CompositeValue&&>(next);
            return true;
        }
        bool AssignArray(const void* elements, size_t count, Text& error)
        {
            if (!_type.Format || _type.Format->Nodes[_type.Format->Root].Form != TypeFormat::Kind::Array)
                return Fail(error, "Array base storage is not a descriptor.");
            const auto& tree = *_type.Format;
            auto element = tree.SubType(tree.Nodes[tree.Root].Element);
            MemoryLayout::Info item;
            if (!Layout(element, item) || !item.Size)
            {
                error = Text("Cannot resolve array element layout: ");
                error.Append(element.Name);
                error.Append(element.ArrayShape);
                return false;
            }
            if (count > SIZE_MAX / item.Size)
                return Fail(error, "Array construction size overflow.");
            CompositeValue next;
            if (!next.Configure(_type, _source, _scope, error, nullptr, _runtimeTypes))
                return false;
            auto& array = *static_cast<FormatArrayData*>(next.Data());
            next.Destroy(_type, next.Data());
            array.Data = FormatAllocate(count * item.Size, item.Alignment);
            if (count && !array.Data)
                return Fail(error, "Cannot allocate array base storage.");
            for (size_t n = 0; n < count; ++n)
            {
                auto* target = static_cast<char*>(array.Data) + n * item.Size;
                if (!next.Construct(element, target, nullptr, error))
                    return false;
                ++array.Count;
                if (elements && !next.Copy(element, target, static_cast<const char*>(elements) + n * item.Size, error))
                    return false;
            }
            *this = static_cast<CompositeValue&&>(next);
            return true;
        }
        bool CopyTo(void* destination, Text& error) const
        {
            if (!destination || !_data)
                return false;
            if (_trivial)
            {
                memmove(destination, _data, _size);
                return true;
            }
            return Copy(_type, destination, _data, error);
        }
        bool Assign(const void* source, Text& error)
        {
            if (source == _data)
                return true;
            if (!_data || !source)
                return false;
            if (_trivial)
            {
                memmove(_data, source, _size);
                return true;
            }
            return Copy(_type, _data, source, error);
        }
    };
} // namespace VoidScriptRuntime
