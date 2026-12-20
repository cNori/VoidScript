#pragma once
#include "Dependency/Enums.h"
namespace EnumFixture
{
inline bool IsLeft(MouseButton button) { return button==MouseButton::Left; }
inline MouseButton Echo(MouseButton button) { return button; }
inline void SetRight(MouseButton& button) { button=MouseButton::Right; }
inline bool Read(const MouseButton& button) { return button==MouseButton::Right; }
inline SignedSmall EchoSmall(SignedSmall value) { return value; }
inline Wide EchoWide(Wide value) { return value; }
inline Plain EchoPlain(Plain value) { return value; }
inline bool IsNegative(SignedSmall value) { return value==SignedSmall::Negative; }
inline bool IsMaximum(Wide value) { return value==Wide::Maximum; }
inline bool IsPlain(Plain value) { return value==PlainMinus; }
inline OtherButton EchoOther(OtherButton value) { return value; }
}
