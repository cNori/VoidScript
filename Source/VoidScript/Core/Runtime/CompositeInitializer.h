#pragma once
#include "../Graph/Variable.h"
// Shared initializer projection for VM storage and native aggregate emission.
class CompositeInitializer
{
public:
    using Text=TypeFormat::Text;using Value=VariableDeclaration::Value;
    using Values=VEUtils::Array<const Value*>;
    static bool CharacterArray(const TypeInfo& type)
    {
        if(!type.IsArray())return false;
        if(!type.Format)return type.IsCharacterArray();
        const auto& tree=*type.Format;const auto& node=tree.Nodes[tree.Root];
        return node.Form==TypeFormat::Kind::Array && tree.Nodes[node.Element].Form==TypeFormat::Kind::Named && tree.Nodes[node.Element].Type.IsCharacter();
    }
    // Convert text rows to ordinary scalar array initializers. VM and native
    // generation consume the same decoded code units, including a terminator.
    static bool NormalizeText(const TypeInfo& type,const Value* input,Value& storage,const Value*& output,Text& error)
    {
        output=input;if(!input || input->IsArray || !CharacterArray(type))return true;
        VEUtils::Array<Tokenizer::Token> tokens;for(const auto& token:input->Tokens)if(!token.IsTrivia() && token.kind!=Tokenizer::Token::EndOfFile)tokens.Add(token);
        size_t at=0;Text prefix;
        if(tokens.Count() && tokens[0].kind==Tokenizer::Token::Identifier){prefix=tokens[0].text;++at;}
        if(at>=tokens.Count() || tokens.Count()!=at+1 || tokens[at].kind!=Tokenizer::Token::String ||
           (!prefix.IsEmpty() && !prefix.Equals(Text("u")) && !prefix.Equals(Text("u8"))))
        {error=Text("Character array initializer requires [...] or a text literal.");return false;}
        const bool wide=type.Type==TypeInfo::Kind::CharShort;
        if((prefix.Equals(Text("u"))&&!wide) || (prefix.Equals(Text("u8"))&&wide))
        {error=Text("Text literal prefix does not match the character array encoding.");return false;}
        storage=Value();storage.IsArray=true;
        const auto unit=[&](uint32_t value)
        {
            auto child=VEUtils::SharedObject<Value>(new Value());Tokenizer::Token token{};token.kind=Tokenizer::Token::Number;
            char number[32];snprintf(number,sizeof(number),"%u%s",static_cast<unsigned int>(value),wide?"us":"b");token.text=Text(number);child->Tokens.Add(token);storage.Elements.Add(child);
        };
        const auto codepoint=[&](uint32_t value)->bool
        {
            if(value>0x10ffff || (value>=0xd800 && value<=0xdfff))return false;
            if(wide){if(value<0x10000)unit(value);else{value-=0x10000;unit(0xd800+(value>>10));unit(0xdc00+(value&1023));}}
            else if(value<0x80)unit(value);
            else if(value<0x800){unit(0xc0|(value>>6));unit(0x80|(value&63));}
            else if(value<0x10000){unit(0xe0|(value>>12));unit(0x80|((value>>6)&63));unit(0x80|(value&63));}
            else{unit(0xf0|(value>>18));unit(0x80|((value>>12)&63));unit(0x80|((value>>6)&63));unit(0x80|(value&63));}return true;
        };
        const auto hex=[](char c)->int{return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;};
        const Text& literal=tokens[at].text;const size_t end=literal.Length()-1;
        if(literal.Length()<2 || literal[0]!='"' || literal[end]!='"'){error=Text("Unclosed text literal.");return false;}
        for(size_t n=1;n<end;)
        {
            uint32_t value=static_cast<unsigned char>(literal[n++]);bool rawUnit=false;
            if(value=='\\')
            {
                if(n>=end){error=Text("Incomplete text escape.");return false;}
                const char escape=literal[n++];
                switch(escape)
                {
                case '\\':value='\\';break;case '"':value='"';break;case '\'':value='\'';break;
                case 'n':value='\n';break;case 'r':value='\r';break;case 't':value='\t';break;case '0':value=0;break;
                case 'a':value=7;break;case 'b':value=8;break;case 'f':value=12;break;case 'v':value=11;break;
                case 'u':case 'U':case 'x':
                {
                    const size_t digits=escape=='u'?4:escape=='U'?8:wide?4:2;value=0;size_t read=0;
                    while(n<end && read<digits && hex(literal[n])>=0){value=(value<<4)|uint32_t(hex(literal[n++]));++read;}
                    if(!read || (escape!='x' && read!=digits)){error=Text("Invalid hexadecimal text escape.");return false;}
                    rawUnit=escape=='x';break;
                }
                default:error=Text("Unsupported text escape.");return false;
                }
            }
            else if(value>=0x80)
            {
                const uint32_t first=value;size_t remaining=first>=0xc2&&first<=0xdf?1:first>=0xe0&&first<=0xef?2:first>=0xf0&&first<=0xf4?3:0;
                if(!remaining || end-n<remaining){error=Text("Invalid UTF-8 text literal.");return false;}
                const uint32_t minimum=remaining==1?0x80:remaining==2?0x800:0x10000;value=first&((1u<<(6-remaining))-1);
                while(remaining--){uint32_t next=static_cast<unsigned char>(literal[n++]);if((next&0xc0)!=0x80){error=Text("Invalid UTF-8 continuation.");return false;}value=(value<<6)|(next&63);}
                if(value<minimum){error=Text("Overlong UTF-8 sequence.");return false;}
            }
            if(rawUnit)unit(value);
            else if(!codepoint(value)){error=Text("Invalid Unicode code point.");return false;}
        }
        unit(0);output=&storage;return true;
    }
    static bool Expand(const TypeFormat& tree,size_t root,const Value& value,Values& slots,Text& error)
    {
        slots.Clear();const auto& shape=tree.Nodes[root];size_t count=0;
        if(!value.IsArray){error=Text("Array initializer must use [...].");return false;}
        if(!tree.FixedCount(root,count)){error=Text("Resolve array extents before initializing storage.");return false;}
        // A nested array is one owned element. Its initializer must survive for
        // that child's own shape/count processing, rather than flattening rows.
        if(tree.Nodes[shape.Element].Form==TypeFormat::Kind::Array)
        {
            if(count && value.Elements.Count()>count){error=Text("Too many array initializer elements.");return false;}
            for(const auto& item:value.Elements)
            {
                if(!item->IsArray && !CharacterArray(tree.SubType(shape.Element))){error=Text("Array-of-arrays elements require [...] initializers.");return false;}
                slots.Add(item.Get());
            }
            return true;
        }
        bool rows=false;for(const auto& item:value.Elements)if(item->IsArray)rows=true;
        if(!rows)
        {
            if(count&&value.Elements.Count()>count){error=Text("Too many array initializer elements.");return false;}
            for(const auto& item:value.Elements)slots.Add(item.Get());return true;
        }
        if(shape.Dimensions.Count()<2){error=Text("Nested initializer rows require a multidimensional shape.");return false;}
        size_t position=0;
        const auto row=[&](auto&& self,const Value& v,size_t dimension)->bool
        {
            const size_t extent=size_t(shape.Dimensions[dimension].Value);
            if(!v.IsArray || v.Elements.Count()>extent){error=Text("Initializer row exceeds or does not match its array dimension.");return false;}
            size_t stride=1;for(size_t n=dimension+1;n<shape.Dimensions.Count();++n)stride*=size_t(shape.Dimensions[n].Value);
            for(size_t n=0;n<extent;++n)
            {
                if(n>=v.Elements.Count()){position+=stride;continue;}
                const auto& child=*v.Elements[n];
                if(dimension+1<shape.Dimensions.Count()){if(!self(self,child,dimension+1))return false;}
                else
                {
                    if(child.IsArray){error=Text("Initializer has more row levels than its declared shape.");return false;}
                    while(slots.Count()<position)slots.Add(nullptr);slots.Add(&child);++position;
                }
            }
            return true;
        };
        return row(row,value,0);
    }
};
