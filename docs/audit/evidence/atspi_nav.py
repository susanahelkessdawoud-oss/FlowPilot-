import ctypes,sys,time
L=ctypes.CDLL('libatspi.so.0'); GC=ctypes.CDLL('libglib-2.0.so.0')
V=ctypes.c_void_p
def sig(n,r,a):
    f=getattr(L,n); f.restype=r; f.argtypes=a; return f
init=sig('atspi_init',ctypes.c_int,[]); getdesk=sig('atspi_get_desktop',V,[ctypes.c_int])
gname=sig('atspi_accessible_get_name',V,[V,V]); grole=sig('atspi_accessible_get_role_name',V,[V,V])
gcc=sig('atspi_accessible_get_child_count',ctypes.c_int,[V,V]); gch=sig('atspi_accessible_get_child_at_index',V,[V,ctypes.c_int,V])
gss=sig('atspi_accessible_get_state_set',V,[V]); sc=sig('atspi_state_set_contains',ctypes.c_int,[V,ctypes.c_int])
gact=sig('atspi_accessible_get_action_iface',V,[V]); doact=sig('atspi_action_do_action',ctypes.c_int,[V,ctypes.c_int,V])
GC.g_free.argtypes=[V]
def s(fn,o):
    p=fn(o,None)
    if not p: return ''
    v=ctypes.string_at(p).decode('utf8','replace'); GC.g_free(p); return v
init(); d=getdesk(0)
def app():
    for i in range(gcc(d,None)):
        a=gch(d,i,None)
        if a and 'flowpilot' in s(gname,a).lower(): return a
def walk(o,fn,depth=0):
    if depth>45: return
    fn(o,depth)
    for i in range(max(gcc(o,None),0)):
        c=gch(o,i,None)
        if c: walk(c,fn,depth+1)
def find(name,role):
    r=[]
    def f(o,dp):
        if not r and s(grole,o)==role and s(gname,o)==name: r.append(o)
    walk(app(),f); return r[0] if r else None
def click(name):
    b=find(name,'push button') or find(name,'toggle button')
    if not b: print('!! no button',name); return
    a=gact(b); doact(a,0,None)
def dump(title):
    print('=== SCREEN',title)
    seen=[]
    def f(o,dp):
        ss=gss(o)
        if ss and sc(ss,11):  # FOCUSABLE
            r=s(grole,o); n=s(gname,o)
            if r in ('scroll pane','panel','filler','viewport','list','table'): return
            seen.append((r,n))
    walk(app(),f)
    for r,n in seen:
        print(('  UNNAMED ' if not n else '  ok      ')+f"{r:14} | {n}")
    print('  focusable total',len(seen),'unnamed',sum(1 for r,n in seen if not n))
steps=sys.argv[1:]
for st in steps:
    if st.startswith('nav:'):
        click(st[4:]); time.sleep(1.3); dump(st[4:])
    elif st.startswith('click:'):
        click(st[6:]); time.sleep(1.0); dump('after '+st)
