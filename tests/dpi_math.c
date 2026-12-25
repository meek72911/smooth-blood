/* SPDX-License-Identifier: GPL-3.0-only */
#include "../platform/dpi_math.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    const unsigned dpis[]={96,120,144,168,192,240,288,384,768};
    unsigned long checks=0;
    for(unsigned i=0;i<sizeof(dpis)/sizeof(*dpis);++i) {
        unsigned d=dpis[i];
        for(int dip=0;dip<2048;++dip) {
            int first=sb_px(dip,d),end=sb_px(dip+1,d);
            assert(end>first);
            for(int px=first;px<end;++px) {assert(sb_dip_point(px,d)==dip);++checks;}
            assert(sb_px(sb_dip_size(end,d),d)<=end);++checks;
        }
        assert(sb_dip_point(-1,d)==-1);
        assert(sb_px(54,d)==(54*(int)d)/96);
    }
    assert(sb_dpi_safe(0)==96&&sb_dpi_safe(999)==96);
    printf("DPI coordinate checks: %lu passed (9 scales)\n",checks);
}
