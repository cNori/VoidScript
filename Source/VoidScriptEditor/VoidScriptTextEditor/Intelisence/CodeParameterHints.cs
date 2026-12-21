using System;
using System.Collections.Generic;
using System.Linq;

namespace VoidScript.Editor
{
    internal sealed class CodeParameterHint
    {
        internal int Offset;
        internal string Text;
        internal bool Active, ExpectsNext;
    }
    internal static partial class CodeLanguage
    {
        private sealed class HintParameter
        {internal string Name;internal bool Optional;}
        private static List<HintParameter> HintParameters(string signature)
        {
            var tokens=Tokenize(signature??"").Where(t=>!t.Trivia).ToList();var result=new List<HintParameter>();
            int open=tokens.FindIndex(t=>t.Text=="(");if(open<0)return result;
            int start=open+1,depth=0;
            for(int n=start;n<tokens.Count;n++)
            {
                string word=tokens[n].Text;
                if(depth==0&&(word==","||word==")"))
                {
                    int first=start;while(first<n&&tokens[first].Text!="in"&&tokens[first].Text!="out")first++;
                    if(first<n&&tokens[first].Text=="in")
                    {
                        int end=n,equals=tokens.FindIndex(first,n-first,t=>t.Text=="=");if(equals>=0)end=equals;
                        int name=end-1;while(name>first&&!IsIdentifier(tokens[name].Text[0]))name--;
                        int typeStart=first+1;while(typeStart<end&&(tokens[typeStart].Text=="const"||tokens[typeStart].Text=="softref"))typeStart++;
                        if(name>typeStart)result.Add(new HintParameter{Name=tokens[name].Text,Optional=equals>=0});
                    }
                    if(word==")")break;start=n+1;continue;
                }
                if(word=="("||word=="["||word=="{"||word=="<")depth++;
                else if(word==")"||word=="]"||word=="}"||word==">")depth--;
            }
            return result;
        }
        // A completed argument (accepted completion or space) can add a separator. A dot or letter
        // must never split an expression that is still being written.
        internal static bool ShouldAppendArgumentSeparator(CodeAnalysis doc,string path,int caret,Entry[] librarySnapshot=null)
        {
            if(caret<=0||caret>doc.Source.Length||!IsIdentifier(doc.Source[caret-1]))return false;
            int next=caret;while(next<doc.Source.Length&&char.IsWhiteSpace(doc.Source[next]))next++;
            if(next>=doc.Source.Length||doc.Source[next]!=')')return false;
            if(!doc.Tokens.Any(t=>!t.Trivia&&t.End==caret&&t.Text.All(IsIdentifier)))return false;
            string word=doc.Tokens.Last(t=>!t.Trivia&&t.End==caret).Text;
            if(Complete(doc,path,caret,out _,librarySnapshot).Any(item=>item.Text==word&&item.IsCallable))return false;
            return ParameterHints(doc,path,caret,librarySnapshot,true).Any(h=>h.Active&&h.ExpectsNext);
        }
        internal static bool TryFinishArgument(CodeAnalysis doc,string path,int caret,out DeclarationEdit edit,Entry[] librarySnapshot=null)
        {
            edit=null;
            if(caret<=0||caret>doc.Source.Length||doc.Source[caret-1]!=' '||
                !ShouldAppendArgumentSeparator(doc,path,caret-1,librarySnapshot))return false;
            edit=new DeclarationEdit{Start=caret-1,End=caret,Text=", ",Caret=caret+1};
            return true;
        }
        // Hints describe the innermost active call. They never become source tokens.
        internal static List<CodeParameterHint> ParameterHints(CodeAnalysis doc,string path,int caret,Entry[] librarySnapshot=null, bool allowMissingArguments=false)
        {
            var result=new List<CodeParameterHint>();caret=Math.Max(0,Math.Min(caret,doc.Source.Length));
            if(doc.Tokens.Any(t=>t.Trivia&&(t.Text.StartsWith("//",StringComparison.Ordinal)||t.Text.StartsWith("/*",StringComparison.Ordinal))&&caret>t.Start&&caret<t.End))return result;
            var tokens=doc.Tokens.Where(t=>!t.Trivia).ToList();var opens=new Stack<int>();
            for(int n=0;n<tokens.Count&&tokens[n].End<=caret;n++)
            {
                if(tokens[n].Text=="(")opens.Push(n);
                else if(tokens[n].Text==")"&&opens.Count>0)opens.Pop();
            }
            if(opens.Count==0)return result;int open=opens.Peek(),nameEnd=open-1;
            if(nameEnd<0||!char.IsLetter(tokens[nameEnd].Text[0])&&tokens[nameEnd].Text[0]!='_')return result;
            int nameStart=nameEnd;while(nameStart>=2&&tokens[nameStart-1].Text==".")nameStart-=2;
            if(nameStart>0&&Callable(tokens[nameStart-1].Text)||tokens[nameStart].Text=="typeof")return result;
            string name=string.Concat(tokens.Skip(nameStart).Take(nameEnd-nameStart+1).Select(t=>t.Text));
            int line=tokens[open].Line;string owner=Context(doc,line,false),function=Context(doc,line,true);
            var all=Entries(doc,path,librarySnapshot).ToArray();var candidates=new List<Entry>();
            int dot=name.LastIndexOf('.');
            if(dot>=0)
            {
                string receiver=name.Substring(0,dot),method=name.Substring(dot+1);
                string target=ReceiverType(receiver,owner,function,all,Aliases(doc,caret,all,owner));var scopes=Owners(target,all);
                candidates.AddRange(all.Where(e=>Callable(e.Symbol.Kind)&&e.Symbol.Name==method&&scopes.Contains(e.Symbol.Owner)));
            }
            else
            {
                var scopes=Owners(owner,all);
                var imports=new HashSet<string>(doc.Symbols.Where(s=>s.QualifiedName==owner||s.QualifiedName==function).SelectMany(s=>(s.Imports??"").Split(new[]{'\n'},StringSplitOptions.RemoveEmptyEntries)));
                candidates.AddRange(all.Where(e=>Callable(e.Symbol.Kind)&&e.Symbol.Name==name&&(scopes.Contains(e.Symbol.Owner)||e.Symbol.Global||imports.Contains(e.Symbol.Owner)||string.IsNullOrEmpty(e.Symbol.Owner))));
            }
            if(candidates.Count==0)return result;
            var positions=new List<int>();int begin=tokens[open].End,depth=0,active=0;bool closed=false,finalized=false;
            for(int n=open+1;n<tokens.Count;n++)
            {
                string word=tokens[n].Text;
                if(depth==0&&(word==","||word==")"||word==";"||word=="}"))
                {
                    int offset=begin;while(offset<tokens[n].Start&&char.IsWhiteSpace(doc.Source[offset]))offset++;
                    positions.Add(offset);
                    if(word==","){if(tokens[n].Start<caret)active++;begin=tokens[n].End;finalized=false;continue;}
                    closed=word==")";finalized=true;break;
                }
                if(word=="("||word=="["||word=="{"||word=="<")depth++;
                else if(word==")"||word=="]"||word=="}"||word==">")depth--;
                if(n==tokens.Count-1){int offset=begin;while(offset<doc.Source.Length&&char.IsWhiteSpace(doc.Source[offset]))offset++;positions.Add(offset);finalized=true;}
            }
            if(!finalized){int offset=begin;while(offset<doc.Source.Length&&char.IsWhiteSpace(doc.Source[offset]))offset++;positions.Add(offset);}
            var signatures=candidates.Select(e=>HintParameters(e.Symbol.Signature)).Where(p=>p.Count>=positions.Count&&( allowMissingArguments||!closed||p.Skip(positions.Count).All(v=>v.Optional))).ToArray();
            if(signatures.Length==0)return result;
            for(int n=0;n<positions.Count;n++)
            {
                var names=signatures.Select(p=>p[n].Name).Distinct(StringComparer.Ordinal).ToArray();
                if(names.Length==1)result.Add(new CodeParameterHint{Offset=n==active?Math.Min(positions[n],caret):positions[n],Text=names[0]+": ",Active=n==active,ExpectsNext=signatures.All(p=>p.Skip(n+1).Any(parameter=>!parameter.Optional))});
            }
            return result;
        }
    }
}
