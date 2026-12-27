/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * dinput.dll (DirectInput 5) for Windows 9x games: IDirectInputA, and IDirectInputDevice(2)A for the system mouse, the
 * system keyboard and one joystick (the host's first gamepad). Force feedback: the joystick has it (DIDC_FORCEFEEDBACK)
 * unless PC_FF=0; its effects (IDirectInputEffect: constant force, ramp, periodic; conditions play nothing) become
 * the pad's rumble (host_rumble): the strength of the playing effects, constant and slow periodic ones on the low
 * motor, fast periodic ones on the high motor. Written from the DirectX 5 SDK documentation.
 *
 * A device's state is laid out by the game's own DIDATAFORMAT (SetDataFormat): each object of the format (an axis, a
 * button, a POV, a key) is written at its offset. The joystick's values come from the game's profile
 * (dinput_joy_profile, default: left stick X/Y, right stick Rx/Ry, triggers Z (LT) and Rz (RT), buttons 0-9 in HOST_PAD
 * order from A to the right stick press, the d-pad as the POV hat, as Windows reports an Xbox pad), scaled to the range
 * the game sets (DIPROP_RANGE, default 0..65535). Buffered data (GetDeviceData): the
 * state is compared with the one last reported, and each changed object (a mouse axis: any movement) is one event. */
#include "win32.h"
#include "../host/host.h"

#include <stdlib.h>
#include <string.h>

void (*dinput_joy_profile)(const HostJoy *pad, DIJoy *out);
static int ff_on(void);
static void rumble_update(int force);
static int have_effects;
void win32_cursor(int *x, int *y, uint32_t *buttons);   /* user32.c */

#define DI_OK 0u
#define DI_NOEFFECT 1u
#define DIERR_INVALIDPARAM 0x80070057u
#define DIERR_DEVICENOTREG 0x80040154u
#define DIERR_UNSUPPORTED 0x80004001u
#define DIERR_NOTFOUND 0x80070002u
#define DIERR_OBJECTNOTFOUND 0x80070002u
#define DI_DOWNLOADSKIPPED 3u
#define DIERR_OUTOFMEMORY 0x8007000Eu

/* GUIDs (first dword, then the rest): the predefined ones share their tail */
typedef struct { uint32_t d1; uint16_t d2, d3; uint8_t d4[8]; } Guid;
static const Guid GUID_SysMouse = {0x6F1D2B60, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static const Guid GUID_SysKeyboard = {0x6F1D2B61, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static const Guid GUID_Joystick = {0x6F1D2B70, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
/* our joystick instance */
static const Guid GUID_Pad = {0x4e465350, 0x0001, 0x0001, {0x50, 0x41, 0x44, 0x30, 0x00, 0x00, 0x00, 0x01}};
/* object type GUIDs: 0xA36D02E0 X, E1 Y, E2 Z, F4 Rx, F5 Ry, E3 Rz, E4 Slider, F0 Button, F1 Key, F2 POV */
enum { OBJ_X = 0xA36D02E0, OBJ_Y = 0xA36D02E1, OBJ_Z = 0xA36D02E2, OBJ_RX = 0xA36D02F4, OBJ_RY = 0xA36D02F5,
       OBJ_RZ = 0xA36D02E3, OBJ_SLIDER = 0xA36D02E4, OBJ_BUTTON = 0xA36D02F0, OBJ_KEY = 0xA36D02F1, OBJ_POV = 0xA36D02F2 };
enum { DIDFT_RELAXIS = 1, DIDFT_ABSAXIS = 2, DIDFT_AXIS = 3, DIDFT_PSHBUTTON = 4, DIDFT_TGLBUTTON = 8, DIDFT_BUTTON = 12,
       DIDFT_POV = 16, DIDFT_ANYINSTANCE = 0xffff00 };
enum { DEV_MOUSE, DEV_KEYBOARD, DEV_JOY };

/* the joystick's buttons: A B X Y LB RB Back Start LS RS (the d-pad is the hat, never a button: one game's menus take
 * a held joystick button as "select", so a d-pad reported as buttons 10-13 entered sub-menus) */
enum { JOY_BUTTONS = HOST_PAD_RSTICK + 1 };

/* the d-pad as a POV direction in hundredths of a degree clockwise from up; 0xffffffff centred */
static uint32_t dpad_pov(uint32_t b) {
    int u = b >> HOST_PAD_UP & 1, d = b >> HOST_PAD_DOWN & 1, l = b >> HOST_PAD_LEFT & 1, r = b >> HOST_PAD_RIGHT & 1;
    int y = u - d, x = r - l;
    static const uint32_t dir[3][3] = {{22500, 18000, 13500}, {27000, 0xffffffffu, 9000}, {31500, 0, 4500}};
    return dir[y + 1][x + 1];
}

static int guid_eq(uint32_t g, const Guid *h) { return g && !memcmp(M + g, h, 16); }

typedef struct { uint32_t guid_d1; int has_guid; uint32_t ofs, type; } Obj;
typedef struct {
    int kind;
    uint32_t data_size;
    Obj obj[256];
    int nobj;
    int32_t lo[8], hi[8];          /* axis ranges: X Y Z Rx Ry Rz S0 S1 */
    int last_x, last_y, have_last;
    int acquired;
    uint8_t prev[512];             /* the state last reported by GetDeviceData */
    int has_prev;
} Dev;

static uint32_t vt_di, vt_dev;

/* ---- IDirectInputA */
static void DI_QueryInterface(X86 *c) { wr32(ARG(2), ARG(0)); wr32(ARG(0) + 4, rd32(ARG(0) + 4) + 1); RET(c, 3, DI_OK); }

static void write_instance(uint32_t p, const Guid *inst, const Guid *prod, uint32_t type, const char *name) {
    uint32_t size = rd32(p);
    memset(M + p + 4, 0, size - 4);
    memcpy(M + p + 4, inst, 16);
    memcpy(M + p + 20, prod, 16);
    wr32(p + 36, type);
    snprintf((char *)M + p + 40, 260, "%s", name);
    snprintf((char *)M + p + 300, 260, "%s", name);
}

static void DI_EnumDevices(X86 *c) {
    uint32_t type = ARG(1), cb = ARG(2), ref = ARG(3);
    TRACE("IDirectInput::EnumDevices type %u flags %x", type, ARG(4));
    HostJoy j = {0};
    host_joystick(0, &j);
    if ((type == 0 || type == 4) && j.present && (!(ARG(4) & 0x100) || ff_on())) {   /* DIDEVTYPE_JOYSTICK; FF only */
        uint32_t di = x86_alloc(580, 16);
        wr32(di, 580);
        write_instance(di, &GUID_Pad, &GUID_Pad, 4 | 1u << 8, "Gamepad");   /* joystick, DIDEVTYPEJOYSTICK_TRADITIONAL */
        uint32_t a[2] = { di, ref };
        x86_callback(c, cb, 2, a);
        x86_free(di);
    }
    RET(c, 5, DI_OK);
}

static uint32_t new_device(int kind);
static void DI_CreateDevice(X86 *c) {
    uint32_t g = ARG(1), out = ARG(2);
    int kind = guid_eq(g, &GUID_SysMouse) ? DEV_MOUSE : guid_eq(g, &GUID_SysKeyboard) ? DEV_KEYBOARD :
               guid_eq(g, &GUID_Pad) || guid_eq(g, &GUID_Joystick) ? DEV_JOY : -1;
    TRACE("IDirectInput::CreateDevice %08x -> kind %d", g ? rd32(g) : 0, kind);
    if (kind < 0) { wr32(out, 0); RET(c, 4, DIERR_DEVICENOTREG); return; }
    wr32(out, new_device(kind));
    RET(c, 4, DI_OK);
}
static void DI_GetDeviceStatus(X86 *c) { RET(c, 2, DI_OK); }
static void DI_RunControlPanel(X86 *c) { RET(c, 3, DI_OK); }
static void DI_Initialize(X86 *c) { RET(c, 3, DI_OK); }

/* ---- IDirectInputDevice2A */
static Dev *dev_of(X86 *c) { return com_host(ARG(0)); }

static uint32_t new_device(int kind) {
    Dev *d = calloc(1, sizeof *d);
    d->kind = kind;
    for (int k = 0; k < 8; k++) { d->lo[k] = 0; d->hi[k] = 65535; }
    return com_new(vt_dev, 0, d);
}

static void Dev_QueryInterface(X86 *c) { wr32(ARG(2), ARG(0)); wr32(ARG(0) + 4, rd32(ARG(0) + 4) + 1); RET(c, 3, DI_OK); }
static void Dev_GetCapabilities(X86 *c) {
    Dev *d = dev_of(c);
    uint32_t p = ARG(1), size = rd32(p);
    memset(M + p + 4, 0, size - 4);
    wr32(p + 4, 1 | 4 | (d->kind == DEV_JOY && ff_on() ? 0x100 : 0));   /* DIDC_ATTACHED | DIDC_POLLEDDEVICE | FF */
    wr32(p + 8, d->kind == DEV_MOUSE ? 2 : d->kind == DEV_KEYBOARD ? 3 : 4 | 1u << 8);
    wr32(p + 12, d->kind == DEV_MOUSE ? 3 : d->kind == DEV_JOY ? 6 : 0);           /* axes */
    wr32(p + 16, d->kind == DEV_MOUSE ? 3 : d->kind == DEV_KEYBOARD ? 128 : JOY_BUTTONS);   /* buttons */
    wr32(p + 20, d->kind == DEV_JOY ? 1 : 0);                                       /* POVs */
    RET(c, 2, DI_OK);
}

/* the joystick's objects as EnumObjects lists them */
static const struct { uint32_t guid, type; const char *name; } joy_objs[] = {
    {OBJ_X, DIDFT_ABSAXIS | 0 << 8, "X Axis"}, {OBJ_Y, DIDFT_ABSAXIS | 1 << 8, "Y Axis"},
    {OBJ_Z, DIDFT_ABSAXIS | 2 << 8, "Z Axis"}, {OBJ_RX, DIDFT_ABSAXIS | 3 << 8, "X Rotation"},
    {OBJ_RY, DIDFT_ABSAXIS | 4 << 8, "Y Rotation"}, {OBJ_RZ, DIDFT_ABSAXIS | 5 << 8, "Z Rotation"},
    {OBJ_POV, DIDFT_POV | 0 << 8, "Hat"},
};
static void Dev_EnumObjects(X86 *c) {
    Dev *d = dev_of(c);
    uint32_t cb = ARG(1), ref = ARG(2), flags = ARG(3);
    TRACE("IDirectInputDevice::EnumObjects kind %d flags %x", d->kind, flags);
    if (d->kind != DEV_JOY) { RET(c, 4, DI_OK); return; }
    uint32_t oi = x86_alloc(316, 16);
    for (unsigned k = 0; k < sizeof joy_objs / sizeof *joy_objs + JOY_BUTTONS; k++) {
        uint32_t guid, type;
        char name[32];
        if (k < sizeof joy_objs / sizeof *joy_objs) { guid = joy_objs[k].guid; type = joy_objs[k].type; snprintf(name, sizeof name, "%s", joy_objs[k].name); }
        else { unsigned b = k - sizeof joy_objs / sizeof *joy_objs; guid = OBJ_BUTTON; type = DIDFT_PSHBUTTON | b << 8; snprintf(name, sizeof name, "Button %u", b + 1); }
        if (flags && !(flags & (type & 0xff))) continue;
        memset(M + oi, 0, 316);
        wr32(oi, 316);
        Guid g = {guid, 0x4F28, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
        g.d2 = 0xC9F3; g.d3 = 0x11CF;
        memcpy(M + oi + 4, &g, 16);
        wr32(oi + 20, 0);
        wr32(oi + 24, type);
        snprintf((char *)M + oi + 32, 260, "%s", name);
        uint32_t a[2] = { oi, ref };
        if (!x86_callback(c, cb, 2, a)) break;
    }
    x86_free(oi);
    RET(c, 4, DI_OK);
}

/* the axis index (0..7) an object of the data format stands for */
static int axis_of(const Obj *o, int *slider_n) {
    if (!o->has_guid) {
        int inst = (int)(o->type >> 8 & 0xffff);
        return (o->type & DIDFT_AXIS) && inst < 6 ? inst : -1;
    }
    switch (o->guid_d1) {
    case OBJ_X: return 0; case OBJ_Y: return 1; case OBJ_Z: return 2; case OBJ_RX: return 3;
    case OBJ_RY: return 4; case OBJ_RZ: return 5;
    case OBJ_SLIDER: { int n = (*slider_n)++; return n < 2 ? 6 + n : -1; }
    }
    return -1;
}

/* DIPROPHEADER: dwSize, dwHeaderSize, dwObj, dwHow (0 device, 1 by offset, 2 by id) */
static void set_range(Dev *d, uint32_t ph, int32_t lo, int32_t hi) {
    uint32_t how = rd32(ph + 12), obj = rd32(ph + 8);
    int sn = 0;
    for (int k = 0; k < 8; k++) if (how == 0) { d->lo[k] = lo; d->hi[k] = hi; }
    if (how == 1)
        for (int k = 0; k < d->nobj; k++)
            if (d->obj[k].ofs == obj) { int a = axis_of(&d->obj[k], &sn); if (a >= 0) { d->lo[a] = lo; d->hi[a] = hi; } }
    if (how == 2) { int a = (int)(obj >> 8 & 0xffff); if ((obj & DIDFT_AXIS) && a < 8) { d->lo[a] = lo; d->hi[a] = hi; } }
}
static void Dev_GetProperty(X86 *c) {
    Dev *d = dev_of(c);
    uint32_t prop = ARG(1), ph = ARG(2);
    if (prop == 4 && d->kind == DEV_JOY) { wr32(ph + 16, (uint32_t)d->lo[0]); wr32(ph + 20, (uint32_t)d->hi[0]); RET(c, 3, DI_OK); return; }
    if (prop == 5 || prop == 6) { wr32(ph + 16, 0); RET(c, 3, DI_OK); return; }   /* dead zone, saturation */
    RET(c, 3, DIERR_UNSUPPORTED);
}
static void Dev_SetProperty(X86 *c) {
    Dev *d = dev_of(c);
    uint32_t prop = ARG(1), ph = ARG(2);
    TRACE("IDirectInputDevice::SetProperty %u obj %x how %u: %d %d", prop, rd32(ph + 8), rd32(ph + 12), (int32_t)rd32(ph + 16), (int32_t)rd32(ph + 20));
    if (prop == 4) set_range(d, ph, (int32_t)rd32(ph + 16), (int32_t)rd32(ph + 20));   /* DIPROP_RANGE */
    RET(c, 3, DI_OK);
}
static void Dev_Acquire(X86 *c) { Dev *d = dev_of(c); d->acquired = 1; d->have_last = 0; RET(c, 1, DI_OK); }
static void Dev_Unacquire(X86 *c) { Dev *d = dev_of(c); d->acquired = 0; RET(c, 1, DI_OK); }

static uint32_t scale_axis(const Dev *d, int a, uint32_t v) {   /* v 0..65535 */
    return (uint32_t)(d->lo[a] + (int32_t)(((int64_t)(d->hi[a] - d->lo[a]) * v + 32767) / 65535));
}

static void fill_state(Dev *d, uint8_t *out, uint32_t n) {
    memset(out, 0, n);
    if (d->kind == DEV_KEYBOARD) {
        /* DirectInput key codes are PC scan codes: the host's key state by virtual key */
        static const uint8_t sc_vk[128] = {
            0, 0x1b, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', 0xbd, 0xbb, 8, 9, 'Q', 'W', 'E', 'R', 'T', 'Y',
            'U', 'I', 'O', 'P', 0xdb, 0xdd, 0x0d, 0x11, 'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', 0xba, 0xde, 0xc0,
            0x10, 0xdc, 'Z', 'X', 'C', 'V', 'B', 'N', 'M', 0xbc, 0xbe, 0xbf, 0x10, 0x6a, 0x12, ' ', 0x14, 0x70, 0x71,
            0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x90, 0x91, 0x24, 0x26, 0x21, 0x6d, 0x25, 0x0c, 0x27, 0x6b,
            0x23, 0x28, 0x22, 0x2d, 0x2e, 0, 0, 0, 0x7a, 0x7b };
        for (uint32_t k = 0; k < 128 && k < n; k++) if (sc_vk[k] && host_key_down(sc_vk[k])) out[k] = 0x80;
        /* extended keys (0xC8 up, 0xD0 down, 0xCB left, 0xCD right, 0x9C keypad Enter) */
        static const uint8_t ext[][2] = {{0xc8, 0x26}, {0xd0, 0x28}, {0xcb, 0x25}, {0xcd, 0x27}, {0x9c, 0x0d},
                                         {0xc7, 0x24}, {0xcf, 0x23}, {0xc9, 0x21}, {0xd1, 0x22}, {0xd2, 0x2d}, {0xd3, 0x2e}};
        for (unsigned k = 0; k < sizeof ext / sizeof *ext; k++) if (ext[k][0] < n && host_key_down(ext[k][1])) out[ext[k][0]] = 0x80;
        return;
    }
    int32_t axis[8] = {0};
    uint8_t btn[32] = {0};
    uint32_t pov = 0xffffffffu;
    if (d->kind == DEV_MOUSE) {
        int x, y;
        uint32_t b;
        win32_cursor(&x, &y, &b);
        if (d->have_last) { axis[0] = x - d->last_x; axis[1] = y - d->last_y; }
        d->last_x = x; d->last_y = y; d->have_last = 1;
        btn[0] = b & 1 ? 0x80 : 0;
        btn[1] = b & 2 ? 0x80 : 0;
    } else {
        HostJoy j = {0};
        host_joystick(0, &j);
        DIJoy w = { .axis = {32768, 32768, 0, 32768, 32768, 0, 0, 0}, .pov = 0xffffffffu };
        if (dinput_joy_profile) dinput_joy_profile(&j, &w);
        else {
            w.axis[0] = j.lx; w.axis[1] = j.ly; w.axis[2] = j.lt; w.axis[3] = j.rx; w.axis[4] = j.ry; w.axis[5] = j.rt;
            for (int k = 0; k < JOY_BUTTONS; k++) w.buttons[k] = j.buttons >> k & 1;
            w.pov = dpad_pov(j.buttons);
        }
        for (int a = 0; a < 8; a++) axis[a] = (int32_t)scale_axis(d, a, w.axis[a]);
        for (int k = 0; k < 32; k++) btn[k] = w.buttons[k] ? 0x80 : 0;
        pov = w.pov;
    }
    int sn = 0;
    for (int k = 0; k < d->nobj; k++) {
        const Obj *o = &d->obj[k];
        if (o->ofs >= n) continue;
        int inst = (int)(o->type >> 8 & 0xffff);
        int is_btn = o->has_guid ? o->guid_d1 == OBJ_BUTTON : (o->type & DIDFT_BUTTON) != 0;
        int is_pov = o->has_guid ? o->guid_d1 == OBJ_POV : (o->type & DIDFT_POV) != 0;
        if (is_btn) {
            out[o->ofs] = inst < 32 && (o->type & DIDFT_ANYINSTANCE) != DIDFT_ANYINSTANCE ? btn[inst] : 0;
        } else if (is_pov) {
            if (o->ofs + 4 <= n) memcpy(out + o->ofs, &pov, 4);
        } else {
            int a = axis_of(o, &sn);
            if (a >= 0 && o->ofs + 4 <= n) memcpy(out + o->ofs, &axis[a], 4);
        }
    }
    /* "any instance" buttons take the next free button in order */
    int nb = 0;
    for (int k = 0; k < d->nobj; k++) {
        const Obj *o = &d->obj[k];
        int is_btn = o->has_guid ? o->guid_d1 == OBJ_BUTTON : (o->type & DIDFT_BUTTON) != 0;
        if (is_btn && (o->type & DIDFT_ANYINSTANCE) == DIDFT_ANYINSTANCE && o->ofs < n) out[o->ofs] = nb < 32 ? btn[nb++] : 0;
    }
}

static void Dev_GetDeviceState(X86 *c) {
    Dev *d = dev_of(c);
    if (d->kind == DEV_JOY && have_effects) rumble_update(0);
    uint32_t n = ARG(1), p = ARG(2);
    fill_state(d, M + p, n);
    RET(c, 3, DI_OK);
}
/* (this, cbObjectData, rgdod, pdwInOut, dwFlags): DIDEVICEOBJECTDATA is dwOfs, dwData, dwTimeStamp, dwSequence */
static void Dev_GetDeviceData(X86 *c) {
    Dev *d = dev_of(c);
    uint32_t cb = ARG(1), out = ARG(2), pn = ARG(3), peek = ARG(4) & 1;
    uint32_t room = pn ? rd32(pn) : 0, n = 0;
    static uint32_t seq;
    uint32_t sz = d->data_size < sizeof d->prev ? d->data_size : sizeof d->prev;
    uint8_t cur[512];
    fill_state(d, cur, sz);
    if (!d->has_prev) {                      /* the first call: the state at rest is no event */
        memcpy(d->prev, cur, sz);
        if (d->kind == DEV_MOUSE) memset(d->prev, 0, sz);
        d->has_prev = 1;
    }
    uint32_t now = (uint32_t)(host_ticks_ns() / 1000000u);
    for (int k = 0; k < d->nobj && (!out || n < room); k++) {
        const Obj *o = &d->obj[k];
        int is_btn = o->has_guid ? o->guid_d1 == OBJ_BUTTON || o->guid_d1 == OBJ_KEY : (o->type & DIDFT_BUTTON) != 0;
        uint32_t w = is_btn ? 1 : 4;
        if (o->ofs + w > sz) continue;
        uint32_t v = 0, was = 0;
        memcpy(&v, cur + o->ofs, w);
        memcpy(&was, d->prev + o->ofs, w);
        int rel_axis = d->kind == DEV_MOUSE && !is_btn;
        if (rel_axis ? v == 0 : v == was) continue;
        if (out) {
            uint32_t e = out + n * cb;
            wr32(e, o->ofs); wr32(e + 4, v); wr32(e + 8, now); wr32(e + 12, ++seq);
        }
        n++;
        if (!peek && !rel_axis) memcpy(d->prev + o->ofs, cur + o->ofs, w);
    }
    if (pn) wr32(pn, n);
    if (win32_trace >= 2 && n) TRACE("IDirectInputDevice::GetDeviceData kind %d: %u events", d->kind, n);
    RET(c, 5, DI_OK);
}
/* DIDATAFORMAT: dwSize, dwObjSize, dwFlags, dwDataSize, dwNumObjs, rgodf; DIOBJECTDATAFORMAT: pguid, dwOfs, dwType,
 * dwFlags */
static void Dev_SetDataFormat(X86 *c) {
    Dev *d = dev_of(c);
    uint32_t f = ARG(1), objsz = rd32(f + 4), n = rd32(f + 16), objs = rd32(f + 20);
    d->data_size = rd32(f + 12);
    d->nobj = 0;
    for (uint32_t k = 0; k < n && d->nobj < 256; k++) {
        uint32_t o = objs + k * objsz, g = rd32(o);
        Obj *ob = &d->obj[d->nobj++];
        ob->has_guid = g != 0;
        ob->guid_d1 = g ? rd32(g) : 0;
        ob->ofs = rd32(o + 4);
        ob->type = rd32(o + 8);
    }
    TRACE("IDirectInputDevice::SetDataFormat kind %d: %u bytes, %u objects", d->kind, d->data_size, n);
    RET(c, 2, DI_OK);
}
static void Dev_SetEventNotification(X86 *c) { RET(c, 2, DI_OK); }
static void Dev_SetCooperativeLevel(X86 *c) { RET(c, 3, DI_OK); }
/* (this, DIDEVICEOBJECTINSTANCE *, dwObj, dwHow): the joystick's objects by data format offset (the 6 axes, 10
 * buttons and the hat; no sliders). DIDEVICEOBJECTINSTANCE: dwSize, guidType, dwOfs, dwType, dwFlags, tszName[260]. */
static void Dev_GetObjectInfo(X86 *c) {
    Dev *d = dev_of(c);
    uint32_t p = ARG(1), obj = ARG(2), how = ARG(3);
    static const char *const axis_name[6] = {"X Axis", "Y Axis", "Z Axis", "X Rotation", "Y Rotation", "Z Rotation"};
    int sn = 0;
    for (int k = 0; d->kind == DEV_JOY && how == 1 && k < d->nobj; k++) {
        const Obj *o = &d->obj[k];
        int is_btn = o->has_guid ? o->guid_d1 == OBJ_BUTTON : (o->type & DIDFT_BUTTON) != 0;
        int is_pov = o->has_guid ? o->guid_d1 == OBJ_POV : (o->type & DIDFT_POV) != 0;
        int a = is_btn || is_pov ? -1 : axis_of(o, &sn);
        if (o->ofs != obj) continue;
        int nb = 0;
        for (int j = 0; j < k; j++) {
            const Obj *q = &d->obj[j];
            nb += q->has_guid ? q->guid_d1 == OBJ_BUTTON : (q->type & DIDFT_BUTTON) != 0;
        }
        int npov = 0;
        for (int j = 0; j < k; j++) {
            const Obj *q = &d->obj[j];
            npov += q->has_guid ? q->guid_d1 == OBJ_POV : (q->type & DIDFT_POV) != 0;
        }
        uint32_t gd1, type;
        char name[32];
        if (is_btn && nb < JOY_BUTTONS) { gd1 = OBJ_BUTTON; type = DIDFT_PSHBUTTON | (uint32_t)nb << 8; snprintf(name, sizeof name, "Button %d", nb); }
        else if (is_pov && npov == 0) { gd1 = OBJ_POV; type = DIDFT_POV; snprintf(name, sizeof name, "Hat Switch"); }
        else if (a >= 0 && a < 6) { gd1 = OBJ_X + (uint32_t)(a < 3 ? a : a == 5 ? 3 : 0x14 + a - 3); type = DIDFT_ABSAXIS | (uint32_t)a << 8; snprintf(name, sizeof name, "%s", axis_name[a]); }
        else break;
        uint32_t size = rd32(p);
        if (size < 32 || size > 1024) break;
        memset(M + p + 4, 0, size - 4);
        Guid g = GUID_SysMouse;                  /* the object type GUIDs share the predefined tail */
        g.d1 = gd1; g.d2 = 0xC9F3;
        memcpy(M + p + 4, &g, 16);
        wr32(p + 20, o->ofs);
        wr32(p + 24, type);
        snprintf((char *)M + p + 32, 260, "%s", name);
        RET(c, 4, DI_OK);
        return;
    }
    RET(c, 4, DIERR_OBJECTNOTFOUND);
}
static void Dev_GetDeviceInfo(X86 *c) {
    Dev *d = dev_of(c);
    const Guid *g = d->kind == DEV_MOUSE ? &GUID_SysMouse : d->kind == DEV_KEYBOARD ? &GUID_SysKeyboard : &GUID_Pad;
    write_instance(ARG(1), g, g, d->kind == DEV_MOUSE ? 2 : d->kind == DEV_KEYBOARD ? 3 : 4 | 1u << 8,
                   d->kind == DEV_JOY ? "Gamepad" : d->kind == DEV_MOUSE ? "Mouse" : "Keyboard");
    RET(c, 2, DI_OK);
}
static void Dev_RunControlPanel(X86 *c) { RET(c, 3, DI_OK); }
static void Dev_Initialize(X86 *c) { RET(c, 4, DI_OK); }
/* ---- force feedback: IDirectInputEffect. Effects are kept here; the playing ones' strength goes to the pad's rumble
 * whenever an effect changes and again while the game polls (a rumble lasts 400 ms unless renewed). */
static uint32_t vt_eff;
enum { EFF_CONSTANT, EFF_RAMP, EFF_PERIODIC, EFF_CONDITION, EFF_OTHER };
typedef struct Eff {
    struct Eff *next;
    int kind, playing, live;
    uint32_t guid[4];
    uint32_t duration_us, gain;            /* 0xffffffff duration: until Stop */
    int32_t mag;                           /* -10000..10000 */
    uint32_t period_us;
    uint64_t start_ns;
} Eff;
static Eff *effects;
static uint64_t rumble_sent_ns;
static float rumble_low, rumble_high;

static int ff_on(void) {
    const char *v = pc_env("FF");
    return !v || atoi(v) != 0;
}
/* the effect GUIDs (first dword): their tail is 0x11D08E33 9AD0 00A0C9A06E35 */
static int eff_kind(uint32_t d1) {
    switch (d1) {
    case 0x13541C20: return EFF_CONSTANT;
    case 0x13541C21: return EFF_RAMP;
    case 0x13541C22: case 0x13541C23: case 0x13541C24: case 0x13541C25: case 0x13541C26: return EFF_PERIODIC;
    case 0x13541C27: case 0x13541C28: case 0x13541C29: case 0x13541C2A: return EFF_CONDITION;
    }
    return EFF_OTHER;
}

static void rumble_update(int force) {
    uint64_t now = host_ticks_ns();
    float low = 0, high = 0;
    uint64_t ms = 0;                       /* how long the strongest set lasts: 400 ms (renewed) or the effects' rest */
    for (Eff *e = effects; e; e = e->next) {
        if (!e->live || !e->playing) continue;
        uint64_t left_ms = 400;
        if (e->duration_us != 0xffffffffu) {
            uint64_t end = e->start_ns + (uint64_t)e->duration_us * 1000u;
            if (now >= end) { e->playing = 0; continue; }
            if ((end - now) / 1000000u < left_ms) left_ms = (end - now) / 1000000u + 1;
        }
        if (e->kind == EFF_CONDITION || e->kind == EFF_OTHER) continue;
        if (left_ms > ms) ms = left_ms;
        float v = (float)(e->mag < 0 ? -e->mag : e->mag) / 10000.0f * (float)(e->gain > 10000 ? 10000 : e->gain) / 10000.0f;
        if (v > 1) v = 1;
        if (e->kind == EFF_PERIODIC && e->period_us && e->period_us < 50000) { if (v > high) high = v; }
        else if (v > low) low = v;
    }
    if (!force && low == rumble_low && high == rumble_high && (low + high == 0 || now - rumble_sent_ns < 250000000ull)) return;
    rumble_low = low; rumble_high = high; rumble_sent_ns = now;
    host_rumble(0, low, high, low + high > 0 ? (int)ms : 0);
}

/* DIEFFECT: dwSize, dwFlags, dwDuration, dwSamplePeriod, dwGain, dwTriggerButton, dwTriggerRepeatInterval, cAxes,
 * rgdwAxes, rglDirection, lpEnvelope, cbTypeSpecificParams, lpvTypeSpecificParams (, dwStartDelay in DirectX 6) */
static void eff_params(Eff *e, uint32_t p, uint32_t flags) {
    if (!p) return;
    if (flags & 1) e->duration_us = rd32(p + 8);
    if (flags & 4) e->gain = rd32(p + 16);
    uint32_t cb = rd32(p + 44), ts = rd32(p + 48);
    if ((flags & 0x100) && ts && cb >= 4) {
        if (e->kind == EFF_CONSTANT) e->mag = (int32_t)rd32(ts);
        else if (e->kind == EFF_RAMP && cb >= 8) {
            int32_t a = (int32_t)rd32(ts), b = (int32_t)rd32(ts + 4);
            e->mag = (a < 0 ? -a : a) > (b < 0 ? -b : b) ? a : b;
        } else if (e->kind == EFF_PERIODIC && cb >= 16) { e->mag = (int32_t)rd32(ts); e->period_us = rd32(ts + 12); }
    }
}

static Eff *eff_of(X86 *c) { return com_host(ARG(0)); }
static void Eff_QueryInterface(X86 *c) { wr32(ARG(2), ARG(0)); wr32(ARG(0) + 4, rd32(ARG(0) + 4) + 1); RET(c, 3, DI_OK); }
static void Eff_Release(X86 *c) {
    uint32_t refs = rd32(ARG(0) + 4);
    if (refs <= 1) { Eff *e = eff_of(c); e->live = 0; e->playing = 0; rumble_update(0); }
    com_Release(c);
}
static void Eff_Initialize(X86 *c) { RET(c, 4, DI_OK); }
static void Eff_GetEffectGuid(X86 *c) { Eff *e = eff_of(c); memcpy(M + ARG(1), e->guid, 16); RET(c, 2, DI_OK); }
static void Eff_GetParameters(X86 *c) {
    Eff *e = eff_of(c);
    uint32_t p = ARG(1), flags = ARG(2);
    if (flags & 1) wr32(p + 8, e->duration_us);
    if (flags & 4) wr32(p + 16, e->gain);
    RET(c, 3, DI_OK);
}
static void Eff_SetParameters(X86 *c) {
    Eff *e = eff_of(c);
    uint32_t flags = ARG(2);
    eff_params(e, ARG(1), flags);
    if (flags & 0x20000000u) { e->playing = 1; e->start_ns = host_ticks_ns(); }   /* DIEP_START */
    TRACE("IDirectInputEffect::SetParameters kind %d flags %x: mag %d gain %u dur %u", e->kind, flags, e->mag, e->gain, e->duration_us);
    rumble_update(0);
    RET(c, 3, DI_OK);
}
static void Eff_Start(X86 *c) {
    Eff *e = eff_of(c);
    e->playing = 1;
    e->start_ns = host_ticks_ns();
    TRACE("IDirectInputEffect::Start kind %d mag %d", e->kind, e->mag);
    rumble_update(0);
    RET(c, 3, DI_OK);
}
static void Eff_Stop(X86 *c) { Eff *e = eff_of(c); e->playing = 0; rumble_update(0); RET(c, 1, DI_OK); }
static void Eff_GetEffectStatus(X86 *c) { Eff *e = eff_of(c); wr32(ARG(1), e->playing ? 1 : 0); RET(c, 2, DI_OK); }
static void Eff_Download(X86 *c) { RET(c, 1, DI_OK); }
static void Eff_Unload(X86 *c) { Eff *e = eff_of(c); e->playing = 0; rumble_update(0); RET(c, 1, DI_OK); }
static void Eff_Escape(X86 *c) { RET(c, 2, DIERR_UNSUPPORTED); }

/* (this, rguid, lpeff, ppdeff, punkOuter) */
static void Dev_CreateEffect(X86 *c) {
    Dev *d = dev_of(c);
    uint32_t g = ARG(1), out = ARG(3);
    if (out) wr32(out, 0);
    if (d->kind != DEV_JOY || !ff_on() || !g || !out) { RET(c, 5, DIERR_UNSUPPORTED); return; }
    Eff *e = calloc(1, sizeof *e);
    memcpy(e->guid, M + g, 16);
    e->kind = eff_kind(e->guid[0]);
    e->gain = 10000;
    e->duration_us = 0xffffffffu;
    e->live = 1;
    eff_params(e, ARG(2), 0xffffffffu & ~0xe0000000u);
    e->next = effects;
    effects = e;
    have_effects = 1;
    wr32(out, com_new(vt_eff, 0, e));
    TRACE("IDirectInputDevice2::CreateEffect %08x -> kind %d mag %d", e->guid[0], e->kind, e->mag);
    RET(c, 5, DI_OK);
}
/* (this, callback(DIEFFECTINFO *, ref), ref, dwEffType): the effects we play. DIEFFECTINFO: dwSize, guid, dwEffType,
 * dwStaticParams, dwDynamicParams, tszName[260] */
static void Dev_EnumEffects(X86 *c) {
    static const struct { uint32_t d1, type; const char *name; } fx[] = {
        {0x13541C20, 0x01, "Constant Force"}, {0x13541C21, 0x02, "Ramp Force"}, {0x13541C22, 0x03, "Square"},
        {0x13541C23, 0x03, "Sine"}, {0x13541C24, 0x03, "Triangle"}, {0x13541C25, 0x03, "Sawtooth Up"},
        {0x13541C26, 0x03, "Sawtooth Down"} };
    uint32_t cb = ARG(1), ref = ARG(2), want = ARG(3) & 0xff;
    if (dev_of(c)->kind == DEV_JOY && ff_on()) {
        uint32_t ei = x86_alloc(296, 16);
        for (unsigned k = 0; k < sizeof fx / sizeof *fx; k++) {
            if (want && want != fx[k].type) continue;
            memset(M + ei, 0, 296);
            wr32(ei, 296);
            Guid g = {fx[k].d1, 0x8E33, 0x11D0, {0x9A, 0xD0, 0x00, 0xA0, 0xC9, 0xA0, 0x6E, 0x35}};
            memcpy(M + ei + 4, &g, 16);
            wr32(ei + 20, fx[k].type);
            wr32(ei + 24, 0x1ff); wr32(ei + 28, 0x1ff);
            snprintf((char *)M + ei + 36, 260, "%s", fx[k].name);
            uint32_t a[2] = { ei, ref };
            if (!x86_callback(c, cb, 2, a)) break;
        }
        x86_free(ei);
    }
    RET(c, 4, DI_OK);
}
static void Dev_GetEffectInfo(X86 *c) { RET(c, 3, DIERR_UNSUPPORTED); }
static void Dev_GetForceFeedbackState(X86 *c) { wr32(ARG(1), 0x10 | 0x400); RET(c, 2, DI_OK); }   /* actuators on, power on */
/* DISFFC_RESET 1, STOPALL 2, PAUSE 4, CONTINUE 8, SETACTUATORSON 0x10, OFF 0x20 */
static void Dev_SendForceFeedbackCommand(X86 *c) {
    uint32_t cmd = ARG(1);
    TRACE("IDirectInputDevice2::SendForceFeedbackCommand %x", cmd);
    if (cmd & 3) for (Eff *e = effects; e; e = e->next) e->playing = 0;
    rumble_update(1);
    RET(c, 2, DI_OK);
}
static void Dev_EnumCreatedEffectObjects(X86 *c) { RET(c, 4, DI_OK); }
static void Dev_Escape(X86 *c) { RET(c, 2, DIERR_UNSUPPORTED); }
static void Dev_Poll(X86 *c) { if (dev_of(c)->kind == DEV_JOY) rumble_update(0); RET(c, 1, DI_OK); }
static void Dev_SendDeviceData(X86 *c) { RET(c, 5, DIERR_UNSUPPORTED); }

static void DirectInputCreateA(X86 *c) {
    TRACE("DirectInputCreateA version %x", ARG(1));
    wr32(ARG(2), com_new(vt_di, 0, NULL));
    RET(c, 4, DI_OK);
}

#define M_(n, f) {n, f}
static const ComMethod di_methods[] = {
    M_("IDirectInput::QueryInterface", DI_QueryInterface), M_("IDirectInput::AddRef", com_AddRef),
    M_("IDirectInput::Release", com_Release), M_("IDirectInput::CreateDevice", DI_CreateDevice),
    M_("IDirectInput::EnumDevices", DI_EnumDevices), M_("IDirectInput::GetDeviceStatus", DI_GetDeviceStatus),
    M_("IDirectInput::RunControlPanel", DI_RunControlPanel), M_("IDirectInput::Initialize", DI_Initialize),
};
static const ComMethod dev_methods[] = {
    M_("IDirectInputDevice::QueryInterface", Dev_QueryInterface), M_("IDirectInputDevice::AddRef", com_AddRef),
    M_("IDirectInputDevice::Release", com_Release), M_("IDirectInputDevice::GetCapabilities", Dev_GetCapabilities),
    M_("IDirectInputDevice::EnumObjects", Dev_EnumObjects), M_("IDirectInputDevice::GetProperty", Dev_GetProperty),
    M_("IDirectInputDevice::SetProperty", Dev_SetProperty), M_("IDirectInputDevice::Acquire", Dev_Acquire),
    M_("IDirectInputDevice::Unacquire", Dev_Unacquire), M_("IDirectInputDevice::GetDeviceState", Dev_GetDeviceState),
    M_("IDirectInputDevice::GetDeviceData", Dev_GetDeviceData), M_("IDirectInputDevice::SetDataFormat", Dev_SetDataFormat),
    M_("IDirectInputDevice::SetEventNotification", Dev_SetEventNotification),
    M_("IDirectInputDevice::SetCooperativeLevel", Dev_SetCooperativeLevel),
    M_("IDirectInputDevice::GetObjectInfo", Dev_GetObjectInfo), M_("IDirectInputDevice::GetDeviceInfo", Dev_GetDeviceInfo),
    M_("IDirectInputDevice::RunControlPanel", Dev_RunControlPanel), M_("IDirectInputDevice::Initialize", Dev_Initialize),
    M_("IDirectInputDevice2::CreateEffect", Dev_CreateEffect), M_("IDirectInputDevice2::EnumEffects", Dev_EnumEffects),
    M_("IDirectInputDevice2::GetEffectInfo", Dev_GetEffectInfo),
    M_("IDirectInputDevice2::GetForceFeedbackState", Dev_GetForceFeedbackState),
    M_("IDirectInputDevice2::SendForceFeedbackCommand", Dev_SendForceFeedbackCommand),
    M_("IDirectInputDevice2::EnumCreatedEffectObjects", Dev_EnumCreatedEffectObjects),
    M_("IDirectInputDevice2::Escape", Dev_Escape), M_("IDirectInputDevice2::Poll", Dev_Poll),
    M_("IDirectInputDevice2::SendDeviceData", Dev_SendDeviceData),
};

static const ComMethod eff_methods[] = {
    M_("IDirectInputEffect::QueryInterface", Eff_QueryInterface), M_("IDirectInputEffect::AddRef", com_AddRef),
    M_("IDirectInputEffect::Release", Eff_Release), M_("IDirectInputEffect::Initialize", Eff_Initialize),
    M_("IDirectInputEffect::GetEffectGuid", Eff_GetEffectGuid), M_("IDirectInputEffect::GetParameters", Eff_GetParameters),
    M_("IDirectInputEffect::SetParameters", Eff_SetParameters), M_("IDirectInputEffect::Start", Eff_Start),
    M_("IDirectInputEffect::Stop", Eff_Stop), M_("IDirectInputEffect::GetEffectStatus", Eff_GetEffectStatus),
    M_("IDirectInputEffect::Download", Eff_Download), M_("IDirectInputEffect::Unload", Eff_Unload),
    M_("IDirectInputEffect::Escape", Eff_Escape),
};

static const Win32Export exports[] = { {"dinput.dll!DirectInputCreateA", DirectInputCreateA}, {NULL, NULL} };

void win32_init_dinput(void) {
    vt_di = com_vtable(di_methods, sizeof di_methods / sizeof *di_methods);
    vt_dev = com_vtable(dev_methods, sizeof dev_methods / sizeof *dev_methods);
    vt_eff = com_vtable(eff_methods, sizeof eff_methods / sizeof *eff_methods);
    win32_register(exports);
}
