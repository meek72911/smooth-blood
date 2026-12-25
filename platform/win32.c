// SPDX-License-Identifier: GPL-3.0-only
// Narrow Windows host: only this application's window, drawing and explicit app switch.
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#define D2D_USE_C_DEFINITIONS
#include <d2d1.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <wchar.h>
// Declared here so Blood's native source staging needs no additional include path.
unsigned sb_dpi_safe(unsigned dpi);
int sb_px(int dip, unsigned dpi);
int sb_dip_size(int px, unsigned dpi);
int sb_dip_point(int px, unsigned dpi);

static HWND win, windows[8];
static HICON icons[8];
static HTHUMBNAIL thumb;
static uint64_t thumb_index;
static SIZE thumb_size;
static RECT thumb_destination;
static int32_t shape_cache[40];
static size_t shape_count;
void sb_thumb_end(void);
static void clear_icons(void) {
    for(unsigned i=0;i<8;++i) if(icons[i]) { DestroyIcon(icons[i]); icons[i]=NULL; }
}
static DWORD pids[8], tids[8];
static WCHAR titles[8][256];
static int title_lens[8];
static unsigned count;
static HDC frame;
static HBITMAP bitmap, previous;
static int fw, fh, capw, caph, running, kind, mx, my, focus_lost;
// Geometry resource budget: reserve the normal expanded surface once, but cap at 64 MiB.
#define MAX_BACKBUFFER_PIXELS (16u*1024u*1024u)
#define FONT_CACHE_SIZE 24
static struct { int px, weight; HFONT font; } font_cache[FONT_CACHE_SIZE];
static HBRUSH background_brush;
static uint32_t background_color;
static UINT interval = 1000;
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
static HANDLE frame_timer;
static int high_timer_active;
static unsigned high_timer_ticks;
static LARGE_INTEGER monotonic_start,monotonic_freq;
static uint64_t monotonic_last;
static int monotonic_qpc;
static UINT dpi = 96;
static int requested_height = 92, geometry_pending, setting_geometry;
static DPI_AWARENESS_CONTEXT previous_dpi_context;
static DWORD qa_fixture_pid;
static int qa_force_animation,qa_force_gdi;
static LARGE_INTEGER qa_start,qa_freq,qa_last_active_present;
// Explicit, isolated QA mode limits discovery to the synthetic fixture process.
// Nothing is logged in normal use, and no window titles are ever logged.
static int qa_setup(void) {
    WCHAR digits[16]; DWORD n=GetEnvironmentVariableW(L"SB_QA_FIXTURE_PID",digits,16);
    if(!n) return 1;
    // QA opt-in is a CI test contract, not an OS security boundary. Fail closed
    // for ordinary desktop invocations supplying synthetic-test variables.
    WCHAR ci[8]; DWORD ci_n=GetEnvironmentVariableW(L"GITHUB_ACTIONS",ci,8);
    if(ci_n!=4||wcscmp(ci,L"true")!=0||n>=16) return 0;
    uint64_t v=0;
    for(DWORD i=0;i<n;++i) { if(digits[i]<L'0'||digits[i]>L'9') return 0; v=v*10+(digits[i]-L'0'); if(v>UINT32_MAX) return 0; }
    if(!v) return 0;
    qa_fixture_pid=(DWORD)v;
    WCHAR force[2]; qa_force_animation=GetEnvironmentVariableW(L"SB_QA_FORCE_ANIMATION",force,2)==1&&force[0]==L'1';
    qa_force_gdi=GetEnvironmentVariableW(L"SB_QA_FORCE_GDI",force,2)==1&&force[0]==L'1';
    return QueryPerformanceFrequency(&qa_freq)&&qa_freq.QuadPart>0;
}
static void qa_note(const char *tag,unsigned value) {
    if(qa_fixture_pid) { printf("SB_QA %s %u\n",tag,value); fflush(stdout); }
}
// Cached native Direct2D material tiles. Opaque, per-primitive antialiasing,
// not a DWM acrylic/backdrop claim. GDI keeps its independent fallback and
// remains the text, icon, present and live-thumbnail compatible host.
#define MATERIAL_SLOTS 8u
#define MATERIAL_MAX_PIXELS (512u*1024u) // <=2MiB/tile, <=16MiB cache total at 32bpp
static struct MaterialTile {
    HDC dc; HBITMAP bitmap,previous;
    int w,h,radius;uint32_t top,bottom,edge,bg;uint64_t age;
} material_tiles[MATERIAL_SLOTS];
static ID2D1Factory *material_factory;
static uint64_t material_age;
static int material_disabled;
static void release_com(void *p) { if(p) { IUnknown *u=(IUnknown*)p;u->lpVtbl->Release(u); } }
static void release_material(struct MaterialTile *t) {
    if(t->dc){if(t->previous&&t->previous!=HGDI_ERROR)SelectObject(t->dc,t->previous);DeleteDC(t->dc);}
    if(t->bitmap)DeleteObject(t->bitmap);
    memset(t,0,sizeof(*t));
}
static void discard_materials(void) {
    for(unsigned i=0;i<MATERIAL_SLOTS;++i)release_material(&material_tiles[i]);
    release_com(material_factory);material_factory=NULL;material_disabled=0;material_age=0;
}
static D2D1_COLOR_F material_color(uint32_t v) {
    D2D1_COLOR_F c={(float)(v&255)/255.0f,(float)((v>>8)&255)/255.0f,(float)((v>>16)&255)/255.0f,1.0f};return c;
}
static int paint_material(struct MaterialTile *tile) {
    // Native DCRenderTarget uses an owned compatible bitmap, never screen capture.
    // A temporary render target is released before the bitmap can be evicted.
    static const IID iid_factory={0x06152247,0x6f50,0x465a,{0x92,0x45,0x11,0x8b,0xfd,0x3b,0x60,0x07}};
    if(!material_factory&&FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,&iid_factory,NULL,(void**)&material_factory)))return 0;
    if(!material_factory)return 0;
    ID2D1DCRenderTarget *target=NULL;ID2D1GradientStopCollection *stops=NULL;
    ID2D1LinearGradientBrush *gradient=NULL;ID2D1SolidColorBrush *outline=NULL;
    D2D1_RENDER_TARGET_PROPERTIES props={D2D1_RENDER_TARGET_TYPE_SOFTWARE,{DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE},96.0f,96.0f,D2D1_RENDER_TARGET_USAGE_NONE,D2D1_FEATURE_LEVEL_DEFAULT};
    HRESULT hr=material_factory->lpVtbl->CreateDCRenderTarget(material_factory,&props,&target);
    if(FAILED(hr)||!target)goto done;
    ID2D1RenderTarget *rt=(ID2D1RenderTarget*)target;
    RECT bounds={0,0,tile->w,tile->h};
    hr=target->lpVtbl->BindDC(target,tile->dc,&bounds);if(FAILED(hr))goto done;
    D2D1_GRADIENT_STOP gs[2]={{0.0f,material_color(tile->top)},{1.0f,material_color(tile->bottom)}};
    hr=rt->lpVtbl->CreateGradientStopCollection(rt,gs,2,D2D1_GAMMA_2_2,D2D1_EXTEND_MODE_CLAMP,&stops);if(FAILED(hr)||!stops)goto done;
    D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES gp={{0.0f,0.0f},{0.0f,(float)tile->h}};
    hr=rt->lpVtbl->CreateLinearGradientBrush(rt,&gp,NULL,stops,&gradient);if(FAILED(hr)||!gradient)goto done;
    D2D1_COLOR_F border=material_color(tile->edge),bg=material_color(tile->bg);
    hr=rt->lpVtbl->CreateSolidColorBrush(rt,&border,NULL,&outline);if(FAILED(hr)||!outline)goto done;
    float rad=(float)tile->radius*0.5f,max=(float)(tile->w<tile->h?tile->w:tile->h)*0.5f;
    if(rad>max)rad=max;
    D2D1_ROUNDED_RECT rr={{0.5f,0.5f,(float)tile->w-0.5f,(float)tile->h-0.5f},rad,rad};
    rt->lpVtbl->SetAntialiasMode(rt,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    rt->lpVtbl->BeginDraw(rt);rt->lpVtbl->Clear(rt,&bg);
    rt->lpVtbl->FillRoundedRectangle(rt,&rr,(ID2D1Brush*)gradient);
    rt->lpVtbl->DrawRoundedRectangle(rt,&rr,(ID2D1Brush*)outline,1.0f,NULL);
    hr=rt->lpVtbl->EndDraw(rt,NULL,NULL);
 done:;
    int ok=SUCCEEDED(hr)&&outline&&gradient&&stops&&target;
    release_com(outline);release_com(gradient);release_com(stops);release_com(target);
    return ok;
}
static int cached_material(RECT r,int radius,uint32_t top,uint32_t bottom,uint32_t edge) {
    int w=r.right-r.left,h=r.bottom-r.top;
    if(qa_force_gdi||material_disabled||w<2||h<2||(uint64_t)w*(uint64_t)h>MATERIAL_MAX_PIXELS)return 0;
    unsigned replace=0;
    for(unsigned i=0;i<MATERIAL_SLOTS;++i) {
        struct MaterialTile *t=&material_tiles[i];
        if(t->dc&&t->w==w&&t->h==h&&t->radius==radius&&t->top==top&&t->bottom==bottom&&t->edge==edge&&t->bg==background_color) {
            t->age=++material_age;
            if(BitBlt(frame,r.left,r.top,w,h,t->dc,0,0,SRCCOPY))return 1;
            release_material(t);material_disabled=1;qa_note("material_d2d_blit_fail",1);return 0;
        }
        if(!t->dc||t->age<material_tiles[replace].age)replace=i;
    }
    struct MaterialTile fresh={0};fresh.w=w;fresh.h=h;fresh.radius=radius;fresh.top=top;fresh.bottom=bottom;fresh.edge=edge;fresh.bg=background_color;
    fresh.dc=CreateCompatibleDC(frame);fresh.bitmap=CreateCompatibleBitmap(frame,w,h);
    if(fresh.dc&&fresh.bitmap)fresh.previous=(HBITMAP)SelectObject(fresh.dc,fresh.bitmap);
    if(!fresh.dc||!fresh.bitmap||!fresh.previous||fresh.previous==HGDI_ERROR||!paint_material(&fresh)) {
        release_material(&fresh);material_disabled=1;qa_note("material_d2d_unavailable",1);return 0;
    }
    fresh.age=++material_age;release_material(&material_tiles[replace]);material_tiles[replace]=fresh;
    qa_note("material_d2d_render",1);
    if(BitBlt(frame,r.left,r.top,w,h,fresh.dc,0,0,SRCCOPY))return 1;
    release_material(&material_tiles[replace]);material_disabled=1;qa_note("material_d2d_blit_fail",1);return 0;
}
void sb_resize(int height);
static int px(int v) { return sb_px(v,dpi); }
static int dip(int v) { return sb_dip_point(v,dpi); }
static RECT physical_rect(int x,int y,int w,int h) {
    RECT r={px(x),px(y),px(x+w),px(y+h)}; return r;
}

