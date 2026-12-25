/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef SB_DPI_MATH_H
#define SB_DPI_MATH_H
unsigned sb_dpi_safe(unsigned dpi);
int sb_px(int dip, unsigned dpi);
int sb_dip_size(int px, unsigned dpi);
int sb_dip_point(int px, unsigned dpi);
#endif
