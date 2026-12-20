// Appended to generated C++; this exercises compiled code, not the VM.
#include "MetadataChecks.h"
#include <limits.h>
int main()
{
    using namespace VoidScriptGenerated;
    if(!ValidateSourceRecords()||!ValidateAssetMetadata(&SnapshotData::GetTypeInfo(),&UI_2EScriptableBrush::GetTypeInfo()))return 1;
    if(!ValidationRequire(sizeof(ValidationPropertyOwner::Data)==16,"blueprint.native_vector_data_inline"))return 1;
    if(!ValidationRequire(sizeof(ValidationMixedUnion)==12&&offsetof(ValidationMixedUnion,Bits)==4&&offsetof(ValidationMixedUnion,Number)==4&&offsetof(ValidationMixedUnion,Suffix)==8&&sizeof(ValidationTwoUnions)==16&&offsetof(ValidationTwoUnions,C)==8&&offsetof(ValidationTwoUnions,D)==8,"union.native_mixed_groups"))return 1;
    if(!ValidationRequire(sizeof(ValidationWord)==4&&alignof(ValidationWord)==4&&sizeof(ValidationWide)==8&&alignof(ValidationWide)==8&&(ValidationWord::GetTypeInfo().Flags&VE_TypeInfo::Union),"union.native_layout_metadata"))return 1;
    for(size_t n=0;n<sizeof(ValidationCases)/sizeof(ValidationCases[0]);++n)
    {
        const auto& test=ValidationCases[n];
        for(int repeat=0;repeat<2;++repeat)
        {
            int32_t result=INT32_MIN;
            ValidationFunctions[n](result);
            if(result!=test.Expected)
            {
                fprintf(stderr,"FAIL native %s.%s repeat=%d expected=%d actual=%d\n",test.Owner,test.Method,repeat,test.Expected,result);
                return 1;
            }
        }
        printf("PASS native %s.%s = %d\n",test.Owner,test.Method,test.Expected);
    }
    if(!ValidateInterfaceMetadata(ValidationIValue::GetTypeInfo(),ValidationICombined::GetTypeInfo(),ValidationWorker::GetTypeInfo()))return 1;
    ValidationWorker first,second;
    auto& events=first.GetEvents();
    const auto slot=events.Find(ValidationIValue::GetTypeInfo(),"Transform");
    const auto* triple=ValidationWorker::GetTypeInfo().FindNode("Triple");
    const auto* wrong=ValidationWorker::GetTypeInfo().FindNode("Wrong");
    int input=5,result=-1;void* args[]={&input,&result};
    if(!ValidationRequire(!events.Invoke(slot,args,2),"interface.unbound_is_not_callable"))return 1;
    if(!ValidationRequire(triple&&events.Bind(slot,*triple,first),"interface.bind_graph_method"))return 1;
    if(!ValidationRequire(events.Invoke(slot,args,2)&&result==15,"interface.native_dispatch_result_15"))return 1;
    if(!ValidationRequire(!second.GetEvents().Invoke(slot,args,2),"interface.bindings_are_per_instance"))return 1;
    if(!ValidationRequire(wrong&&!events.Bind(slot,*wrong,first),"interface.reject_signature_mismatch"))return 1;
    result=-1;
    if(!ValidationRequire(events.Invoke(slot,args,2)&&result==15,"interface.failed_bind_preserves_target"))return 1;
    void* badArgs[]={&input,nullptr};
    if(!ValidationRequire(!events.Invoke(slot,args,1)&&!events.Invoke(slot,badArgs,2),"interface.reject_bad_arguments"))return 1;
    if(!ValidationRequire(events.Unbind(slot)&&!events.Invoke(slot,args,2),"interface.unbind"))return 1;
    const auto* library=vs_reflection.FindScope("InterfaceCases");
    const auto* target=library?library->FindNode("Double"):nullptr;
    if(!ValidationRequire(target&&events.Bind(slot,*target)&&events.Invoke(slot,args,2)&&result==10,"interface.bind_library_target_result_10"))return 1;
    puts("PASS native interface schema and dispatch");
    puts("LANGUAGE_NATIVE_PASS");
    return 0;
}