static void discard_frame(void) {
    if (frame) { if(previous && previous!=HGDI_ERROR) SelectObject(frame, previous); DeleteDC(frame); frame = NULL; }
    previous = NULL;
    if (bitmap) { DeleteObject(bitmap); bitmap = NULL; }
    fw = fh = capw = caph = 0;
}
static void discard_cached_art(void) {
    for(unsigned i=0;i<FONT_CACHE_SIZE;++i) {
        if(font_cache[i].font) { DeleteObject(font_cache[i].font); font_cache[i].font=NULL; }
    }
    if(background_brush){DeleteObject(background_brush);background_brush=NULL;}
}
static int ensure_frame(int w,int h) {
    if(w<1||h<1||(uint64_t)w*(uint64_t)h>MAX_BACKBUFFER_PIXELS) return 0;
    if(frame&&w<=capw&&h<=caph) { fw=w;fh=h;return 1; }
    int want_h=px(448);if(want_h<h)want_h=h;
    int max_h=(int)(MAX_BACKBUFFER_PIXELS/(unsigned)w);if(want_h>max_h)want_h=max_h;
    HDC dc=GetDC(win);if(!dc)return 0;
    HDC new_dc=CreateCompatibleDC(dc);HBITMAP new_bitmap=CreateCompatibleBitmap(dc,w,want_h);
    ReleaseDC(win,dc);
    if(!new_dc||!new_bitmap) {if(new_dc)DeleteDC(new_dc);if(new_bitmap)DeleteObject(new_bitmap);return 0;}
    HGDIOBJ old=SelectObject(new_dc,new_bitmap);
    if(!old||old==HGDI_ERROR){DeleteDC(new_dc);DeleteObject(new_bitmap);return 0;}
    discard_frame();frame=new_dc;bitmap=new_bitmap;previous=(HBITMAP)old;
    fw=w;fh=h;capw=w;caph=want_h;
    qa_note("backbuffer_alloc",1);
    return 1;
}
static HFONT get_font(int physical_px,int weight,int *transient) {
    int free_slot=-1;
    for(unsigned i=0;i<FONT_CACHE_SIZE;++i) {
        if(font_cache[i].font&&font_cache[i].px==physical_px&&font_cache[i].weight==weight)return font_cache[i].font;
        if(!font_cache[i].font&&free_slot<0)free_slot=(int)i;
    }
    HFONT font=CreateFontW(-physical_px,0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    if(!font)return NULL;
    qa_note("font_alloc",1);
    if(free_slot>=0) {font_cache[free_slot].px=physical_px;font_cache[free_slot].weight=weight;font_cache[free_slot].font=font;}
    else *transient=1;
    return font;
}
static int copy_frame(HDC dc) {
    return frame && fw && fh && BitBlt(dc,0,0,fw,fh,frame,0,0,SRCCOPY);
}
static LRESULT CALLBACK procedure(HWND h, UINT m, WPARAM p, LPARAM l) {
    switch(m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h,&ps);
            copy_frame(dc);
            EndPaint(h,&ps);
            return 0;
        }
        case WM_PRINT: case WM_PRINTCLIENT:
            copy_frame((HDC)p); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_DPICHANGED: {
            dpi=sb_dpi_safe(HIWORD(p)); shape_count=0;
            const RECT *r=(const RECT *)l;
            if(r) { setting_geometry=1; SetWindowPos(h,NULL,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE); setting_geometry=0; }
            geometry_pending=1; kind=5; return 0;
        }
        case WM_DISPLAYCHANGE: case WM_SETTINGCHANGE:
            geometry_pending=1; shape_count=0; kind=5; return 0;
        // The sustained CI workload alone uses explicit synthetic events.
        // Its moving preview can receive OS-generated physical cursor moves
        // even when no test action occurs; ignore only in that QA mode.
        // Normal native WM_MOUSEMOVE / WM_MOUSELEAVE behavior is unchanged.
        case WM_APP+41:
            if(!qa_fixture_pid||!qa_force_animation) break;
            mx=dip(GET_X_LPARAM(l));my=dip(GET_Y_LPARAM(l));kind=2;qa_note("qa_hover",1);return 0;
        case WM_APP+42:
            if(!qa_fixture_pid||!qa_force_animation) break;
            mx=my=-1;kind=2;qa_note("qa_leave",1);return 0;
        case WM_MOUSEMOVE: {
            if(qa_fixture_pid&&qa_force_animation) {qa_note("mouse_move_ignored",1);return 0;}
            mx = dip(GET_X_LPARAM(l)); my = dip(GET_Y_LPARAM(l));
            qa_note("mouse_move",1);
            TRACKMOUSEEVENT t = {sizeof(t),TME_LEAVE,h,0};
            if(!qa_fixture_pid) TrackMouseEvent(&t); // isolated QA sends explicit leave; normal tracking unchanged
            kind = 2; return 0;
        }
        case WM_MOUSELEAVE: if(qa_fixture_pid&&qa_force_animation)return 0; mx = my = -1; kind = 2; qa_note("mouse_leave",1); return 0;
        case WM_LBUTTONDOWN: mx = dip(GET_X_LPARAM(l)); my = dip(GET_Y_LPARAM(l)); kind = 6; return 0;
        case WM_KILLFOCUS: focus_lost = 1; kind = 7; return 0;
        case WM_LBUTTONUP: mx = dip(GET_X_LPARAM(l)); my = dip(GET_Y_LPARAM(l)); kind = 3; return 0;
        case WM_KEYDOWN: mx = (int)p; kind = 4; return 0;
        case WM_TIMER: if(!high_timer_active)kind = 1; return 0;
        case WM_MOVE: if(!setting_geometry) {geometry_pending=1;kind=5;qa_note("external_move",1);} return 0;
        case WM_SIZE: shape_count=0; if(!setting_geometry) {kind = 5;qa_note("external_size",1);} return 0;
        case WM_CLOSE: DestroyWindow(h); return 0;
        case WM_DESTROY: running = 0; PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h,m,p,l);
}

