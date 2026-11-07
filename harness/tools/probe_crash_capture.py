"""Verify local-only Crashpad capture with an exception in our own new fixture.

No existing process is inspected or modified. RtlRaiseStatus is invoked only in
the child created below; this is a synthetic crash, not proof of the reported
heap-corruption root cause.
"""
import argparse
import ctypes as c
from ctypes import wintypes as w
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import time

ROOT=Path(__file__).resolve().parents[2]

def dump_exception(path):
    raw=path.read_bytes()
    if raw[:4]!=b'MDMP': return None
    count,directory=struct.unpack_from('<II',raw,8)
    code=pid=None
    for index in range(count):
        kind,size,offset=struct.unpack_from('<III',raw,directory+12*index)
        if kind==6: code=struct.unpack_from('<I',raw,offset+8)[0]
        if kind==15 and size>=12: pid=struct.unpack_from('<I',raw,offset+8)[0]
    return code,pid

def main():
    parser=argparse.ArgumentParser();parser.add_argument('--binary',type=Path,default=ROOT/'harness/out/grancypher_qt.exe');args=parser.parse_args()
    run=Path(tempfile.mkdtemp(prefix='grancypher_crash_capture_'));profile=run/'Grancypher/Profiles/SyntheticCrash';profile.mkdir(parents=True)
    (profile/'settings.json').write_text(json.dumps({'HomeUrl':'data:text/html,<title>Synthetic crash fixture</title>',
        'CheckForUpdatesOnStartup':False,'AutoCropGameContentOnPageLoad':False}),encoding='utf-8')
    dumps=run/'CrashReports'
    env=dict(os.environ,LOCALAPPDATA=str(run),BREAKPAD_DUMP_LOCATION=str(dumps),CEF_CRASH_REPORTER_SERVER_URL='')
    with (run/'stderr.log').open('w') as output:
        process=subprocess.Popen([str(args.binary.resolve()),'--profile','SyntheticCrash'],cwd=run,env=env,
            stdout=output,stderr=output,creationflags=subprocess.CREATE_NO_WINDOW)
        deadline=time.monotonic()+35
        log=run/'grancypher_host.log'
        while time.monotonic()<deadline:
            assert process.poll() is None,'fixture exited early'
            text=log.read_text(encoding='utf-8',errors='replace') if log.exists() else ''
            if '本地崩溃转储已启用' in text and '主窗格主框架加载完成' in text:break
            time.sleep(.1)
        else:raise TimeoutError('fixture not ready')
        # Trigger the specific exception code on a new thread in this own child.
        # Native DLL addresses are shared between same-bitness processes.
        k=c.WinDLL('kernel32',use_last_error=True)
        k.OpenProcess.argtypes=[w.DWORD,w.BOOL,w.DWORD];k.OpenProcess.restype=w.HANDLE
        k.GetModuleHandleW.argtypes=[w.LPCWSTR];k.GetModuleHandleW.restype=w.HMODULE
        k.GetProcAddress.argtypes=[w.HMODULE,c.c_char_p];k.GetProcAddress.restype=c.c_void_p
        k.CreateRemoteThread.argtypes=[w.HANDLE,c.c_void_p,c.c_size_t,c.c_void_p,c.c_void_p,w.DWORD,c.POINTER(w.DWORD)];k.CreateRemoteThread.restype=w.HANDLE
        k.CloseHandle.argtypes=[w.HANDLE]
        handle=k.OpenProcess(0x43a,False,process.pid);assert handle,c.get_last_error()
        try:
            start=k.GetProcAddress(k.GetModuleHandleW('ntdll.dll'),b'RtlRaiseStatus');assert start
            thread=k.CreateRemoteThread(handle,None,0,start,c.c_void_p(0xc0000374),0,None);assert thread,c.get_last_error()
            k.CloseHandle(thread)
        finally:k.CloseHandle(handle)
        status=process.wait(timeout=25)&0xffffffff
        assert status==0xc0000374,hex(status)
        deadline=time.monotonic()+15;match=None
        while time.monotonic()<deadline and match is None:
            for dump in dumps.rglob('*.dmp'):
                try:
                    if dump_exception(dump)==(0xc0000374,process.pid):match=dump;break
                except (OSError,struct.error):pass
            if match is None:time.sleep(.2)
        assert match,'no main-process heap-exception dump'
        result={'synthetic_exception':'0xc0000374','main_pid':process.pid,'dump':str(match),
                'upload_url':'none','root_cause_claimed_fixed':False}
        (run/'result.json').write_text(json.dumps(result,indent=2),encoding='utf-8')
        print(json.dumps(result,indent=2));print('Artifacts:',run)

if __name__=='__main__':main()
