using System;
using System.Collections.Generic;
using FlaxEngine;
using FlaxEngine.GUI;

namespace VoidScript.Editor
{
    internal sealed class DiagnosticPanel : Control
    {
        private string _text = "";
        private int _first;
        internal string Text { get => _text; set => _text = value ?? ""; }
        internal List<CodeDiagnostic> Items = new List<CodeDiagnostic>();
        internal Action<CodeDiagnostic> Navigate;
        private const float Row = 22;
        internal DiagnosticPanel() : base(0, 0, 100, 100) { AutoFocus = false; }
        internal void SetText(string text) { Text = text; }
        internal void SetDiagnostics(List<CodeDiagnostic> items) { Items = items; _first = 0; }
        internal CodeDiagnostic DiagnosticAt(Float2 location)
        { int index = _first + (int)((location.Y - Row) / Row); return location.Y >= Row && index >= 0 && index < Items.Count ? Items[index] : null; }
        public override void Draw()
        {
            Render2D.FillRectangle(new Rectangle(0, 0, Width, Height), Color.FromRGB(0x252526)); Render2D.PushClip(new Rectangle(0, 0, Width, Height));
            var lines = _text.Split('\n'); var font = Style.Current.FontSmall;
            Render2D.DrawText(font, lines.Length > 0 ? lines[0] : "", new Rectangle(6, 0, Width - 12, Row), Color.White);
            if (Items.Count > 0)
            {
                int count = Math.Max(1, (int)((Height - Row) / Row));
                for (int n = _first; n < Items.Count && n < _first + count; n++)
                {
                    var item = Items[n]; float y = Row + (n - _first) * Row;
                    Render2D.DrawText(font, item.Display.Split('\n')[0], new Rectangle(6, y, Width - 12, Row), item.Severity == "warning" ? Color.FromRGB(0xd7ba7d) : item.Severity == "note" || item.Severity == "info" ? Color.FromRGB(0x9cdcfe) : Color.FromRGB(0xf48771));
                }
            }
            else for (int n = 1; n < lines.Length && n * Row < Height; n++) Render2D.DrawText(font, lines[n], new Rectangle(6, n * Row, Width - 12, Row), Color.Gray);
            Render2D.PopClip();
        }
        public override bool OnMouseDown(Float2 location, MouseButton button)
        { var item = DiagnosticAt(location); if (button == MouseButton.Left && item != null) { Navigate?.Invoke(item); return true; } return base.OnMouseDown(location, button); }
        public override void OnMouseMove(Float2 location) { TooltipText = DiagnosticAt(location)?.Display; base.OnMouseMove(location); }
        public override bool OnMouseWheel(Float2 location, float delta)
        { int count = Math.Max(1, (int)((Height - Row) / Row)); _first = Math.Max(0, Math.Min(Math.Max(0, Items.Count - count), _first - (int)Math.Sign(delta))); return true; }
    }
}