static RECT work_area(void) {
    POINT pt = {0,0};
    GetCursorPos(&pt);
    HMONITOR mon = win ? MonitorFromWindow(win,MONITOR_DEFAULTTONEAREST)
                       : MonitorFromPoint(pt,MONITOR_DEFAULTTONEAREST);
    MONITORINFO info = {sizeof(info)};
    if (GetMonitorInfoW(mon,&info)) return info.rcWork;
    RECT r = {0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)};
    return r;
}
static void geometry(int h, int *x, int *y, int *w, int *height) {
    RECT r = work_area();
    int available = r.right-r.left, tall = r.bottom-r.top;
    *w = available > px(992) ? px(960) : (available > px(32) ? available-px(32) : available);
    *height = px(h) < tall-px(24) ? px(h) : tall-px(24);
    if (*height < 1) *height = 1;
    *x = r.left+(available-*w)/2;
    *y = r.bottom-*height-(tall>px(32)?px(12):0);
    if (*y < r.top) *y = r.top;
}
int sb_open(void) {
    if(!qa_setup()) return 0;
    // Set thread awareness before any app window is created. Restore on close.
    previous_dpi_context=SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    dpi=sb_dpi_safe(GetDpiForSystem());
    WNDCLASSW cls = {0};
    cls.lpfnWndProc = procedure; cls.hInstance = GetModuleHandleW(NULL);
    cls.hCursor = LoadCursorW(NULL,IDC_ARROW); cls.lpszClassName = L"SmoothBloodPreview";
    if (!RegisterClassW(&cls)) { if(previous_dpi_context) SetThreadDpiAwarenessContext(previous_dpi_context); return 0; }
    int x,y,w,h; geometry(92,&x,&y,&w,&h);
    if (w < px(320) || h < px(92)) { if(previous_dpi_context) SetThreadDpiAwarenessContext(previous_dpi_context); return 0; }
    win = CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST,L"SmoothBloodPreview",
        L"Smooth Blood - safe preview",WS_POPUP,x,y,w,h,NULL,NULL,cls.hInstance,NULL);
    if (!win) { if(previous_dpi_context) SetThreadDpiAwarenessContext(previous_dpi_context); return 0; }
    dpi=sb_dpi_safe(GetDpiForWindow(win));
    sb_resize(requested_height);
    running = 1;
    if(!SetTimer(win,1,interval,NULL)) { DestroyWindow(win); win=NULL; if(previous_dpi_context) SetThreadDpiAwarenessContext(previous_dpi_context); return 0; }
    // A per-process high-resolution synchronization timer is enabled only
    // while Blood reports active motion. Idle remains normal 1s WM_TIMER.
    frame_timer=CreateWaitableTimerExW(NULL,NULL,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_MODIFY_STATE|SYNCHRONIZE);
    monotonic_qpc=QueryPerformanceFrequency(&monotonic_freq)&&monotonic_freq.QuadPart>0&&QueryPerformanceCounter(&monotonic_start);
    ShowWindow(win,SW_SHOWNOACTIVATE);
    qa_note("high_timer_available",frame_timer?1:0);
    qa_note("dpi",dpi); qa_note("force_animation",qa_force_animation);qa_note("force_gdi",qa_force_gdi);
    return 1;
}
static void stop_high_timer(void) {
    if(high_timer_active) {
        CancelWaitableTimer(frame_timer);high_timer_active=0;
        qa_note("high_timer_ticks",high_timer_ticks);high_timer_ticks=0;
    }
}
void sb_close(void) {
    stop_high_timer();if(frame_timer){CloseHandle(frame_timer);frame_timer=NULL;}
    sb_thumb_end(); clear_icons();
    if (win && IsWindow(win)) DestroyWindow(win);
    discard_materials();discard_frame(); discard_cached_art(); win = NULL; running = 0;
    if(previous_dpi_context) { SetThreadDpiAwarenessContext(previous_dpi_context); previous_dpi_context=NULL; }
}
int sb_wait(int32_t *out, size_t n) {
    if (!running || n < 5) return 0;
    MSG msg;
    while (running && !kind && !focus_lost) {
        if(high_timer_active) {
            // Messages first: never replace the GUI queue with a timer sleep.
            if(!PeekMessageW(&msg,NULL,0,0,PM_REMOVE)) {
                DWORD w=MsgWaitForMultipleObjectsEx(1,&frame_timer,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
                if(w==WAIT_OBJECT_0){++high_timer_ticks;kind=1;continue;}
                if(w==WAIT_OBJECT_0+1)continue;
                // An unavailable/failed timer must not leave the GUI stuck.
                if(!SetTimer(win,1,16,NULL))return 0;
                stop_high_timer();qa_note("timer_backend",0);continue;
            }
            if(msg.message==WM_QUIT)return 0;
        } else {
            int ok=GetMessageW(&msg,NULL,0,0);if(ok<=0)return 0;
        }
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    if (!running) return 0;
    if(geometry_pending) { geometry_pending=0; sb_resize(requested_height); }
    RECT r = {0}; GetClientRect(win,&r);
    out[0]=focus_lost?7:kind; out[1]=mx; out[2]=my; out[3]=sb_dip_size(r.right,dpi); out[4]=sb_dip_size(r.bottom,dpi);
    if(qa_fixture_pid)qa_note("dispatch_kind",(unsigned)out[0]);
    kind=0; focus_lost=0;
    return 1;
}
uint64_t sb_now(void) {
    if(!monotonic_qpc)return GetTickCount64();
    LARGE_INTEGER now;
    if(QueryPerformanceCounter(&now)&&now.QuadPart>=monotonic_start.QuadPart) {
        uint64_t ticks=(uint64_t)(now.QuadPart-monotonic_start.QuadPart), freq=(uint64_t)monotonic_freq.QuadPart;
        uint64_t ms=(ticks/freq)*1000+(ticks%freq)*1000/freq;
        if(ms>=monotonic_last)monotonic_last=ms;
    }
    return monotonic_last;
}
int sb_reduced(void) {
    if(qa_fixture_pid&&qa_force_animation)return 0; // explicit synthetic CI only, never changes OS preference
    BOOL enabled = FALSE;
    return !SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0) || !enabled;
}
void sb_rate(int active) {
    UINT next = active ? 16 : 1000;
    if(next==interval)return;
    if(active&&frame_timer) {
        LARGE_INTEGER due;due.QuadPart=-160000; // relative 16 ms, 100 ns units
        if(SetWaitableTimer(frame_timer,&due,16,NULL,NULL,FALSE)) {
            high_timer_active=1;high_timer_ticks=0;KillTimer(win,1);
            interval=next;qa_last_active_present.QuadPart=0;qa_note("timer_interval",next);qa_note("timer_backend",1);return;
        }
    }
    // Install the conventional timer before canceling active high-res work;
    // if it fails keep the existing timer and retry on the next event.
    if(SetTimer(win,1,next,NULL)) {
        stop_high_timer();interval=next;qa_last_active_present.QuadPart=0;qa_note("timer_interval",next);
        if(active)qa_note("timer_backend",0);
    }
}
void sb_resize(int height) {
    requested_height=height;
    int x,y,w,h; geometry(height,&x,&y,&w,&h);
    RECT r = {0};
    if (GetWindowRect(win,&r) && (r.left!=x||r.top!=y||r.right!=x+w||r.bottom!=y+h)) {
        setting_geometry=1; SetWindowPos(win,NULL,x,y,w,h,SWP_NOZORDER|SWP_NOACTIVATE); setting_geometry=0;
        qa_note("requested_height_px",(unsigned)h); RECT actual={0};if(GetClientRect(win,&actual))qa_note("client_height_px",(unsigned)actual.bottom);
    }
}
int sb_begin(int32_t *out,size_t n,uint32_t color) {
    if (n < 2 || !running) return 0;
    qa_start.QuadPart=0;
    if(qa_fixture_pid) QueryPerformanceCounter(&qa_start);
    RECT r = {0}; if (!GetClientRect(win,&r) || r.right<1 || r.bottom<1) return 0;
    out[0]=sb_dip_size(r.right,dpi); out[1]=sb_dip_size(r.bottom,dpi);
    if(!ensure_frame(r.right,r.bottom))return 0;
    if(!background_brush||background_color!=color) {
        HBRUSH brush=CreateSolidBrush(color);if(!brush)return 0;
        if(background_brush)DeleteObject(background_brush);
        background_brush=brush;background_color=color;
    }
    if(!FillRect(frame,&r,background_brush))return 0;
    return 1;
}
void sb_round(int x,int y,int w,int h,int radius,uint32_t fill,uint32_t line) {
    if (!frame || w<1 || h<1) return;
    RECT r=physical_rect(x,y,w,h); int rad=px(radius);
    // Stock DC pen/brush avoid creating and destroying two GDI handles per tile.
    HGDIOBJ b=SelectObject(frame,GetStockObject(DC_BRUSH)), p=SelectObject(frame,GetStockObject(DC_PEN));
    if(b && b!=HGDI_ERROR && p && p!=HGDI_ERROR) {
        if(SetDCBrushColor(frame,fill)!=CLR_INVALID && SetDCPenColor(frame,line)!=CLR_INVALID)
            RoundRect(frame,r.left,r.top,r.right,r.bottom,rad,rad);
    }
    if(p && p!=HGDI_ERROR) SelectObject(frame,p);
    if(b && b!=HGDI_ERROR) SelectObject(frame,b);
}
// Subtle native gradient material: opaque GDI styling, not compositor acrylic.
static TRIVERTEX gradient_vertex(LONG x,LONG y,uint32_t c) {
    TRIVERTEX v={x,y,(COLOR16)((c&255)<<8),(COLOR16)(((c>>8)&255)<<8),(COLOR16)(((c>>16)&255)<<8),0};return v;
}
void sb_surface(int x,int y,int w,int h,int radius,uint32_t top,uint32_t bottom,uint32_t edge) {
    if(!frame||w<1||h<1)return;
    RECT r=physical_rect(x,y,w,h);int rad=px(radius);
    if(cached_material(r,rad,top,bottom,edge))return;
    HRGN region=CreateRoundRectRgn(r.left,r.top,r.right,r.bottom,rad,rad);
    int saved=region?SaveDC(frame):0;BOOL painted=FALSE;
    if(saved&&ExtSelectClipRgn(frame,region,RGN_AND)!=ERROR) {
        TRIVERTEX verts[]={gradient_vertex(r.left,r.top,top),gradient_vertex(r.right,r.bottom,bottom)};
        GRADIENT_RECT gradient={0,1};painted=GradientFill(frame,verts,2,&gradient,1,GRADIENT_FILL_RECT_V);
    }
    if(saved)RestoreDC(frame,saved);if(region)DeleteObject(region);
    if(!painted){sb_round(x,y,w,h,radius,top,edge);return;}
    HGDIOBJ brush=SelectObject(frame,GetStockObject(NULL_BRUSH)),pen=SelectObject(frame,GetStockObject(DC_PEN));
    if(brush&&brush!=HGDI_ERROR&&pen&&pen!=HGDI_ERROR&&SetDCPenColor(frame,edge)!=CLR_INVALID)
        RoundRect(frame,r.left,r.top,r.right,r.bottom,rad,rad);
    if(pen&&pen!=HGDI_ERROR)SelectObject(frame,pen);
    if(brush&&brush!=HGDI_ERROR)SelectObject(frame,brush);
}
static void draw_text(int x,int y,int w,int h,int px,int weight,uint32_t color,const uint8_t *utf8,size_t n,UINT align) {
    if (!frame||n==0||n>1024||w<1||h<1) return;
    WCHAR buf[1024];
    int len=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,(LPCCH)utf8,(int)n,buf,1024);
    if (!len) return;
    int transient=0;HFONT font=get_font(sb_px(px,dpi),weight,&transient);
    if(!font)return;
    HGDIOBJ old=SelectObject(frame,font);
    if(!old||old==HGDI_ERROR){if(transient)DeleteObject(font);return;}
    SetTextColor(frame,color); SetBkMode(frame,TRANSPARENT);
    RECT r=physical_rect(x,y,w,h);
    DrawTextW(frame,buf,len,&r,align|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
    SelectObject(frame,old); if(transient)DeleteObject(font);
}
void sb_text(int x,int y,int w,int h,int px,int weight,uint32_t color,const uint8_t *utf8,size_t n) { draw_text(x,y,w,h,px,weight,color,utf8,n,DT_LEFT); }
void sb_text_center(int x,int y,int w,int h,int px,int weight,uint32_t color,const uint8_t *utf8,size_t n) { draw_text(x,y,w,h,px,weight,color,utf8,n,DT_CENTER); }
void sb_present(void) {
    HDC dc=GetDC(win);
    if (dc) {
        int drawn=copy_frame(dc); ReleaseDC(win,dc);
        if(drawn&&qa_fixture_pid&&qa_start.QuadPart) {
            LARGE_INTEGER end;
            if(QueryPerformanceCounter(&end)&&end.QuadPart>=qa_start.QuadPart) {
                double micros=(double)(end.QuadPart-qa_start.QuadPart)*1000000.0/(double)qa_freq.QuadPart;
                if(micros<=UINT32_MAX) {
                    qa_note("draw_us",(unsigned)micros);
                    if(interval==16) {
                        qa_note("active_draw_us",(unsigned)micros);
                        if(qa_last_active_present.QuadPart&&end.QuadPart>=qa_last_active_present.QuadPart) {
                            double gap=(double)(end.QuadPart-qa_last_active_present.QuadPart)*1000000.0/(double)qa_freq.QuadPart;
                            if(gap<=UINT32_MAX)qa_note("active_gap_us",(unsigned)gap);
                        }
                        qa_last_active_present=end;
                    }
                }
            }
        }
    }
}
static int uncloaked(HWND h) {
    DWORD cloak=0;
    return SUCCEEDED(DwmGetWindowAttribute(h,DWMWA_CLOAKED,&cloak,sizeof(cloak))) && cloak==0;
}
static BOOL CALLBACK collect(HWND h,LPARAM unused) {
    (void)unused;
    if (count>=8) return FALSE;
    if (h==win || !IsWindowVisible(h) || !uncloaked(h) || GetWindow(h,GW_OWNER) ||
        (GetWindowLongPtrW(h,GWL_EXSTYLE)&WS_EX_TOOLWINDOW) || !GetWindowTextLengthW(h)) return TRUE;
    DWORD pid=0, tid=GetWindowThreadProcessId(h,&pid);
    if(qa_fixture_pid && pid!=qa_fixture_pid) return TRUE;
    int len=GetWindowTextW(h,titles[count],256);
    if(!tid||!pid||len<=0) return TRUE;
    pids[count]=pid; tids[count]=tid; title_lens[count]=len;
    // Prefer actual per-window icon (large where available), but never block
    // the shell indefinitely on a hung source process. Class/default fallback.
    DWORD_PTR icon_reply=0;
    HICON ico=NULL;
    if(SendMessageTimeoutW(h,WM_GETICON,ICON_BIG,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,12,&icon_reply))ico=(HICON)icon_reply;
    if(!ico) ico=(HICON)GetClassLongPtrW(h,GCLP_HICON);
    if(!ico) ico=(HICON)GetClassLongPtrW(h,GCLP_HICONSM);
    if(!ico) ico=LoadIconW(NULL,IDI_APPLICATION);
    icons[count]=ico?CopyIcon(ico):NULL;
    windows[count++]=h;
    return TRUE;
}
uint64_t sb_refresh(void) {
    sb_thumb_end(); clear_icons(); count=0; EnumWindows(collect,0); qa_note("windows",count); return count;
}
uint64_t sb_title(uint64_t index,uint8_t *out,size_t n) {
    if(index>=count||n<1||n>1024) return 0;
    int size=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,titles[index],title_lens[index],(LPSTR)out,(int)n,NULL,NULL);
    return size>0?(uint64_t)size:0;
}
static int valid_snapshot(uint64_t index) {
    if(index>=count||!IsWindow(windows[index])) return 0;
    HWND h=windows[index];
    DWORD pid=0,tid=GetWindowThreadProcessId(h,&pid);
    if(tid!=tids[index]||pid!=pids[index]||!IsWindowVisible(h)||!uncloaked(h)||GetWindow(h,GW_OWNER) ||
        (GetWindowLongPtrW(h,GWL_EXSTYLE)&WS_EX_TOOLWINDOW)) return 0;
    WCHAR title[256];
    int len=GetWindowTextW(h,title,256);
    if(len!=title_lens[index]||memcmp(title,titles[index],(size_t)len*sizeof(WCHAR))) return 0;
    return 1;
}
int sb_switch(uint64_t index) {
    if(!valid_snapshot(index)) return 0;
    HWND h=windows[index];
    if(IsIconic(h)) ShowWindowAsync(h,SW_RESTORE);
    return SetForegroundWindow(h)!=0;
}
uint64_t sb_clock(uint8_t *out,size_t n) {
    if(n<5) return 0;
    SYSTEMTIME t; GetLocalTime(&t);
    out[0]=(uint8_t)('0'+t.wHour/10); out[1]=(uint8_t)('0'+t.wHour%10);
    out[2]=':'; out[3]=(uint8_t)('0'+t.wMinute/10); out[4]=(uint8_t)('0'+t.wMinute%10);
    return 5;
}
int sb_battery(void) {
    SYSTEM_POWER_STATUS power;
    return GetSystemPowerStatus(&power)&&power.BatteryLifePercent<=100?power.BatteryLifePercent:-1;
}


