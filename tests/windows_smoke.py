#!/usr/bin/env python3
"""Native Windows acceptance for an isolated CI desktop only.
Uses a disposable synthetic fixture and captures only a verified owned window.
No user desktop input, no settings changes, taskbar is never modified.
PrintWindow verifies the GDI surface, NOT DWM-composited thumbnail pixels.
"""
import argparse, ctypes as C, ctypes.wintypes as T, hashlib, json, math, os
from pathlib import Path
import re, statistics, struct, subprocess, sys, time, zlib


def require_ci():
    assert sys.platform=='win32','native Windows only'
    assert os.environ.get('GITHUB_ACTIONS')=='true','isolated Windows CI only; do not capture a personal desktop'


def api():
    u=C.WinDLL('user32', use_last_error=True)
    u.SetThreadDpiAwarenessContext.argtypes=[C.c_void_p]
    u.SetThreadDpiAwarenessContext.restype=C.c_void_p
    u.SetThreadDpiAwarenessContext(C.c_void_p(-4))
    u.GetWindowRect.argtypes=[T.HWND,C.POINTER(T.RECT)]
    u.GetWindowThreadProcessId.argtypes=[T.HWND,C.POINTER(T.DWORD)]
    u.GetWindowThreadProcessId.restype=T.DWORD
    u.GetDpiForWindow.argtypes=[T.HWND];u.GetDpiForWindow.restype=T.UINT
    u.IsWindowVisible.argtypes=[T.HWND]
    u.PostMessageW.argtypes=[T.HWND,T.UINT,T.WPARAM,T.LPARAM]
    u.GetClassNameW.argtypes=[T.HWND,T.LPWSTR,C.c_int]
    u.FindWindowW.argtypes=[T.LPCWSTR,T.LPCWSTR];u.FindWindowW.restype=T.HWND
    return u


def owner(u,h):
    pid=T.DWORD();u.GetWindowThreadProcessId(h,C.byref(pid));return pid.value


def rect(u,h):
    r=T.RECT();assert u.GetWindowRect(h,C.byref(r))
    return r.left,r.top,r.right-r.left,r.bottom-r.top


def owned_windows(u,pid,classname):
    found=[];cb_type=C.WINFUNCTYPE(T.BOOL,T.HWND,T.LPARAM)
    @cb_type
    def cb(h,_):
        if owner(u,h)==pid and u.IsWindowVisible(h):
            buf=C.create_unicode_buffer(256);u.GetClassNameW(h,buf,len(buf))
            if buf.value.casefold()==classname.casefold():found.append(h)
        return True
    u.EnumWindows.argtypes=[cb_type,T.LPARAM];u.EnumWindows(cb,0)
    return found


def owned(u,pid,classname):
    found=owned_windows(u,pid,classname)
    return found[0] if len(found)==1 else None


def fixture(count=1):
    require_ci();assert 1<=count<=4
    u=api();k=C.WinDLL('kernel32',use_last_error=True)
    k.GetModuleHandleW.argtypes=[T.LPCWSTR];k.GetModuleHandleW.restype=T.HMODULE
    u.CreateWindowExW.argtypes=[T.DWORD,T.LPCWSTR,T.LPCWSTR,T.DWORD,C.c_int,C.c_int,C.c_int,C.c_int,T.HWND,T.HMENU,T.HINSTANCE,C.c_void_p]
    u.CreateWindowExW.restype=T.HWND
    u.LoadIconW.argtypes=[T.HINSTANCE,C.c_void_p];u.LoadIconW.restype=T.HICON
    u.SendMessageW.argtypes=[T.HWND,T.UINT,T.WPARAM,T.LPARAM];u.SendMessageW.restype=C.c_ssize_t
    titles=['Smooth QA synthetic fixture','Browser study','Terminal study','File study']
    # Stock icons belong only to isolated synthetic QA windows; never bundle artwork.
    for i in range(count):
        h=u.CreateWindowExW(0,'STATIC',titles[i],0x10CF0000,60+i*45,60+i*35,480,320,None,None,k.GetModuleHandleW(None),None)
        assert h and u.IsWindowVisible(h),'synthetic fixture unavailable'
        stock=u.LoadIconW(None,C.c_void_p([32512,32516,32514,32515][i]))
        if stock:
            u.SendMessageW(h,0x80,1,stock);u.SendMessageW(h,0x80,0,stock)
    print('ready',flush=True)
    u.GetMessageW.argtypes=[C.POINTER(T.MSG),T.HWND,T.UINT,T.UINT]
    u.TranslateMessage.argtypes=[C.POINTER(T.MSG)]
    u.DispatchMessageW.argtypes=[C.POINTER(T.MSG)]
    msg=T.MSG()
    while u.GetMessageW(C.byref(msg),None,0,0)>0:
        u.TranslateMessage(C.byref(msg));u.DispatchMessageW(C.byref(msg))


