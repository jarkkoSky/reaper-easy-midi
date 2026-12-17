# Easy Midi acoustic kit, 2026-12-17. GPL-2. Run with Python 3, NumPy and FluidSynth 2.
# Render GM Standard percussion to dry mono PCM, trim leading silence, balance and fade tails.
import ctypes as c, numpy as np, base64, json
from pathlib import Path
lib=c.CDLL('libfluidsynth.so.3')
P,I,S=c.c_void_p,c.c_int,c.c_char_p
def function(name,result,*args):
    f=getattr(lib,name)
    f.restype=result
    f.argtypes=args
    return f
settings=function('new_fluid_settings',P)()
rate=32000
function('fluid_settings_setnum',I,P,S,c.c_double)(settings,b'synth.sample-rate',rate)
for key in [b'synth.reverb.active',b'synth.chorus.active']:
    function('fluid_settings_setint',I,P,S,I)(settings,key,0)
synth=function('new_fluid_synth',P,P)(settings)
sf=function('fluid_synth_sfload',I,P,S,I)(synth,b'TimGM6mb.sf2',1)
assert sf>=0
assert function('fluid_synth_program_select',I,P,I,I,I,I)(synth,9,sf,128,0)==0
kit={}
peaks=dict([(49,.22),(51,.18),(46,.16),(42,.15),(50,.34),(41,.37),(38,.41),(35,.39)])
for note in range(35,82):
    peak=peaks.get(note,.28)
    function('fluid_synth_all_sounds_off',I,P,I)(synth,9)
    assert function('fluid_synth_noteon',I,P,I,I,I)(synth,9,note,106)==0
    x=np.zeros(rate*4,dtype=np.float32)
    y=x.copy()
    assert function('fluid_synth_write_float',I,P,I,P,I,I,P,I,I)(synth,len(x),x.ctypes.data,0,1,y.ctypes.data,0,1)==0
    x+=y
    x/=np.max(abs(x))
    active=np.flatnonzero(abs(x)>.002)
    x=x[max(0,active[0]-24):active[-1]+500]
    x[-480:]*=np.linspace(1,0,480)
    x*=peak
    print(note,round(len(x)/rate,3),round(np.sqrt(np.mean(x[:3200]**2)),3),round(rate*np.argmax(abs(np.fft.rfft(x[:3200])))/3200))
    kit[note]=base64.b64encode((x*32767).astype('<i2').tobytes()).decode()
Path('kit.js').write_text('// TimGM6mb, GPL-2. See credits.txt, COPYING.txt and render.py.\nconst acousticKit='+json.dumps(kit)+';\n')
