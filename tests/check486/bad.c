/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * bad.c - negative test for tools/check486.sh.
 * Contains instructions that do not exist on a 486. The checker MUST reject it,
 * in both gate A (assembly) and gate B (EXE sweep). Never run this program.
 */
int pick(int a, int b, int c)
{
    __asm__ __volatile__("cmovl %1, %0" : "+r"(a) : "r"(b));
    __asm__ __volatile__("rdtsc" : : : "eax", "edx");
    __asm__ __volatile__("nopl 0(%eax)");
    __asm__ __volatile__("emms");
    return a + c;
}

int main(void)
{
    return pick(1, 2, 3);
}
