#ifdef VOID_SCRIPT_LLMLINK_STANDALONE
#include "Link.h"
#include "GeneratorHost.h"
#include "MCP.h"
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

int main(int argc, char** argv)
{
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    bool mcp = false;
    LLMLink::Text pipe, endpoint;
    for (int n = 1; n < argc; ++n)
    {
        if (!strcmp(argv[n], "--mcp"))
            mcp = true;
        else if (!strcmp(argv[n], "--endpoint") && n + 1 < argc)
            endpoint = LLMLink::Text(argv[++n]);
        else if (!strcmp(argv[n], "--pipe") && n + 1 < argc)
            pipe = LLMLink::Text(argv[++n]);
        else
        {
            fprintf(stderr, "Usage: LLMLink.exe [--mcp (--pipe NAME | --endpoint FILE)]\n");
            return 2;
        }
    }
    if (mcp)
    {
        if (pipe.IsEmpty() && endpoint.IsEmpty())
        {
            fprintf(stderr, "--mcp requires --pipe NAME or --endpoint FILE from the Flax project.\n");
            return 2;
        }
        LLMLink::PipeHost backend(pipe, endpoint);
        LLMLink::McpHost host(backend);
        return LLMLink::Run(host, stdin, stdout, true);
    }
    LLMLink::GeneratorHost host;
    return LLMLink::Run(host, stdin, stdout);
}
#endif
