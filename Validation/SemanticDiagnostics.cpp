#include "Core/Graph/Lowering.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
using Text = AssemblyProgram::Text;
int main()
{
    const char* cases[] = {"struct S { UnknownA A; UnknownB B; }",
                           "library L {bool A = 42; bool B = 43;}",
                           "library L {node A(){ MissingA(); } node B(){ MissingB(); }}",
                           "library L {asm A(){add r0,unknownA,1;ret;} asm B(){add r0,unknownB,1;ret;}}",
                           "#tag [field] OnlyField()\nlibrary L {[OnlyField] node A(){} [OnlyField] node B(){}}"};
    for (const auto* code : cases)
    {
        Source source;
        source.Parshe(Text(code));
        if (source.HasErrors())
        {
            puts(code);
            return 2;
        }
        auto module = NodeLowerer::LowerModule(source, false, nullptr, false);
        if (module.Success || module.Issues.Count() != 2)
        {
            printf("Expected two independent diagnostics, got %zu: %s\n", module.Issues.Count(), module.Error.CStr());
            return 1;
        }
        assert(module.Error.Equals(module.Issues[0].Message));
        for (const auto& issue : module.Issues)
            assert(issue.Message.Length());
    }
    puts("Semantic diagnostics: independent declaration, instruction and attribute errors collected.");
}
