using System;
using System.Collections.Generic;
using FlaxEngine;
using FlaxEngine.GUI;

namespace VoidScript.Editor
{
    internal sealed class CompletionView : Control
    {
        internal List<CodeSuggestion> Items = new List<CodeSuggestion>();
        internal int Selected;
        internal Action Accept;
        internal bool Active;
        internal const float Row = 24, Footer = 44;
        internal CompletionView() : base(0, 0, 320, 263) { Visible = false; }
        private int Rows => Math.Max(1, (int)((Height - Footer) / Row));
        private int First => Math.Max(0, Selected - Rows + 1);
        public override void Draw()
        {
            Render2D.FillRectangle(new Rectangle(0, 0, Width, Height), Color.FromRGB(0x252526));
            Render2D.DrawRectangle(new Rectangle(0, 0, Width, Height), Color.FromRGB(0x555555));
            var font = Style.Current.FontSmall;
            int first = First;
            for (int n = first; n < Items.Count && n < first + Rows; n++)
            {
                float y = (n - first) * Row + 1;
                if (n == Selected) Render2D.FillRectangle(new Rectangle(2, y, Width - 4, Row), Color.FromRGB(0x3e3e42));
                Render2D.DrawText(font, Items[n].Detail == "keyword" ? "{}" : "T", new Rectangle(8, y + 2, 24, Row), Color.FromRGB(0x75b9df));
                float sourceX = Math.Max(100, Width * 0.48f);
                Render2D.DrawText(font, Items[n].Text, new Rectangle(36, y + 2, sourceX - 40, Row), Color.White);
                Render2D.DrawText(font, Items[n].Origin ?? "", new Rectangle(sourceX, y + 2, Width - sourceX - 8, Row), Color.Gray);
            }
            if (Items.Count > 0)
            {
                var selected = Items[Selected];
                string source = string.IsNullOrEmpty(selected.Path) ? selected.Origin : selected.Path + ":" + (selected.Line + 1);
                Render2D.DrawText(font, source ?? "", new Rectangle(8, Height - Footer + 2, Width - 16, 21), Color.Gray);
                TooltipText = source;
            }
            Render2D.DrawText(font, "Tab/Enter insert    Up/Down select    Esc close", new Rectangle(8, Height - 21, Width - 16, 21), Color.Gray);
        }
        public override bool OnMouseDown(Float2 location, MouseButton button)
        {
            if (button == MouseButton.Left)
            {
                int index = First + (int)(location.Y / Row);
                if (location.Y < Height - Footer && index >= 0 && index < Items.Count) { Selected = index; Accept?.Invoke(); }
                return true;
            }
            return base.OnMouseDown(location, button);
        }
        public override bool OnMouseWheel(Float2 location, float delta)
        {
            Selected = Math.Max(0, Math.Min(Items.Count - 1, Selected - Math.Sign(delta) * 3));
            return true;
        }
    }
}
