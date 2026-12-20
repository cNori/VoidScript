#pragma once
enum class UnusedEnum : unsigned short { Zero=0, Last=7 };
struct UnusedData { int Value; };
struct WithMethods { static int Sum(int a,int b) { return a+b; } };