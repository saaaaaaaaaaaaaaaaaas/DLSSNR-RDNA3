"""Generate two 24-frame SDR fixtures for run_sequence with normalized backward vectors, forward depth and disocclusion masks."""
from pathlib import Path
import numpy as np
from PIL import Image
def generate(path,seed=71,w=512,h=288):
 path.mkdir(exist_ok=True)
 rng=np.random.default_rng(seed)
 y,x=np.indices((h,w),dtype='f')
 prev=None
 for i in range(24):
    camera=min(i,18)*2.35
    u=x+camera
    lum=np.clip((u/w-.12)*42,0,44)+2
    wall=lum*(.88+.12*np.sin(u*.22)+.13*np.cos(y*.32)) + (u//19%2)*2
    wall=np.where(y<h*.2,115+20*np.sin(u*.19),wall)
    wall=np.where((u%90<3)&(y<h*.7),80,wall)
    rgb=wall[...,None]*np.array([1.05,.96,.81])
    a=(u-w*.23-min(i,18)*w*.028)
    mask=((a/26)**2+((y-h*.58)/65)**2<1)|((np.abs(a+32)<2)&(y>52)&(y<232))
    rgb[mask]=np.where((y[mask]%18<3)[:,None],[52,57,65],[7,10,16])
    rgb+=rng.normal(0,.85,rgb.shape)
    if seed!=71:
        rgb*=.62+.35*np.sin(i*.51)
    rgba=np.concatenate([rgb,np.full((h,w,1),255)],axis=2).round().clip(0,255).astype('u1')
    rgba.tofile(path/f'in-{i:02}.rgba8')
    if i==9:Image.fromarray(rgba).save(path/'preview.png')
    depth=np.where(mask,.32,.76).astype('f')
    depth.tofile(path/f'depth-{i:02}.f32')
    mv=np.zeros((h,w,2),'f')
    if 0<i<=18:mv[...,0]=2.35/w-mask*.028
    mv.tofile(path/f'motion-{i:02}.f32')
    ix=np.clip(np.rint(x+mv[...,0]*w).astype(int),0,w-1)
    exposed=~mask & prev[np.arange(h)[:,None],ix] if i else np.zeros_like(mask)
    exposed.astype('u1').tofile(path/f'exposed-{i:02}.u8')
    prev=mask
if __name__=='__main__':
 generate(Path('dark'))
 generate(Path('pulse'),94)
