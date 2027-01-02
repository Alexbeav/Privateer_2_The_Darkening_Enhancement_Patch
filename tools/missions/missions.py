"""Prints every Privateer 2 mission layout in plain words. missions.py <game folder> [output file]

MISSION?.IFF holds chunks NNNL: mission NNN, part A to D. A part is a list of int32: a command number, then its values.
0x7FFFFFFF before a value: that value names one of the mission's random picks. 0x7FFFFFFE: none. 0x7FFFFFFD: the player's nav point.
All meanings below were read from DARK.EXE (41 handlers, table at 0x4BB1B4). "?" marks the ones that are only likely.

 1 nav point for the ships that follow        21 delay of the carried ship
 2 end of part                                 22 name of the carried ship
 3 place a ship (see below)                    23 copies of the ship, each moved by x, y, z
 4 event: what, points, points needed, effect  26, 27 wait for the player to accept or decline
 5 second event on the same points slot        28 change the points needed
 6 create the ship now, not when it is needed? 29 time limit, in game frames
 7 name label (text from the DATA chunk)       30 jumps allowed (9999: no limit)
 8 pilot number                                31 next part on success, on failure (added to this part's number)
 9 life, or delay of a trigger in game frames  32 show a message on success, on failure
10 nav point the ship travels to               34 credits on success, on failure
11 comms menu                                  37 story flag set on success, on failure
12 flags: 4 holds its fire, 32 takes no damage 38 story variable, value on success; variable, value on failure
13 escapes instead of being destroyed          39 afterwards: 1 ships go back to normal, 2 ships leave
18 ship carried by the ship or trigger         40 story flag cleared on success, on failure
19 event, 20 second event, for the carried ship
Commands 0, 14-17, 24 and 25 do nothing. 33, 35 and 36 are stored and never read. 5, 20, 23, 27, 28, 29, 33, 35, 36 are in no mission.

Place a ship: type, first behaviour, second behaviour, x, y, z, leader, target, side.
 x, y, z are nav map units from the nav point. One unit is 16 units of space in flight. Ships within 128 units of the player are live.
 leader and target: 9999 nobody, 9998 the player, else a ship, counted from this one (-1 is the ship placed before it).
 About 50 of these numbers point at a trigger or at nothing. That is how the mission files are written.
 A behaviour is a small program in SPACE.IFF. 17 waits until the player is there, then starts the second behaviour.
 A trigger with 19 waits out its delay while the player is there, then turns into the ship it carries. 25 waits out its delay.
 A trigger with 21, 20 stops random encounters while the player is there. Behaviours come in pairs: even when live, odd when not.

A part is won when its points reach the sum of "points needed", and lost when they fall below zero, the jumps run out or time runs out."""
import struct,sys,zlib
ARGS=[0,1,0,9,4,2,0,1,1,1,1,1,1,0,0,0,0,0,3,4,2,1,1,4,0,0,0,0,1,1,1,2,2,2,2,2,2,2,4,1,2]
EVENT={0:'player comes close',1:'destroyed',2:'scooped up',3:'dropped again',6:'player arrives here',7:'leaves',8:"reaches the player's nav point",9:'scooped up',10:'reaches its destination',11:'attacked by another side',12:'rammed'}
EFFECT={0:'part is won',1:'part is lost',3:'reward multiplier +1',4:'reward multiplier -1',5:'starts its second behaviour',6:"empties the player's hold",7:'clears its flags',8:'goes back to normal behaviour',9:"joins the player's side",10:"clears its leader's flags",11:"clears its target's flags",12:'destroys its leader',13:'destroys its target',14:'is removed'}
SIDE={0:'player',2:'civilian',3:'military',4:'Kindred',5:'Jincilla',6:'Kiowan',7:'Chirichan',8:'Papogod'}
# Short names for the behaviours the missions use, from reading the programs in SPACE.IFF.
DOES={0:'stays put',1:'stays put',14:'jumps in, then second behaviour',34:'tumbles',46:'fights nearest enemy, then leaves',48:'fights, then leaves',50:'fights, then leaves',54:'holds position',56:'travels on, then fights',58:'travels to destination',64:'travels to destination',84:'gun turret',74:'drifts and turns slowly',88:'waits for the player\'s order, then travels to destination',96:'attacks its target',118:'gun turret',120:'follows leader, fights',126:'follows leader, attacks when target is near',134:'attacks when target is near',136:'patrols, attacks when target is near',138:'tumbles',142:'cruises',143:'stays put',148:'follows leader'}
def chunks(d,o,e):
    while o+8<=min(e,len(d)):
        t=d[o:o+4];n=struct.unpack('>I',d[o+4:o+8])[0]
        if t==b'FORM':yield from chunks(d,o+12,min(len(d),o+8+n) if n<e else len(d))
        else:yield t.decode('latin1'),d[o+8:o+8+n]
        o+=8+n+(n&1)
def strings(z):
    n=struct.unpack_from('<I',z)[0]//4
    return [z[o:z.find(b'\0',o)].decode('latin1') for o in struct.unpack_from('<%dI'%n,z)]
