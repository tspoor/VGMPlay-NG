/* pit.c - see pit.h */
#include "sys/io.h"
#include "sys/pit.h"

#define PIT_CH0   0x40
#define PIT_CMD   0x43

static int pit_mode2;

static void pit_program_ch0(uint8_t mode_bits)
{
    uint32_t f = irq_save();
    io_out8(PIT_CMD, (uint8_t)(0x30 | mode_bits));  /* ch0, lo/hi, mode, binary */
    io_out8(PIT_CH0, 0x00);                         /* count 0 = 65536 */
    io_out8(PIT_CH0, 0x00);
    irq_restore(f);
}

void pit_init(void)
{
    if (pit_mode2)
        return;
    pit_program_ch0(0x04);          /* mode 2 */
    pit_mode2 = 1;
}

void pit_restore(void)
{
    if (!pit_mode2)
        return;
    pit_program_ch0(0x06);          /* mode 3, BIOS default */
    pit_mode2 = 0;
}

int pit_active(void)
{
    return pit_mode2;
}

int pit_ch0_mode(void)
{
    uint8_t st;
    uint32_t f = irq_save();
    io_out8(PIT_CMD, 0xE2);         /* read-back: status only (count not latched), ch0 */
    st = io_in8(PIT_CH0);
    irq_restore(f);
    return (st >> 1) & 0x07;        /* modes 6 and 7 are aliases of 2 and 3 */
}

uint16_t pit_read(void)
{
    uint8_t lo, hi;
    uint32_t f = irq_save();
    io_out8(PIT_CMD, 0x00);         /* counter latch command, ch0 */
    lo = io_in8(PIT_CH0);
    hi = io_in8(PIT_CH0);
    irq_restore(f);
    return (uint16_t)(lo | (hi << 8));
}

void pit_delay(uint32_t clocks)
{
    uint16_t last = pit_read();
    uint32_t acc = 0;

    while (acc < clocks) {
        uint16_t now = pit_read();
        acc += pit_elapsed(last, now);
        last = now;
    }
}
