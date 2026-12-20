using System;
using System.Collections.Generic;
using System.Linq;

namespace VoidScript.Editor
{
    // Tolerant, source-local binding colors. This is a paint index, not a second
    // compiler: incomplete declarations can be colored without running native code.
    // Rebuilt once per edit; unchanged lexical runs and viewport slices stay cached.
    internal sealed class CodeScopeHighlight
    {
        private sealed class Binding
        {
            internal CodeInk Ink;
            internal bool Template, Placement;
        }
        private sealed class Scope
        {
            internal int Start, End;
            internal bool Container;
            internal Scope Parent;
            internal Dictionary<string, Binding> Names = new Dictionary<string, Binding>(StringComparer.Ordinal);
        }
        private readonly List<CodeToken> _tokens;
        private readonly Dictionary<int, int> _close = new Dictionary<int, int>();
        private readonly Dictionary<int, CodeInk> _declarations = new Dictionary<int, CodeInk>();
        private readonly HashSet<int> _typeUses = new HashSet<int>();
        private readonly HashSet<string> _types;
        private readonly List<Scope> _scopes = new List<Scope>();
        private readonly Dictionary<int, CodeInk> _ink = new Dictionary<int, CodeInk>();
        private readonly Scope _file;
        private static bool Identifier(string text) => text.Length > 0 && (char.IsLetter(text[0]) || text[0] == '_') && text.All(CodeLanguage.IsIdentifier);
        private static bool Container(string word) => word == "graph" || word == "blueprint" || word == "struct" || word == "interface" || word == "library" || word == "enum";
        private static bool Function(string word) => word == "node" || word == "asm" || word == "macro" || word == "event";
        private bool Type(string name) => _types.Contains(name) || CodeLanguage.IsTypeName(name) || CodeLanguage.LiteralTypes.Contains(name) || name.StartsWith("const_", StringComparison.Ordinal) || name == "Wildcard" || name == "MemoryAddress" || name == "exec";
        private string Word(int at) => at >= 0 && at < _tokens.Count ? _tokens[at].Text : "";
        private int End(int at, int limit) => _close.TryGetValue(at, out int end) && end < limit ? end : limit;
        private Scope NewScope(int start, int end, Scope parent, bool container = false)
        {
            var scope = new Scope {Start=start, End=end, Parent=parent, Container=container};
            _scopes.Add(scope); return scope;
        }
        private void Bind(Scope scope, int at, CodeInk ink, bool template = false, bool placement = false)
        {
            if(at < 0 || at >= _tokens.Count || !Identifier(Word(at))) return;
            var name = Word(at);
            if(!template || !scope.Names.ContainsKey(name)) scope.Names[name] = new Binding {Ink=ink, Template=template, Placement=placement};
            _declarations[_tokens[at].Start] = ink;
        }
        private static Binding Find(Scope scope, string name)
        {
            for(; scope != null; scope=scope.Parent) if(scope.Names.TryGetValue(name, out var value)) return value;
            return null;
        }
        internal CodeScopeHighlight(string source, IEnumerable<string> types)
        {
            _tokens = CodeLanguage.Tokenize(source).Where(t => !t.Trivia).ToList();
            _types = new HashSet<string>(types, StringComparer.Ordinal);
            _file = new Scope {Start=0, End=source.Length, Container=true};
            var stack = new Stack<int>();
            for(int n=0;n<_tokens.Count;n++)
            {
                string word=Word(n);
                if(Container(word) && Identifier(Word(n+1))) _types.Add(Word(n+1));
                if(word == "(" || word == "[" || word == "{" || word == "<") stack.Push(n);
                else if(word == ")" || word == "]" || word == "}" || word == ">")
                {
                    string open=word==")"?"(":word=="]"?"[":word=="}"?"{":"<";
                    if(stack.Count>0 && Word(stack.Peek())==open) _close[stack.Pop()]=n;
                }
            }
            Region(0,_tokens.Count,_file,false);
            PaintIndex();
        }
        private void TypeUses(int first, int end)
        {for(int n=first;n<end;n++)if(Identifier(Word(n)))_typeUses.Add(_tokens[n].Start);}
        private void Captures(int first, int end, Scope scope)
        {
            for(int n=first;n<end;n++)if(Word(n)=="[")
            {
                int close=End(n,end);
                for(int p=n+1;p<close;p++)if(Identifier(Word(p)) && !Type(Word(p)) && Word(p-1)!="." && Word(p+1)!=".")Bind(scope,p,CodeInk.Local,true);
                n=close;
            }
        }
        private int Name(int first, int end)
        {
            for(int n=first;n<end;n++)
            {
                if(Word(n)=="=") {end=n;break;}
                if(Word(n)=="[" || Word(n)=="(" || Word(n)=="<" || Word(n)=="{")n=End(n,end);
            }
            int last=end-1;
            while(last>=first && !Identifier(Word(last)))last--;
            return last>=first && Word(last-1)!="." ? last : -1;
        }
        private void Parameters(int first, int end, Scope scope, bool template)
        {
            for(int start=first;start<end;)
            {
                int stop=start;
                while(stop<end && Word(stop)!=",")
                {if(Word(stop)=="[" || Word(stop)=="(" || Word(stop)=="<" || Word(stop)=="{")stop=End(stop,end);stop++;}
                int content=start;
                while(content<stop && Word(content)=="[")content=End(content,stop)+1;
                int name=Name(content,stop);
                if(name>=content)
                {
                    if(template)
                    {
                        Bind(scope,name,CodeInk.Local,true);
                        // Both T and its alias in <T Element> name the captured type.
                        if(name>content && Identifier(Word(content)) && Word(content+1)!="." && !Type(Word(content)) && !CodeLanguage.Keywords.Contains(Word(content)))Bind(scope,content,CodeInk.Local,true);
                    }
                    else if(name>content && (Word(content)=="in" || Word(content)=="out"))
                    {
                        // An incomplete 'in float' has no variable name yet.
                        int typeStart=content+1;while(Word(typeStart)=="const" || Word(typeStart)=="softref")typeStart++;
                        if(name>typeStart)Bind(scope,name,Word(content)=="out"?CodeInk.Output:CodeInk.Input);
                    }
                    TypeUses(content,name);Captures(content,name,scope);
                }
                start=stop+1;
            }
        }
        private bool Field(int first, int limit, Scope scope, bool local, out int next)
        {
            next=first+1;int end=first, names=0;
            while(end<limit && Word(end)!=";" && Word(end)!="=")
            {
                string word=Word(end);
                if(word==":" || word=="}" || Container(word) || Function(word) || word=="local")return false;
                if(Identifier(word) && word!="const" && word!="softref" && Word(end-1)!="." && Word(end+1)!="." && ++names>2)return false;
                if(word=="(" )return false;
                if(word=="[" || word=="<" || word=="{" && (end==first || Word(end-1)=="const" || Word(end-1)=="Wildcard"))end=End(end,limit);
                else if(word=="{")return false;
                end++;
            }
            int name=Name(first,Math.Min(end,limit));
            int typeStart=first;while(Word(typeStart)=="const" || Word(typeStart)=="softref")typeStart++;
            if(name<=typeStart || !Identifier(Word(name)))return false;
            Bind(scope,name,local?CodeInk.Local:CodeInk.Field);TypeUses(first,name);
            // Skip the initializer without interpreting its expressions as declarations.
            while(end<limit && Word(end)!=";")
            {if(Word(end)=="[" || Word(end)=="(" || Word(end)=="{" || Word(end)=="<")end=End(end,limit);end++;}
            next=Math.Min(end+1,limit);return true;
        }
        private void Region(int first, int end, Scope scope, bool locals)
        {
            for(int n=first;n<end;)
            {
                string word=Word(n);
                if(word=="union" && Word(n+1)=="{"){int close=End(n+1,end);Region(n+2,close,scope,locals);n=close+1;continue;}
                if((word=="get"||word=="set")&&Word(n+1)=="{"){int close=End(n+1,end);var accessor=NewScope(_tokens[n].Start,close<end?_tokens[close].End:scope.End,scope,false);accessor.Names["value"]=new Binding{Ink=word=="get"?CodeInk.Output:CodeInk.Input};Region(n+2,close,accessor,false);n=close+1;continue;}
                if(word=="#") {int line=_tokens[n].Line;while(n<end && _tokens[n].Line==line)n++;continue;}
                if(word=="[") {n=End(n,end)+1;continue;}
                if((word=="public" || word=="private" || word=="internal" || word=="protected") && Word(n+1)==":") {n+=2;continue;}
                if(Container(word) && Identifier(Word(n+1)))
                {
                    int header=n+2,body=header;
                    while(body<end && Word(body)!="{" && Word(body)!=";")
                    {if(Word(body)=="<" || Word(body)=="[" || Word(body)=="(")body=End(body,end);body++;}
                    // A bare literal record extension precedes the declaration body.
                    if(Word(body)=="{" && Word(body-1)=="const") {body=End(body,end)+1;while(body<end&&Word(body)!="{")body++;}
                    int close=body<end?End(body,end):end;
                    var child=NewScope(_tokens[n].Start,close<end?_tokens[close].End:scope.End,scope,true);
                    _declarations[_tokens[n+1].Start]=CodeInk.Type;
                    if(Word(header)=="<")Parameters(header+1,End(header,end),child,true);
                    TypeUses(header,body);
                    if(body<end && word!="enum")Region(body+1,close,child,false);
                    n=close<end?close+1:end;continue;
                }
                if(Function(word) && Identifier(Word(n+1)))
                {
                    if(Word(n+2)=="=") {Bind(scope,n+1,CodeInk.Local,false,true);n+=3;continue;}
                    if(Word(n+2)=="(")
                    {
                        int signature=End(n+2,end),body=Math.Min(signature+1,end);
                        while(body<end && Word(body)!="{" && Word(body)!=";")body++;
                        int close=Word(body)=="{"?End(body,end):body;
                        var child=NewScope(_tokens[n].Start,close<end?_tokens[close].End:scope.End,scope);
                        Parameters(n+3,signature,child,false);
                        if(Word(body)=="{")Region(body+1,close,child,false);
                        n=close<end?close+1:end;continue;
                    }
                }
                int propertyName=n+1;while(Word(propertyName)=="."&&Identifier(Word(propertyName+1)))propertyName+=2;
                if(scope.Container&&Identifier(word)&&Identifier(Word(propertyName))&&Word(propertyName+1)=="{"&&(Word(propertyName+2)=="get"||Word(propertyName+2)=="set"))
                {
                    int close=End(propertyName+1,end);Bind(scope,propertyName,CodeInk.Field);TypeUses(n,propertyName);
                    var propertyScope=NewScope(_tokens[n].Start,close<end?_tokens[close].End:scope.End,scope);
                    Region(propertyName+2,close,propertyScope,false);n=close+1;continue;
                }
                if(word=="local" && Word(n+1)=="{") {int close=End(n+1,end);Region(n+2,close,scope,true);n=close<end?close+1:end;continue;}
                if(word=="{" && (scope.Container||locals) && Field(n,end,scope,locals,out int recordNext)){n=recordNext;continue;}
                if(word=="{") {int close=End(n,end);var child=NewScope(_tokens[n].Start,close<end?_tokens[close].End:scope.End,scope);Region(n+1,close,child,false);n=close<end?close+1:end;continue;}
                if((scope.Container || locals) && (Identifier(word) && !CodeLanguage.Keywords.Contains(word) || word=="const" || word=="softref" || word=="{"))
                    if(Field(n,end,scope,locals,out int next)){n=next;continue;}
                n++;
            }
        }
        private void PaintIndex()
        {
            var scopes=_scopes.OrderBy(s=>s.Start).ThenByDescending(s=>s.End).ToArray();int next=0;
            var active=new Stack<Scope>();active.Push(_file);
            for(int n=0;n<_tokens.Count;n++)
            {
                var token=_tokens[n];
                while(next<scopes.Length && scopes[next].Start<=token.Start)
                {var scope=scopes[next++];while(active.Count>1&&active.Peek().End<=scope.Start)active.Pop();active.Push(scope);}
                while(active.Count>1 && active.Peek().End<=token.Start)active.Pop();
                if(!Identifier(token.Text))continue;
                if(_declarations.TryGetValue(token.Start,out var declared)){_ink[token.Start]=declared;continue;}
                var binding=Find(active.Peek(),token.Text);
                if(_typeUses.Contains(token.Start)) {if(binding!=null&&binding.Template)_ink[token.Start]=CodeInk.Local;continue;}
                if(Word(n-1)==".")
                {
                    if(Word(n+1)=="(")continue;
                    int root=n-2;while(root>=2&&Word(root-1)==".")root-=2;
                    string name=Word(root);var owner=Find(active.Peek(),name);
                    if(name=="this" || name=="base" || owner!=null)_ink[token.Start]=owner!=null&&owner.Placement&&root==n-2?CodeInk.Output:CodeInk.Field;
                }
                else if(binding!=null)_ink[token.Start]=binding.Ink;
            }
        }
        internal void Apply(List<CodeLine> lines)
        {
            foreach(var line in lines)
            {
                bool changed=false;
                foreach(var run in line.Runs)
                {
                    var ink=run.BaseInk;
                    if((ink==CodeInk.Text || ink==CodeInk.Type || ink==CodeInk.Function) && _ink.TryGetValue(line.Start+run.Start,out var scoped))ink=scoped;
                    if(run.Ink!=ink){run.Ink=ink;changed=true;}
                }
                if(changed)line.InvalidatePaint();
            }
        }
    }
}
