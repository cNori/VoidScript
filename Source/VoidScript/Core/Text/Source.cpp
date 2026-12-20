// Public source parsing and anchor rebuild entry points.
#include "Internal/SourceParser.h"

void Source::Parshe(VEUtils::String source)
{
    TemplatesExpanded = false;
    BindGenerated = nullptr;
    GeneratedContext = nullptr;
    if (source.Length() > static_cast<size_t>(INT_MAX))
    {
        _hasErrors = true;
        VEUtils::String message("error VS0301: Source exceeds the current tokenizer's index range.");
        Diagnostic::Write(message);
        return;
    }
    auto lines = Parser::TokenizeLines(source);
    Parser parser(lines);
    VEUtils::Array<Anchor> anchors;
    VEUtils::Array<AttributeSection> globals;
    VEUtils::Array<Import> imports;
    FileNamespace.Clear();
    FileUsings.Clear();
    _hasErrors = !parser.ParseFile(anchors, globals, imports, FileNamespace, FileUsings);
    Imports = static_cast<VEUtils::Array<Import>&&>(imports);
    Anchors = static_cast<VEUtils::Array<Anchor>&&>(anchors);
    GlobalAttributes = static_cast<VEUtils::Array<AttributeSection>&&>(globals);
    for (const auto& anchor : Anchors)
        if (const auto* c = dynamic_cast<const IContainer*>(anchor.Get()))
        {
            VEUtils::String error;
            if (!DeclarationNames::Validate(*c, error))
            {
                _hasErrors = true;
                Diagnostic::Write(error);
            }
        }
}

bool Source::ParsheAttributeSection(const VEUtils::String& text, AttributeSection& result, VEUtils::String& error)
{
    auto lines = Parser::TokenizeLines(text);
    Parser parser(lines);
    AttributeSection section;
    if (!parser.AttributeSectionOnly(section))
    {
        error = VEUtils::String("Invalid attribute section.");
        return false;
    }
    result = static_cast<AttributeSection&&>(section);
    return true;
}

bool Source::ParsheContainer(IContainer& container)
{
    // Builders and virtual placements can change text without updating cached
    // tokens. Retokenize the materialized source, including generated calls.
    auto lines = Parser::TokenizeLines(container.Generate());
    const auto original = Parser::ExpandLines(container.GetLines());
    if (original.Count())
        for (size_t i = 0; i < lines.Count(); ++i)
        {
            lines[i].SourceLine = original[0].SourceLine + i;
            lines[i].SourceColumn = i == 0 ? original[0].SourceColumn : 0;
        }
    Parser parser(lines);
    return parser.ParseHeader(container);
}

void IContainer::Parshe()
{
    _hasErrors = !Source::ParsheContainer(*this);
    VEUtils::String error;
    if (!DeclarationNames::Validate(*this, error))
    {
        _hasErrors = true;
        Diagnostic::Write(error);
    }
}