int sb_icon(uint64_t index,int x,int y,int w,int h) {
    if(index>=count||!icons[index]||!frame||w<=0||h<=0) return 0;
    RECT r=physical_rect(x,y,w,h);
    return DrawIconEx(frame,r.left,r.top,icons[index],r.right-r.left,r.bottom-r.top,0,NULL,DI_NORMAL)!=0;
}
void sb_thumb_end(void) {
    if(thumb) { DwmUnregisterThumbnail(thumb); qa_note("thumbnail_end",1); }
    thumb=NULL; thumb_index=0; thumb_size.cx=thumb_size.cy=0;
    SetRectEmpty(&thumb_destination);
}
int sb_thumb_open(uint64_t index,int32_t *size,size_t n) {
    if(n<2||!valid_snapshot(index)) { sb_thumb_end(); return 0; }
    if(!thumb||thumb_index!=index+1) {
        sb_thumb_end();
        HTHUMBNAIL t=NULL;
        if(FAILED(DwmRegisterThumbnail(win,windows[index],&t))) return 0;
        thumb=t; thumb_index=index+1; qa_note("thumbnail_open",1);
    }
    if(FAILED(DwmQueryThumbnailSourceSize(thumb,&thumb_size))||thumb_size.cx<=0||thumb_size.cy<=0) {
        sb_thumb_end(); return 0;
    }
    size[0]=thumb_size.cx; size[1]=thumb_size.cy;
    return 1;
}
int sb_thumb_move(int x,int y,int w,int h) {
    if(!thumb||!valid_snapshot(thumb_index-1)||x<0||y<0||w<=0||h<=0||
        px(x+w)>fw||px(y+h)>fh) { sb_thumb_end(); return 0; }
    RECT r=physical_rect(x,y,w,h);
    if(EqualRect(&r,&thumb_destination)) return 1;
    DWM_THUMBNAIL_PROPERTIES p={0};
    p.dwFlags=DWM_TNP_RECTDESTINATION|DWM_TNP_VISIBLE|DWM_TNP_OPACITY|DWM_TNP_SOURCECLIENTAREAONLY;
    p.rcDestination=r; p.opacity=255; p.fVisible=TRUE; p.fSourceClientAreaOnly=FALSE;
    if(FAILED(DwmUpdateThumbnailProperties(thumb,&p))) { sb_thumb_end(); return 0; }
    thumb_destination=r; qa_note("thumbnail_move",1);
    return 1;
}
int sb_shape(const int32_t *boxes,size_t n) {
    if(!win||n<5||n>40||n%5) return 0;
    if(n==shape_count&&!memcmp(shape_cache,boxes,n*sizeof(*boxes))) return 1;
    HRGN all=CreateRectRgn(0,0,0,0);
    if(!all) { SetWindowRgn(win,NULL,TRUE); shape_count=0; return 0; }
    for(size_t i=0;i<n;i+=5) {
        int x=boxes[i],y=boxes[i+1],w=boxes[i+2],h=boxes[i+3],r=boxes[i+4];
        if(x<0||y<0||w<1||h<1||px(x+w)>fw||px(y+h)>fh||r<0||r>128) {
            DeleteObject(all); SetWindowRgn(win,NULL,TRUE); shape_count=0; return 0;
        }
        RECT pr=physical_rect(x,y,w,h);
        HRGN part=CreateRoundRectRgn(pr.left,pr.top,pr.right,pr.bottom,px(r),px(r));
        if(!part||CombineRgn(all,all,part,RGN_OR)==ERROR) {
            if(part) DeleteObject(part);
            DeleteObject(all); SetWindowRgn(win,NULL,TRUE); shape_count=0; return 0;
        }
        DeleteObject(part);
    }
    if(!SetWindowRgn(win,all,TRUE)) {
        DeleteObject(all); SetWindowRgn(win,NULL,TRUE); shape_count=0; return 0;
    }
    // Successful SetWindowRgn transfers ownership of all to the OS.
    memcpy(shape_cache,boxes,n*sizeof(*boxes)); shape_count=n; return 1;
}
