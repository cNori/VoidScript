#include "VE_Reflect.h"
#include <assert.h>
#include <string.h>
extern "C" const VE_Reflect::Module* VE_Reflect_Get_FolderProbe();
int main()
{
    const auto& module=*VE_Reflect_Get_FolderProbe();bool data=false,enumeration=false,implementation=false;
    for(size_t n=0;n<module.Types.Count;++n){const auto& t=module.Types.Data[n];if(!strcmp(t.Name,"UnusedData"))data=true;if(!strcmp(t.Name,"UnusedEnum"))enumeration=true;if(!strcmp(t.Name,"CppOnly"))implementation=true;}
    assert(data&&enumeration&&implementation);
}