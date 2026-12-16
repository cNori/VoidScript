#include "ScreenHost.h"
#include "Engine/Core/Math/Viewport.h"
#include "Engine/Core/Math/Rectangle.h"
#include "Engine/Input/Input.h"
#include "Engine/Render2D/Render2D.h"

namespace VoidScript
{
float Screen::Width() { return Render2D::IsRendering() ? Render2D::GetViewport().Width : 0.0f; }
float Screen::Height() { return Render2D::IsRendering() ? Render2D::GetViewport().Height : 0.0f; }
bool Screen::Key(int code) { return code>0 && code<256 && Input::GetKey(static_cast<KeyboardKeys>(code)); }
bool Screen::KeyDown(int code) { return code>0 && code<256 && Input::GetKeyDown(static_cast<KeyboardKeys>(code)); }
void Screen::FillRect(float x,float y,float width,float height,float r,float g,float b,float a)
{
    if(Render2D::IsRendering() && width>0 && height>0)
        Render2D::FillRectangle(Rectangle(x,y,width,height),Color(r,g,b,a));
}
void Screen::OutlineRect(float x,float y,float width,float height,float r,float g,float b,float a,float thickness)
{
    if(Render2D::IsRendering() && width>0 && height>0 && thickness>0)
        Render2D::DrawRectangle(Rectangle(x,y,width,height),Color(r,g,b,a),thickness);
}
void Screen::Glyph(int ascii,float x,float y,float scale,float r,float g,float b,float a)
{
    // Five-column, seven-row bitmap font. Each column's low bit is its top pixel.
    static const unsigned char digits[10][5]={
        {62,81,73,69,62},{0,66,127,64,0},{66,97,81,73,70},{33,65,69,75,49},{24,20,18,127,16},
        {39,69,69,69,57},{60,74,73,73,48},{1,113,9,5,3},{54,73,73,73,54},{6,73,73,41,30}};
    static const unsigned char letters[26][5]={
        {126,17,17,17,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},{127,73,73,73,65},
        {127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},{0,65,127,65,0},{32,64,65,63,1},
        {127,8,20,34,65},{127,64,64,64,64},{127,2,12,2,127},{127,4,8,16,127},{62,65,65,65,62},
        {127,9,9,9,6},{62,65,81,33,94},{127,9,25,41,70},{70,73,73,73,49},{1,1,127,1,1},
        {63,64,64,64,63},{31,32,64,32,31},{63,64,56,64,63},{99,20,8,20,99},{7,8,112,8,7},{97,81,73,69,67}};
    if(!Render2D::IsRendering() || scale<=0) return;
    if(ascii>='a' && ascii<='z') ascii-=32;
    const unsigned char* bits=ascii>='0' && ascii<='9' ? digits[ascii-'0'] : ascii>='A' && ascii<='Z' ? letters[ascii-'A'] : nullptr;
    if(!bits) return;
    const Color color(r,g,b,a);
    for(int col=0;col<5;++col) for(int row=0;row<7;++row)
        if(bits[col]&(1<<row)) Render2D::FillRectangle(Rectangle(x+col*scale,y+row*scale,scale,scale),color);
}
void Screen::Number(int value,float x,float y,float scale,float r,float g,float b,float a)
{
    unsigned magnitude=value<0 ? 0u-static_cast<unsigned>(value) : static_cast<unsigned>(value);
    if(value<0) { FillRect(x,y+3*scale,4*scale,scale,r,g,b,a);x+=6*scale; }
    char digits[10];int count=0;
    do {digits[count++]=static_cast<char>('0'+magnitude%10);magnitude/=10;} while(magnitude);
    for(int i=count-1;i>=0;--i) {Glyph(digits[i],x,y,scale,r,g,b,a);x+=6*scale;}
}
}
