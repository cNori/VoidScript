using System;
using FlaxEngine;
using FlaxEngine.GUI;

namespace VoidScript.Editor
{
    // Pixel scroll position with a proportional thumb and no delayed animation.
    internal sealed class CodeScrollBar : Control
    {
        internal bool Vertical;
        internal float ContentSize, ViewSize, Value;
        internal int DrawCount;
        internal Action<float> Changed;
        private bool _dragging;
        private float _grab;
        private float Track => Vertical ? Height : Width;
        private float Maximum => Math.Max(0, ContentSize - ViewSize);
        private float ThumbLength => Maximum <= 0 ? Track : Math.Min(Track, Math.Max(24, Track * ViewSize / Math.Max(1, ContentSize)));
        private float ThumbStart => Maximum <= 0 ? 0 : (Track - ThumbLength) * Value / Maximum;
        internal CodeScrollBar(bool vertical) : base(0, 0, 14, 14) { Vertical = vertical; AutoFocus = false; IsScrollable = false; }
        private float Axis(Float2 point) => Vertical ? point.Y : point.X;
        public override void Draw()
        {
            DrawCount++;
            Render2D.FillRectangle(new Rectangle(0, 0, Width, Height), Color.FromRGB(0x333337));
            var thumb = Vertical ? new Rectangle(3, ThumbStart, Width - 6, ThumbLength) : new Rectangle(ThumbStart, 3, ThumbLength, Height - 6);
            Render2D.FillRectangle(thumb, Color.FromRGB(Maximum <= 0 ? 0x49494du : _dragging ? 0xb0b0b0u : IsMouseOver ? 0x98989cu : 0x78787cu));
        }
        public override bool OnMouseDown(Float2 point, MouseButton button)
        {
            if (button != MouseButton.Left) return false;
            if (Maximum <= 0) return true;
            float p = Axis(point);
            if (p >= ThumbStart && p <= ThumbStart + ThumbLength) { _dragging = true; _grab = p - ThumbStart; StartMouseCapture(); }
            else Changed?.Invoke(Math.Max(0, Math.Min(Maximum, Value + (p < ThumbStart ? -ViewSize : ViewSize))));
            return true;
        }
        public override void OnMouseMove(Float2 point)
        {
            if (_dragging) Changed?.Invoke(Math.Max(0, Math.Min(Maximum, (Axis(point) - _grab) / Math.Max(1, Track - ThumbLength) * Maximum)));
            base.OnMouseMove(point);
        }
        public override bool OnMouseUp(Float2 point, MouseButton button)
        { if (button == MouseButton.Left && _dragging) { _dragging = false; EndMouseCapture(); return true; } return base.OnMouseUp(point, button); }
        public override void OnEndMouseCapture() { _dragging = false; base.OnEndMouseCapture(); }
    }
}
