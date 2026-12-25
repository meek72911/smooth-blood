// SPDX-License-Identifier: GPL-3.0-only
// Narrow native Direct2D COM adapter: official C++ SDK interfaces behind C ABI.
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <d2d1.h>
#include <stdint.h>

static ID2D1Factory *material_factory;
static D2D1_COLOR_F material_color(uint32_t v) {
    D2D1_COLOR_F c={(float)(v&255)/255.0f,(float)((v>>8)&255)/255.0f,(float)((v>>16)&255)/255.0f,1.0f};return c;
}
extern "C" void sb_d2d_discard(void) {
    if(material_factory) {material_factory->Release();material_factory=nullptr;}
}
extern "C" int sb_d2d_paint(HDC dc,int w,int h,int radius,uint32_t top,uint32_t bottom,uint32_t edge,uint32_t bg) {
    // Native DCRenderTarget draws an owned compatible bitmap, never the desktop.
    // All temporary resources release before the C tile cache can evict its DC.
    static const IID iid_factory={0x06152247,0x6f50,0x465a,{0x92,0x45,0x11,0x8b,0xfd,0x3b,0x60,0x07}};
    if(!dc||w<2||h<2||(uint64_t)w*(uint64_t)h>512u*1024u||radius<0)return 0;
    if(!material_factory&&FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,iid_factory,nullptr,reinterpret_cast<void**>(&material_factory))))return 0;
    if(!material_factory)return 0;
    ID2D1DCRenderTarget *target=nullptr;ID2D1GradientStopCollection *stops=nullptr;
    ID2D1LinearGradientBrush *gradient=nullptr;ID2D1SolidColorBrush *outline=nullptr;
    D2D1_RENDER_TARGET_PROPERTIES props={D2D1_RENDER_TARGET_TYPE_SOFTWARE,{DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE},96.0f,96.0f,D2D1_RENDER_TARGET_USAGE_NONE,D2D1_FEATURE_LEVEL_DEFAULT};
    bool ok=false;
    do {
        if(FAILED(material_factory->CreateDCRenderTarget(&props,&target))||!target)break;
        RECT bounds={0,0,w,h};if(FAILED(target->BindDC(dc,&bounds)))break;
        D2D1_GRADIENT_STOP gs[2]={{0.0f,material_color(top)},{1.0f,material_color(bottom)}};
        if(FAILED(target->CreateGradientStopCollection(gs,2,D2D1_GAMMA_2_2,D2D1_EXTEND_MODE_CLAMP,&stops))||!stops)break;
        D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES gp={{0.0f,0.0f},{0.0f,(float)h}};
        if(FAILED(target->CreateLinearGradientBrush(&gp,nullptr,stops,&gradient))||!gradient)break;
        D2D1_COLOR_F border=material_color(edge),background=material_color(bg);
        if(FAILED(target->CreateSolidColorBrush(&border,nullptr,&outline))||!outline)break;
        float rad=(float)radius*0.5f,maxrad=(float)(w<h?w:h)*0.5f;
        if(rad>maxrad)rad=maxrad;
        D2D1_ROUNDED_RECT rr={{0.5f,0.5f,(float)w-0.5f,(float)h-0.5f},rad,rad};
        target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        target->BeginDraw();target->Clear(&background);
        target->FillRoundedRectangle(&rr,gradient);
        target->DrawRoundedRectangle(&rr,outline,1.0f,nullptr);
        ok=SUCCEEDED(target->EndDraw(nullptr,nullptr));
    } while(false);
    if(outline)outline->Release();if(gradient)gradient->Release();if(stops)stops->Release();if(target)target->Release();
    return ok?1:0;
}
