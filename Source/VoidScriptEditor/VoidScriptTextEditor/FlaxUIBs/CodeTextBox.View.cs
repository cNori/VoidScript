using System;
using FlaxEngine;
using FlaxEngine.GUI;

namespace VoidScript.Editor
{
    internal sealed partial class CodeTextBox
    {
        private CodeDocument _document;
        internal void SetSymbols(VECodeSymbol[] symbols)
        {
            var names = new System.Collections.Generic.List<string>();
            foreach (var symbol in symbols) if (symbol.Kind == "graph" || symbol.Kind == "struct" || symbol.Kind == "enum" || symbol.Kind == "interface" || symbol.Kind == "blueprint") names.Add(symbol.Name);
            Document.SetTypes(names);
        }
        internal int ParameterHintCount { get; private set; }
        internal bool SetParameterHints(System.Collections.Generic.List<CodeParameterHint> hints)
        {
            var values=Syntax==CodeSyntax.VoidScript?hints:new System.Collections.Generic.List<CodeParameterHint>();
            ParameterHintCount=values.Count;
            if(!Document.SetParameterHints(values))return false;
            ScrollToCaret();return true;
        }
        internal CodeSyntax Syntax { get => Document.Syntax; set { Document.Syntax = value; Document.SetText(_text ?? ""); } }
        private CodeDocument Document { get { if (_document == null) _document = new CodeDocument(); _document.SetText(_text ?? ""); return _document; } }
        private CodeScrollBar _vertical, _horizontal;
        private Font _metricFont;
        private float _cell = 8, _lineHeight = 18;
        private float Gutter => Math.Max(44, (Document.Lines.Count.ToString().Length + 2) * _cell);
        private const float Bar = 16, TextTop = 4;
        internal float Zoom { get; private set; } = 1;
        internal int WheelEvents { get; private set; }
        internal int LastDrawnLines { get; private set; }
        internal int LastDrawnCharacters { get; private set; }
        internal int LineCount => Document.Lines.Count;
        internal CodeScrollBar VerticalBar => _vertical;
        internal CodeScrollBar HorizontalBar => _horizontal;
        internal float LineHeight => _lineHeight;
        internal float CellWidth => _cell;
        protected override Rectangle TextRectangle => new Rectangle(Gutter, TextTop, Math.Max(1, Width - Gutter - Bar), Math.Max(1, Height - TextTop - Bar));
        private void InitializeView()
        {
            CodeLanguage.EnsureSyntax();
            Font = new FontReference(Content.LoadAsyncInternal<FontAsset>(FlaxEditor.EditorAssets.InconsolataRegularFont), 12);
            EndEditOnClick = false;
            // Text has its own viewport culling; always submit the two fixed scrollbar children.
            CullChildren = false;
            _vertical = new CodeScrollBar(true) { Parent = this };
            _horizontal = new CodeScrollBar(false) { Parent = this };
            _vertical.Changed = value => SetScroll(new Float2(_viewOffset.X, value));
            _horizontal.Changed = value => SetScroll(new Float2(value, _viewOffset.Y));
        }
        private void Metrics()
        {
            var font = Font?.GetFont(); if (font == null || ReferenceEquals(font, _metricFont)) return;
            _metricFont = font; _cell = Math.Max(1, font.MeasureText("M").X); _lineHeight = Math.Max(1, font.Height + 2);
        }
        internal void SetScroll(Float2 value)
        {
            var area = TextRectangle;
            var size = GetTextSize();
            value.X = Math.Max(0, Math.Min(value.X, size.X - area.Width));
            value.Y = Math.Max(0, Math.Min(value.Y, size.Y - area.Height));
            _viewOffset = _targetViewOffset = value;
            SyncBars();
        }
        private void SyncBars()
        {
            if (_vertical == null) return;
            var area = TextRectangle; var size = GetTextSize();
            _vertical.Visible = Width >= Bar * 2 && Height >= Bar * 2;
            _horizontal.Visible = _vertical.Visible;
            _vertical.Bounds = new Rectangle(Math.Max(0, Width - Bar), 0, Bar, Math.Max(0, Height - Bar));
            _horizontal.Bounds = new Rectangle(Gutter, Math.Max(0, Height - Bar), Math.Max(0, Width - Gutter - Bar), Bar);
            _vertical.ContentSize = size.Y; _vertical.ViewSize = area.Height; _vertical.Value = _viewOffset.Y;
            _horizontal.ContentSize = size.X; _horizontal.ViewSize = area.Width; _horizontal.Value = _viewOffset.X;
        }
        public override Float2 GetTextSize()
        {
            Metrics(); var doc = Document; int columns = doc.MaxColumns; if (_multiple != null) foreach (var selection in _multiple) columns = Math.Max(columns, Math.Max(selection.VirtualColumn, selection.VirtualAnchor));
            return new Float2((columns + 2) * _cell, doc.Lines.Count * _lineHeight + TextTop);
        }
        public override Float2 GetCharPosition(int index, out float height)
        {
            Metrics(); var doc = Document; int row = doc.LineAt(index); var line = doc.Lines[row];
            int character = Math.Max(0, Math.Min(index - line.Start, line.Text.Length)); height = _lineHeight;
            return new Float2(Gutter + line.Columns[character] * _cell, TextTop + row * _lineHeight);
        }
        public override int HitTestText(Float2 location)
        {
            Metrics(); var doc = Document;
            int row = Math.Max(0, Math.Min(doc.Lines.Count - 1, (int)Math.Floor((location.Y - TextTop) / _lineHeight)));
            int column = Math.Max(0, (int)Math.Round((location.X - Gutter) / _cell));
            return doc.OffsetAt(row, column);
        }
        public override void ScrollToCaret()
        {
            if (_selectionEnd < 0) return;
            var point = GetCharPosition(_selectionEnd, out var height); var area = TextRectangle; var view = _viewOffset;
            if (_multiple != null && _primary < _multiple.Count && _multiple[_primary].VirtualColumn >= 0) point.X = Gutter + _multiple[_primary].VirtualColumn * _cell;
            float x = point.X - area.X, y = point.Y - area.Y;
            if (x < view.X) view.X = x; else if (x + _cell > view.X + area.Width) view.X = x + _cell - area.Width;
            if (y < view.Y) view.Y = y; else if (y + height > view.Y + area.Height) view.Y = y + height - area.Height;
            SetScroll(view);
        }
        internal void GoToLocation(int offset)
        {
            offset = Math.Max(0, Math.Min(offset, TextLength));
            var point = GetCharPosition(offset, out var height);
            var area = TextRectangle;
            float previousY = _viewOffset.Y, y = point.Y - area.Y;
            bool visible = y >= previousY && y + height <= previousY + area.Height;
            GoTo(offset);
            // Navigation reveals context above an offscreen target; ordinary typing
            // keeps ScrollToCaret's minimal scrolling behavior.
            SetScroll(new Float2(_viewOffset.X, visible ? previousY : Math.Max(0, y - 3 * height)));
        }
        public override bool OnMouseWheel(Float2 location, float delta)
        {
            return HandleWheel(location, delta, Root != null && Root.GetKey(KeyboardKeys.Control), Root != null && Root.GetKey(KeyboardKeys.Shift));
        }
        internal bool HandleWheel(Float2 location, float delta, bool control, bool shift)
        {
            WheelEvents++;
            if (control) SetZoom(Zoom * (float)Math.Pow(1.1, delta), location);
            else if (shift) SetScroll(_viewOffset - new Float2(delta * _cell * 5, 0));
            else SetScroll(_viewOffset - new Float2(0, delta * _lineHeight * 3));
            return true;
        }
        internal void SetZoom(float zoom, Float2 anchor)
        {
            zoom = Math.Max(0.5f, Math.Min(3, zoom)); if (Math.Abs(Zoom - zoom) < 0.0001f) return;
            Metrics(); float column = Math.Max(0, (anchor.X - Gutter + _viewOffset.X) / _cell), row = Math.Max(0, (anchor.Y - TextTop + _viewOffset.Y) / _lineHeight);
            Zoom = zoom; Font.Size = 12 * zoom; _metricFont = null; Metrics(); _textSize = GetTextSize();
            SetScroll(new Float2(column * _cell - (anchor.X - Gutter), row * _lineHeight - (anchor.Y - TextTop)));
        }
        public override void Update(float deltaTime)
        {
            base.Update(deltaTime); Metrics(); _textSize = GetTextSize();
            SetScroll(_targetViewOffset);
        }
        private static Color Ink(CodeInk kind)
        {
            switch (kind)
            {
                case CodeInk.Keyword: return Color.FromRGB(0x569cd6);
                case CodeInk.Type: return Color.FromRGB(0x4ec9b0);
                case CodeInk.Field: return Color.FromRGB(0xd4d4d4);
                case CodeInk.Local: return Color.FromRGB(0x9cdcfe);
                case CodeInk.Input: return Color.FromRGB(0x9b9b9b);
                case CodeInk.Output: return Color.FromRGB(0xe8a0a0);
                case CodeInk.Attribute: return Color.FromRGB(0xb8d7a3);
                case CodeInk.Function: return Color.FromRGB(0xdcdcaa);
                case CodeInk.Number: return Color.FromRGB(0xb5cea8);
                case CodeInk.String: return Color.FromRGB(0xce9178);
                case CodeInk.Comment: return Color.FromRGB(0x6a9955);
                case CodeInk.Preprocessor: return Color.FromRGB(0xc586c0);
                case CodeInk.Event: return Color.FromRGB(0xf05a5a);
                case CodeInk.Label: return Color.FromRGB(0xc8c8c8);
                case CodeInk.EnumMember: return Color.FromRGB(0x4fc1ff);
                default: return Color.FromRGB(0xd4d4d4);
            }
        }
        private void PaintSelection(CodeSelection selection, int row, float y, CodeLine line)
        {
            if (selection.VirtualColumn >= 0 && selection.VirtualAnchor >= 0 && row == Document.LineAt(selection.Caret))
            {
                int aColumn = Math.Min(selection.VirtualColumn, selection.VirtualAnchor), bColumn = Math.Max(selection.VirtualColumn, selection.VirtualAnchor);
                if (bColumn > aColumn) Render2D.FillRectangle(new Rectangle(Gutter + aColumn * _cell - _viewOffset.X, y, (bColumn - aColumn) * _cell, _lineHeight), Color.FromRGB(0x264f78));
                return;
            }
            int left = selection.Left, right = selection.Right;
            int lineEnd = line.Start + line.Text.Length;
            if (left > lineEnd || right < line.Start || left == right) return;
            int a = Math.Max(0, left - line.Start), b = Math.Min(line.Text.Length, right - line.Start);
            float x0 = line.Columns[Math.Min(a, line.Text.Length)] * _cell, x1 = line.Columns[Math.Max(0, b)] * _cell;
            if (right > lineEnd) x1 += _cell;
            Render2D.FillRectangle(new Rectangle(Gutter + x0 - _viewOffset.X, y, Math.Max(2, x1 - x0), _lineHeight), Color.FromRGB(IsFocused ? 0x264f78u : 0x3a3d41u));
        }
        private void PaintCaret(CodeSelection selection, Font font)
        {
            var point = GetCharPosition(selection.Caret, out var height);
            if (selection.VirtualColumn >= 0) point.X = Gutter + selection.VirtualColumn * _cell;
            point -= _viewOffset;
            if (point.Y + height >= TextTop && point.Y < Height - Bar)
                Render2D.FillRectangle(new Rectangle(point.X, point.Y, 1.5f, height), Color.White);
        }
        public override void DrawSelf()
        {
            Metrics(); SyncBars(); var doc = Document; var font = Font?.GetFont();
            LastDrawnLines = LastDrawnCharacters = LastUnderlinedRanges = 0;
            Render2D.FillRectangle(new Rectangle(0, 0, Width, Height), Color.FromRGB(0x1e1e1e));
            Render2D.FillRectangle(new Rectangle(0, 0, Gutter - 5, Height - Bar), Color.FromRGB(0x252526));
            if (font == null) return;
            var area = TextRectangle;
            int first = Math.Max(0, (int)Math.Floor(_viewOffset.Y / _lineHeight));
            int last = Math.Min(doc.Lines.Count, first + (int)Math.Ceiling(area.Height / _lineHeight) + 2);
            var selections = GetSelections(); int activeLine = doc.LineAt(Caret);
            Render2D.PushClip(new Rectangle(0, 0, Math.Max(0, Width - Bar), Math.Max(0, Height - Bar)));
            for (int row = first; row < last; row++)
            {
                float y = TextTop + row * _lineHeight - _viewOffset.Y;
                if (row == activeLine) Render2D.FillRectangle(new Rectangle(0, y, Width - Bar, _lineHeight), Color.FromRGB(0x282828));
                Render2D.DrawText(font, (row + 1).ToString(), Color.FromRGB(0x858585), new Float2(6, y));
            }
            Render2D.PopClip(); Render2D.PushClip(area);
            for (int row = first; row < last; row++)
            {
                var line = doc.Lines[row]; float y = TextTop + row * _lineHeight - _viewOffset.Y; LastDrawnLines++;
                foreach (var selection in selections) PaintSelection(selection, row, y, line);
                int leftColumn = Math.Max(0, (int)Math.Floor(_viewOffset.X / _cell) - 1), rightColumn = leftColumn + (int)Math.Ceiling(area.Width / _cell) + 3;
                int a = line.CharacterAt(leftColumn), b = Math.Min(line.Text.Length, line.CharacterAt(rightColumn) + 1);
                foreach (var run in line.Slice(a, b))
                {
                    LastDrawnCharacters += run.Text.Length;
                                        if(run.Hint)
                    {
                        float x=Gutter+run.Column*_cell-_viewOffset.X;
                        Render2D.FillRectangle(new Rectangle(x,y+1,run.Text.Length*_cell,_lineHeight-2),Color.FromRGB(run.Active?0x363638u:0x29292bu));
                        Render2D.DrawText(font,run.Text,Color.FromRGB(run.Active?0xbfbfbfu:0x858585u),new Float2(x,y));
                    }
                    else Render2D.DrawText(font, run.Text, Ink(run.Ink), new Float2(Gutter + run.Column * _cell - _viewOffset.X, y));
                }
                PaintDiagnostics(row, y);
            }
            if (IsFocused && Mathf.Cos(_animateTime * CaretFlashSpeed) > -0.25f) foreach (var selection in selections) PaintCaret(selection, font);
            Render2D.PopClip();
        }
    }
}


