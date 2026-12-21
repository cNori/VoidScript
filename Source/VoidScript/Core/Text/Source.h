#pragma once
#include "../VEUtils.h"
#include "../Export.h"
#include "Tokenizer.h"

class Source
{
public:
    class IAnchor;
    using Anchor = VEUtils::SharedObject<IAnchor>;

    enum class AttributeTarget
    {
        Default,
        Assembly,
        Module,
        Type,
        Method,
        Return,
        Field,
        Event,
        Param,
        Property,
        TypeVar,
        Unknown
    };
    struct Attribute
    {
        VEUtils::String Name;
        // Distinguish [Attribute] from [Attribute()] when arguments are empty.
        bool HasArgumentList = false;
        // Raw argument tokens, without parentheses; evaluation belongs to the compiler.
        VEUtils::Array<Tokenizer::Token> Arguments;
    };
    struct AttributeSection
    {
        AttributeTarget Target = AttributeTarget::Default;
        // Exact explicit target spelling; applicability is defined by the host, not this enum.
        VEUtils::String TargetName;
        VEUtils::Array<Attribute> Attributes;
        VEUtils::Array<Tokenizer::Token> Tokens;
    };

    struct Line
    {
        enum class TypeKind
        {
            Text,
            AnchorReference
        };
        TypeKind Type = TypeKind::Text;
        VEUtils::String Raw;
        // Kept separately so the editor can retain CRLF, LF, CR or no final newline.
        enum class EndingKind : unsigned char
        {
            None,
            LF,
            CRLF,
            CR
        };
        EndingKind Ending = EndingKind::None;
        VEUtils::Array<Tokenizer::Token> Tokens;
        Anchor Reference;
        // Original zero-based source position, retained when extracting a partial physical line.
        size_t SourceLine = 0;
        size_t SourceColumn = 0;

        void Tokenizere()
        {
            Tokens.Clear();
            if (Type == TypeKind::Text)
                Tokens = Tokenizer::Tokenize(Raw);
        }

        // The referenced anchor owns its complete lines, including any attached comments/indentation.
        static Line Placement(const Anchor& anchor)
        {
            Line result;
            result.Type = TypeKind::AnchorReference;
            result.Reference = anchor;
            return result;
        }
    };

    using LineArray = VEUtils::Array<Line>;

    /// <summary>Source-backed object. Containers consume their own lines; no whole-file string dependency.</summary>
    class IAnchor
    {
    protected:
        LineArray Lines;

    public:
        // Editor policy only: readonly source remains inspectable and debuggable.
        bool IsReadOnlySource = false;
        bool IsImportedSource = false;
        VEUtils::String DiagnosticFile;
        IAnchor() = default;
        explicit IAnchor(const LineArray& lines) : Lines(lines) {}
        explicit IAnchor(LineArray&& lines) : Lines(static_cast<LineArray&&>(lines)) {}
        virtual ~IAnchor() = default;

        LineArray& GetLines() noexcept
        {
            return Lines;
        }
        const LineArray& GetLines() const noexcept
        {
            return Lines;
        }
        void SetLines(const LineArray& lines)
        {
            Lines = lines;
        }
        void SetLines(LineArray&& lines) noexcept
        {
            Lines = static_cast<LineArray&&>(lines);
        }

        // Writes current line layout only. Build() is a separate container operation.
        // Placement references form an acyclic source tree; no owning parent backlink is stored.
        virtual void AppendTo(VEUtils::String& output) const;
        VEUtils::String Generate() const;
    };

    // Plain text/comments outside containers use the same source ownership model.
    class FileSegment : public IAnchor
    {
    public:
        using IAnchor::IAnchor;
    };

    // Create a polymorphic handle once, then share it; do not adopt the same raw pointer twice.
    template <typename T, typename... Args> static Anchor MakeAnchor(Args&&... args)
    {
        return Anchor(new T(static_cast<Args&&>(args)...));
    }

    // Optional host binder rerun after generators produce concrete declarations.
    // Context is borrowed for the compilation lifetime; source text never stores it.
    bool (*BindGenerated)(void*, Source&, VEUtils::String&) = nullptr;
    void* GeneratedContext = nullptr;
    bool TemplatesExpanded = false; // Internal compilation view, never serialized.
    struct NativeResource
    {
        virtual ~NativeResource() = default;
        VEUtils::String DiagnosticSourcePath;
    };
    using NativeOwner = VEUtils::SharedObject<NativeResource>;
    VEUtils::Array<NativeOwner> NativeResources;
    VEUtils::Array<VEUtils::String> CppIncludes;
    struct Import
    {
        VEUtils::String Path;
        size_t Line = 0, Column = 0;
        bool IsCpp = false, IsSystem = false;
    };
    VEUtils::Array<Import> Imports;
    VEUtils::String FileNamespace; // Nonempty only for namespace Name;
    VEUtils::Array<VEUtils::String> FileUsings;
    VEUtils::Array<Anchor> Anchors;
    VEUtils::Array<AttributeSection> GlobalAttributes;
    bool HasErrors() const noexcept
    {
        return _hasErrors;
    }

    VEUtils::String Generate() const
    {
        VEUtils::String output;
        for (const auto& anchor : Anchors)
            if (anchor)
                anchor->AppendTo(output);
        return output;
    }

    // Preserves malformed input as file text and reports errors through Diagnostic.
    VOID_SCRIPT_CORE_API void Parshe(VEUtils::String source);
    // Reuse the source attribute grammar for metadata in call/expression bodies.
    static VOID_SCRIPT_CORE_API bool ParsheAttributeSection(const VEUtils::String&,
                                                            AttributeSection&,
                                                            VEUtils::String& error);

private:
    friend class IContainer;
    friend class StandardLibrary;
    class Parser;
    bool _hasErrors = false;
    static VOID_SCRIPT_CORE_API bool ParsheContainer(IContainer& container);
};

inline void Source::IAnchor::AppendTo(VEUtils::String& output) const
{
    for (const auto& line : Lines)
    {
        if (line.Type == Line::TypeKind::AnchorReference)
        {
            if (line.Reference)
                line.Reference->AppendTo(output);
        }
        else
        {
            output.Append(line.Raw.CStr(), line.Raw.Length());
            switch (line.Ending)
            {
            case Line::EndingKind::None:
                break;
            case Line::EndingKind::LF:
                output.Append("\n", 1);
                break;
            case Line::EndingKind::CRLF:
                output.Append("\r\n", 2);
                break;
            case Line::EndingKind::CR:
                output.Append("\r", 1);
                break;
            }
        }
    }
}

inline VEUtils::String Source::IAnchor::Generate() const
{
    VEUtils::String output;
    AppendTo(output);
    return output;
}
