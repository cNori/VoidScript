#ifdef VOID_SCRIPT_LLMLINK_STANDALONE
#include "Link.h"
#include "GeneratorHost.h"
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

int main()
{
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    LLMLink::GeneratorHost host;
    return LLMLink::Run(host, stdin, stdout);
}
#endif
