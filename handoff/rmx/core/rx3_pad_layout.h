/* SPDX-License-Identifier: MPL-2.0 */
/* Which of the row's controls an x lands on, and where in it. Integer arithmetic only, unsigned divisions (no
 * __aeabi_idiv). Include after rx3_core.h. */
#ifndef RX3_PAD_LAYOUT_H
#define RX3_PAD_LAYOUT_H

/* Each deck's half of the strip is a 640 px window; its top is at y 495 of the player's 1280x800 screen. */
#define RX3_PAD_DECK_STRIDE   640
#define RX3_PAD_TOUCH_TOP     (495 + RX3_PAD_BRUSH_TOP)
#define RX3_PAD_TOUCH_BOTTOM  (495 + RX3_PAD_BRUSH_BOTTOM)

#define RX3_PAD_CELL_MAX 8

/* The cell under x, or -1 for a gap. */
static int rx3_pad_hit(const struct rx3_pad_cell *cells, int count, int x)
{
    for (int i = 0; i < count; i++)
        if (x >= cells[i].x1 && x <= cells[i].x2) return i;
    return -1;
}

/* x inside a cell as 0..max, rounded to nearest. */
static int rx3_pad_slider_value(struct rx3_pad_cell cell, int x, int max)
{
    int width = cell.x2 - cell.x1 + 1;
    if (max <= 0 || width <= 1 || x <= cell.x1) return 0;
    if (x >= cell.x2) return max;
    unsigned int travel = (unsigned int)(width - 1);
    return (int)(((unsigned int)(x - cell.x1) * (unsigned int)max + travel / 2u) / travel);
}

#endif
