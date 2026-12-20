#include "Diagnostic.h"

thread_local VEUtils::Array<VEUtils::String> Diagnostic::Massanges;

size_t Diagnostic::Count() noexcept
{
    return Massanges.Count();
}
const VEUtils::String& Diagnostic::Get(size_t index) noexcept
{
    return Massanges[index];
}
void Diagnostic::Clear() noexcept
{
    Massanges.Clear();
}
void Diagnostic::Write(VEUtils::String& message)
{
    Massanges.Add(message);
}
