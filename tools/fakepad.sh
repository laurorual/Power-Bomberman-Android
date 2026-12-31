#!/usr/bin/env bash
# T2: a gamepad (Xbox layout) that exists only while this runs.   tools/fakepad.sh [-n PADS] KEY...   keys: u d l r a b x y lb rb start select mode wN
#   tools/fakepad.sh [-n PADS] - < FIFO    reads "PAD KEY..." lines and plays them at once, until the end of the input
# More than one pad: the keys go to the last one.
set -euo pipefail
pads=1; [ "${1:-}" != -n ] || { pads=$2; shift 2; }
python3 -I /dev/fd/9 "$pads" "$@" 9<<'P' | adb shell uinput -
import sys,json,time
n=int(sys.argv[1]); keys=sys.argv[2:]
B={'a':304,'b':305,'x':307,'y':308,'lb':310,'rb':311,'select':314,'start':315,'mode':316}
def out(o): print(json.dumps(o),flush=True)
for i in range(1,n+1):
    out({"id":i,"command":"register","name":"PB test pad %d"%i,"vid":0x045e,"pid":0x028e,"bus":"usb",
     "configuration":[{"type":100,"data":[1,3]},{"type":101,"data":list(B.values())+[317,318]},{"type":103,"data":[0,1,16,17]}],
     "abs_info":[{"code":c,"info":{"value":0,"minimum":-32768,"maximum":32767,"fuzz":16,"flat":128,"resolution":0}} for c in (0,1)]+
                [{"code":c,"info":{"value":0,"minimum":-1,"maximum":1,"fuzz":0,"flat":0,"resolution":0}} for c in (16,17)]})
out({"id":n,"command":"delay","duration":2500})
D={'u':(17,-1),'d':(17,1),'l':(16,-1),'r':(16,1)}
keys_live=keys==['-']
def play(p,keys):
    for k in keys:
        if k[0]=='w' and k[1:].isdigit(): 
            if keys_live: time.sleep(int(k[1:]))
            else: out({"id":p,"command":"delay","duration":int(k[1:])*1000})
            continue
        t,c,v=(3,)+D[k] if k in D else (1,B[k],1)
        for x in (v,0):
            out({"id":p,"command":"inject","events":[t,c,x,0,0,0]})
            # uinput counts its delays from the start: with keys that come later they would all be over
            if keys_live: time.sleep(.12)
            else: out({"id":p,"command":"delay","duration":120})
if keys==['-']:
    for l in sys.stdin: play(int(l.split()[0]),l.split()[1:])
else: play(n,keys)
P
