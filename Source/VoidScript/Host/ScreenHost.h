#pragma once
#include "../Core/Export.h"

namespace VoidScript
{
// Small scalar UI boundary. Reflected like any other C++ header; it has no
// knowledge of the loaded program, its fields, controls or game rules.
class VOID_SCRIPT_CORE_API Screen
{
public:
    static float Width();
    static float Height();
    static bool Key(int code);
    static bool KeyDown(int code);
    static void FillRect(float x,float y,float width,float height,float r,float g,float b,float a);
    static void OutlineRect(float x,float y,float width,float height,float r,float g,float b,float a,float thickness);
    static void Glyph(int ascii,float x,float y,float scale,float r,float g,float b,float a);
    static void Number(int value,float x,float y,float scale,float r,float g,float b,float a);
};
}