def capture(h,pid,out):
    require_ci()
    assert os.environ.get('SB_QA_CAPTURE_PID')==str(pid),'capture not authorized by the isolated parent run'
    assert os.environ.get('SB_QA_FIXTURE_PID','').isdigit() and int(os.environ['SB_QA_FIXTURE_PID'])!=pid,'missing synthetic fixture identity'
    u=api();g=C.WinDLL('gdi32',use_last_error=True)
    assert owner(u,h)==pid and owned(u,pid,'SmoothBloodPreview')==h,'not the owned Smooth Blood preview window'
    # Match the actual running image to the parent-launched, reviewed preview.
    k=C.WinDLL('kernel32',use_last_error=True)
    k.OpenProcess.argtypes=[T.DWORD,T.BOOL,T.DWORD];k.OpenProcess.restype=T.HANDLE
    k.QueryFullProcessImageNameW.argtypes=[T.HANDLE,T.DWORD,T.LPWSTR,C.POINTER(T.DWORD)]
    k.CloseHandle.argtypes=[T.HANDLE]
    process=k.OpenProcess(0x1000,False,pid);assert process,'cannot verify preview image'
    try:
        image=C.create_unicode_buffer(32768);n=T.DWORD(len(image))
        assert k.QueryFullProcessImageNameW(process,0,image,C.byref(n))
        expected=Path(os.environ['SB_QA_CAPTURE_EXE']).resolve()
        assert Path(image.value).resolve()==expected,'unexpected executable image'
    finally:k.CloseHandle(process)
    _,_,w,height=rect(u,h);assert 100<=w<=8192 and 40<=height<=4096
    u.GetWindowDC.argtypes=[T.HWND];u.GetWindowDC.restype=T.HDC
    u.ReleaseDC.argtypes=[T.HWND,T.HDC];u.PrintWindow.argtypes=[T.HWND,T.HDC,T.UINT]
    g.CreateCompatibleDC.argtypes=[T.HDC];g.CreateCompatibleDC.restype=T.HDC
    g.CreateCompatibleBitmap.argtypes=[T.HDC,C.c_int,C.c_int];g.CreateCompatibleBitmap.restype=T.HBITMAP
    g.SelectObject.argtypes=[T.HDC,T.HGDIOBJ];g.SelectObject.restype=T.HGDIOBJ
    g.DeleteObject.argtypes=[T.HGDIOBJ];g.DeleteDC.argtypes=[T.HDC]
    g.GetDIBits.argtypes=[T.HDC,T.HBITMAP,T.UINT,T.UINT,C.c_void_p,C.c_void_p,T.UINT]
    dc=u.GetWindowDC(h);assert dc
    mem=bmp=old=None
    try:
        mem=g.CreateCompatibleDC(dc);assert mem
        bmp=g.CreateCompatibleBitmap(dc,w,height);assert bmp
        old=g.SelectObject(mem,bmp);assert old and old!=C.c_void_p(-1).value
        assert u.PrintWindow(h,mem,2),'owned PrintWindow failed'
        g.SelectObject(mem,old);old=None
        info=C.create_string_buffer(struct.pack('<IiiHHIIiiII',40,w,-height,1,32,0,0,0,0,0,0))
        data=C.create_string_buffer(w*height*4)
        assert g.GetDIBits(mem,bmp,0,height,data,info,0)==height
        raw=data.raw;rows=[];colors=set()
        for y in range(height):
            line=raw[y*w*4:(y+1)*w*4];rgb=bytearray(w*3)
            rgb[0::3]=line[2::4];rgb[1::3]=line[1::4];rgb[2::3]=line[0::4]
            rows.append(b'\0'+rgb)
            if y%max(1,height//64)==0:
                colors.update(bytes(rgb[i:i+3]) for i in range(0,w*3,3*max(1,w//64)))
        assert len(colors)>=8,'blank or unpainted GDI surface'
        def chunk(tag,b):return struct.pack('>I',len(b))+tag+b+struct.pack('>I',zlib.crc32(tag+b)&0xffffffff)
        png=b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',w,height,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(b''.join(rows)))+chunk(b'IEND',b'')
        Path(out).write_bytes(png)
        print(json.dumps({'width':w,'height':height,'sample_colors':len(colors),'sha256':hashlib.sha256(png).hexdigest(),'method':'owned PrintWindow; no compositor pixels claimed'}))
    finally:
        if old and mem:g.SelectObject(mem,old)
        if bmp:g.DeleteObject(bmp)
        if mem:g.DeleteDC(mem)
        u.ReleaseDC(h,dc)


def stop(p):
    if p and p.poll() is None:
        p.terminate()
        try:p.wait(5)
        except subprocess.TimeoutExpired:p.kill();p.wait()


def wait_for(fn, seconds=20):
    deadline=time.monotonic()+seconds
    while time.monotonic()<deadline:
        value=fn()
        if value:return value
        time.sleep(.05)
    raise TimeoutError('expected native state did not appear')


def first_icon_center(width_px,height_px,dpi,count=1):
    # Explicit expected content-sized dock geometry across viewport sizes. This
    # independent model drives native input into the authored Blood hit target.
    lw=width_px*96//dpi;lh=height_px*96//dpi
    pad=max(6,min(10,lw//96));bar=max(1,min(68,lh-2*pad))
    if lw<480:status,pill,motion,close,slot,gap=66,72,46,38,50,6
    elif lw<720:status,pill,motion,close,slot,gap=92,116,64,44,56,8
    else:status,pill,motion,close,slot,gap=112,148,76,44,62,10
    available=max(lw-2*pad-4*gap-status-pill-motion-close,0)
    icons=min(count,8,max(available-12,0)//slot);assert icons>=1
    apps=slot*icons+12;total=status+apps+pill+motion+close+4*gap
    assert total<=lw and slot>=46
    x=(lw-total)//2+status+gap+6+slot//2
    y=max(0,lh-bar-pad)+bar//2
    return x*dpi//96,y*dpi//96


def control_gap_center(width_px,height_px,dpi,count):
    # Independently compute the gap between Windows and Motion hit targets.
    lw=width_px*96//dpi;lh=height_px*96//dpi
    pad=max(6,min(10,lw//96));bar=max(1,min(68,lh-2*pad))
    if lw<480:status,pill,motion,close,slot,gap=66,72,46,38,50,6
    elif lw<720:status,pill,motion,close,slot,gap=92,116,64,44,56,8
    else:status,pill,motion,close,slot,gap=112,148,76,44,62,10
    avail=max(lw-2*pad-4*gap-status-pill-motion-close,0)
    icons=min(count,8,max(avail-12,0)//slot);assert icons>=1
    apps=slot*icons+12;total=status+apps+pill+motion+close+4*gap
    x=(lw-total)//2+status+apps+2*gap+pill+gap//2
    y=max(0,lh-bar-pad)+bar//2
    return x*dpi//96,y*dpi//96


def measures(text, name):
    return [int(v)/1000 for v in re.findall(r'^SB_QA '+re.escape(name)+r' (\d+)$',text,re.M)]


def timing_summary(xs):
    a=sorted(xs);assert a,'no native timing samples'
    return {'n':len(a),'p50':statistics.median(a),'p95':a[math.ceil(len(a)*.95)-1],'max':a[-1]}


def native_resources(u,pid):
    k=C.WinDLL('kernel32',use_last_error=True)
    k.OpenProcess.argtypes=[T.DWORD,T.BOOL,T.DWORD];k.OpenProcess.restype=T.HANDLE
    k.CloseHandle.argtypes=[T.HANDLE]
    u.GetGuiResources.argtypes=[T.HANDLE,T.DWORD];u.GetGuiResources.restype=T.DWORD
    process=k.OpenProcess(0x400,False,pid);assert process,'cannot sample native object counts'
    try:
        gdi=u.GetGuiResources(process,0);user=u.GetGuiResources(process,1)
        assert gdi>0 and user>0,'native object counts unavailable'
        return {'gdi_objects':gdi,'user_objects':user}
    finally:k.CloseHandle(process)


def monitors(u):
    found=[];cb_type=C.WINFUNCTYPE(T.BOOL,C.c_void_p,T.HDC,C.POINTER(T.RECT),T.LPARAM)
    class MI(C.Structure):
        _fields_=[('cbSize',T.DWORD),('rcMonitor',T.RECT),('rcWork',T.RECT),('dwFlags',T.DWORD)]
    u.GetMonitorInfoW.argtypes=[C.c_void_p,C.POINTER(MI)]
    @cb_type
    def cb(h,dc,r,param):
        info=MI();info.cbSize=C.sizeof(info)
        if u.GetMonitorInfoW(h,C.byref(info)):
            w=info.rcWork;found.append((h,(w.left,w.top,w.right,w.bottom)))
        return True
    u.EnumDisplayMonitors.argtypes=[T.HDC,C.POINTER(T.RECT),cb_type,T.LPARAM]
    assert u.EnumDisplayMonitors(None,None,cb,0)
    u.MonitorFromWindow.argtypes=[T.HWND,T.DWORD];u.MonitorFromWindow.restype=C.c_void_p
    u.SetWindowPos.argtypes=[T.HWND,T.HWND,C.c_int,C.c_int,C.c_int,C.c_int,T.UINT]
    return found


def main(exe,out):
    require_ci()
    out=Path(out);out.mkdir(parents=True,exist_ok=False)
    u=api();app=fix=None;h=None;motion_mode=False;logpath=out/'diagnostics.log'
    report={'status':'FAIL','limitations':['Synthetic window input; no physical mouse interaction','Owned GDI/Direct2D surface only; actual DWM composition not captured','draw_us is begin-render-to-BitBlt CPU wall time, not display FPS or GPU timings','One monitor/DPI on CI; physical multi-monitor/hardware performance unverified']}
    def lines():return logpath.read_text(errors='replace') if logpath.exists() else ''
    def snapshot(name):
        capenv=dict(os.environ,SB_QA_CAPTURE_PID=str(app.pid),SB_QA_FIXTURE_PID=str(fix.pid),SB_QA_CAPTURE_EXE=str(Path(exe).resolve()))
        r=subprocess.run([sys.executable,__file__,'--capture',str(h),str(app.pid),str(out/name)],env=capenv,check=True,text=True,capture_output=True,timeout=15)
        return json.loads(r.stdout)
    def hover_at(x,y):
        assert owner(u,h)==app.pid
        assert u.PostMessageW(h,0x8000+41 if motion_mode else 0x200,0,(int(y)<<16)|int(x))
    taskbar=u.FindWindowW('Shell_TrayWnd',None)
    taskbar_before=bool(taskbar and u.IsWindowVisible(taskbar));report['native_taskbar_visible_before']=taskbar_before
    try:
        fix=subprocess.Popen([sys.executable,__file__,'--fixture'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        wait_for(lambda:owned(u,fix.pid,'Static'))
        env=dict(os.environ,SB_QA_FIXTURE_PID=str(fix.pid))
        with logpath.open('wb') as log:
            app=subprocess.Popen([str(Path(exe).resolve())],stdout=log,stderr=log,env=dict(env,SB_QA_FORCE_GDI="1"))
            h=wait_for(lambda:owned(u,app.pid,'SmoothBloodPreview'))
            wait_for(lambda:'SB_QA windows 1' in lines() and 'SB_QA draw_us ' in lines())
            x,y,w,height=rect(u,h);dpi=u.GetDpiForWindow(h);assert dpi>=96
            report['dpi']=dpi;report['initial_window_size']=[w,height]
            assert 'SB_QA force_gdi 1' in lines() and 'SB_QA material_d2d_render 1' not in lines()
            report['forced_gdi_fallback']=True
            report['collapsed_screenshot']=snapshot('collapsed.png')
            # Mirror the core layout at the actual logical client size. There is
            # exactly one synthetic eligible window, so its slot spans the app tile.
            hover_at(*first_icon_center(w,height,dpi))
            wait_for(lambda:'SB_QA thumbnail_open 1' in lines() and 'SB_QA thumbnail_move 1' in lines(),10)
            wait_for(lambda:rect(u,h)[3]>height*2,10)
            time.sleep(.3)
            report['expanded_window_size']=list(rect(u,h)[2:]);report['expanded_screenshot']=snapshot('expanded.png')
            assert u.PostMessageW(h,0x8000+42 if motion_mode else 0x2a3,0,0)  # explicit leave in isolated QA
            wait_for(lambda:rect(u,h)[3]==height and 'SB_QA thumbnail_end 1' in lines(),10)
            report['native_dwm_register_move_unregister']=True
            assert u.PostMessageW(h,0x10,0,0)
            assert app.wait(10)==0,'native close failed'
            after=u.FindWindowW('Shell_TrayWnd',None);report['native_taskbar_visible_after']=bool(after and u.IsWindowVisible(after))
            assert report['native_taskbar_visible_after']==taskbar_before,'taskbar visibility changed'
            report['draw_cpu_wall_ms']=timing_summary(measures(lines(),'draw_us'))
        # A separate run benchmarks actual native motion even when the CI machine
        # requests reduced motion. Override is confined to the synthetic fixture
        # process's preview; ordinary users and the OS preference are untouched.
        report['taskbar_after_first_test_unchanged']=report['native_taskbar_visible_after']==taskbar_before
        motion_mode=True;logpath=out/'motion-diagnostics.log'
        with logpath.open('wb') as log:
            app=subprocess.Popen([str(Path(exe).resolve())],stdout=log,stderr=log,env=dict(env,SB_QA_FORCE_ANIMATION='1'))
            h=wait_for(lambda:owned(u,app.pid,'SmoothBloodPreview'))
            wait_for(lambda:'SB_QA windows 1' in lines() and 'SB_QA force_animation 1' in lines() and 'SB_QA draw_us ' in lines())
            _,_,w,height=rect(u,h);dpi=u.GetDpiForWindow(h)
            def transition(opening):
                assert owner(u,h)==app.pid
                if opening:
                    wait_for(lambda:rect(u,h)[3]==height,5)
                    hover_at(*first_icon_center(w,height,dpi))
                    wait_for(lambda:rect(u,h)[3]>height*2,5)
                else:
                    assert u.PostMessageW(h,0x8000+42 if motion_mode else 0x2a3,0,0)
                    wait_for(lambda:rect(u,h)[3]==height,5)
                # Ensure each spring has time to settle. Timers, rendering,
                # resize and DWM updates are actual main-thread Win32 events.
                time.sleep(.40)
            for _ in range(2):transition(True);transition(False)
            warmup=lines();resources_before=native_resources(u,app.pid);start=time.monotonic()
            for _ in range(16):transition(True);transition(False)
            measured=lines()[len(warmup):];active=measures(measured,'active_draw_us');gaps=measures(measured,'active_gap_us')
            assert len(active)>=300,('insufficient real active frame samples',len(active))
            assert len(gaps)>=250,('insufficient active draw cadence samples',len(gaps))
            m=report['motion_benchmark']={'warmup_cycles':2,'measured_cycles':16,'elapsed_seconds':round(time.monotonic()-start,3),'active_draw_cpu_wall_ms':timing_summary(active),'active_cpu_draw_completion_gap_ms':timing_summary(gaps),'all_warm_draw_cpu_wall_ms':timing_summary(measures(measured,'draw_us')),'backbuffer_allocations_during_measured_cycles':measured.count('SB_QA backbuffer_alloc 1'),'font_allocations_during_measured_cycles':measured.count('SB_QA font_alloc 1'),'target_p95_cpu_draw_ms':16.7,'display_gpu_fps_proven':False,'scope':'QA-only animation override; 32 synthetic hover/leave transitions; actual timers and drawing; CPU timings only; diagnostics logging included in scheduling gaps'}
            m['cpu_draw_p95_target_met']=m['active_draw_cpu_wall_ms']['p95']<=16.7
            m['high_timer_available']='SB_QA high_timer_available 1' in warmup
            m['high_timer_activations']=measured.count('SB_QA timer_backend 1')
            m['fallback_timer_activations']=measured.count('SB_QA timer_backend 0')
            m['high_timer_ticks']=sum(int(v) for v in re.findall(r'^SB_QA high_timer_ticks (\d+)$',measured,re.M))
            m['d2d_material_cold_tiles']=warmup.count('SB_QA material_d2d_render 1')
            cold_draws=measures(warmup,'draw_us');assert cold_draws
            m['d2d_first_draw_cpu_wall_ms']=cold_draws[0]
            m['d2d_warmup_max_draw_cpu_wall_ms']=max(cold_draws)
            m['d2d_material_warm_tile_allocations']=measured.count('SB_QA material_d2d_render 1')
            assert m['d2d_material_cold_tiles']>=3, 'native Direct2D material backend not proven'
            assert m['d2d_material_warm_tile_allocations']==0, 'stable material cache reallocated'
            assert 'SB_QA material_d2d_unavailable 1' not in lines() and 'SB_QA material_d2d_blit_fail 1' not in lines(), 'native Direct2D fallback activated unexpectedly'
            resources_after=native_resources(u,app.pid);m['native_objects_before']=resources_before;m['native_objects_after']=resources_after
            assert resources_after==resources_before,('native object count changed after settled warm cycles',resources_before,resources_after)
            # Verify cold/warm allocation reuse: a fixed monitor/DPI should reuse
            # the reserved surface and common fonts after two warmup cycles.
            assert m['backbuffer_allocations_during_measured_cycles']==0,'backbuffer unexpectedly reallocated during sustained motion'
            assert m['font_allocations_during_measured_cycles']==0,'font allocation cache not warm'
            transition(True);report['motion_screenshot']=snapshot('motion.png');transition(False)
            display=monitors(u);report['enumerated_monitor_count']=len(display)
            current=u.MonitorFromWindow(h,2)
            if len(display)>1:
                alternative=next((x for x in display if x[0]!=current),None);assert alternative
                monitor,work=alternative
                assert u.SetWindowPos(h,None,work[0]+10,work[1]+10,0,0,0x15)
                wait_for(lambda:u.MonitorFromWindow(h,2)==monitor,5)
                report['second_monitor_move']={'status':'PASS','dpi':u.GetDpiForWindow(h),'synthetic_owned_window_move':True}
            else:report['second_monitor_move']={'status':'SKIP','reason':'CI enumerated one display; nine-scale coordinate regression remains separate'}
            assert u.PostMessageW(h,0x10,0,0);assert app.wait(10)==0
            after=u.FindWindowW('Shell_TrayWnd',None);report['native_taskbar_visible_after_motion']=bool(after and u.IsWindowVisible(after));assert report['native_taskbar_visible_after_motion']==taskbar_before
        # Same one-window performance workload above; separate real native four-window visuals.
        stop(fix);fix=subprocess.Popen([sys.executable,__file__,'--fixture','4'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        wait_for(lambda:len(owned_windows(u,fix.pid,'Static'))==4)
        motion_mode=False;logpath=out/'multi-diagnostics.log'
        with logpath.open('wb') as log:
            app=subprocess.Popen([str(Path(exe).resolve())],stdout=log,stderr=log,env=dict(os.environ,SB_QA_FIXTURE_PID=str(fix.pid)))
            h=wait_for(lambda:owned(u,app.pid,'SmoothBloodPreview'))
            wait_for(lambda:'SB_QA windows 4' in lines() and 'SB_QA draw_us ' in lines())
            _,_,w,height=rect(u,h);dpi=u.GetDpiForWindow(h)
            # The unified material region includes a visible but inactive divider.
            # Exercise the actual native click path and ensure it neither opens
            # Windows list, closes the overlay nor activates a thumbnail.
            assert owner(u,h)==app.pid
            gx,gy=control_gap_center(w,height,dpi,4);xy=(gy<<16)|gx
            before=lines();assert u.PostMessageW(h,0x201,1,xy)
            wait_for(lambda:'SB_QA dispatch_kind 6' in lines()[len(before):])
            before=lines();assert u.PostMessageW(h,0x202,0,xy)
            wait_for(lambda:'SB_QA dispatch_kind 3' in lines()[len(before):])
            time.sleep(.4)
            assert app.poll() is None and rect(u,h)[3]==height and 'SB_QA thumbnail_open 1' not in lines()
            assert lines().count('SB_QA material_d2d_render 1')>=3 and 'SB_QA material_d2d_unavailable 1' not in lines() and 'SB_QA material_d2d_blit_fail 1' not in lines()
            report['multi_app_visual']={'synthetic_window_count':4,'dpi':dpi,'control_divider_click_noop':True,'direct2d_material':True,'collapsed':snapshot('multi-collapsed.png')}
            hover_at(*first_icon_center(w,height,dpi,4))
            wait_for(lambda:'SB_QA thumbnail_open 1' in lines() and 'SB_QA thumbnail_move 1' in lines(),10)
            wait_for(lambda:rect(u,h)[3]>height*2,10);time.sleep(.4)
            report['multi_app_visual']['expanded']=snapshot('multi-expanded.png')
            assert u.PostMessageW(h,0x8000+42 if motion_mode else 0x2a3,0,0)
            wait_for(lambda:rect(u,h)[3]==height and 'SB_QA thumbnail_end 1' in lines(),10)
            assert u.PostMessageW(h,0x10,0,0);assert app.wait(10)==0
            after=u.FindWindowW('Shell_TrayWnd',None);assert bool(after and u.IsWindowVisible(after))==taskbar_before
        report['status']='PASS'
    except Exception as e:
        report['error']=f'{type(e).__name__}: {e}'
        # Only numeric counters, no window titles, paths, or full process logs.
        events=re.findall(r'^SB_QA ([a-z_]+) ([0-9]+)$',lines(),re.M)
        from collections import Counter
        report['qa_event_counts']=dict(Counter(k for k,v in events))
        report['qa_geometry_input_trace']=[dict(event=k,value=int(v)) for k,v in events if k in ('mouse_move','mouse_leave','qa_hover','qa_leave','mouse_move_ignored','external_move','external_size','requested_height_px','client_height_px','timer_interval')][-180:]
        report['qa_recent_dispatch']=[int(v) for k,v in events if k=='dispatch_kind'][-60:]
        if h and app and owner(u,h)==app.pid:report['failure_window_size']=list(rect(u,h)[2:])
        raise
    finally:
        stop(app);stop(fix)
        (out/'report.json').write_text(json.dumps(report,indent=2),encoding='utf8')

if __name__=='__main__':
    require_ci()
    if sys.argv[1:2]==['--fixture']:fixture(int(sys.argv[2]) if len(sys.argv)>2 else 1)
    elif sys.argv[1:2]==['--capture']:capture(int(sys.argv[2]),int(sys.argv[3]),sys.argv[4])
    else:
        p=argparse.ArgumentParser();p.add_argument('--exe',required=True);p.add_argument('--out',required=True)
        a=p.parse_args();main(a.exe,a.out)
