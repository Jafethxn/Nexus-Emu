# Música de fondo de Nexus Emu. Original: acordes largos, campanas suaves y aire. Es circular: lo que suena al final sigue al principio, y el bucle no tiene corte.
import numpy as np, wave
SR=44100; BAR=8.0; rng=np.random.default_rng(7)
f=lambda m:440*2**((m-69)/12)
chords=[(38,[54,57,61,64]),(35,[54,57,61,62]),(43,[55,59,62,64]),(45,[55,57,61,64]),(38,[54,57,61,64]),(42,[54,57,61,64]),(43,[54,55,59,62]),(45,[55,57,59,62])]
bells=[(4,66),(13,64),(20,62),(29,61),(36,66),(45,64),(52,62),(61,57)]
T=len(chords)*BAR+8; N=int(T*SR); t=np.arange(N)/SR; out=np.zeros((N,2))
def pad(m,a,b,amp,pan,bright):
    i0,i1=int(max(0,a)*SR),min(N,int(b*SR)); x=t[i0:i1]-a; L=b-a
    env=np.clip(x/3.2,0,1)**1.5*np.clip((L-x)/4.2,0,1)**1.5; s=np.zeros((len(x),2))
    for d,p in((-.09,-.6),(.0,0),(.08,.6)):
        w=f(m+d)*(1+.0009*np.sin(2*np.pi*(.11+.03*d)*x+m)); ph=2*np.pi*np.cumsum(w)/SR+rng.uniform(0,6.28)
        y=sum(np.sin(k*ph)*bright**(k-1)/k for k in range(1,6)); q=np.clip(.5+(pan+p)*.5,.05,.95)
        s+=y[:,None]*[np.sqrt(1-q),np.sqrt(q)]
    trem=1+.12*np.sin(2*np.pi*.07*x+m); out[i0:i1]+=s*(env*trem*amp)[:,None]
for i,(b,ns) in enumerate(chords):
    a=i*BAR; pad(b,a,a+BAR+4,.075,0,.22); pad(b+12,a,a+BAR+4,.03,0,.2)
    for j,n in enumerate(ns): pad(n,a+j*.35,a+BAR+4,.030,(j-1.5)*.4,.33); 
wet=out.copy()
for a,m in bells:
    i0=int(a*SR); x=t[i0:min(N,i0+6*SR)]-a; w=2*np.pi*f(m)
    y=(np.sin(w*x)*np.exp(-x*.8)+.12*np.sin(2.001*w*x)*np.exp(-x*2.2)+0)*np.clip(x/.12,0,1)**2*np.clip((6-x)/1.5,0,1)*.022
    q=.3+.4*((m*7)%10)/10
    for k,(d,g) in enumerate(((0,1),(.55,.42),(1.1,.2),(1.65,.09))):
        j=i0+int(d*SR); e=min(N,j+len(y)); r=q if k%2==0 else 1-q; out[j:e]+=(y[:e-j]*g)[:,None]*[np.sqrt(1-r),np.sqrt(r)]; 
# aire muy bajo
n=rng.normal(size=(N,2)); F=np.fft.rfftfreq(N,1/SR); 
S=np.fft.rfft(n,axis=0)*np.exp(-((np.log(np.maximum(F,1)/500))**2)/.9)[:,None]; air=np.fft.irfft(S,N,axis=0); air/=np.abs(air).max(); out+=air*(.012*(1+.5*np.sin(2*np.pi*t/16)))[:,None]
# sala: ruido que se apaga, sin graves
L=int(4.5*SR); ir=rng.normal(size=(L,2))*np.exp(-np.arange(L)/SR*1.5)[:,None]; M=1<<int(np.ceil(np.log2(N+L)))
fr=np.fft.rfftfreq(M,1/SR); H=np.fft.rfft(ir,M,axis=0)*(np.clip(fr/180,0,1)/(1+(fr/3200)**2))[:,None]
rev=np.fft.irfft(np.fft.rfft(out,M,axis=0)*H,M,axis=0)
C=int(len(chords)*BAR*SR)
def ring(x):
    r=np.zeros((C,2))
    for k in range(0,len(x),C): p=x[k:k+C]; r[:len(p)]+=p
    return r
dry,rev=ring(out),ring(rev); out=dry/np.sqrt((dry**2).mean())+.8*rev/np.sqrt((rev**2).mean())
fr=np.fft.rfftfreq(C,1/SR); eq=lambda x,lo,hi:np.fft.irfft(np.fft.rfft(x,axis=0)*(np.clip(fr/lo,0,1)/(1+(fr/hi)**4))[:,None],C,axis=0)
out=eq(out,50,1500)
# Todo al mismo nivel: ninguna parte sobresale.
G=np.exp(-.5*(np.minimum(np.arange(C),C-np.arange(C))/SR/1.2)**2); G/=G.sum()
for _ in range(3):
    lev=np.sqrt(np.fft.irfft(np.fft.rfft((out**2).mean(1))*np.fft.rfft(G),C)); out/=lev[:,None]
out=np.tanh(out*.33); out*=.32/np.abs(out).max()
r=[20*np.log10(np.sqrt((out[int(k*SR):int((k+2)*SR)]**2).mean())) for k in range(0,64,2)]
print('nivel cada 2 s: de %.1f a %.1f dB'%(min(r),max(r)), 'salto en la unión',float(np.abs(out[0]-out[-1]).max()), 'salto normal',float(np.abs(np.diff(out,axis=0)).max()))
out=np.vstack([out[-SR:],out,out[:SR]])  # Un segundo de más a cada lado: la app repite de 1 a 65.
w=wave.open('ambiente.wav','wb'); w.setparams((2,2,SR,0,'NONE','')); w.writeframes((out*32767).astype('<i2').tobytes()); w.close()
