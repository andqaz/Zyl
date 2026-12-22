/* Световое поле состоит из запечённого газового кольца и трёх слоёв частиц.
   Свечение луча хранится в спрайте и не требует размытия всего кадра. */
const lightfield = (() => {
  const canvas=document.querySelector('#space'), ctx=canvas.getContext('2d');
  const sky=document.createElement('canvas'), ink=sky.getContext('2d');
  let w,h,cx,cy,radius,frame,last=0,clock=0,route=0,thrust=0,enabled=false;
  function generator(seed){return ()=>((seed=(Math.imul(seed,1664525)+1013904223)>>>0)/4294967296);}
  const random=generator(851), tau=Math.PI*2;
  const tones=['255,157,102','217,114,174','117,153,255','255,221,168'];
  function flare(rgb){
    const sprite=document.createElement('canvas'); sprite.width=150;sprite.height=32;
    const c=sprite.getContext('2d'); c.scale(75,16);c.translate(1,1);
    const g=c.createRadialGradient(0,0,0,0,0,1);
    for(const [p,a] of [[0,1],[.09,.97],[.21,.51],[.44,.16],[1,0]])g.addColorStop(p,'rgba('+rgb+','+a+')');
    c.fillStyle=g;c.fillRect(-1,-1,2,2);return sprite;
  }
  const sprites=tones.map(flare);
  const particles=Array.from({length:510},(_,i)=>{
    const layer=i%3;
    return {angle:random()*tau,z:random(),rate:(.035+.038*random())*[.55,1.7,3.8][layer],size:(.7+random())*[.48,1.2,2.4][layer],length:.55+random()*2,sprite:sprites[Math.floor(random()*4)]};
  });
  // Рельсы и поперечные дуги используют одну проекцию. При движении камеры
  // ближайший пролёт заполняет экран, дальние постепенно выходят из дымки.
  function project(angle,z,distance){
    const r=1/z, bend=Math.sin(distance*.55+z*.34)-Math.sin(distance*.55);
    const a=angle+.17*Math.log(z)+.06*Math.sin(distance*.5);
    return [cx+radius*r*(1.65*Math.cos(a)+.53*bend),cy+radius*r*(1.09*Math.sin(a)-.2*bend)];
  }
  function backdrop(){
    const g=ink.createRadialGradient(cx,cy,0,cx,cy,Math.max(w,h)*.82);
    for(const [stop,color] of [[0,'#fff4d4'],[.007,'#ffdcaf'],[.025,'#a77472'],[.07,'#594363'],[.16,'#282542'],[.39,'#13132d'],[1,'#050712']])g.addColorStop(stop,color);
    ink.fillStyle=g;ink.fillRect(0,0,w,h);
  }
  const rails=Array.from({length:62},()=>({angle:random()*tau,color:tones[Math.floor(random()*4)],width:.38+random()**3*2.4}));
  function tunnel(distance){
    ctx.lineCap='round';ctx.globalCompositeOperation='lighter';
    for(const rail of rails){
      ctx.beginPath();
      for(let j=0;j<=30;j++){
        const z=19*Math.pow(.012,j/30),[x,y]=project(rail.angle,z,distance);
        if(j)ctx.lineTo(x,y);else ctx.moveTo(x,y);
      }
      for(const [width,alpha] of [[8,.032],[3,.085],[.7,.36]]){
        ctx.lineWidth=rail.width*width;ctx.strokeStyle='rgba('+rail.color+','+alpha+')';ctx.stroke();
      }
    }
    const gap=1.55,offset=distance%gap;
    for(let gate=12;gate>=0;gate--){
      const z=(gate+1)*gap-offset;
      if(z<.17)continue;
      const id=Math.floor(distance/gap)+gate;
      for(let arc=0;arc<3;arc++){
        const start=id*.66+arc*tau/3;
        ctx.beginPath();
        for(let j=0;j<=24;j++){
          const [x,y]=project(start+j/24*1.64,z,distance);
          if(j)ctx.lineTo(x,y);else ctx.moveTo(x,y);
        }
        const color=tones[(id+arc)%tones.length];
        const opacity=Math.min(.65,1.3/z)*Math.min(1,(19-z)/4);
        for(const [width,alpha] of [[16,.07],[6,.22],[1.5,.9]]){
          ctx.lineWidth=Math.max(.4,width/z);ctx.strokeStyle='rgba('+color+','+Math.max(0,alpha*opacity)+')';ctx.stroke();
        }
      }
    }
  }
  function resize(){
    w=canvas.clientWidth;h=canvas.clientHeight;if(!w||!h)return;
    const d=Math.min(devicePixelRatio,1.5);
    sky.width=canvas.width=Math.round(w*d);sky.height=canvas.height=Math.round(h*d);
    ink.setTransform(d,0,0,d,0,0);ctx.setTransform(d,0,0,d,0,0);
    cx=w*(w>700?.76:.63);cy=h*(w>700?.43:.31);radius=w>700?Math.min(w*.32,h*.64):w*.58;
    backdrop();draw();
  }
  function draw(){
    if(!w)return;
    ctx.drawImage(sky,0,0,w,h);
    tunnel(clock*.85+route*5.5);
    for(const p of particles){
      const t=(p.z+clock*p.rate*1.9+route*.57*p.size)%1;
      const r=.035+.26*t/(1.045-t),a=p.angle+.3*Math.log1p(r);
      const dx=Math.cos(a)*r*w*.87,dy=Math.sin(a)*r*h*.81,x=cx+dx,y=cy+dy;
      if(x< -80||x>w+80||y< -80||y>h+80)continue;
      const width=(1.7+p.size*r*3.2),length=(5+r*r*138)*p.length*(1+thrust)*p.size;
      ctx.save();ctx.translate(x,y);ctx.rotate(Math.atan2(dy,dx)+.08*r);
      ctx.globalAlpha=Math.min(.94,.18+r*.86);ctx.drawImage(p.sprite,-length*.5,-width*.65,length,width*1.3);ctx.restore();
    }
    ctx.globalCompositeOperation='source-over';
  }
  function tick(now){
    if(now-last>=25){clock+=Math.min(.08,(now-last)/1000)*(1+thrust*3);last=now;thrust*=.93;draw();}
    frame=requestAnimationFrame(tick);
  }
  function schedule(){cancelAnimationFrame(frame);last=performance.now();if(enabled&&!document.hidden)frame=requestAnimationFrame(tick);else draw();}
  window.addEventListener('resize',resize);document.addEventListener('visibilitychange',schedule);resize();
  return {
    /** Доля маршрута изменяет перспективу и ускоряет ближайшие лучи. */
    travel(value){thrust=Math.min(1,thrust+Math.abs(value-route)*8);route=value;if(!enabled)draw();},
    /** Отключает фоновый цикл при уменьшенном движении. */
    motion(value){enabled=value;schedule();}
  };
})();
