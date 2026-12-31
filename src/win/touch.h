/* Copyright (C) 2026 Kxinha. This credit must be kept, see the end of LICENSE. */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* touch.h: whether somebody at this PC uses it, from the raw input of Windows:
 * each mouse, touchpad, finger, pen and key, whatever is in front. What a friend
 * does from far away comes along, and carries THEIRS. For the window of Elo, in
 * hands_win.cpp, and for the helper of admin.c, which hears what the window may
 * not: raw input tells a program nothing about one that has more rights. It only
 * says that there was something, and never which key. */
#ifndef ELO_TOUCH_H
#define ELO_TOUCH_H
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#define THEIRS 0x456c6f31
enum { TOUCH_REST = 1, TOUCH_HELD, TOUCH_EVERY = 100 }; /* its timers; ms between two that are told */
struct touch {
    HWND ear;                 /* where the raw input and the timers come */
    void (*did)(void *of, int alarm); /* alarm: Ctrl and F3 */
    void *of;
    BYTE down[256];           /* the keys and the buttons that are held, by their names in Windows */
    int held, waits;
    ULONGLONG told, from, at; /* when that was told; since when these movements are added up; when one of those changed */
    LONGLONG dx, dy;
    LONG x, y;                /* of a mouse that says where it is, as in a virtual machine */
};
static inline void touch_now(struct touch *t)
{
    const ULONGLONG n = GetTickCount64();
    if (n - t->told < TOUCH_EVERY) {
        if (!t->waits) t->waits = 1, SetTimer(t->ear, TOUCH_REST, (UINT)(TOUCH_EVERY - (n - t->told)), 0);
        return;
    }
    if (t->waits) t->waits = 0, KillTimer(t->ear, TOUCH_REST);
    t->told = n, t->did(t->of, 0);
}
static inline void touch_press(struct touch *t, int key, int on)
{
    if (!t->down[key] != !on) t->down[key] = (BYTE)on, t->held += on ? 1 : -1;
    t->at = GetTickCount64();
    if (t->held) SetTimer(t->ear, TOUCH_HELD, 400, 0);
    else KillTimer(t->ear, TOUCH_HELD);
    touch_now(t);
}
static inline void touch_forget(struct touch *t) { memset(t->down, 0, sizeof t->down), t->held = 0; }
/* with every WM_INPUT */
static inline void touch_heard(struct touch *t, HRAWINPUT h)
{
    static const struct { USHORT on, off; int key; } five[] = {{RI_MOUSE_LEFT_BUTTON_DOWN, RI_MOUSE_LEFT_BUTTON_UP, VK_LBUTTON}, {RI_MOUSE_RIGHT_BUTTON_DOWN, RI_MOUSE_RIGHT_BUTTON_UP, VK_RBUTTON},
        {RI_MOUSE_MIDDLE_BUTTON_DOWN, RI_MOUSE_MIDDLE_BUTTON_UP, VK_MBUTTON}, {RI_MOUSE_BUTTON_4_DOWN, RI_MOUSE_BUTTON_4_UP, VK_XBUTTON1}, {RI_MOUSE_BUTTON_5_DOWN, RI_MOUSE_BUTTON_5_UP, VK_XBUTTON2}};
    RAWINPUT r;
    UINT n = sizeof r;
    if (GetRawInputData(h, RID_HEADER, &r, &n, sizeof r.header) == (UINT)-1) return;
    if (r.header.dwType == RIM_TYPEHID) { /* a finger or a pen */
        touch_now(t);
        return;
    }
    n = sizeof r;
    if (GetRawInputData(h, RID_INPUT, &r, &n, sizeof r.header) == (UINT)-1) return;
    if (r.header.dwType == RIM_TYPEKEYBOARD) {
        const RAWKEYBOARD *k = &r.data.keyboard;
        const int on = !(k->Flags & RI_KEY_BREAK);
        if (k->ExtraInformation == THEIRS || k->VKey > 254 /* only a part of one */) return;
        /* that it came up is all that is seen of it when another program has asked for the same keys */
        if (!on && k->VKey == VK_F3 && t->down[VK_CONTROL] && !t->down[VK_SHIFT] && !t->down[VK_MENU] && !t->down[VK_LWIN] && !t->down[VK_RWIN]) t->did(t->of, 1);
        touch_press(t, k->VKey, on);
        return;
    }
    const RAWMOUSE *m = &r.data.mouse;
    if (m->ulExtraInformation == THEIRS) return;
    for (int i = 0; i < 5; i++) if (m->usButtonFlags & (five[i].on | five[i].off)) touch_press(t, five[i].key, !!(m->usButtonFlags & five[i].on));
    if (m->usButtonFlags & (RI_MOUSE_WHEEL | 0x800 /* the other wheel */)) touch_now(t);
    if (m->usFlags & MOUSE_MOVE_ABSOLUTE) {
        if (labs(m->lLastX - t->x) + labs(m->lLastY - t->y) > 200) t->x = m->lLastX, t->y = m->lLastY, touch_now(t);
        return;
    }
    /* a desk that shakes moves a mouse too, a hair to one side and back */
    const ULONGLONG now = GetTickCount64();
    if (now - t->from > 200) t->from = now, t->dx = t->dy = 0;
    t->dx += m->lLastX, t->dy += m->lLastY;
    if (llabs(t->dx) + llabs(t->dy) >= 10) t->from = 0, touch_now(t);
}
/* with every WM_TIMER */
static inline void touch_tick(struct touch *t, WPARAM which)
{
    if (which == TOUCH_REST) KillTimer(t->ear, TOUCH_REST), t->waits = 0, touch_now(t);
    if (which != TOUCH_HELD) return;
    /* what came up while nobody told of it, as over a window of the administrator */
    for (int i = 0; t->held && i < 256; i++) if (t->down[i] && !(GetAsyncKeyState(i) & 0x8000)) t->down[i] = 0, t->held--;
    if (!t->held || GetTickCount64() - t->at > 60000) KillTimer(t->ear, TOUCH_HELD); /* one that is stuck is nobody */
    else touch_now(t);
}
/* a mouse is 1, 2, a keyboard 1, 6, a finger, a pen and a touchpad 13 with 4, 2, 5. w: null for not any more */
static inline void touch_listen(USHORT page, USHORT what, HWND w)
{
    RAWINPUTDEVICE d;
    d.usUsagePage = page, d.usUsage = what, d.dwFlags = w ? RIDEV_INPUTSINK : RIDEV_REMOVE, d.hwndTarget = w;
    RegisterRawInputDevices(&d, 1, sizeof d);
}
#endif
