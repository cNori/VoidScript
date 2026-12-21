#pragma once
static const char* FunctionJitFixture=R"VS(
struct Pair { int X=5; int Y=6; }
graph Counter {
    int Value=1;
    bit[9] Count=[true,1,1,1,1,1,1,1,1];
    bit[65] Flags=[1,false,true];
    asm Step(){
        load r0,this.Value;add r0,r0,1;store r0,this.Value;
        load r0,this.Count;add r0,r0,1us;store r0,this.Count;
        load r0,this.Count[0];store r0,this.Count[0];
        move r0,1;store r0,this.Flags[64];
        ret;
    }
}
library Shared {
    int State=4;
    Pair Data;
    wildcard Any;
    bool Valid;
    bit Enabled=true;
    bit[9] Count=[true,1,1,1,1,1,1,1,1];
    bit[64] Word=[true,false,1];
    bit[65] Flags=[1,false,true];
    Counter Instance;
    asm Update(){
        load r0,State;add r0,r0,3;store r0,State;
        load r0,Data.X;add r0,r0,2;store r0,Data.X;
        load r0,Any.IsValid;store r0,Valid;
        move r0,3;store r0,Enabled;
        load r0,Count;add r0,r0,2us;store r0,Count;
        load r0,Word;add r0,r0,1ul;store r0,Word;
        move r5,8;move r0,3;store r0,Count[r5];load r0,Count[r5];
        store r0,Flags[63];store r0,Flags[64];
        move r5,63;store r0,Word[r5];
        move r0,0;store r0,Word[2];
        move r0,0;store r0,Flags[62];
        ret;
    }
}
)VS";
