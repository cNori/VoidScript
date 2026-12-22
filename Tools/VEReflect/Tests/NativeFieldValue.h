#pragma once
struct NativeFieldValue
{
    int Number = 7;
    int* Storage;
    static int& Live() { static int value = 0; return value; }
    NativeFieldValue() : Storage(new int(7)) { ++Live(); }
    NativeFieldValue(const NativeFieldValue& other) : Number(other.Number), Storage(new int(*other.Storage)) { ++Live(); }
    ~NativeFieldValue() { delete Storage; --Live(); }
};
struct NativeLockedValue { int Number = 1; NativeLockedValue() = default; NativeLockedValue(const NativeLockedValue&) = delete; };
