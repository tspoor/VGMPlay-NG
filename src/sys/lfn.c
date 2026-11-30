/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* lfn.c - see lfn.h */
#include <string.h>
#include <dpmi.h>
#include <go32.h>
#include <sys/movedata.h>
#include <fcntl.h>
#include "sys/lfn.h"

static char current_drive(void)
{
    __dpmi_regs r;
    memset(&r, 0, sizeof(r));
    r.h.ah = 0x19;
    __dpmi_int(0x21, &r);
    return (char)('A' + r.h.al);
}

void lfn_query(char drive, lfn_info_t *li)
{
    __dpmi_regs r;
    char root[4];
    unsigned long tb = __tb;                   /* conventional-memory transfer buffer */

    memset(li, 0, sizeof(*li));
    if (!drive)
        drive = current_drive();
    root[0] = drive; root[1] = ':'; root[2] = '\\'; root[3] = '\0';
    li->libc_lfn = _use_lfn(root);

    dosmemput(root, sizeof(root), tb);
    memset(&r, 0, sizeof(r));
    r.x.ax = 0x71A0;
    r.x.ds = (unsigned short)(tb >> 4);
    r.x.dx = (unsigned short)(tb & 0x0F);
    r.x.es = (unsigned short)(tb >> 4);
    r.x.di = (unsigned short)((tb & 0x0F) + 16);
    r.x.cx = sizeof(li->fs_name);
    r.x.flags = 0x0001;                        /* CF set: unsupported calls leave it set */
    __dpmi_int(0x21, &r);
    if ((r.x.flags & 0x0001) || r.x.ax == 0x7100)
        return;
    li->available = 1;
    li->fs_flags = r.x.bx;
    li->max_name = r.x.cx;
    li->max_path = r.x.dx;
    dosmemget(tb + 16, sizeof(li->fs_name), li->fs_name);
    li->fs_name[sizeof(li->fs_name) - 1] = '\0';
}

int lfn_short_path(const char *in, char *out, size_t n)
{
    __dpmi_regs r;
    unsigned long tb = __tb;
    char buf[264];
    size_t l = strlen(in), i;

    if (l >= 260 || n < 2)
        return -1;
    for (i = 0; i <= l; i++)
        buf[i] = in[i] == '/' ? '\\' : in[i];
    dosmemput(buf, l + 1, tb);
    memset(&r, 0, sizeof(r));
    r.x.ax = 0x7160;
    r.x.cx = 0x8001;                           /* CL=1: short path, CH=80h: no SUBST expansion */
    r.x.ds = (unsigned short)(tb >> 4);
    r.x.si = (unsigned short)(tb & 0x0F);
    r.x.es = (unsigned short)(tb >> 4);
    r.x.di = (unsigned short)((tb & 0x0F) + 264);
    r.x.flags = 0x0001;
    __dpmi_int(0x21, &r);
    if ((r.x.flags & 0x0001) || r.x.ax == 0x7100)
        return -1;
    dosmemget(tb + 264, sizeof(buf), buf);
    buf[sizeof(buf) - 1] = '\0';
    if (strlen(buf) >= n)
        return -1;
    strcpy(out, buf);
    return 0;
}
