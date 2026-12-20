#pragma once
namespace EnumFixture
{
enum class MouseButton : int { None=0, Left=1, Right=3, Alias=Left };
enum class OtherButton : int { Left=1 };
enum class SignedSmall : signed char { Negative=-128, MinusOne=-1, Positive=127 };
enum class Wide : unsigned long long { High=0x8000000000000000ULL, Maximum=0xffffffffffffffffULL };
enum Plain { PlainMinus=-4, PlainPlus=7 };
}