def parse(b):
    w=iter(struct.unpack('<%di'%(len(b)//4),b));r=[]
    def value():
        v=next(w)
        return 'random pick %d'%next(w) if v==0x7fffffff else {0x7ffffffe:'none',0x7ffffffd:"player's nav"}.get(v,v)
    for k in w:
        if not 0<=k<=40:raise ValueError('unknown command %d'%k)
        r.append((k,[value() for _ in range(ARGS[k])]))
        if k==2:break
    if r[-1][0]!=2 or next(w,None) is not None:raise ValueError('does not end where it should')
    return r
LIVE=lambda n:n-1 if n in(55,59,85,89,121,35) else n
def does(n):
    n=LIVE(n);return '%s (%s)'%(DOES[n],n) if n in DOES else 'behaviour %s'%n
def event(a,trigger=False):
    e,p,need,f=a;E='its delay is over' if trigger and e==1 else EVENT.get(e,'event %s'%e);s='when %s: %+d point%s'%(E,p,'' if abs(p)==1 else 's') if p else 'when %s:'%E
    if need:s+=', needs %s'%need
    return s+('' if f in(-1,2,15) else ('; ' if p or need else ' ')+EFFECT.get(f,'effect %s'%f))
def pair(what,a):return '%s: success %s, failure %s'%(what,*('-' if v in(-1,'none') else v for v in a))
def main():
    if len(sys.argv)<2:sys.exit('missions.py <game folder> [output file]')
    G=sys.argv[1]+'/';out=open(sys.argv[2],'w',encoding='utf-8') if len(sys.argv)>2 else sys.stdout
    E=open(G+'DARK.EXE','rb').read();pe=struct.unpack_from('<I',E,60)[0];n=struct.unpack_from('<H',E,pe+6)[0];so=pe+24+struct.unpack_from('<H',E,pe+20)[0]
    S=[struct.unpack_from('<8sIIII',E,so+40*i) for i in range(n)];off=lambda v:next(v-0x400000-s[2]+s[4] for s in S if s[2]<=v-0x400000<s[2]+s[3])
    T=strings(zlib.decompress(dict(chunks(open(G+'GAMEFLOW.IFF','rb').read(),0,1<<30))['TEXT'][12:]))
    def ship(t):return T[struct.unpack_from('<h',E,off(0x4C6910+t*72))[0]] if isinstance(t,int) and 0<=t<146 else 'type %s'%t
    parts=0;missions=0;unknown={}
    for f in 'MR0123456789':
        seen=set();C=list(chunks(open(G+'MISSION%s.IFF'%f,'rb').read(),0,1<<30));D=dict(C).get('DATA',b'')
        names=strings(zlib.decompress(D[12:])) if D[:4]==b'Def!' else []
        label=lambda i:'"%s"'%names[i] if isinstance(i,int) and 0<=i<len(names) else '#%s'%i
        for k,b in C:
            if k in('TEXT','DATA'):continue
            r=parse(b);parts+=1
            if len(r)==1:continue
            seen.add(k[:3]);print('\nMISSION%s %s part %s'%(f,k[:3],k[3]),file=out)
            num=0;trigger=False;L=[]
            who=lambda v:{9998:'player',9999:None}.get(v,'#%d'%(num+v) if isinstance(v,int) else v)
            for c,a in r:
                if c==3:
                    num+=1;t,b1,b2,x,y,z,lead,target,side=a;trigger=t==134
                    s='#%d %s at %s, %s, %s from nav, side %s'%(num,ship(t),x,y,z,SIDE.get(side,side))
                    if trigger:
                        s+={19:', releases its ship after a delay',18:', releases its ship after a delay',25:', timer'}.get(b1,', no random encounters here' if b1==21 and b2==20 else ', marker')
                        if b1 not in(19,18,25,21,1) or b2 not in(0,16,20,24):s+=' (behaviour %s, %s)'%(b1,b2)
                    else:s+=', '+(does(b2)+' once the player is there' if b1==17 else does(b2)+' after jumping in' if b1==15 else does(b1) if b1 in(55,59,85,89,121,0,1,35) else '%s, then %s'%(does(b1),does(b2)))
                    if who(lead):s+=', leader '+who(lead)
                    if who(target):s+=', target '+who(target)
                elif c==18:s='    carries %s, %s'%(ship(a[0]),does(a[2]) if a[1] in(14,15,16,17) else '%s, then %s'%(does(a[1]),does(a[2])))
                elif c in(4,19):s=('    ' if c==4 else '      that ship, ')+event(a,trigger and c==4)
                elif c==9:s='    %s %s'%('delay' if trigger else 'life',a[0])
                elif c==1:s='at nav point %s'%a[0]
                elif c==7:s='    name %s'%label(a[0])
                elif c==22:s='      name %s'%label(a[0])
                elif c==21:s='      life %s'%a[0]
                elif c==8:s='    pilot %s'%a[0]
                elif c==10:s='    travels to nav point %s'%a[0]
                elif c==11:s='    comms menu %s'%a[0]
                elif c==12:s='    flags %s'%a[0]+{4:', holds its fire',32:', takes no damage'}.get(a[0],'')
                elif c==13:s='    escapes instead of being destroyed'
                elif c in(26,27):s='waits for the player to accept or decline'
                elif c==30:s='jumps allowed: %s'%('no limit' if a[0]==9999 else a[0])
                elif c==31:s=pair('next part',['+%s'%v if isinstance(v,int) else 'mission ends' if v=='none' else v for v in a])
                elif c==32:s=pair('message',['yes' if v==1 else 'no' if v==0 else v for v in a])
                elif c==34:s=pair('credits',a)
                elif c==37:s=pair('story flag set',a)
                elif c==40:s=pair('story flag cleared',a)
                elif c==38:s=pair('story variable',['-' if v==-1 else '%s = %s'%(v,w) for v,w in(a[:2],a[2:])])
                elif c==39:s='afterwards the ships '+{1:'go back to normal',2:'leave'}.get(a[0],'%s'%a[0])
                elif c in(2,6):continue
                else:unknown[c]=unknown.get(c,0)+1;s='command %d %s'%(c,a)
                L.append('  '+s)
            print('\n'.join(L),file=out)
        missions+=len(seen)
    print('%d missions, %d parts, all read to the end. Commands without a name: %s'%(missions,parts,unknown or 'none'),file=sys.stderr)
main()
