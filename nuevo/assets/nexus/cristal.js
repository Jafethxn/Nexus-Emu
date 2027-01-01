/* Liquid Glass. Un lienzo WebGL dibuja el fondo y, encima, cada botón y panel como una lente de cristal:
   dobla lo que tiene detrás cerca del borde, separa un poco los colores y refleja la luz. Solo dibuja cuando algo cambia. */
const Glass=(()=>{
 const SEL='.pb,.stp,.pt,.chip,.pill,.padc,.seg,.tile,#info,#subs,#panel,#pmain',CLIP='#subs,#panel,#pmain,#plist,#cols,.pts';
 let lastVid=0,cv,gl,bgP,glP,tex,src,sx,ok=null,until=0,raf=0,stale=true,photo=null,fit='fill',lx=-1e4,ly=-1e4,press=0;
 const VS=`#version 300 es
in vec2 a;uniform vec4 R;uniform vec2 S;out vec2 q;void main(){vec2 p=R.xy+(a*.5+.5)*R.zw;q=p;gl_Position=vec4(p.x/S.x*2.-1.,1.-p.y/S.y*2.,0,1);}`;
 const BG=`#version 300 es
precision highp float;in vec2 q;uniform vec2 S;uniform sampler2D T;out vec4 o;void main(){o=vec4(textureLod(T,q/S,0.).rgb,1);}`;
 const GF=`#version 300 es
precision highp float;in vec2 q;out vec4 o;uniform sampler2D T;uniform vec2 S,C,H,P;uniform float r,D,refr,blur,edge,on,press;uniform vec4 tint;
float sd(vec2 p){vec2 k=abs(p)-H+r;return length(max(k,0.))+min(max(k.x,k.y),0.)-r;}
vec3 see(vec2 at){float l=blur*4.2;vec2 e=exp2(l)*.75/vec2(textureSize(T,0));vec2 u=at/S;
 return textureLod(T,u,l).rgb*.32+(textureLod(T,u+e,l).rgb+textureLod(T,u-e,l).rgb+textureLod(T,u+vec2(e.x,-e.y),l).rgb+textureLod(T,u+vec2(-e.x,e.y),l).rgb)*.17;}
void main(){vec2 p=q-C;float d=sd(p);
 if(d>1.5){float s=.30*exp(-d/(9.*D));o=vec4(0,0,0,s*smoothstep(16.*D,10.*D,d));return;}
 vec2 g=vec2(sd(p+vec2(1,0))-sd(p-vec2(1,0)),sd(p+vec2(0,1))-sd(p-vec2(0,1)));g=length(g)>.001?normalize(g):vec2(0);
 float B=min(min(H.x,H.y),20.*D),t=clamp(-d/B,0.,1.),h=sqrt(1.-(1.-t)*(1.-t)),bend=(1.-h)*(1.-h*.35);
 vec2 off=-g*bend*B*2.6*refr-p*.05*refr;float c=.16*refr;
 vec3 x=vec3(see(q+off*(1.-c)).r,see(q+off).g,see(q+off*(1.+c)).b);
 float y=dot(x,vec3(.3,.59,.11));x=mix(vec3(y),x,1.3);x=x*1.04+.045;
 x=mix(x,tint.rgb*(.55+.6*y)+tint.rgb*.35,tint.a);x+=on*.10;
 vec2 L=normalize(vec2(-.5,-.86));float a=dot(g,L),lit=pow(abs(a),1.7)*(a>0.?1.:.72);
 float line=exp(-pow((d+1.1*D)/(.95*D),2.)),soft=pow(1.-t,3.);
 x+=line*(.16+lit*.95+on*.55)*edge+soft*(lit*.16+on*.10)*edge;x-=soft*max(0.,-a)*.05;
 x+=press*exp(-dot(q-P,q-P)/(5200.*D*D))*.22;
 float k=smoothstep(.8,-.8,d);o=vec4(x*k,max(k,.0));}`;
 // La gota: en las barras de consolas, de Nintendo y de Ajustes, lo elegido es una gota que se levanta, va al dedo y se vuelve a asentar.
 const LF=`#version 300 es
precision highp float;in vec2 q;out vec4 o;uniform sampler2D A,T;uniform vec4 Ar,Lr;uniform vec2 C,H;uniform float r,D,up,lab,refr,edge,lit;
float sd(vec2 p){vec2 k=abs(p)-H+r;return length(max(k,0.))+min(max(k.x,k.y),0.)-r;}
vec3 bg(vec2 a){vec2 u=(a-Ar.xy)/Ar.zw;return texture(A,vec2(u.x,1.-u.y)).rgb;}
vec4 tx(vec2 a){vec2 u=(a-Lr.xy)/Lr.zw;return any(lessThan(u,vec2(0)))||any(greaterThan(u,vec2(1)))?vec4(0):texture(T,u)*lab;}
vec3 see(vec2 a){vec4 l=tx(a);return (bg(a)*mix(mix(.5,1.2,lit),1.12,up)+mix(.2*lit,.045+.05*lit,up))*(1.-l.a)+l.rgb;}
void main(){vec2 p=q-C;float d=sd(p);
 if(d>1.){float s=.34*up*exp(-d/(6.*D));o=vec4(0,0,0,s*smoothstep(15.*D,9.*D,d));return;}
 vec2 g=vec2(sd(p+vec2(1,0))-sd(p-vec2(1,0)),sd(p+vec2(0,1))-sd(p-vec2(0,1)));g=length(g)>.001?normalize(g):vec2(0);
 float B=min(min(H.x,H.y)*.72,15.*D),t=clamp(-d/B,0.,1.),h=sqrt(1.-(1.-t)*(1.-t)),b=(1.-h)*up*refr;
 vec2 f=-g*b*B*2.4*vec2(1,.42)-p*.09*up*min(vec2(1),30.*D/H);float c=.05+.34*b;
 vec3 x=vec3(0),w=vec3(0);for(int i=0;i<7;i++){float k=float(i)/6.;vec3 m=vec3(max(0.,1.-abs(k-.12)*2.4),max(0.,1.-abs(k-.5)*2.4),max(0.,1.-abs(k-.88)*2.4));x+=see(q+f*(1.+(k-.5)*2.*c))*m;w+=m;}x/=w;
 float a=dot(g,normalize(vec2(-.35,-.94))),rim=exp(-pow((d+1.6*D)/(1.1*D),2.)),ln=exp(-pow((d+.4*D)/(.6*D),2.)),so=pow(1.-t,2.6);
 vec3 bow=.5+.5*cos(6.283*(t*1.5+vec3(0,.33,.67))+a*2.);
 x+=up*edge*(rim*(.10+.62*pow(abs(a),2.))+so*bow*.20*(.3+abs(a)));x*=1.-ln*up*.55;x+=(1.-up)*rim*mix(.09,.75,lit);
 float k=smoothstep(.7,-.7,d);o=vec4(x*k,k);}`;
 // Los letreros de la barra, dibujados con el mismo cristal para que se doblen dentro de la gota.
 const TF=`#version 300 es
precision highp float;in vec2 q;out vec4 o;uniform sampler2D T;uniform vec4 Lr;uniform vec3 dim;void main(){vec4 l=texture(T,(q-Lr.xy)/Lr.zw);o=vec4(l.rgb*dim,l.a);}`;
 const ITEM='[data-tab],[data-nin],[data-col],[data-cat],[data-sub],[data-ps]',ON='[aria-current],[aria-pressed=true],[aria-selected=true]',pics=new Map();
 // Lo que se desplaza con el dedo lo mueve iOS por su cuenta y el lienzo llegaría tarde: ahí el cristal va en el propio botón (style.css).
 const nat=e=>{const h=e.parentElement?.closest('#panel,#pmain,#plist,#cols');return h&&(h.id==='panel'||h.id==='pmain'||h.dataset.fits==='0')};let slid=-1e4;
 const side=b=>b.id==='subs'||b.id==='plist';const bars=['tabs','cols','catl','subs','plist'].map(id=>({id,box:null,st:null,cv:document.createElement('canvas'),tex:null,sig:'',ok:false,dirty:true,up:false}));let lfP,tfP,copy,grab=null,last=0,skip=0;
 const pic=(k,make)=>{let i=pics.get(k);if(!i){i=new Image();i.onload=()=>{for(const b of bars)b.dirty=true;go()};i.src=make();if(pics.size>90)pics.clear();pics.set(k,i)}return i.complete&&i.naturalWidth?i:null};
 const labels=(b,it,D)=>{b.dirty=false;const o=it[0].getBoundingClientRect(),z=it.at(-1).getBoundingClientRect(),w=z.right-o.left+8,h=z.bottom-o.top+8,sig=[D,w|0,h|0,...it.map(e=>e.innerHTML.length+e.textContent+(e.firstElementChild?.src||''))].join('|');if(b.ok&&sig===b.sig)return;
  b.sig=sig;b.ok=true;b.w=w;b.h=h;const c=b.cv,x=c.getContext('2d');c.width=Math.ceil(w*D);c.height=Math.ceil(h*D);x.setTransform(D,0,0,D,(4-o.left)*D,(4-o.top)*D);x.fillStyle='#fff';x.textBaseline='alphabetic';
  for(const e of it){for(const m of e.querySelectorAll('svg,img,video')){const q=m.getBoundingClientRect();if(q.width<1)continue;let i=m;if(m.tagName==='svg'){const n=m.cloneNode(true),s=getComputedStyle(m);n.setAttribute('xmlns','http://www.w3.org/2000/svg');n.setAttribute('width',q.width*D);n.setAttribute('height',q.height*D);n.setAttribute('style',`color:#fff;fill:${s.fill==='none'?'none':'#fff'};stroke:${s.stroke==='none'?'none':'#fff'};stroke-width:${s.strokeWidth};stroke-linecap:round;stroke-linejoin:round`);const t=new XMLSerializer().serializeToString(n);i=pic(t,()=>'data:image/svg+xml;charset=utf-8,'+encodeURIComponent(t))}else if(m.tagName==='IMG'&&!m.complete)i=null;if(!i){b.ok=false;continue}
     const mw=i.naturalWidth||i.videoWidth,mh=i.naturalHeight||i.videoHeight,k=Math.min(q.width/mw,q.height/mh)||0;x.drawImage(i,q.left+(q.width-mw*k)/2,q.top+(q.height-mh*k)/2,mw*k,mh*k)}
   const tw=document.createTreeWalker(e,NodeFilter.SHOW_TEXT);for(let n;n=tw.nextNode();){if(!n.data.trim())continue;const g=document.createRange(),ls=[];for(const w of n.data.matchAll(/\S+/g)){g.setStart(n,w.index);g.setEnd(n,w.index+w[0].length);const q=g.getBoundingClientRect(),l=ls.at(-1);if(q.width<1)continue;if(l&&Math.abs(l.q.top-q.top)<3)l.t+=' '+w[0];else ls.push({q,t:w[0]})}if(!ls.length)continue;const s=getComputedStyle(n.parentElement);x.font=`${s.fontStyle} ${s.fontWeight} ${s.fontSize} ${s.fontFamily}`;if('letterSpacing'in x)x.letterSpacing=s.letterSpacing==='normal'?'0px':s.letterSpacing;const m=x.measureText(n.data),a=m.fontBoundingBoxAscent,d=m.fontBoundingBoxDescent;for(const{q,t}of ls)x.fillText(t,q.left,q.top+(q.height-a-d)/2+a)}}
  gl.activeTexture(gl.TEXTURE1);b.tex??=smooth();gl.bindTexture(gl.TEXTURE_2D,b.tex);gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL,true);gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,gl.RGBA,gl.UNSIGNED_BYTE,c);gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL,false);gl.activeTexture(gl.TEXTURE0)};
 const smooth=()=>{const t=gl.createTexture();gl.bindTexture(gl.TEXTURE_2D,t);for(const[k,v]of[[gl.TEXTURE_MIN_FILTER,gl.LINEAR],[gl.TEXTURE_MAG_FILTER,gl.LINEAR],[gl.TEXTURE_WRAP_S,gl.CLAMP_TO_EDGE],[gl.TEXTURE_WRAP_T,gl.CLAMP_TO_EDGE]])gl.texParameteri(gl.TEXTURE_2D,k,v);return t};
 const still=matchMedia('(prefers-reduced-motion:reduce)');
 // Dónde va la gota en este fotograma. Las medidas van respecto al primer botón, así ni el giro ni el desplazamiento la mueven.
 const step=(b,dt)=>{const el=$('#'+b.id),it=[...el.querySelectorAll(ITEM)];b.box=null;if(!it.length||!seen(it[0])||root.classList.contains('pausing')!==(b.id==='plist')||b.id==='plist'&&innerHeight>innerWidth){b.st=null;if(b.up){b.up=false;el.classList.remove('gota')}return false}
  const U=it[0].offsetHeight/(b.id==='tabs'?52:b.id==='subs'||b.id==='catl'?44:b.id==='plist'?36:34),rs=it.map(e=>e.getBoundingClientRect()),o=rs[0],ver=rs.length>1&&rs[1].top>o.top+4,z=rs.at(-1),cr=el.getBoundingClientRect(),ai=it.findIndex(e=>e.matches(ON));if(ai<0){b.st=null;return false}
  const key=it.map(e=>e.textContent).join('|'),mid=r=>ver?r.top+r.height/2-o.top:r.left+r.width/2-o.left,len=r=>ver?r.height:r.width;let t=mid(rs[ai]),tw=len(rs[ai]);const held=grab?.b===b;
  if(held){const f=(ver?grab.y-o.top:grab.x-o.left);t=Math.max(mid(o),Math.min(mid(z),f));let j=0;rs.forEach((r,i)=>{if(Math.abs(mid(r)-f)<Math.abs(mid(rs[j])-f))j=i});tw=len(rs[j]);if(!grab.moved)t=mid(rs[j])}
  let s=b.st;if(!s||s.key!==key||s.ver!==ver)s=b.st={key,ver,x:t,w:tw,v:0,vw:0,up:0,vu:0};
  if(still.matches){s.x=t;s.w=tw;s.up=0}else for(let n=Math.max(1,Math.ceil(dt/.006)),h=dt/n;n--;){const go=held||Math.abs(t-s.x)>3||Math.abs(s.v)>60?1:0,k=held&&grab.moved?900:230,c=held&&grab.moved?52:24;s.v+=(k*(t-s.x)-c*s.v)*h;s.x+=s.v*h;s.vw+=(260*(tw-s.w)-27*s.vw)*h;s.w+=s.vw*h;s.vu+=(330*(go-s.up)-27*s.vu)*h;s.up+=s.vu*h}
  const up=Math.max(0,Math.min(1.12,s.up)),busy=held||Math.abs(t-s.x)>.3||Math.abs(s.v)>4||s.up>.008||Math.abs(s.vu)>.05;if(!busy){s.x=t;s.w=tw;s.up=s.vu=s.v=s.vw=0}
  const fast=Math.min(1,Math.abs(s.v)/1500),cross=ver?o.width:o.height,hb=b.id==='tabs'?40*U:b.id==='catl'?35*U:b.id==='cols'?cross+7*U:cross,rest=ver||side(b)?cross:hb-6*U;
  let L=s.w+(ver||side(b)?0:b.id==='tabs'?4*U:0)+up*(ver?7*U:13*U)+fast*(ver?14:26)*U,Q=rest+up*(ver?6*U:(side(b)?6:13)*U)-fast*4*U;
  const c0=ver?[o.left+o.width/2,o.top+s.x]:[o.left+s.x,o.top+o.height/2],W=ver?Q:L,H=ver?L:Q;b.box={U,x:c0[0],y:c0[1],w:W,h:H,r:Math.min(H/2,W/2,ver||side(b)?(16+up*8)*U:99*U),up,o,cr,it,ai,
   cap:side(b)?null:{x:Math.max(o.left-5*U,cr.left+2*U),x1:Math.min(z.right+5*U,cr.right-2*U),y:o.top+o.height/2-hb/2,h:hb}};
  const fits=ver?el.scrollHeight<=el.clientHeight+1:el.scrollWidth<=el.clientWidth+1;if(el.dataset.fits!==String(+fits))el.dataset.fits=+fits;return busy};
 const drops=(D,W,H,dt,cap)=>{let busy=false;for(const b of bars){const m=step(b,dt);busy||=m;const x=b.box,el=$('#'+b.id);if(!x)continue;if(b.dirty||!b.ok)labels(b,x.it,D);const up=m&&b.ok;if(up!==b.up){b.up=up;el.classList.toggle('gota',up)}
   if(x.cap){const c=x.cap;cap(c.x,c.y,c.x1-c.x,c.h,c.h/2)}
   if(!up&&(side(b)||el.dataset.fits==='0'))continue;
   const pad=16*x.U,cx=[Math.max(0,x.cr.left-12*x.U),Math.max(0,x.cr.top-12*x.U),Math.min(W,x.cr.right+12*x.U),Math.min(H,x.cr.bottom+12*x.U)],R=[x.x-x.w/2-pad,x.y-x.h/2-pad,x.w+pad*2,x.h+pad*2];
   if(cx[2]<=cx[0]||cx[3]<=cx[1])continue;gl.scissor(Math.floor(cx[0]*D),Math.floor((H-cx[3])*D),Math.ceil((cx[2]-cx[0])*D),Math.ceil((cx[3]-cx[1])*D));
   const ax=Math.round(R[0]*D),ay=Math.round(R[1]*D),aw=Math.round(R[2]*D),ah=Math.round(R[3]*D);gl.activeTexture(gl.TEXTURE2);copy??=smooth();gl.bindTexture(gl.TEXTURE_2D,copy);gl.copyTexImage2D(gl.TEXTURE_2D,0,gl.RGB,ax,cv.height-ay-ah,aw,ah,0);
   const Lr=[(x.o.left-4)*D,(x.o.top-4)*D,b.cv.width,b.cv.height];gl.activeTexture(gl.TEXTURE1);gl.bindTexture(gl.TEXTURE_2D,b.tex);
   if(up){const i=x.it.findIndex((_,j)=>j!==x.ai),c=(getComputedStyle(x.it[Math.max(0,i)]).color.match(/[\d.]+/g)||[200,200,200]).map(n=>n/255);gl.useProgram(tfP.p);gl.uniform1i(tfP.u.T,1);gl.uniform2f(tfP.u.S,cv.width,cv.height);gl.uniform4f(tfP.u.R,...Lr);gl.uniform4f(tfP.u.Lr,...Lr);gl.uniform3f(tfP.u.dim,c[0],c[1],c[2]);gl.drawArrays(gl.TRIANGLE_STRIP,0,4)}
   const u=lfP.u,l=me().look;gl.useProgram(lfP.p);gl.uniform1i(u.A,2);gl.uniform1i(u.T,1);gl.uniform2f(u.S,cv.width,cv.height);gl.uniform4f(u.R,ax,ay,aw,ah);gl.uniform4f(u.Ar,ax,ay,aw,ah);gl.uniform4f(u.Lr,...Lr);gl.uniform2f(u.C,x.x*D,x.y*D);gl.uniform2f(u.H,x.w/2*D,x.h/2*D);gl.uniform1f(u.r,x.r*D);gl.uniform1f(u.D,D);gl.uniform1f(u.up,x.up);gl.uniform1f(u.lit,b.id==='plist'?1:0);gl.uniform1f(u.lab,up?1:0);gl.uniform1f(u.refr,(.35+.65*(l.gr??70)/70)*(side(b)?.62:1));gl.uniform1f(u.edge,(l.ge??70)/70);gl.drawArrays(gl.TRIANGLE_STRIP,0,4);gl.activeTexture(gl.TEXTURE0);gl.bindTexture(gl.TEXTURE_2D,tex)}
  return busy};
 const mk=(v,f)=>{const p=gl.createProgram();for(const[t,s]of[[gl.VERTEX_SHADER,v],[gl.FRAGMENT_SHADER,f]]){const h=gl.createShader(t);gl.shaderSource(h,s);gl.compileShader(h);if(!gl.getShaderParameter(h,gl.COMPILE_STATUS))throw Error(gl.getShaderInfoLog(h));gl.attachShader(p,h)}gl.bindAttribLocation(p,0,'a');gl.linkProgram(p);const u={};for(let i=0,n=gl.getProgramParameter(p,gl.ACTIVE_UNIFORMS);i<n;i++){const x=gl.getActiveUniform(p,i).name;u[x]=gl.getUniformLocation(p,x)}return{p,u}};
 const init=()=>{if(ok!==null)return ok;try{cv=$('#gl');if(cv.used){const n=cv.cloneNode();cv.replaceWith(n);cv=n}cv.used=true;gl=cv.getContext('webgl2',{alpha:false,antialias:false,powerPreference:'low-power'});if(!gl)return ok=false;bgP=mk(VS,BG);glP=mk(VS,GF);lfP=mk(VS,LF);tfP=mk(VS,TF);copy=null;for(const b of bars){b.tex=null;b.ok=false;b.sig=''}
   const b=gl.createBuffer();gl.bindBuffer(gl.ARRAY_BUFFER,b);gl.bufferData(gl.ARRAY_BUFFER,new Float32Array([-1,-1,1,-1,-1,1,1,1]),gl.STATIC_DRAW);gl.enableVertexAttribArray(0);gl.vertexAttribPointer(0,2,gl.FLOAT,false,0,0);
   tex=gl.createTexture();gl.bindTexture(gl.TEXTURE_2D,tex);for(const[k,v]of[[gl.TEXTURE_MIN_FILTER,gl.LINEAR_MIPMAP_LINEAR],[gl.TEXTURE_MAG_FILTER,gl.LINEAR],[gl.TEXTURE_WRAP_S,gl.CLAMP_TO_EDGE],[gl.TEXTURE_WRAP_T,gl.CLAMP_TO_EDGE]])gl.texParameteri(gl.TEXTURE_2D,k,v);
   src=document.createElement('canvas');sx=src.getContext('2d');cv.addEventListener('webglcontextlost',e=>{e.preventDefault();ok=null;gl=null;setTimeout(()=>{if(!document.hidden)Glass.wake()},400)},{once:true});ok=true}catch(e){console.warn(e);ok=false}return ok};
 const draw=(m,w,h,how)=>{const mw=m.videoWidth||m.naturalWidth||m.width,mh=m.videoHeight||m.naturalHeight||m.height;if(!mw)return;if(how==='fill')return sx.drawImage(m,0,0,w,h);const k=(how==='cover'?Math.max:Math.min)(w/mw,h/mh);sx.drawImage(m,(w-mw*k)/2,(h-mh*k)/2,mw*k,mh*k)};
 const paint=()=>{const w=1024,h=Math.max(1,Math.round(1024*innerHeight/innerWidth));if(src.width!==w||src.height!==h){src.width=w;src.height=h}
  const cs=getComputedStyle(root);
  if(root.classList.contains('pausing')){sx.fillStyle='#000';sx.fillRect(0,0,w,h);if(photo)draw(photo,w,h,fit);sx.fillStyle='rgb(4 6 5/.38)';sx.fillRect(0,0,w,h)}
  else{sx.fillStyle=getComputedStyle($('#bg')).backgroundColor;sx.fillRect(0,0,w,h);const m=$('#custom').firstElementChild;if(m){draw(m,w,h,'cover');const T=aniOn()&&aniTint();if(T){sx.globalCompositeOperation='color';sx.fillStyle=T.color;sx.fillRect(0,0,w,h);if(T.light>1){sx.globalCompositeOperation='lighter';sx.globalAlpha=Math.min(1,T.light-1);sx.drawImage(src,0,0);sx.globalAlpha=1}sx.globalCompositeOperation='source-over';if(T.light<1){sx.fillStyle=`rgb(0 0 0/${1-T.light})`;sx.fillRect(0,0,w,h)}}}else if(!$('#neb').hidden){sx.imageSmoothingQuality='high';draw($('#neb'),w,h,'cover')}
   const v=+cs.getPropertyValue('--veil')||0;if(v){sx.fillStyle=`rgb(0 0 0/${v})`;sx.fillRect(0,0,w,h)}}
  gl.bindTexture(gl.TEXTURE_2D,tex);gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL,false);gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,gl.RGBA,gl.UNSIGNED_BYTE,src);gl.generateMipmap(gl.TEXTURE_2D);stale=false};
 const seen=e=>e.isConnected&&e.offsetParent!==null||getComputedStyle(e).position==='fixed'&&!e.hidden;
 const frame=()=>{raf=0;if(!root.classList.contains('lg')||!gl||root.classList.contains('away')&&!root.classList.contains('pausing'))return;const now=performance.now(),vid=$('#custom video')&&!root.classList.contains('pausing');const due=vid&&now-lastVid>31;if(vid&&!due&&!stale&&now>=until&&!press&&!last){raf=requestAnimationFrame(frame);return}if(due)lastVid=now;   // Con un video de fondo basta con 30 veces por segundo, si no se mueve nada más.
  if(stale||due)try{paint()}catch(e){console.warn(e);ok=false;gl=null;root.classList.remove('lg');root.classList.add('lgc');return}   // Sin permiso para leer la imagen: cristal sencillo.
 
  const D=Math.min(2,devicePixelRatio||1),W=innerWidth,H=innerHeight;if(cv.width!==Math.round(W*D)||cv.height!==Math.round(H*D)){cv.width=Math.round(W*D);cv.height=Math.round(H*D)}
  gl.viewport(0,0,cv.width,cv.height);gl.disable(gl.BLEND);gl.disable(gl.SCISSOR_TEST);gl.bindTexture(gl.TEXTURE_2D,tex);
  gl.useProgram(bgP.p);gl.uniform4f(bgP.u.R,0,0,cv.width,cv.height);gl.uniform2f(bgP.u.S,cv.width,cv.height);gl.drawArrays(gl.TRIANGLE_STRIP,0,4);
  const goC=(()=>{const L=me().look,s=Math.min(1,(L.s*1.5+14)/100),f=k=>{k=(k+L.h/30)%12;return Math.min(1,(.8-s*.2*Math.max(-1,Math.min(k-3,9-k,1)))*1.12)};return[f(0),f(8),f(4)]})();   // El color de Jugar, el mismo que --go.
  const L=me().look,u=glP.u,box=root.classList.contains('pausing')?$('#pause'):$('#app');gl.enable(gl.BLEND);gl.blendFunc(gl.ONE,gl.ONE_MINUS_SRC_ALPHA);gl.enable(gl.SCISSOR_TEST);gl.useProgram(glP.p);
  gl.uniform2f(u.S,cv.width,cv.height);gl.uniform1f(u.D,D);gl.uniform1f(u.refr,(L.gr??70)/70);gl.uniform1f(u.edge,(L.ge??70)/70);gl.uniform2f(u.P,lx*D,ly*D);
  for(const e of box.querySelectorAll(SEL)){if(!seen(e)||e.id==='info'&&!e.childElementCount||e.matches('[data-nin],[data-col]')||nat(e))continue;const b=e.getBoundingClientRect();if(b.width<8||b.height<8||b.bottom<0||b.top>H||b.right<0||b.left>W)continue;
   const s=getComputedStyle(e),big=/^(info|subs|panel|pmain)$/.test(e.id),r=Math.min(parseFloat(s.borderTopLeftRadius)||0,b.width/2,b.height/2),ce=e.parentElement?.closest(CLIP),cb=ce?.getBoundingClientRect(),m=ce?.id==='plist'?12:0,cp=cb&&{left:cb.left-m,top:cb.top-m,right:cb.right+m,bottom:cb.bottom+m},pad=16;
   const x0=Math.max(0,b.left-pad,cp?cp.left:0),y0=Math.max(0,b.top-pad,cp?cp.top:0),x1=Math.min(W,b.right+pad,cp?cp.right:W),y1=Math.min(H,b.bottom+pad,cp?cp.bottom:H);if(x1<=x0||y1<=y0)continue;
   gl.scissor(Math.floor(x0*D),Math.floor((H-y1)*D),Math.ceil((x1-x0)*D),Math.ceil((y1-y0)*D));
   const on=e.dataset.ps&&W>H?0:e.matches('.kf,[aria-current],[aria-pressed=true],.on')?1:0,go=e.matches('.go');
   gl.uniform4f(u.R,(b.left-pad)*D,(b.top-pad)*D,(b.width+pad*2)*D,(b.height+pad*2)*D);gl.uniform2f(u.C,(b.left+b.width/2)*D,(b.top+b.height/2)*D);gl.uniform2f(u.H,b.width/2*D,b.height/2*D);gl.uniform1f(u.r,Math.max(1,r)*D);
   gl.uniform1f(u.blur,big?Math.min(1,(L.gb??35)/100+.35):(L.gb??35)/100*.8);gl.uniform1f(u.on,on);gl.uniform1f(u.press,press);
   if(go)gl.uniform4f(u.tint,...goC,.86);else gl.uniform4f(u.tint,.05,.07,.06,big?.42:.16);gl.drawArrays(gl.TRIANGLE_STRIP,0,4)}
  const cap=(x,y,w,h,r)=>{const p=16;gl.useProgram(glP.p);gl.scissor(Math.floor((x-p)*D),Math.floor((H-y-h-p)*D),Math.ceil((w+p*2)*D),Math.ceil((h+p*2)*D));gl.uniform4f(u.R,(x-p)*D,(y-p)*D,(w+p*2)*D,(h+p*2)*D);gl.uniform2f(u.C,(x+w/2)*D,(y+h/2)*D);gl.uniform2f(u.H,w/2*D,h/2*D);gl.uniform1f(u.r,r*D);gl.uniform1f(u.blur,(L.gb??35)/100*.8);gl.uniform1f(u.on,0);gl.uniform1f(u.press,0);gl.uniform4f(u.tint,.05,.07,.06,.2);gl.drawArrays(gl.TRIANGLE_STRIP,0,4)};
  const mv=drops(D,W,H,Math.min(.034,last?Math.max(.001,(now-last)/1000):.016),cap);last=mv?now:0;
  if(press>0&&!held)press=Math.max(0,press-.06);if(now<until||vid||press>0||mv)raf=requestAnimationFrame(frame)};
 let held=false;const go=(ms=450)=>{until=Math.max(until,performance.now()+ms);if(!raf&&root.classList.contains('lg'))raf=requestAnimationFrame(frame)};
 new MutationObserver(l=>{if(l.some(m=>m.target.id!=='gl'&&m.target.id!=='clock')){for(const b of bars)b.dirty=true;go()}}).observe(document.body,{subtree:true,childList:true,attributes:true,attributeFilter:['class','hidden','style','aria-pressed','aria-current','aria-selected','inert']});
 addEventListener('scroll',e=>{const n=performance.now(),b=bars.find(b=>b.id===e.target.id);if(b&&n-slid<900){slid=n;b.st=null;if(b.up){b.up=false;e.target.classList.remove('gota')}}go(250)},{capture:true,passive:true});addEventListener('resize',()=>{stale=true;for(const b of bars){b.dirty=true;b.st=null}go()});document.fonts?.addEventListener?.('loadingdone',()=>{for(const b of bars){b.dirty=true;b.sig=''}go()});
 addEventListener('pointerdown',e=>{held=true;press=1;lx=e.clientX;ly=e.clientY;go()},{capture:true,passive:true});addEventListener('pointermove',e=>{if(held){lx=e.clientX;ly=e.clientY;go(120)}},{capture:true,passive:true});
 for(const t of['pointerup','pointercancel'])addEventListener(t,()=>{held=false;go()},{capture:true,passive:true});
 // Lo que se está desplazando no lleva gota: el lienzo llegaría tarde y el cristal se saldría. Solo se levanta desde lo elegido.
 const drop=b=>{b.st=null;if(b.up){b.up=false;$('#'+b.id).classList.remove('gota')}};
 // El dedo sobre una barra: la gota se levanta y lo sigue; al soltar se queda en el botón más cercano.
 addEventListener('pointerdown',e=>{if(!root.classList.contains('lg')||!e.isPrimary)return;const b=bars.find(b=>b.box&&e.target.closest?.('#'+b.id)),i=e.target.closest?.(ITEM);if(b&&i&&$('#'+b.id).dataset.fits==='0'&&!i.matches(ON)){drop(b);return}if(b&&i)grab={b,id:e.pointerId,x:e.clientX,y:e.clientY,x0:e.clientX,y0:e.clientY,moved:false}},{capture:true,passive:true});
 addEventListener('pointermove',e=>{if(!grab||e.pointerId!==grab.id)return;grab.x=e.clientX;grab.y=e.clientY;if(Math.hypot(e.clientX-grab.x0,e.clientY-grab.y0)>9)grab.moved=true;go(120)},{capture:true,passive:true});
 addEventListener('pointercancel',()=>{grab=null;slid=performance.now();for(const b of bars)if($('#'+b.id).dataset.fits==='0')drop(b);go()},true);
 addEventListener('pointerup',e=>{if(!grab||e.pointerId!==grab.id)return;const{b,moved}=grab,x=b.box;grab=null;go();if(!moved||!x)return;skip=performance.now()+400;const v=b.st?.ver;let n=null,m=1e9;for(const i of x.it){const r=i.getBoundingClientRect(),d=Math.abs(v?r.top+r.height/2-e.clientY:r.left+r.width/2-e.clientX);if(d<m){m=d;n=i}}if(n?.isConnected&&!n.matches(ON))n.click()},true);
 addEventListener('click',e=>{if(e.isTrusted&&performance.now()<skip){skip=0;e.stopPropagation();e.preventDefault()}},true);
 $('#custom').addEventListener('load',()=>{stale=true;go()},true);
 return{set(){for(const b of bars){b.st=null;b.up=false;$('#'+b.id).classList.remove('gota')}grab=null;last=0;const want=!!me().look.glass,can=want&&init();root.classList.toggle('lg',!!can);root.classList.toggle('lgc',want&&!can);stale=true;go();for(const t of[90,400])setTimeout(()=>{stale=true;go()},t)},
  // Al volver a la app, iOS puede haber tirado el lienzo: se hace otro.
  wake(){if(gl?.isContextLost()){gl=null;ok=null}if(!gl&&ok===null&&me().look.glass)this.set();else{stale=true;go()}},
  photo(i,how){photo=i;fit=how;stale=true;go()},go}})();

