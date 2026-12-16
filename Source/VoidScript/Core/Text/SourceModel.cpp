#include "SourceModel.h"

#include "../../Diagnostic.h"
#include <string.h>
#include <stdlib.h>
#include <errno.h>
using Text=SourceModel::Text;
template<class T> using Array=SourceModel::Array<T>;
namespace
{
using Token=Tokenizer::Token;
Array<Token> Significant(const VariableDeclaration::Value& value)
{Array<Token> tokens;for(const auto& token:value.Tokens)if(!token.IsTrivia()&&token.kind!=Token::EndOfFile)tokens.Add(token);return tokens;}
bool Fail(Text& error,const char* message){error=Text(message);return false;}
void Utf8(Text& out,uint32_t ch)
{
    char bytes[4];size_t count=0;
    if(ch<=0x7f)bytes[count++]=char(ch);
    else if(ch<=0x7ff){bytes[count++]=char(0xc0|(ch>>6));bytes[count++]=char(0x80|(ch&63));}
    else if(ch<=0xffff){bytes[count++]=char(0xe0|(ch>>12));bytes[count++]=char(0x80|((ch>>6)&63));bytes[count++]=char(0x80|(ch&63));}
    else{bytes[count++]=char(0xf0|(ch>>18));bytes[count++]=char(0x80|((ch>>12)&63));bytes[count++]=char(0x80|((ch>>6)&63));bytes[count++]=char(0x80|(ch&63));}
    out.Append(bytes,count);
}
bool String(const Array<Token>& tokens,size_t first,size_t end,Text& out,Text& error)
{
    if(first<end&&tokens[first].kind==Token::Identifier)
    {
        const auto& prefix=tokens[first++].text;
        if(!prefix.Equals(Text("u8"))&&!prefix.Equals(Text("u"))&&!prefix.Equals(Text("U"))&&!prefix.Equals(Text("L")))return Fail(error,"Expected a string literal.");
    }
    if(end-first!=1||tokens[first].kind!=Token::String)return Fail(error,"Expected a single constant string literal.");
    const auto& raw=tokens[first].text;out.Clear();
    for(size_t n=1;n+1<raw.Length();++n)
    {
        char ch=raw[n];
        if(ch!='\\'){if(!ch)return Fail(error,"Settings strings cannot contain NUL.");out.Append(&ch,1);continue;}
        if(++n+1>=raw.Length())return Fail(error,"Incomplete string escape.");ch=raw[n];
        switch(ch)
        {
        case '\\':case '"':case '\'':case '?':out.Append(&ch,1);break;
        case 'n':out.Append("\n");break;case 'r':out.Append("\r");break;case 't':out.Append("\t");break;
        case 'a':out.Append("\a");break;case 'b':out.Append("\b");break;case 'f':out.Append("\f");break;case 'v':out.Append("\v");break;
        case 'u':case 'U':case 'x':
        {
            size_t digits=ch=='u'?4:ch=='U'?8:0,read=0;uint32_t code=0;
            while(n+2<raw.Length()&&(!digits||read<digits))
            {
                char c=raw[n+1];int d=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;
                if(d<0)break;if(code>0x10ffffu/16)return Fail(error,"String escape out of range.");code=code*16+uint32_t(d);++n;++read;
            }
            if(!read||(digits&&read!=digits)||!code||code>0x10ffffu||(code>=0xd800u&&code<=0xdfffu))return Fail(error,"Invalid Unicode string escape.");
            Utf8(out,code);break;
        }
        default:
            if(ch>='0'&&ch<='7')
            {unsigned code=unsigned(ch-'0');for(int read=1;read<3&&n+2<raw.Length()&&raw[n+1]>='0'&&raw[n+1]<='7';++read)code=code*8+unsigned(raw[++n]-'0');if(!code||code>255)return Fail(error,"Invalid byte escape.");char byte=char(code);out.Append(&byte,1);}
            else return Fail(error,"Invalid string escape.");
        }
    }
    return true;
}
}
bool SourceModel::ReadString(const Value& value,Text& result,Text& error)
{auto tokens=Significant(value);return String(tokens,0,tokens.Count(),result,error);}
bool SourceModel::ReadBoolean(const Value& value,bool& result,Text& error)
{
    auto tokens=Significant(value);
    if(tokens.Count()!=1||(!tokens[0].text.Equals(Text("true"))&&!tokens[0].text.Equals(Text("false"))))return Fail(error,"Expected true or false.");
    result=tokens[0].text.Equals(Text("true"));return true;
}
bool SourceModel::ReadUnsigned(const Value& value,uint64_t& result,Text& error)
{
    auto tokens=Significant(value);
    if(tokens.Count()!=1||tokens[0].kind!=Token::Number)return Fail(error,"Expected an unsigned integer literal.");
    const auto& raw=tokens[0].text;if(raw.IsEmpty()||raw[0]=='-')return Fail(error,"Expected an unsigned integer literal.");
    char* end=nullptr;errno=0;unsigned long long number=strtoull(raw.CStr(),&end,0);
    if(errno||end==raw.CStr())return Fail(error,"Unsigned integer literal out of range.");
    Text suffix(end);for(size_t n=0;n<suffix.Length();++n)if(suffix[n]>='A'&&suffix[n]<='Z')suffix[n]=char(suffix[n]-'A'+'a');
    if(!suffix.IsEmpty()&&!suffix.Equals(Text("u"))&&!suffix.Equals(Text("l"))&&!suffix.Equals(Text("ul"))&&!suffix.Equals(Text("lu"))&&!suffix.Equals(Text("ll"))&&!suffix.Equals(Text("ull"))&&!suffix.Equals(Text("llu")))return Fail(error,"Invalid integer literal suffix.");
    result=uint64_t(number);return true;
}
IContainer* SourceModel::FindContainer(Source& source,const Text& name)
{for(const auto& anchor:source.Anchors)if(auto* value=dynamic_cast<IContainer*>(anchor.Get()))if(value->Name.Equals(name))return value;return nullptr;}
VariableDeclaration* SourceModel::FindField(IContainer& container,const Text& name)
{for(size_t n=0;n<container.Fields.Count();++n)if(container.GetField(n)->Name.Equals(name))return container.GetField(n);return nullptr;}
bool SourceModel::Create(const Text& declaration,Source::Anchor& result,Text& error)
{
    Source source;size_t first=Diagnostic::Count();source.Parshe(declaration);
    if(source.HasErrors()){error=Text("Invalid declaration");for(size_t n=first;n<Diagnostic::Count();++n){error.Append("\n");error.Append(Diagnostic::Get(n));}return false;}
    Source::Anchor found;for(const auto& anchor:source.Anchors)if(dynamic_cast<IContainer*>(anchor.Get())){if(found)return Fail(error,"Expected one declaration.");found=anchor;}
    if(!found)return Fail(error,"Expected a container declaration.");result=found;return true;
}
bool SourceModel::CreateMember(const Text& declaration,Source::Anchor& result,Text& error)
{
    Text wrapper("graph __MemberEdit {\n");wrapper.Append(declaration);wrapper.Append("\n}");
    Source::Anchor container;if(!Create(wrapper,container,error))return false;
    auto* parsed=static_cast<IContainer*>(container.Get());
    if(parsed->Members.Count()!=1)return Fail(error,"Expected one member declaration.");
    result=parsed->Members[0];return true;
}
bool SourceModel::AddRoot(Source& source,const Text& declaration,Text& error)
{
    Source::Anchor anchor;if(!Create(declaration,anchor,error))return false;
    auto* value=static_cast<IContainer*>(anchor.Get());if(FindContainer(source,value->Name))return Fail(error,"Duplicate root declaration name.");
    // A separating physical newline is itself a source segment.
    if(source.Anchors.Count()) {auto text=Source::MakeAnchor<Source::FileSegment>();Source::Line line;line.Raw=Text("\n");text->GetLines().Add(line);source.Anchors.Add(text);}
    source.Anchors.Add(anchor);return true;
}
bool SourceModel::AddMember(IContainer& container,const Text& declaration,Text& error)
{
    Text raw=container.Generate();auto tokens=Tokenizer::Tokenize(raw);size_t offset=0,close=raw.Length();
    for(const auto& token:tokens){if(token.kind==Tokenizer::Token::ControlChar&&token.text.Equals(Text("}")))close=offset;offset+=token.text.Length();}
    if(close==raw.Length())return Fail(error,"Container has no closing body.");
    Text changed=raw.Substring(0,close);changed.Append("\n");changed.Append(declaration);changed.Append("\n");changed.Append(raw.Substring(close));
    Source::Anchor candidate;if(!Create(changed,candidate,error))return false;
    auto* parsed=dynamic_cast<IContainer*>(candidate.Get());if(!parsed||parsed->GetKind()!=container.GetKind())return Fail(error,"Container kind changed.");
    container.SetLines(parsed->GetLines());container.Parshe();return !container.HasErrors();
}
bool SourceModel::SetInitializer(VariableDeclaration& field,const Text& initializer,Text& error)
{
    error.Clear();
    if(field.Type==VariableDeclaration::Kind::Property)return Fail(error,"Properties use getter/setter declarations, not a field initializer.");
    auto input=Tokenizer::Tokenize(initializer);
    for(const auto& token:input)if(token.kind==Tokenizer::Token::ControlChar&&token.text.Equals(Text(";")))return Fail(error,"Initializer cannot contain a declaration terminator.");
    Text raw=field.Generate();auto tokens=Tokenizer::Tokenize(raw);size_t offset=0,equal=raw.Length(),semi=raw.Length();int depth=0;
    for(const auto& token:tokens)
    {
        if(token.kind==Tokenizer::Token::ControlChar)
        {
            if(token.text.Equals(Text("["))||token.text.Equals(Text("("))||token.text.Equals(Text("{")))++depth;
            if(token.text.Equals(Text("]"))||token.text.Equals(Text(")"))||token.text.Equals(Text("}")))--depth;
            if(!depth&&token.text.Equals(Text("="))&&equal==raw.Length())equal=offset;
            if(!depth&&(token.text.Equals(Text(";"))||((field.Type==VariableDeclaration::Kind::EnumValue||field.Type==VariableDeclaration::Kind::Parameter)&&token.text.Equals(Text(","))))){semi=offset;break;}
        }
        offset+=token.text.Length();
    }
    if(semi==raw.Length()&&field.Type!=VariableDeclaration::Kind::EnumValue&&field.Type!=VariableDeclaration::Kind::Parameter)return Fail(error,"Field has no declaration terminator.");
    Text changed=raw.Substring(0,equal==raw.Length()?semi:equal);changed.Append(equal==raw.Length()?" = ":"= ");changed.Append(initializer);changed.Append(raw.Substring(semi));
    Text wrapper;const bool parameter=field.Type==VariableDeclaration::Kind::Parameter,enumeration=field.Type==VariableDeclaration::Kind::EnumValue,local=field.Type==VariableDeclaration::Kind::Local;
    if(parameter){wrapper=Text("node __FieldEdit(");wrapper.Append(changed);wrapper.Append(") {}\n");}
    else if(enumeration){wrapper=Text("enum __FieldEdit {\n");wrapper.Append(changed);wrapper.Append("\n}\n");}
    else if(local){wrapper=Text("node __FieldEdit() { local {\n");wrapper.Append(changed);wrapper.Append("\n} }\n");}
    else{wrapper=Text("library __FieldEdit {\n");wrapper.Append(changed);wrapper.Append("\n}\n");}
    Source::Anchor candidate;if(!Create(wrapper,candidate,error))return false;
    auto* container=static_cast<IContainer*>(candidate.Get());VariableDeclaration* parsed=nullptr;
    if(local){auto* node=static_cast<NodeDeclaration*>(container);if(node->Locals.Count()==1)parsed=&node->Locals[0];}
    else if(container->Fields.Count()==1&&!container->Declarations.Count()&&!container->Properties.Count())parsed=container->GetField(0);
    if(!parsed)return Fail(error,"Expected one field.");
    if(!parsed->Name.Equals(field.Name))return Fail(error,"Initializer changed the field name.");
    field.Default=parsed->Default;field.HasDefault=parsed->HasDefault;field.SetLines(parsed->GetLines());return true;
}