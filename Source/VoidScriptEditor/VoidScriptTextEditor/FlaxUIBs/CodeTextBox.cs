using System;
using System.Collections.Generic;
using FlaxEngine;
using FlaxEngine.GUI;

namespace VoidScript.Editor
{
    // Temporary Flax control adapter; language services have no dependency on this class.
    internal sealed partial class CodeTextBox : TextBox
    {
        internal Action SaveRequested, CompletionRequested, DefinitionRequested, CompileRequested;
        internal Func<bool> AcceptCompletion, CompleteDeclaration;
        internal Func<int, bool> MoveCompletion, NavigateDeclaration;
        internal Action HideCompletion, Typed;
        internal Action<char> CharacterTyped;
        internal int Caret => Math.Max(0, CaretPosition);
        private sealed class State { internal string Text; internal int Caret, Primary; internal CodeSelection[] Selections; internal Float2 View; }
        private readonly Stack<State> _undo = new Stack<State>(), _redo = new Stack<State>();
        private State _before;
        private string _lastText = "";
        private bool _restoring;
        internal CodeTextBox() : base(true, 0, 0)
        {
            MaxLength = -1; Wrapping = TextWrapping.NoWrap;
            TextChanged += Remember;
            InitializeView();
        }
        private State Snapshot() => new State { Text = Text, Caret = Caret, View = _viewOffset, Selections = GetSelections().ToArray(), Primary = _primary };
        private void Remember()
        {
            if (!_restoring && Text != _lastText)
            {
                _undo.Push(_before ?? new State { Text = _lastText, Caret = Caret, View = _viewOffset });
                _redo.Clear();
                if (_undo.Count > 256) { var recent = _undo.ToArray(); _undo.Clear(); for (int n = 255; n >= 0; n--) _undo.Push(recent[n]); }
            }
            _lastText = Text; _before = null; _preferredColumn = -1;
        }
        internal void LoadText(string text)
        {
            ClearMultiple(); _restoring = true; SetText(text); _restoring = false;
            _lastText = Text; _undo.Clear(); _redo.Clear(); SetSelection(0);
        }
        internal void ApplyExternalText(string text)
        {
            if (Text == text) return;
            var before = Snapshot();
            int prefix = 0, suffix = 0;
            while (prefix < before.Text.Length && prefix < text.Length && before.Text[prefix] == text[prefix]) prefix++;
            while (suffix < before.Text.Length - prefix && suffix < text.Length - prefix &&
                before.Text[before.Text.Length - suffix - 1] == text[text.Length - suffix - 1]) suffix++;
            int Map(int offset) => offset <= prefix ? offset : offset >= before.Text.Length - suffix ?
                offset + text.Length - before.Text.Length : Math.Min(offset, text.Length - suffix);
            _before = before;
            ClearMultiple();
            SetText(text);
            var selections = (CodeSelection[])before.Selections.Clone();
            for (int i = 0; i < selections.Length; i++)
                selections[i] = new CodeSelection(Map(selections[i].Anchor), Map(selections[i].Caret), selections[i].VirtualColumn)
                    { VirtualAnchor = selections[i].VirtualAnchor };
            InstallSelections(selections, before.Primary, false);
            _viewOffset = _targetViewOffset = before.View;
            HideCompletion?.Invoke();
        }
        private static void WriteState(System.IO.BinaryWriter writer,State state)
        {
            writer.Write(state.Text ?? "");writer.Write(state.Caret);writer.Write(state.Primary);
            writer.Write(state.View.X);writer.Write(state.View.Y);
            var selections=state.Selections ?? new[] {new CodeSelection(state.Caret,state.Caret)};
            writer.Write(selections.Length);
            foreach(var selection in selections){writer.Write(selection.Anchor);writer.Write(selection.Caret);writer.Write(selection.VirtualColumn);writer.Write(selection.VirtualAnchor);}
        }
        private static State ReadState(System.IO.BinaryReader reader)
        {
            var state=new State {Text=reader.ReadString(),Caret=reader.ReadInt32(),Primary=reader.ReadInt32(),View=new Float2(reader.ReadSingle(),reader.ReadSingle())};
            int count=reader.ReadInt32();if(count<0||count>100000)throw new System.IO.InvalidDataException("Invalid editor selection count.");
            state.Selections=new CodeSelection[count];
            for(int n=0;n<count;n++)state.Selections[n]=new CodeSelection(reader.ReadInt32(),reader.ReadInt32(),reader.ReadInt32()){VirtualAnchor=reader.ReadInt32()};
            return state;
        }
        internal void WriteSession(System.IO.BinaryWriter writer)
        {
            writer.Write(Zoom);WriteState(writer,Snapshot());
            foreach(var stack in new[]{_undo,_redo}){writer.Write(stack.Count);foreach(var state in stack.ToArray())WriteState(writer,state);}
        }
        internal void ReadSession(System.IO.BinaryReader reader)
        {
            float zoom=reader.ReadSingle();var state=ReadState(reader);
            LoadText(state.Text);_restoring=true;
            try
            {
                InstallSelections(state.Selections,state.Primary,false);SetZoom(zoom,Float2.Zero);
                _viewOffset=_targetViewOffset=state.View;
                foreach(var stack in new[]{_undo,_redo})
                {
                    int count=reader.ReadInt32();if(count<0||count>256)throw new System.IO.InvalidDataException("Invalid editor undo count.");
                    var values=new State[count];for(int n=0;n<count;n++)values[n]=ReadState(reader);
                    stack.Clear();for(int n=count-1;n>=0;n--)stack.Push(values[n]);
                }
            }
            finally {_restoring=false;_lastText=Text;_before=null;}
        }
        internal void GoTo(int offset) { ClearMultiple(); SetSelection(Math.Max(0, Math.Min(offset, TextLength))); Focus(); }
        internal void Replace(int start, int end, string text)
        { _before = Snapshot(); ClearMultiple(); SetSelection(start, end, false); Insert(text); }
        public override void Insert(string str)
        {
            if (IsReadOnly) return;
            if (_multiple != null) { InsertMany(str); return; }
            if (_before == null) _before = Snapshot();
            base.Insert(str);
        }
        internal void ApplyTypedCompletion(DeclarationEdit edit)
        {
            Replace(edit.Start, edit.End, edit.Text);
            // Merge scaffolding into the character insertion that triggered it.
            if (_undo.Count > 0) _undo.Pop();
            GoTo(edit.Caret);
        }
        internal void UndoEdit(bool redo = false)
        {
            var from = redo ? _redo : _undo; var to = redo ? _undo : _redo;
            if (from.Count == 0) return;
            to.Push(Snapshot()); var state = from.Pop(); _restoring = true;
            ClearMultiple(); SetText(state.Text);
            InstallSelections(state.Selections ?? new[] { new CodeSelection(state.Caret, state.Caret) }, state.Primary, false);
            _viewOffset = _targetViewOffset = state.View;
            _restoring = false; _lastText = Text; _before = null;
            HideCompletion?.Invoke();
        }
        private int LineStart(int position) => position <= 0 || TextLength == 0 ? 0 : Text.LastIndexOf('\n', Math.Min(position - 1, TextLength - 1)) + 1;
        internal void IndentSelection(bool unindent)
        {
            int left = Math.Max(0, SelectionLeft), right = Math.Max(left, SelectionRight);
            if (!HasSelection)
            {
                if (!unindent) { Insert("\t"); return; }
                int start = LineStart(left), count = 0;
                if (start < TextLength && Text[start] == '\t') count = 1;
                else while (count < 4 && start + count < TextLength && Text[start + count] == ' ') count++;
                if (count > 0) { Replace(start, start + count, ""); SetSelection(Math.Max(start, left - count)); }
                return;
            }
            int a = LineStart(left), b = right;
            if (right == a || right == 0 || Text[right - 1] != '\n') { int end = Text.IndexOf('\n', right); b = end < 0 ? TextLength : end; }
            string block = Text.Substring(a, b - a); var lines = block.Split('\n');
            for (int n = 0; n < lines.Length; n++)
            {
                if (n == lines.Length - 1 && lines[n].Length == 0) continue;
                if (!unindent) lines[n] = "\t" + lines[n];
                else if (lines[n].StartsWith("\t", StringComparison.Ordinal)) lines[n] = lines[n].Substring(1);
                else { int count = 0; while (count < 4 && count < lines[n].Length && lines[n][count] == ' ') count++; lines[n] = lines[n].Substring(count); }
            }
            string replacement = string.Join("\n", lines); Replace(a, b, replacement); SetSelection(a, a + replacement.Length);
        }
        private DateTime _doubleClickAt;
        private Float2 _doubleClickLocation;
        internal bool TryNavigateDeclaration(Float2 location, bool control)
        {
            if (!control || NavigateDeclaration == null) return false;
            int hit = Math.Max(0, Math.Min(HitTestText(location + _viewOffset), TextLength));
            return NavigateDeclaration(hit);
        }
        public override bool OnMouseDown(Float2 location, MouseButton button)
        {
            if (button == MouseButton.Left && !Root.GetKey(KeyboardKeys.Alt) && TryNavigateDeclaration(location, Root.GetKey(KeyboardKeys.Control))) return true;
            if (BeginMultipleMouse(location, button)) return true;
            if (button == MouseButton.Left && (DateTime.UtcNow - _doubleClickAt).TotalMilliseconds < 450 && (location - _doubleClickLocation).LengthSquared < 25)
            {
                int hit = Math.Max(0, Math.Min(HitTestText(location + _viewOffset), TextLength)); int start = LineStart(hit);
                int end = Text.IndexOf('\n', hit); SetSelection(start, end < 0 ? TextLength : end + 1); _doubleClickAt = DateTime.MinValue; return true;
            }
            return base.OnMouseDown(location, button);
        }
        public override bool OnMouseDoubleClick(Float2 location, MouseButton button)
        {
            if (button != MouseButton.Left) return base.OnMouseDoubleClick(location, button);
            int hit = Math.Max(0, Math.Min(HitTestText(location + _viewOffset), TextLength)); int a = hit, b = hit;
            while (a > 0 && CodeLanguage.IsIdentifier(Text[a - 1])) a--;
            while (b < TextLength && CodeLanguage.IsIdentifier(Text[b])) b++;
            if (a == b && b < TextLength) b++;
            SetSelection(a, b); _doubleClickAt = DateTime.UtcNow; _doubleClickLocation = location; return true;
        }
        public override bool OnCharInput(char c)
        {
            if (IsReadOnly) return true;
            if (c == '\t' || c == '\r' || c == '\n') return true;
            _before = Snapshot(); bool handled = base.OnCharInput(c); CharacterTyped?.Invoke(c); Typed?.Invoke(); return handled;
        }
        public override bool OnKeyDown(KeyboardKeys key)
        {
            bool control = Root.GetKey(KeyboardKeys.Control), shift = Root.GetKey(KeyboardKeys.Shift), alt = Root.GetKey(KeyboardKeys.Alt);
            if (IsReadOnly)
            {
                if (key == KeyboardKeys.F12) { DefinitionRequested?.Invoke(); return true; }
                if (key == KeyboardKeys.Tab || key == KeyboardKeys.Return || key == KeyboardKeys.F5 ||
                    control && (key == KeyboardKeys.S || key == KeyboardKeys.Spacebar || key == KeyboardKeys.Z || key == KeyboardKeys.Y) ||
                    alt && (key == KeyboardKeys.ArrowUp || key == KeyboardKeys.ArrowDown)) return true;
                return base.OnKeyDown(key);
            }
            if (alt && shift && (key == KeyboardKeys.ArrowUp || key == KeyboardKeys.ArrowDown || key == KeyboardKeys.ArrowLeft || key == KeyboardKeys.ArrowRight))
            { ExtendBox(key == KeyboardKeys.ArrowUp ? -1 : key == KeyboardKeys.ArrowDown ? 1 : 0, key == KeyboardKeys.ArrowLeft ? -1 : key == KeyboardKeys.ArrowRight ? 1 : 0); return true; }
            if (alt && control && (key == KeyboardKeys.ArrowUp || key == KeyboardKeys.ArrowDown)) { AddAdjacentCaret(key == KeyboardKeys.ArrowUp ? -1 : 1); return true; }
            if (alt && !shift && !control && (key == KeyboardKeys.ArrowUp || key == KeyboardKeys.ArrowDown)) { MoveSelectedLines(key == KeyboardKeys.ArrowUp ? -1 : 1); return true; }
            if (alt && !shift && !control && (key == KeyboardKeys.ArrowLeft || key == KeyboardKeys.ArrowRight)) return true;
            if (key == KeyboardKeys.Escape && _multiple != null) { ClearMultiple(); HideCompletion?.Invoke(); return true; }
            if (_multiple != null)
            {
                if (key == KeyboardKeys.Backspace || key == KeyboardKeys.Delete) { DeleteMany(key == KeyboardKeys.Backspace); return true; }
                if (!control && !alt && (key == KeyboardKeys.ArrowLeft || key == KeyboardKeys.ArrowRight || key == KeyboardKeys.ArrowUp || key == KeyboardKeys.ArrowDown || key == KeyboardKeys.Home || key == KeyboardKeys.End)) { MoveMany(key, shift); return true; }
                if (key == KeyboardKeys.Tab) { if (!shift) InsertMany("\t"); else UnindentMany(); return true; }
                if (key == KeyboardKeys.Return)
                {
                    var ranges = GetSelections(); ranges.Sort((a,b) => a.Left.CompareTo(b.Left)); var insertions = new string[ranges.Count];
                    for (int n = 0; n < ranges.Count; n++)
                    {
                        int start = LineStart(ranges[n].Left), end = start;
                        while (end < ranges[n].Left && (_text[end] == ' ' || _text[end] == '\t')) end++;
                        insertions[n] = "\n" + _text.Substring(start, end - start) + (ranges[n].Left > 0 && _text[ranges[n].Left - 1] == '{' ? "\t" : "");
                    }
                    InsertMany("", insertions); return true;
                }
            }
            if (control && key == KeyboardKeys.S) { SaveRequested?.Invoke(); return true; }
            if (control && key == KeyboardKeys.Spacebar) { CompletionRequested?.Invoke(); return true; }
            if (control && key == KeyboardKeys.Z) { UndoEdit(shift); return true; }
            if (control && key == KeyboardKeys.Y) { UndoEdit(true); return true; }
            if (key == KeyboardKeys.F5) { CompileRequested?.Invoke(); return true; }
            if (key == KeyboardKeys.F12) { DefinitionRequested?.Invoke(); return true; }
            if (key == KeyboardKeys.Escape) { HideCompletion?.Invoke(); return true; }
            if (key == KeyboardKeys.ArrowDown && (MoveCompletion?.Invoke(1) ?? false)) return true;
            if (key == KeyboardKeys.ArrowUp && (MoveCompletion?.Invoke(-1) ?? false)) return true;
            if (key == KeyboardKeys.ArrowUp || key == KeyboardKeys.ArrowDown)
            {
                int delta = key == KeyboardKeys.ArrowUp ? -1 : 1;
                if (control) SetScroll(_viewOffset + new Float2(0, delta * _lineHeight)); else NavigateVertical(delta, shift);
                return true;
            }
            if (key == KeyboardKeys.ArrowLeft || key == KeyboardKeys.ArrowRight || key == KeyboardKeys.Home || key == KeyboardKeys.End) _preferredColumn = -1;
            if (key == KeyboardKeys.Tab)
            {
                if (!shift && ((AcceptCompletion?.Invoke() ?? false) || (CompleteDeclaration?.Invoke() ?? false))) return true;
                IndentSelection(shift);
                return true;
            }
            if (key == KeyboardKeys.Return)
            {
                if ((AcceptCompletion?.Invoke() ?? false) || (CompleteDeclaration?.Invoke() ?? false)) return true;
                int start = Caret == 0 ? 0 : Text.LastIndexOf('\n', Caret - 1) + 1;
                int end = start; while (end < Caret && (Text[end] == ' ' || Text[end] == '\t')) end++;
                string indent = Text.Substring(start, end - start);
                if (Caret > 0 && Text[Caret - 1] == '{') indent += "\t";
                Insert("\n" + indent); HideCompletion?.Invoke(); return true;
            }
            _before = Snapshot(); string previous = Text; bool handled = base.OnKeyDown(key);
            if (Text != previous && (key == KeyboardKeys.Backspace || key == KeyboardKeys.Delete)) Typed?.Invoke();
            return handled;
        }
    }
}

