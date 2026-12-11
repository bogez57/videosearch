////////////////////////////////
//~ bgz: Window Manager, Windows
//
// bgz's own window manager functions that need Windows. The rest of
// bgz/window_manager/window_manager.c calls raddebugger's, which has its own
// per-OS files.

exported B32
Core_WM_RectIsOnAMonitor(Rng2F32 rect) {
   RECT r = {(LONG)rect.x0, (LONG)rect.y0, (LONG)rect.x1, (LONG)rect.y1};
   B32  result = MonitorFromRect(&r, MONITOR_DEFAULTTONULL) != 0;
   return result;
}

exported Vec2F32
Core_WM_MouseOnScreen(void) {
   POINT   p = {0};
   Vec2F32 result = {0};
   if (GetCursorPos(&p)) {
      result = V2F32((F32)p.x, (F32)p.y);
   }
   return result;
}

exported void
Core_WM_SetMouseOnScreen(Vec2F32 at) {
   SetCursorPos((int)at.x, (int)at.y);
}

// ShowCursor counts; this keeps it to one hide at most.
exported void
Core_WM_SetCursorHidden(B32 hidden) {
   static B32 is_hidden = 0;
   if (hidden != is_hidden) {
      ShowCursor(hidden ? FALSE : TRUE);
      is_hidden = hidden;
   }
}
