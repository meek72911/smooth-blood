/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdint.h>
/* Scale DIP edges, not widths, so adjacent physical rectangles meet exactly. */
unsigned sb_dpi_safe(unsigned dpi) { return dpi >= 96 && dpi <= 768 ? dpi : 96; }
int sb_px(int dip, unsigned dpi) { return (int)((int64_t)dip * sb_dpi_safe(dpi) / 96); }
int sb_dip_size(int px, unsigned dpi) { return (int)((int64_t)px * 96 / sb_dpi_safe(dpi)); }
/* Inverse of the floor-scaled edges: a physical pixel belongs to the original DIP cell. */
int sb_dip_point(int px, unsigned dpi) {
    return px < 0 ? -1 : (int)((((int64_t)px + 1) * 96 - 1) / sb_dpi_safe(dpi));
}
