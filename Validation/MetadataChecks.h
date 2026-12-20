#pragma once
#include <stdio.h>
#include "Core/Reflection/VE_VTable.h"
// These checks compile into both the interpreter runner and generated native driver.
static bool ValidationRequire(bool okay,const char* name)
{
    if(!okay)fprintf(stderr,"FAIL %s\n",name);
    return okay;
}
static bool ValidateInterfaceMetadata(const VE_TypeInfo& contract,const VE_TypeInfo& combined,const VE_TypeInfo& worker)
{
    VE_EventTable interfaceEvents,workerEvents;
    if(!ValidationRequire(contract.Type==VE_TypeInfo::Kind::Interface,"interface.kind"))return false;
    if(!ValidationRequire(combined.VTable&&interfaceEvents.Initialize(combined.VTable)&&interfaceEvents.Count()==4,"interface.diamond_has_four_unique_events"))return false;
    if(!ValidationRequire(worker.VTable&&workerEvents.Initialize(worker.VTable)&&workerEvents.Count()==6,"interface.worker_has_six_events"))return false;
    const auto run=workerEvents.Find(contract,"Transform");
    const auto first=workerEvents.Find(worker,"Changed"),second=workerEvents.Find(worker,"Changed",1);
    if(!ValidationRequire(run!=VE_EventTable::InvalidSlot&&first!=second&&second!=VE_EventTable::InvalidSlot,"interface.overload_slots"))return false;
    if(!ValidationRequire(workerEvents.Find(worker,"Triple")==VE_EventTable::InvalidSlot,"interface.ordinary_nodes_are_not_virtual"))return false;
    const auto* signature=contract.FindNode("Transform");
    return ValidationRequire(signature&&signature->Parameters.Count==2&&signature->Parameters[0].Flow==VE_TypeInfo::Direction::In&&signature->Parameters[1].Flow==VE_TypeInfo::Direction::Out,"interface.parameter_flow");
}

static bool ValidateAssetMetadata(const VE_TypeInfo* data,const VE_TypeInfo* brush)
{
    const auto has=[](VE_TypeInfo::View<VE_TypeInfo::Attribute> attrs,const char* name){for(const auto& item:attrs)if(VE_TypeInfo::Equal(item.Name,name))return true;return false;};
    const auto* saved=data?data->FindField("Saved"):nullptr;const auto* transient=data?data->FindField("Transient"):nullptr;
    const auto* settings=brush?brush->FindField("Settings"):nullptr;
    return ValidationRequire(data&&brush&&has(data->Attributes,"Asset")&&has(brush->Attributes,"Asset")&&saved&&transient&&settings&&saved->HasOffset&&settings->HasOffset&&has(saved->Attributes,"Savable")&&has(settings->Attributes,"Savable")&&!has(transient->Attributes,"Savable"),"asset.reflected_type_and_field_attributes");
}
#include "Core/Runtime/ReflectionServices.h"
static bool ValidateSourceRecords()
{
    using R=VoidScriptRuntime::ReflectionServices;
    const char truncated[]={'V','S','R','C',1};
    if(!ValidationRequire(!R::ParseRecord(const_cast<char*>(truncated),sizeof truncated),"asset.reject_truncated_binary"))return false;
    const char duplicate[]="{const int X=1;const int X=2;}";
    if(!ValidationRequire(!R::ParseRecord(const_cast<char*>(duplicate),sizeof duplicate-1),"asset.reject_duplicate_record_fields"))return false;
    VE_TypeInfo integer;integer.Name="int";integer.Type=VE_TypeInfo::Kind::SignedInt;integer.Flags=VE_TypeInfo::LayoutKnown;integer.Size=4;integer.Alignment=4;
    int value=5;
    const char* literals[]={"0b1001","08"};
    for(const auto* literal:literals)
    {
        void* source=R::TextFromBytes(const_cast<char*>(literal),strlen(literal));
        void* plan=R::PrepareValue(&integer,&value,source);R::ReleaseText(source);
        if(!ValidationRequire(plan&&value==(literal[1]=='b'?5:9),"asset.prepare_does_not_mutate")){R::ReleasePrepared(plan);return false;}
        R::CommitValue(plan);R::ReleasePrepared(plan);
        if(!ValidationRequire(value==(literal[1]=='b'?9:8),"asset.binary_and_decimal_literals"))return false;
    }
    return true;
}