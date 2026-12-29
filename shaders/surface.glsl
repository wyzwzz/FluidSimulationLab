// Orthographic sphere approximation in the local tangent plane of a
// perspective projection. Reversed eye depth occupies the upper 24 bits.
const float radius=.52;
int pixel(ivec2 p){return p.y*int(screen)+p.x;}
#ifdef PASS_splat
shared uint zTile[1024],tTile[1024];
#endif
void splat(ivec2 q){
    vec4 particle=imageLoad(positions,q);
    if(particle.w<=0.)return;
    vec3 p=(particle.xyz-target)*camera();
    float z=u.distanceToTarget*96.-p.z;
    float scale=focus*screen/z;
    vec2 center=screen*.5+p.xy*vec2(1,-1)*scale-.5;
    float r=radius*scale;
#ifdef PHASES
    r*=pow(particle.w,1./3.);
#endif
    ivec2 lo=max(ivec2(0),ivec2(ceil(center-r)));
    ivec2 hi=min(ivec2(screen-1.),ivec2(floor(center+r)));
    if(any(greaterThan(lo,hi)))return;
#ifdef PASS_groupScreen
    ivec2 tile=clamp(ivec2(center)/16,ivec2(0),ivec2(63));
    ivec2 origin=tile*16-8;
    // A large projected sphere at close zoom can extend beyond the halo.
    // Rasterize it directly in this pass, just like excess list entries.
    if(all(greaterThanEqual(lo,origin)) && all(lessThan(hi,origin+32))
       && enqueue(screenID(tile),screenCapacity,q))return;
#endif
    uint foam=uint(imageLoad(speeds,q).w*255.);
    for(int y=lo.y;y<=hi.y;y++){
        float row=r*r-(y-center.y)*(y-center.y);
        for(int x=lo.x;x<=hi.x;x++){
            float t=row-(x-center.x)*(x-center.x);
            if(t<=0.)continue;
            float dz=sqrt(t)/scale;
            uint depth=uint((512.-z+dz)*32768.);
            uint amount=uint(round(2048.*dz*.125/(4.18879*radius*radius*radius)));
#ifdef PASS_splat
            ivec2 pos=ivec2(x,y)-ivec2(gl_WorkGroupID.xy)*16+8;
            int index=pos.x+pos.y*32;
            atomicMax(zTile[index],(depth<<8)|foam);
            atomicAdd(tTile[index],amount);
#else
            atomicMax(front[pixel(ivec2(x,y))],(depth<<8)|foam);
            atomicAdd(thickness[pixel(ivec2(x,y))],amount);
#endif
        }
    }
}
vec2 readDepth(ivec2 p){
    p=clamp(p,ivec2(0),ivec2(screen-1.));
#ifdef PASS_blurY
    return imageLoad(filterTemp,p).xy;
#else
    uint bits=front[pixel(p)];
    return bits==0u?vec2(0):vec2(512.-float(bits>>8)/32768.,float(bits&255u)/255.);
#endif
}
vec2 filterDepth(ivec2 p,ivec2 axis){
    vec2 center=readDepth(p);
    if(center.x==0. || u.smoothing==0.)return center;
    vec2 sum=center;
    float weight=1.;
    float sigma=clamp(u.smoothing*165./center.x,1.,9.);
    int limit=int(2.*sigma);
    for(int i=-limit;i<=limit;i++){
        if(i==0)continue;
        vec2 tap=readDepth(p+i*axis);
        float z=tap.x-center.x;
        float w=exp(-.5*float(i*i)/(sigma*sigma)-.045*z*z);
        sum+=tap*w;
        weight+=w;
    }
    return sum/weight;
}
vec3 ray(vec2 q,mat3 axes){
    return axes*vec3(((q+.5)/screen-.5)*vec2(1,-1)/focus,-1);
}
float slope(ivec2 q,ivec2 axis,float z){
    float a=z-imageLoad(surface,max(q-axis,ivec2(0))).x;
    float b=imageLoad(surface,min(q+axis,ivec2(screen-1.))).x-z;
    if(min(abs(a),abs(b))>2.)return 0.;
    return abs(a)<abs(b)?a:b;
}
vec3 sky(vec3 r){
    float y=smoothstep(-.25,1.,r.y);
    vec3 col=mix(vec3(.035,.065,.115),vec3(.56,.82,1.),y);
    float stripe=smoothstep(.91,.96,dot(r,normalize(vec3(-.53,.68,-.52))));
    col+=stripe*vec3(2.3,2.6,3.);
    col+=vec3(2.,1.75,1.35)*smoothstep(.966,.99,dot(r,normalize(vec3(.82,.45,.35))));
    col+=vec3(.85,1.,1.3)*exp(-180.*pow(abs(r.y-.22),2.))*smoothstep(.1,.6,abs(r.z));
    return col;
}
vec3 floorColor(vec2 p){
    vec2 edge=abs(p-vec2(48,32))-vec2(48,32);
    float border=max(edge.x,edge.y);
    vec2 grid=abs(fract(p/8.+.5)-.5)*8.;
    float joint=1.-smoothstep(.025,.14,min(grid.x,grid.y));
    float checker=mod(dot(floor(p/8.),vec2(1)),2.);
    vec3 tile=mix(vec3(.31,.46,.52),vec3(.53,.65,.68),checker);
    tile*=1.-joint*.38;
    tile*=.75+.25*(1.-smoothstep(-12.,-2.,border));
    vec3 ground=vec3(.016,.031,.056)*(.4+1.6*exp(-.00010*dot(p-target.xz,p-target.xz)));
    ground*=.4+.6*smoothstep(0.,11.,border);
    vec3 color=mix(tile,ground,smoothstep(-.12,.12,border));
    if(border>0. && border<1.5)color=vec3(.035,.075,.095);
    return color+vec3(.27,.54,.68)*exp(-26.*pow(abs(border-1.35),2.));
}
vec3 shade(ivec2 q){
    mat3 axes=camera();
    vec3 eye=target+axes[2]*(u.distanceToTarget*96.);
    vec3 d=ray(vec2(q),axes);
    vec2 layer=imageLoad(surface,q).xy;
    float z=layer.x;
    vec3 background=d.y<-.001?floorColor((eye-d*eye.y/d.y).xz):vec3(.0064,.0124,.0224);
    vec3 hit=eye+d*z;
    if(z==0.)return u.mode==0?background:vec3(.009,.015,.026);
    float t=float(thickness[pixel(q)])/1024.;
    vec3 dx=axes[0]*z/(screen*focus)+d*slope(q,X.xy,z);
    vec3 dy=-axes[1]*z/(screen*focus)+d*slope(q,Y.xy,z);
    vec3 n=normalize(cross(dy,dx));
    vec3 v=normalize(d);
#ifndef PHASES
    if(u.mode==1) return vec3(.11,.55,.95)*pow(clamp(.55+(u.distanceToTarget*96.-readDepth(q).x)/115.,.01,1.),2.);
    if(u.mode==2) return vec3(.02,.53,.76)*(1.-exp(-.04*t));
    if(u.mode==3) return .5+.5*n;
    if(u.mode==4) return vec3(layer.y);
    if(u.mode==5) return vec3(.4,.8,1.)*fract(readDepth(q).x*.7);
#endif
    vec3 r=reflect(v,n);
    vec3 transmitted=mix(v,refract(v,n,.7502),u.refraction);
    float path=clamp(hit.y/max(.02,-transmitted.y),0.,max(1.,t*1.4));
    vec3 exitPoint=hit+transmitted*path;
    vec3 behind=floorColor(exitPoint.xz+v.xz*max(exitPoint.y,0.)/max(.15,-v.y));
    vec3 attenuation=exp(-t*u.absorption*vec3(.106,.034,.021));
    vec3 deep=vec3(.008,.17,.255)*(.48+.52*max(0.,n.y));
    vec3 water=mix(deep,behind,attenuation);
    float fresnel=.0204+.9796*pow(1.-clamp(dot(-v,n),0.,1.),5.);
    vec3 light=normalize(vec3(-.45,.83,-.29));
    vec3 spec=vec3(6.)*pow(max(dot(r,light),0.),180.);
    vec3 lit=mix(water,sky(r),fresnel)+spec+.064*sky(r);
    float foam=u.foam*smoothstep(.04,.62,layer.y);
    // Highlight contact with the transparent tank walls.
    vec3 edge=abs(hit-vec3(size)*.5)-vec3(size)*.5;
    float seam=max(min(edge.x,edge.y),max(min(edge.z,edge.y),min(edge.x,edge.z)));
    lit+=vec3(.18,.32,.4)*smoothstep(-.62,.14,seam);
    return mix(lit,vec3(.78,.92,1.)*(.72+.28*n.y),foam);
}
void render(ivec2 q){
#ifdef PASS_clearScreen
    front[pixel(q)]=0u;
    thickness[pixel(q)]=0u;
    if(pixel(q)<4096)accum[counters+pixel(q)]=0;
#elif defined(PASS_groupScreen)
    splat(q);
#elif defined(PASS_splat)
    ivec2 tile=ivec2(gl_WorkGroupID.xy);
    int id=screenID(tile),count=min(screenCapacity,accum[counters+id]);
    if(count==0)return;
    int lane=int(gl_LocalInvocationIndex);
    for(int j=lane;j<1024;j+=256){zTile[j]=0u;tTile[j]=0u;}
    barrier();
    for(int j=lane;j<count;j+=256)splat(particleAt(id,screenCapacity,j));
    barrier();
    for(int j=lane;j<1024;j+=256){
        ivec2 pos=tile*16+ivec2(j%32,j/32)-8;
        if(zTile[j]!=0u && all(greaterThanEqual(pos,ivec2(0))) && all(lessThan(pos,ivec2(screen)))){
            atomicMax(front[pixel(pos)],zTile[j]);
            atomicAdd(thickness[pixel(pos)],tTile[j]);
        }
    }
#elif defined(PASS_blurX)
    imageStore(filterTemp,q,vec4(filterDepth(q,X.xy),0,0));
#elif defined(PASS_blurY)
    imageStore(surface,q,vec4(filterDepth(q,Y.xy),0,0));
#elif defined(PASS_shade)
    vec3 color=shade(q);
    imageStore(result,q,vec4(pow(clamp(color,0.,1.),vec3(1./2.2)),1));
#endif
}
