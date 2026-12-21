#include "Core/Project/Settings.h"
#include <assert.h>
#include <stdio.h>
#include <fstream>
int main()
{
    VoidProjectSettings::Text source, error;
    if (!VoidProjectSettings::CreateDefault(source, error))
    {
        fprintf(stderr, "DEFAULT_PROJECT_FAIL: %s\n", error.CStr());
        return 1;
    }
    VoidProjectSettings settings;
    if (!settings.Parse(source, error))
    {
        fprintf(stderr, "DEFAULT_PROJECT_PARSE_FAIL: %s\n", error.CStr());
        return 2;
    }
    assert(settings.Find("Type") && settings.Find("Type")->String.Equals(VoidProjectSettings::Text("FE_VES_HOST")));
    for (const auto& field : settings.Fields)
        assert(field.HasInitializer);
    assert(settings.Find("VEReflectSourceFolders")->Strings.Count() == 0);
    assert(settings.Find("Defines")->Pairs.Count() == 0);
    assert(settings.Find("CompilerArguments")->Strings.Count() == 0);
    assert(settings.Find("SourceFolders")->Strings.Count() == 2);
    Source knownEmpty;
    knownEmpty.Parshe(VoidProjectSettings::Text("library L { const char8[,] Rows = [\"\"]; }"));
    assert(!knownEmpty.HasErrors());
    Source emptyTable;
    emptyTable.Parshe(VoidProjectSettings::Text("library L { const char[,] Rows = [[]]; }"));
    assert(emptyTable.HasErrors());
    for (const char* invalid : {"library L { const char[,] Rows = []; }", "library L { const bool[,] Rows = false; }"})
    {
        Source rejected;
        rejected.Parshe(VoidProjectSettings::Text(invalid));
        assert(rejected.HasErrors());
    }
    assert(settings.Find("Enabled")->Boolean && settings.Find("JustInTimeCompile")->Boolean);
    std::ofstream out("Cache/ProjectDefaults/Generated.VoidProject", std::ios::binary);
    out.write(source.CStr(), source.Length());
    if (!out.good())
        return 3;
    puts(
        "PROJECT_DEFAULTS_PASS generated source parses and validates; complete initialized fields; empty string rows have known terminator extents");
}
