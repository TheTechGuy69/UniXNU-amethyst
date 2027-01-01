# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Notes for archive_list.py, only when BUILD_NOTES names a folder and PYTHONPATH this one: every Python of an archive build writes down its start, its end, the programs it
starts and the project files it and its compilers read. It changes nothing the build does; the same bytes come out (checked 2027-01-01)."""
import os
if os.environ.get('BUILD_NOTES'):
    import atexit, itertools, json, resource, subprocess, sys, threading, time
    _name = f"{os.environ['BUILD_NOTES']}/{os.getpid()}-{time.time_ns()}"; _f = open(_name + '.jsonl', 'a', buffering=1); _lock = threading.Lock(); _read = set()
    _top = os.path.expanduser('~/unixnu/')
    _count = itertools.count()
    def _w(**k):
        try:
            with _lock: _f.write(json.dumps(k) + '\n')
        except Exception: pass
    def _note(p, cwd=None):
        try:
            p = os.path.normpath(os.path.join(cwd or os.getcwd(), os.fsdecode(p)))
            if p.startswith(_top): _read.add(p)
        except Exception: pass
    def _end():
        r = resource.getrusage(resource.RUSAGE_CHILDREN); s = resource.getrusage(resource.RUSAGE_SELF)
        _w(e='end', t=time.time(), pid=os.getpid(), cpu=r.ru_utime + r.ru_stime + s.ru_utime + s.ru_stime, mb=max(r.ru_maxrss, s.ru_maxrss) // 1024, read=sorted(_read))
    def _hook(event, args):
        if event == 'open' and isinstance(args[0], (str, bytes)) and not (isinstance(args[1], str) and set(args[1]) & set('wax+')) and not (args[1] is None and isinstance(args[2], int) and args[2] & 3): _note(args[0])
        elif event == 'os.exec': _end()   # exec: atexit does not run
    _argv = [a.decode(errors='replace') for a in open('/proc/self/cmdline', 'rb').read().split(b'\0')[:-1]]
    _w(e='start', t=time.time(), pid=os.getpid(), ppid=os.getppid(), argv=_argv[:8]); atexit.register(_end); sys.addaudithook(_hook)
    _init = subprocess.Popen.__init__
    def init(self, args, *a, **k):
        try:
            v = [os.fsdecode(x) for x in args] if isinstance(args, (list, tuple)) else []; cwd = os.fsdecode(k['cwd']) if k.get('cwd') else os.getcwd()
            for x in v[1:]:
                if not x.startswith('-') and os.path.isfile(os.path.join(cwd, x)): _note(x, cwd)
            if v:
                name = os.path.basename(v[0]); cc = name.startswith(('clang', 'cc', 'c++', 'gcc', 'g++', 'xcrun')); h = None
                if cc and not a: h = f'{_name}-{next(_count)}.headers'; k['env'] = dict(os.environ if k.get('env') is None else k['env'], CC_PRINT_HEADERS='1', CC_PRINT_HEADERS_FILE=h)   # clang writes the headers it read there, nothing else changes
                _w(e='run', t=time.time(), pid=os.getpid(), program=name, compiles=cc, cwd=cwd, headers=h)
        except Exception: pass
        _init(self, args, *a, **k)
    subprocess.Popen.__init__ = init