/* La barra de desplazar: ancha, para agarrarla con el dedo. La del sistema no se puede coger. */
(()=>{const all=['subs','panel','plist','pmain'].map(id=>{const list=$('#'+id),bar=document.createElement('div');bar.className='sb';bar.innerHTML='<i></i>';bar.hidden=true;list.after(bar);return{list,bar}});let raf=0;
 const place=()=>{raf=0;for(const o of all){const{list:l,bar:b}=o,r=l.getBoundingClientRect(),more=l.scrollHeight-l.clientHeight,show=more>6&&r.height>60&&l.offsetParent!==null&&getComputedStyle(l).overflowY!=='hidden';if(b.hidden===show)b.hidden=!show;if(l.classList.contains('sbs')!==show)l.classList.toggle('sbs',show);if(!show)continue;
   const edge=Math.min(20,r.height*.08),track=r.height-edge*2,h=Math.max(54,track*l.clientHeight/l.scrollHeight);o.k=more/Math.max(1,track-h);const y=r.top+edge+Math.max(0,Math.min(more,l.scrollTop))/o.k;b.style.height=h+'px';b.style.transform=`translate(${r.right}px,${y}px) translateX(-100%)`}},
  ask=()=>{raf||=requestAnimationFrame(place)};
 for(const o of all){const{list:l,bar:b}=o;l.addEventListener('scroll',ask,{passive:true});new ResizeObserver(ask).observe(l);new MutationObserver(ask).observe(l,{childList:true,subtree:true,attributes:true,attributeFilter:['hidden','class']});
  b.addEventListener('pointerdown',e=>{e.preventDefault();e.stopPropagation();b.setPointerCapture(e.pointerId);o.y=e.clientY;o.t=l.scrollTop;b.classList.add('held')});
  b.addEventListener('pointermove',e=>{if(b.classList.contains('held'))l.scrollTop=o.t+(e.clientY-o.y)*o.k});
  for(const t of['pointerup','pointercancel'])b.addEventListener(t,()=>b.classList.remove('held'))}
 new MutationObserver(ask).observe(root,{attributes:true,attributeFilter:['class']});for(const q of['#set','#pause','#app'])$(q)&&new MutationObserver(ask).observe($(q),{attributes:true,attributeFilter:['hidden','class']});addEventListener('resize',ask);ask()})();
