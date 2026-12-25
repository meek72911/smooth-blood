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


def owned(u,pid,classname):
    found=[];cb_type=C.WINFUNCTYPE(T.BOOL,T.HWND,T.LPARAM)
    @cb_type
    def cb(h,_):
        if owner(u,h)==pid and u.IsWindowVisible(h):
            buf=C.create_unicode_buffer(256);u.GetClassNameW(h,buf,len(buf))
            if buf.value.casefold()==classname.casefold():found.append(h)
        return True
    u.EnumWindows.argtypes=[cb_type,T.LPARAM];u.EnumWindows(cb,0)
    return found[0] if len(found)==1 else None


def fixture():
    require_ci()
    u=api();k=C.WinDLL('kernel32',use_last_error=True)
    k.GetModuleHandleW.argtypes=[T.LPCWSTR];k.GetModuleHandleW.restype=T.HMODULE
    u.CreateWindowExW.argtypes=[T.DWORD,T.LPCWSTR,T.LPCWSTR,T.DWORD,C.c_int,C.c_int,C.c_int,C.c_int,T.HWND,T.HMENU,T.HINSTANCE,C.c_void_p]
    u.CreateWindowExW.restype=T.HWND
    h=u.CreateWindowExW(0,'STATIC','Smooth QA synthetic fixture',0x10CF0000,60,60,480,320,None,None,k.GetModuleHandleW(None),None)
    assert h and u.IsWindowVisible(h),'synthetic fixture unavailable'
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


def main(exe,out):
    require_ci()
    out=Path(out);out.mkdir(parents=True,exist_ok=False)
    u=api();app=fix=None;h=None;logpath=out/'diagnostics.log'
    report={'status':'FAIL','limitations':['Synthetic window input; no physical mouse interaction','Owned GDI surface only; actual DWM composition not captured','draw_us is begin-render-to-BitBlt CPU wall time, not display FPS or GPU timings','One monitor/DPI on CI; physical multi-monitor/hardware performance unverified']}
    def lines():return logpath.read_text(errors='replace') if logpath.exists() else ''
    def snapshot(name):
        capenv=dict(os.environ,SB_QA_CAPTURE_PID=str(app.pid),SB_QA_FIXTURE_PID=str(fix.pid),SB_QA_CAPTURE_EXE=str(Path(exe).resolve()))
        r=subprocess.run([sys.executable,__file__,'--capture',str(h),str(app.pid),str(out/name)],env=capenv,check=True,text=True,capture_output=True,timeout=15)
        return json.loads(r.stdout)
    def hover_at(x,y):
        assert owner(u,h)==app.pid
        assert u.PostMessageW(h,0x200,0,(int(y)<<16)|int(x))
    taskbar=u.FindWindowW('Shell_TrayWnd',None)
    taskbar_before=bool(taskbar and u.IsWindowVisible(taskbar));report['native_taskbar_visible_before']=taskbar_before
    try:
        fix=subprocess.Popen([sys.executable,__file__,'--fixture'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        wait_for(lambda:owned(u,fix.pid,'Static'))
        env=dict(os.environ,SB_QA_FIXTURE_PID=str(fix.pid))
        with logpath.open('wb') as log:
            app=subprocess.Popen([str(Path(exe).resolve())],stdout=log,stderr=log,env=env)
            h=wait_for(lambda:owned(u,app.pid,'SmoothBloodPreview'))
            wait_for(lambda:'SB_QA windows 1' in lines() and 'SB_QA draw_us ' in lines())
            x,y,w,height=rect(u,h);dpi=u.GetDpiForWindow(h);assert dpi>=96
            report['dpi']=dpi;report['initial_window_size']=[w,height]
            report['collapsed_screenshot']=snapshot('collapsed.png')
            # Mirror the core layout at the actual logical client size. There is
            # exactly one synthetic eligible window, so its slot spans the app tile.
            lw=w*96//dpi;lh=height*96//dpi
            pad=max(6,min(16,lw//60));bar=max(1,min(60,lh-2*pad));available=max(5,lw-pad*6)
            center=(2*pad+available*18//100+(available*42//100)//2)*dpi//96
            hover_at(center,(max(0,lh-bar-pad)+bar//2)*dpi//96)
            wait_for(lambda:'SB_QA thumbnail_open 1' in lines() and 'SB_QA thumbnail_move 1' in lines(),10)
            wait_for(lambda:rect(u,h)[3]>height*2,10)
            time.sleep(.3)
            report['expanded_window_size']=list(rect(u,h)[2:]);report['expanded_screenshot']=snapshot('expanded.png')
            assert u.PostMessageW(h,0x2a3,0,0)  # explicit leave in isolated QA
            wait_for(lambda:rect(u,h)[3]==height and 'SB_QA thumbnail_end 1' in lines(),10)
            report['native_dwm_register_move_unregister']=True
            assert u.PostMessageW(h,0x10,0,0)
            assert app.wait(10)==0,'native close failed'
            after=u.FindWindowW('Shell_TrayWnd',None);report['native_taskbar_visible_after']=bool(after and u.IsWindowVisible(after))
            assert report['native_taskbar_visible_after']==taskbar_before,'taskbar visibility changed'
            samples=sorted(int(v)/1000 for v in re.findall(r'^SB_QA draw_us (\d+)$',lines(),re.M));assert samples
            report['draw_cpu_wall_ms']={'n':len(samples),'p50':statistics.median(samples),'p95':samples[math.ceil(len(samples)*.95)-1],'max':samples[-1]}
            report['status']='PASS'
    except Exception as e:
        report['error']=f'{type(e).__name__}: {e}';raise
    finally:
        stop(app);stop(fix)
        (out/'report.json').write_text(json.dumps(report,indent=2),encoding='utf8')

if __name__=='__main__':
    require_ci()
    if sys.argv[1:2]==['--fixture']:fixture()
    elif sys.argv[1:2]==['--capture']:capture(int(sys.argv[2]),int(sys.argv[3]),sys.argv[4])
    else:
        p=argparse.ArgumentParser();p.add_argument('--exe',required=True);p.add_argument('--out',required=True)
        a=p.parse_args();main(a.exe,a.out)
