// SPDX-License-Identifier: GPL-3.0-only
// Test-only host. Fails the real Blood main on any unexpected native call.
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int stage,height=92,opened,paints,switches,refreshes,active_rate,deny_focus,deny_thumb,deny_begin,begin_failed;
static uint64_t clock_ms,thumb_active;
static int expected_row=-1,drew_failure,drew_unavailable,drew_windows,saw_expand,saw_collapse,saw_calm;
static int icon_max[8],icon_min[8],thumb_calls,thumb_updates,thumb_ends,regions,preview_keep;
static void need(int ok,const char *msg){if(!ok){fprintf(stderr,"test_host stage %d: %s\n",stage,msg);exit(99);}}
int sb_open(void){opened=1;deny_focus=getenv("SB_TEST_DENY")!=NULL;deny_thumb=getenv("SB_TEST_THUMB_DENY")!=NULL;deny_begin=getenv("SB_TEST_BEGIN_DENY")!=NULL;for(int i=0;i<8;++i)icon_min[i]=999;return 1;}
void sb_close(void){
    need(opened,"open/close pairing"); need(stage==36,"entire script reached");
    need(switches==2,"two explicit app activations");
    need(saw_expand&&saw_collapse&&saw_calm&&drew_windows,"interactive state transitions");
    need(!deny_focus||drew_failure,"denied focus status visible");
    need(!deny_thumb||drew_unavailable,"denied DWM fallback visible");
    need(!deny_begin||begin_failed,"begin failure exercised");
    need(deny_thumb?thumb_updates==0:thumb_updates>=2,"thumbnail updates or no update when denied");
    need(!thumb_active&&regions>=5&&preview_keep,"thumbnail lifecycle and island shapes");
    need(icon_min[0]==28&&icon_max[0]>28&&icon_max[1]>28,"actual Blood magnifying icons");
    need(refreshes>=2&&paints>=10&&active_rate,"real render and animation calls");
    printf("PASS actual Blood main: 36 events; %d frames; %d refreshes; %d icon sizes (max:%d,%d); %d preview opens; %d DWM geometry updates; %d unregisters; %d region updates; %d explicit selections; focus denial=%d; thumbnail denial=%d\n",paints,refreshes,2,icon_max[0],icon_max[1],thumb_calls,thumb_updates,thumb_ends,regions,switches,deny_focus,deny_thumb);
    opened=0;
}
int sb_wait(int32_t *e,size_t n){
    need(n>=5&&opened,"event capacity/open");
    const int pill=606,motion=728,app0=299,app1=361;
    e[0]=1;e[1]=e[2]=0;e[3]=960;e[4]=height;
    switch(stage++){
        case 0: e[0]=2;e[1]=app0;e[2]=40;break;
        case 1: clock_ms+=80;break;
        case 2: need(height>140,"hover expanded");e[0]=2;e[1]=app1;e[2]=height-35;break;
        case 3: if(begin_failed)need(!thumb_active,"failed begin immediately unregisters");clock_ms+=500;break;
        case 4: need(height>400,"preview expanded");e[0]=2;e[1]=200;e[2]=100;break;
        case 5: preview_keep=height>400; e[0]=6;e[1]=200;e[2]=100;expected_row=1;break;
        case 6: e[0]=3;e[1]=200;e[2]=100;break;
        case 7: if(deny_focus){e[0]=2;e[1]=-1;e[2]=-1;}else{need(!thumb_active,"success immediately unregisters without focus event");clock_ms+=80;}break;
        case 8: clock_ms+=700;break;
        case 9: need(height==92&&!thumb_active,"preview dismissed and unregistered");e[0]=3;e[1]=pill;e[2]=40;break;
        case 10: need(height==92,"stray release ignored");e[0]=6;e[1]=pill;e[2]=40;break;
        case 11: e[0]=2;e[1]=10;e[2]=10;break;
        case 12: e[0]=3;e[1]=pill;e[2]=40;break;
        case 13: need(height==92,"drag canceled");e[0]=2;e[1]=pill;e[2]=40;break;
        case 14: e[0]=6;e[1]=pill;e[2]=40;break;
        case 15: e[0]=3;e[1]=pill;e[2]=40;break;
        case 16: clock_ms+=500;break;
        case 17: need(height>400,"window list expanded");e[0]=6;e[1]=520;e[2]=91;break;
        case 18: clock_ms+=1100;break;
        case 19: e[0]=3;e[1]=520;e[2]=91;break;
        case 20: need(switches==1,"snapshot refresh canceled stale click");e[0]=6;e[1]=200;e[2]=91;expected_row=0;break;
        case 21: e[0]=3;e[1]=200;e[2]=91;break;
        case 22: e[0]=6;e[1]=motion;e[2]=height-35;break;
        case 23: e[0]=3;e[1]=motion;e[2]=height-35;break;
        case 24: e[0]=6;e[1]=pill;e[2]=height-35;break;
        case 25: e[0]=3;e[1]=pill;e[2]=height-35;break;
        case 26: e[0]=height>92?6:3;e[1]=pill;e[2]=height-35;break;
        case 27: e[0]=3;e[1]=pill;e[2]=height-35;break;
        case 28: need(height==92,"calm mode snaps closed");clock_ms+=1000;break;
        case 29: e[0]=2;e[1]=app0;e[2]=40;break;
        case 30: need(height>400,"calm hover snap");e[0]=2;e[1]=-1;e[2]=-1;break;
        case 31: need(height==92&&!thumb_active,"pointer leave snaps and unregisters");e[0]=6;e[1]=app1;e[2]=40;break;
        case 32: e[0]=7;break;
        case 33: e[0]=3;e[1]=app1;e[2]=40;break;
        case 34: need(switches==2,"focus loss canceled app click");clock_ms+=1000;break;
        case 35: e[0]=4;e[1]=27;break;
        default: need(0,"unexpected wait");
    }
    return 1;
}
uint64_t sb_now(void){return clock_ms;}
int sb_reduced(void){return 0;}
void sb_rate(int active){if(active)active_rate=1;}
void sb_resize(int h){need(h>=92&&h<=448,"height bounded");height=h;if(h>400)saw_expand=1;if(saw_expand&&h==92)saw_collapse=1;}
int sb_begin(int32_t *o,size_t n,uint32_t color){(void)color;need(n>=2,"dimensions");if(deny_begin&&!begin_failed&&stage==3){begin_failed=1;return 0;}o[0]=960;o[1]=height;return 1;}
void sb_round(int x,int y,int w,int h,int radius,uint32_t fill,uint32_t edge){(void)radius;(void)fill;(void)edge;need(x>=0&&y>=0&&w>0&&h>0&&x+w<=960&&y+h<=height,"paint within client");}
void sb_surface(int x,int y,int w,int h,int radius,uint32_t top,uint32_t bottom,uint32_t edge){(void)bottom;sb_round(x,y,w,h,radius,top,edge);}
void sb_text(int x,int y,int w,int h,int px,int weight,uint32_t color,const uint8_t *s,size_t n){
    (void)x;(void)y;(void)w;(void)h;(void)px;(void)weight;(void)color;need(n>0&&n<1024,"bounded text");
    if(n==4&&!memcmp(s,"Calm",4))saw_calm=1;
    if(n==12&&!memcmp(s,"OPEN WINDOWS",12))drew_windows=1;
    if(n==12&&!memcmp(s,"Focus denied",12))drew_failure=1;
    if(n==19&&!memcmp(s,"Preview unavailable",19))drew_unavailable=1;
}
void sb_text_center(int x,int y,int w,int h,int px,int weight,uint32_t color,const uint8_t *s,size_t n){
    need(w>0&&h>0,"centered label has positive geometry");sb_text(x,y,w,h,px,weight,color,s,n);
}
void sb_present(void){paints++;}
uint64_t sb_refresh(void){refreshes++;need(!thumb_active,"no reordering live thumbnail snapshot");return 4;}
uint64_t sb_title(uint64_t i,uint8_t *s,size_t n){const char *names[]={"Editor","Browser","Terminal","Files"};need(i<4,"title within snapshot");size_t k=strlen(names[i]);need(n>=k,"title capacity");memcpy(s,names[i],k);return k;}
int sb_switch(uint64_t i){need(i==(uint64_t)expected_row,"correct window selected");switches++;return !deny_focus;}
uint64_t sb_clock(uint8_t *s,size_t n){need(n>=5,"clock buffer");memcpy(s,"22:39",5);return 5;}
int sb_battery(void){return 74;}
int sb_icon(uint64_t index,int x,int y,int w,int h){
    need(index<4&&x>=0&&y>=0&&w==h&&w>=1&&x+w<=960&&y+h<=height,"icon bounds");
    if(w>icon_max[index])icon_max[index]=w;
    if(w<icon_min[index])icon_min[index]=w;
    return 1;
}
int sb_thumb_open(uint64_t index,int32_t *size,size_t n){
    need(index<4&&n>=2,"thumbnail selected index");
    if(deny_thumb){thumb_calls++;return 0;}
    if(thumb_active!=index+1){if(thumb_active)thumb_ends++;thumb_calls++;thumb_active=index+1;}
    size[0]=1920;size[1]=1080;return 1;
}
int sb_thumb_move(int x,int y,int w,int h){
    need(thumb_active>0&&x>=0&&y>=0&&w>0&&h>0&&x+w<=960&&y+h<=height,"thumbnail bounds");
    int aspect_error=w*1080-h*1920; if(aspect_error<0)aspect_error=-aspect_error;
    need(aspect_error<=1920,"thumbnail aspect preserved");
    thumb_updates++;return 1;
}
void sb_thumb_end(void){if(thumb_active){thumb_ends++;thumb_active=0;}}
int sb_shape(const int32_t *boxes,size_t n){
    need(n==15||n==20||n==25,"three dock islands plus optional list or preview/bridge");
    const size_t d=10;
    need(boxes[0]+boxes[2]<=boxes[5]&&boxes[5]+boxes[7]<=boxes[d],"disjoint capsule groups");
    need(boxes[d]<=606&&boxes[d]+boxes[d+2]>728,"shared controls contain existing hit locations");
    for(size_t i=0;i<n;i+=5)need(boxes[i]>=0&&boxes[i+1]>=0&&boxes[i+2]>0&&boxes[i+3]>0&&boxes[i]+boxes[i+2]<=960&&boxes[i+1]+boxes[i+3]<=height,"shape bounds");
    regions++;return 1;
}
