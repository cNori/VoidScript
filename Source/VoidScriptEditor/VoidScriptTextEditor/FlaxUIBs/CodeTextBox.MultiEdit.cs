using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using FlaxEngine;
using FlaxEngine.GUI;

namespace VoidScript.Editor
{
    internal sealed partial class CodeTextBox
    {
        private List<CodeSelection> _multiple;
        private int _primary;
        private bool _installing, _boxMode, _boxDrag;
        private int _boxAnchorLine, _boxAnchorColumn, _boxLine, _boxColumn;
        internal bool ColumnEditingActive => _multiple != null;
        internal bool HasMultipleCarets => _multiple != null && _multiple.Count > 1;
        internal int CaretCount => HasMultipleCarets ? _multiple.Count : 1;
        private List<CodeSelection> GetSelections()
        {
            return _multiple != null ? new List<CodeSelection>(_multiple) : new List<CodeSelection> { new CodeSelection(Math.Max(0, _selectionStart), Caret) };
        }
        private void InstallSelections(IEnumerable<CodeSelection> selections, int primary = -1, bool scroll = true)
        {
            var values = selections.ToList(); if (values.Count == 0) values.Add(new CodeSelection(Caret, Caret));
            _primary = primary < 0 ? values.Count - 1 : Math.Max(0, Math.Min(values.Count - 1, primary));
            _multiple = values.Count > 1 || values[0].VirtualColumn >= 0 ? values : null;
            _installing = true; SetSelection(values[_primary].Anchor, values[_primary].Caret, scroll); _installing = false;
            HideCompletion?.Invoke();
        }
        protected override void SetSelection(int start, int end, bool withScroll = true)
        {
            base.SetSelection(start, end, withScroll);
            if (!_installing && _multiple != null && _primary < _multiple.Count) _multiple[_primary] = new CodeSelection(Math.Max(0, start), Math.Max(0, end));
        }
        private void ClearMultiple()
        { if (_boxDrag) { _boxDrag = false; OnSelectingEnd(); } _multiple = null; _primary = 0; _boxMode = false; _preferredColumn = -1; }
        public override void SelectAll() { ClearMultiple(); base.SelectAll(); }
        internal void SelectBox(int firstLine, int firstColumn, int lastLine, int lastColumn)
        {
            var doc = Document; firstLine = Math.Max(0, Math.Min(doc.Lines.Count - 1, firstLine)); lastLine = Math.Max(0, Math.Min(doc.Lines.Count - 1, lastLine));
            firstColumn = Math.Max(0, firstColumn); lastColumn = Math.Max(0, lastColumn);
            var selections = new List<CodeSelection>();
            for (int line = Math.Min(firstLine, lastLine); line <= Math.Max(firstLine, lastLine); line++)
                selections.Add(new CodeSelection(doc.OffsetAt(line, firstColumn), doc.OffsetAt(line, lastColumn), lastColumn) { VirtualAnchor = firstColumn });
            InstallSelections(selections, lastLine >= firstLine ? selections.Count - 1 : 0);
        }
        internal void ExtendBox(int lineDelta, int columnDelta)
        {
            var doc = Document;
            if (!_boxMode)
            {
                _boxAnchorLine = _boxLine = doc.LineAt(Caret); var line = doc.Lines[_boxLine];
                _boxAnchorColumn = _boxColumn = line.Columns[Math.Min(line.Text.Length, Caret - line.Start)]; _boxMode = true;
            }
            _boxLine = Math.Max(0, Math.Min(doc.Lines.Count - 1, _boxLine + lineDelta)); _boxColumn = Math.Max(0, _boxColumn + columnDelta);
            SelectBox(_boxAnchorLine, _boxAnchorColumn, _boxLine, _boxColumn);
        }
        private int _preferredColumn = -1;
        private void NavigateVertical(int delta, bool shift)
        {
            var doc = Document; int row = doc.LineAt(Caret); var line = doc.Lines[row];
            if (_preferredColumn < 0) _preferredColumn = line.Columns[Math.Min(line.Text.Length, Caret - line.Start)];
            int next = doc.OffsetAt(Math.Max(0, Math.Min(doc.Lines.Count - 1, row + delta)), _preferredColumn);
            SetSelection(shift ? Math.Max(0, _selectionStart) : next, next);
        }
        internal void MoveSelectedLines(int direction)
        {
            if (IsReadOnly) return;
            var doc = Document; var selections = GetSelections(); int left = selections.Min(s => s.Left), right = selections.Max(s => s.Right);
            int first = doc.LineAt(left), last = doc.LineAt(right > left && right > 0 && _text[right - 1] == '\n' ? right - 1 : right);
            if (direction < 0 && first == 0 || direction > 0 && last == doc.Lines.Count - 1) return;
            int start = doc.Lines[first].Start, end = doc.Lines[last].Start + doc.Lines[last].Text.Length;
            string block = _text.Substring(start, end - start); int shift;
            if (direction < 0)
            { var previous = doc.Lines[first - 1]; shift = -previous.Text.Length - 1; Replace(previous.Start, end, block + "\n" + previous.Text); }
            else
            { var next = doc.Lines[last + 1]; shift = next.Text.Length + 1; Replace(start, next.Start + next.Text.Length, next.Text + "\n" + block); }
            InstallSelections(selections.Select(s => new CodeSelection(s.Anchor + shift, s.Caret + shift, s.VirtualColumn) { VirtualAnchor = s.VirtualAnchor }));
        }
        private void AddAdjacentCaret(int delta)
        {
            var doc = Document; var values = GetSelections(); int row = doc.LineAt(Caret); var line = doc.Lines[row]; int column = line.Columns[Math.Min(line.Text.Length, Caret - line.Start)];
            int next = Math.Max(0, Math.Min(doc.Lines.Count - 1, row + delta)); int at = doc.OffsetAt(next, column);
            int existing = values.FindIndex(s => s.Caret == at && s.Anchor == at);
            if (existing < 0) { values.Add(new CodeSelection(at, at, column)); existing = values.Count - 1; }
            InstallSelections(values, existing);
        }
        private sealed class Edit { internal int Start, End; internal string Text; internal int Virtual = -1; }
        private void ApplyEdits(List<Edit> edits)
        {
            if (IsReadOnly || edits.Count == 0) return;
            edits = edits.OrderBy(e => e.Start).ThenBy(e => e.End).ToList(); var merged = new List<Edit>();
            foreach (var edit in edits)
            {
                if (merged.Count > 0 && edit.Start <= merged[merged.Count - 1].End)
                { merged[merged.Count - 1].End = Math.Max(merged[merged.Count - 1].End, edit.End); continue; }
                merged.Add(edit);
            }
            int activePoint = Caret, resultPrimary = merged.Count - 1;
            _before = Snapshot(); var text = new StringBuilder(TextLength); int cursor = 0; var carets = new List<CodeSelection>();
            foreach (var edit in merged)
            {
                if (activePoint >= edit.Start && activePoint <= edit.End) resultPrimary = carets.Count;
                text.Append(_text, cursor, edit.Start - cursor); text.Append(edit.Text); cursor = edit.End;
                carets.Add(new CodeSelection(text.Length, text.Length, edit.Virtual));
            }
            text.Append(_text, cursor, _text.Length - cursor); _text = text.ToString(); OnTextChanged();
            InstallSelections(carets, resultPrimary); _boxMode = false;
        }
        private void InsertMany(string text, string[] perCaret = null)
        {
            var doc = Document; var selections = GetSelections().OrderBy(s => s.Left).ToList(); var edits = new List<Edit>();
            for (int n = 0; n < selections.Count; n++)
            {
                var selection = selections[n]; string value = perCaret == null ? text : perCaret[n];
                var line = doc.Lines[doc.LineAt(selection.Left)]; int column = line.Columns[Math.Min(line.Text.Length, selection.Left - line.Start)];
                int desired = selection.VirtualColumn;
                if (selection.VirtualAnchor >= 0) desired = Math.Min(desired, selection.VirtualAnchor);
                if (selection.VirtualAnchor >= 0)
                {
                    int leftColumn = Math.Min(selection.VirtualAnchor, selection.VirtualColumn), rightColumn = Math.Max(selection.VirtualAnchor, selection.VirtualColumn);
                    int a = line.FloorAt(leftColumn), b = line.CeilAt(rightColumn);
                    int leading = Math.Max(0, leftColumn - line.Columns[a]), trailing = Math.Max(0, line.Columns[b] - rightColumn);
                    bool emptyBeyondEnd = value.Length == 0 && leftColumn >= line.Width;
                    edits.Add(new Edit { Start = line.Start + a, End = line.Start + b, Text = emptyBeyondEnd ? "" : new string(' ', leading) + value + new string(' ', trailing), Virtual = emptyBeyondEnd ? leftColumn : -1 });
                }
                else
                {
                    string pad = desired > column && selection.Left == line.Start + line.Text.Length ? new string(' ', desired - column) : "";
                    edits.Add(new Edit { Start = selection.Left, End = selection.Right, Text = pad + value });
                }
            }
            ApplyEdits(edits);
        }
        internal void DeleteMany(bool backward)
        {
            if (GetSelections().Any(s => s.VirtualAnchor >= 0 && s.VirtualAnchor != s.VirtualColumn)) { InsertMany(""); return; }
            var doc = Document; var edits = new List<Edit>();
            foreach (var selection in GetSelections())
            {
                int a = selection.Left, b = selection.Right, virtualColumn = -1;
                var line = doc.Lines[doc.LineAt(a)]; int column = line.Columns[Math.Min(line.Text.Length, a - line.Start)];
                if (a == b)
                {
                    if (selection.VirtualColumn > column) virtualColumn = backward ? selection.VirtualColumn - 1 : selection.VirtualColumn;
                    else if (backward && a > 0) { a--; if (a > 0 && char.IsLowSurrogate(_text[a]) && char.IsHighSurrogate(_text[a - 1])) a--; }
                    else if (!backward && b < TextLength) { b++; if (b < TextLength && char.IsHighSurrogate(_text[b - 1]) && char.IsLowSurrogate(_text[b])) b++; }
                }
                edits.Add(new Edit { Start = a, End = b, Text = "", Virtual = virtualColumn });
            }
            ApplyEdits(edits);
        }
        internal void UnindentMany()
        {
            var doc = Document; var original = GetSelections(); var edits = new List<Edit>(); var removedColumns = new Dictionary<int, int>();
            foreach (int row in original.Select(s => doc.LineAt(s.Left)).Distinct().OrderBy(n => n))
            {
                var line = doc.Lines[row]; int count = 0;
                if (line.Text.StartsWith("\t", StringComparison.Ordinal)) count = 1;
                else while (count < 4 && count < line.Text.Length && line.Text[count] == ' ') count++;
                if (count > 0) { edits.Add(new Edit { Start = line.Start, End = line.Start + count, Text = "" }); removedColumns[row] = line.Columns[count]; }
            }
            if (edits.Count == 0) return;
            Func<int, int> remap = offset =>
            {
                int delta = 0;
                foreach (var edit in edits)
                {
                    if (offset >= edit.End) delta -= edit.End - edit.Start;
                    else if (offset > edit.Start) return edit.Start + delta;
                    else break;
                }
                return offset + delta;
            };
            var mapped = original.Select(selection =>
            {
                int amount = removedColumns.TryGetValue(doc.LineAt(selection.Caret), out var value) ? value : 0;
                return new CodeSelection(remap(selection.Anchor), remap(selection.Caret), selection.VirtualColumn < 0 ? -1 : Math.Max(0, selection.VirtualColumn - amount)) { VirtualAnchor = selection.VirtualAnchor < 0 ? -1 : Math.Max(0, selection.VirtualAnchor - amount) };
            }).ToArray();
            int primary = _primary; ApplyEdits(edits); InstallSelections(mapped, primary);
        }
        private void MoveMany(KeyboardKeys key, bool shift)
        {
            var doc = Document; var moved = new List<CodeSelection>();
            foreach (var selection in GetSelections())
            {
                int at = selection.Caret, row = doc.LineAt(at); var line = doc.Lines[row]; int column = selection.VirtualColumn >= 0 ? selection.VirtualColumn : line.Columns[Math.Min(line.Text.Length, at - line.Start)];
                int virtualColumn = -1;
                if (key == KeyboardKeys.ArrowUp || key == KeyboardKeys.ArrowDown)
                { int next = Math.Max(0, Math.Min(doc.Lines.Count - 1, row + (key == KeyboardKeys.ArrowUp ? -1 : 1))); at = doc.OffsetAt(next, column); virtualColumn = column; }
                else if (key == KeyboardKeys.ArrowLeft) at = Math.Max(0, shift ? at - 1 : selection.Left == selection.Right ? at - 1 : selection.Left);
                else if (key == KeyboardKeys.ArrowRight) at = Math.Min(TextLength, shift ? at + 1 : selection.Left == selection.Right ? at + 1 : selection.Right);
                else if (key == KeyboardKeys.Home) at = line.Start;
                else if (key == KeyboardKeys.End) at = line.Start + line.Text.Length;
                moved.Add(new CodeSelection(shift ? selection.Anchor : at, at, virtualColumn));
            }
            InstallSelections(moved); _boxMode = false;
        }
        public override void Copy()
        {
            if (!HasMultipleCarets) { base.Copy(); return; }
            var selections = GetSelections().OrderBy(s => s.Left).ToList();
            Clipboard.Text = string.Join("\n", selections.Select(s => s.Left == s.Right ? Document.Lines[Document.LineAt(s.Left)].Text : Text.Substring(s.Left, s.Right - s.Left)));
        }
        public override void Cut()
        {
            if (!HasMultipleCarets) { _before = Snapshot(); base.Cut(); return; }
            Copy(); var doc = Document; var edits = new List<Edit>();
            foreach (var selection in GetSelections())
            {
                int a = selection.Left, b = selection.Right;
                if (a == b) { var line = doc.Lines[doc.LineAt(a)]; a = line.Start; b = Math.Min(TextLength, a + line.Text.Length + 1); }
                edits.Add(new Edit { Start = a, End = b, Text = "" });
            }
            ApplyEdits(edits);
        }
        public override void Paste()
        {
            string text = (Clipboard.Text ?? "").Replace("\r\n", "\n").Replace('\r', '\n');
            if (!HasMultipleCarets) { Insert(text); return; }
            var parts = text.Split('\n'); if (parts.Length == CaretCount + 1 && parts[parts.Length - 1].Length == 0) Array.Resize(ref parts, parts.Length - 1);
            InsertMany(text, parts.Length == CaretCount ? parts : null);
        }
        private bool BeginMultipleMouse(Float2 location, MouseButton button)
        {
            if (button != MouseButton.Left || location.X >= Width - Bar || location.Y >= Height - Bar) return false;
            if (Root.GetKey(KeyboardKeys.Alt))
            {
                Focus(); var point = location + _viewOffset;
                _boxAnchorLine = _boxLine = Math.Max(0, Math.Min(Document.Lines.Count - 1, (int)((point.Y - TextTop) / _lineHeight)));
                _boxAnchorColumn = _boxColumn = Math.Max(0, (int)Math.Round((point.X - Gutter) / _cell));
                _boxDrag = _boxMode = true; OnSelectingBegin(); SelectBox(_boxLine, _boxColumn, _boxLine, _boxColumn); return true;
            }
            if (Root.GetKey(KeyboardKeys.Control))
            {
                Focus(); int at = HitTestText(location + _viewOffset); var values = GetSelections();
                if (!values.Any(s => s.Caret == at && s.Anchor == at)) values.Add(new CodeSelection(at, at));
                InstallSelections(values); return true;
            }
            ClearMultiple(); return false;
        }
        public override void OnMouseMove(Float2 location)
        {
            UpdateDiagnosticHover(location);
            if (_boxDrag)
            {
                var point = location + _viewOffset;
                _boxLine = Math.Max(0, Math.Min(Document.Lines.Count - 1, (int)((point.Y - TextTop) / _lineHeight)));
                _boxColumn = Math.Max(0, (int)Math.Round((point.X - Gutter) / _cell));
                SelectBox(_boxAnchorLine, _boxAnchorColumn, _boxLine, _boxColumn); return;
            }
            base.OnMouseMove(location);
        }
        public override bool OnMouseUp(Float2 location, MouseButton button)
        { if (_boxDrag && button == MouseButton.Left) { _boxDrag = false; OnSelectingEnd(); return true; } return base.OnMouseUp(location, button); }
        public override void OnEndMouseCapture() { _boxDrag = false; base.OnEndMouseCapture(); }
    }
}

