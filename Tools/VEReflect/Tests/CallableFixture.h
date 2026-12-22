#pragma once
#include "NativeFieldValue.h"
struct BindingFixture
{
    int Stored = 3;
    static const int Answer;
    static int* Address;
    static NativeLockedValue Global;
    static const NativeLockedValue ReadonlyGlobal;
    static const NativeFieldValue Snapshot;
    static const BindingFixture Preset;
    int Add(int amount) { return Stored + amount; }
    int GetWidth() const { return Stored; }
    void SetWidth(int width) { Stored = width; }
    void SetOnly(int amount) { Stored = amount; }
    int GetMismatch() const { return Stored; }
    void SetMismatch(float amount) { Stored = int(amount); }
    static int Twice(int value) { return value * 2; }
    int (*Callback)(int) = nullptr;
};
struct VirtualFixture
{
    virtual int Value(int value) { return value; }
};
inline int BindingFree(int value) { return value + 1; }
extern int (*GlobalCallback)(int);

using BindingAlias = BindingFixture;
using AlternateBindingAlias = BindingFixture;
#if VE_ALIAS_DOUBLE
using ActiveReal = double;
#else
using ActiveReal = float;
#endif

struct BindingFieldFixture { NativeFieldValue Payload; int Samples[3] = {1,2,3}; };
