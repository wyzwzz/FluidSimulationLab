#include "skip.glsl"
// The predictor is dead after correction. Reuse its storage as a light volume.
vec3 sun(){return normalize(vec3(sin(p.lightAngle),.87,cos(p.lightAngle)));}
vec2 box(vec3 origin,vec3 dir){
    vec3 inv=mix(vec3(-1),vec3(1),greaterThanEqual(dir,vec3(0)))/max(abs(dir),vec3(1e-7));
    vec3 a=-origin*inv,b=(1.-origin)*inv;
    vec3 near=min(a,b),far=max(a,b);
    return vec2(max(near.x,max(near.y,near.z)),min(far.x,min(far.y,far.z)));
}
float sphereHit(vec3 ro, vec3 rd){
    vec3 q=ro-ball;
    float b=dot(q,rd),c=dot(q,q)-p.radius*p.radius;
    return (p.obstacle!=0 && b<0. && b*b>c)?-b-sqrt(b*b-c):1e3;
}
#ifdef PASS_lighting
void main(){
    ivec3 i=ivec3(gl_GlobalInvocationID);
    vec3 x=uv(i),l=sun();
    float depth=0.;
    if(p.shadow>0.){
        float stop=box(x,l).y;
        // Short near samples preserve small shadow detail around the sample.
        float t=0.;
        for(int k=0;k<48 && t<stop;k++){
            float ds=min(stop-t,h*(1.+float(k)*.15));
            depth+=textureLod(dyeTex,x+l*(t+.5*ds),0).r*ds;
            t+=ds;
        }
    }
    float key=exp(-p.shadow*depth*p.extinction);
    if(sphereHit(x,l)<1e2)key=0.;
    // Enhance small-scale density ridges for the shaded view only.
    float nearDepth=0.;
    for(int axis=0;axis<3;axis++){
        vec3 delta=vec3(0);
        delta[axis]=3.*h;
        nearDepth+=textureLod(dyeTex,x+delta,0).r+textureLod(dyeTex,x-delta,0).r;
    }
    float contrast=imageLoad(dye,i).x-nearDepth/6.;
    float density=max(0.,imageLoad(dye,i).x+.8*contrast);
#ifdef FIRE
    // Coarse incident firelight from nearby burning cells and the source region.
    float glow=imageLoad(dye,i).w*.1;
    for(int k=0;k<3;k++){
        vec3 d=vec3(0);d[k]=.058;
        glow+=.095*(textureLod(dyeTex,x+d,0).w+textureLod(dyeTex,x-d,0).w);
        glow+=.045*(textureLod(dyeTex,x+2.*d,0).w+textureLod(dyeTex,x-2.*d,0).w);
    }
    vec3 r=x-burner();
    float power=textureLod(dyeTex,burner(),0).w;
    glow+=power*.004/(.015+dot(r,r));
    imageStore(predictor,i,vec4(key,density,glow,power));
#else
    imageStore(predictor,i,vec4(key,density,0,0));
#endif
}
#elif defined(FIRE)
#include "fire_render.glsl"
#else
float ring(float r,float radius,float width){
    return 1.-smoothstep(width,width+.0015,abs(r-radius));
}
vec3 studio(vec3 ro,vec3 rd,vec3 l){
    vec3 sky=mix(vec3(.0008,.0014,.0035),vec3(.009,.016,.032),smoothstep(-.45,.24,rd.y));
    sky+=vec3(.013,.011,.007)*pow(max(0.,dot(rd,l)),4.);
    if(rd.y>=-.0001)return sky;
    vec3 floorPos=ro-rd*(ro.y/rd.y);
    vec2 xz=floorPos.xz-.5;
    float r=length(xz);
    float vis=textureLod(predictedTex,clamp(floorPos,vec3(0),vec3(1)),0).x;
    vis=mix(vis,1.,smoothstep(.46,.51,max(abs(xz.x),abs(xz.y))));
    vec3 base=vec3(.009,.018,.032)*(.36+.64*vis);
    vec2 grid=abs(fract(xz*10.+.5)-.5);
    base+=vec3(.006,.014,.021)*(1.-smoothstep(.001,.018,min(grid.x,grid.y)));
    base+=vec3(.03,.083,.115)*(ring(r,.44,.0009)+.42*ring(r,.427,.0005));
    base+=vec3(.015,.047,.075)*ring(r,.26,.0005);
    if(p.emit!=0){
        base*=.27+.73*smoothstep(.081,.085,r);
        base+=vec3(.15,.59,.98)*(.5*ring(r,.074,.0014)+.18*ring(r,.084,.001)+.55*exp(-r*r*210.));
    }
    return mix(base,sky,smoothstep(.45,.93,r));
}
float noise(vec2 pix){
    return fract(52.982*fract(dot(pix,vec2(.06711056,.00583715))));
}
void main(){
    ivec2 i=ivec2(gl_GlobalInvocationID.xy);
    vec2 st=(vec2(i)+.5)/vec2(imageSize(outputColor));
    mat3 cam=camera();
    vec3 ro=center+cam[2]*p.distance;
    vec3 rd=normalize(cam*vec3((st-.5)*vec2(2,-2)*fovScale,-1.));
    vec3 l=sun();
    vec2 hit=box(ro,rd);
    float start=max(0.,hit.x);
    float end=min(hit.y,sphereHit(ro,rd));
    vec3 bg=studio(ro,rd,l);
    if(end<hit.y && end>start){
        vec3 q=ro+end*rd;
        vec3 normal=normalize(q-ball);
        float lit=max(0.,dot(normal,l))*textureLod(predictedTex,q+normal*h,0).x;
        bg=vec3(.035,.056,.081)+vec3(.36,.44,.51)*lit;
        bg+=vec3(.35,.63,.88)*pow(1.+dot(normal,rd),4.);
    }
    vec3 sum=vec3(0);
    float trans=1.;
    float phase=.74+.26*.91/pow(1.09-.6*dot(rd,l),1.5);
    float ds=h*.83;
    float offset=noise(vec2(i));
    int left=0;
    for(float t=start;t<end && trans>.006;t+=ds){
        if(p.mode==0 && left--==0){
            if(emptySegment((ro+rd*(t+4.*ds))*n)){
                for(int j=1;j<8;j++)t+=ds;
                left=0;
                continue;
            }
            left=7;
        }
        float stepLen=min(end-t,ds);
        vec3 pos=ro+rd*(t+offset*stepLen);
        vec2 light=textureLod(predictedTex,pos,0).rg;
        vec2 s=p.mode==0?vec2(light.y,0):textureLod(dyeTex,pos,0).rg;
        if(s.x<.0001)continue;
        float key=light.x;
        float alpha=1.-exp(-s.x*p.extinction*stepLen);
        vec3 direct=vec3(1.32,.93,.63)*key*phase;
        vec3 ambient=vec3(.024,.073,.148)*(.46+.92*pos.y);
        vec3 nozzle=pos-vec3(.5,0,.5);
        float glow=p.emit==0?0.:.015/(.014+dot(nozzle,nozzle));
        vec3 scatter=(direct+ambient+glow*vec3(.022,.37,.96))*p.albedo;
        if(p.mode==1)scatter=vec3(.74,.85,1.);
        if(p.mode==2)scatter=vec3(key);
        if(p.mode==3)scatter=mix(vec3(.02,.11,.35),vec3(2.,.44,.04),clamp(s.y,0.,1.));
        if(p.mode==4)scatter=abs(flow(pos))*4.;
        sum+=trans*alpha*scatter;
        trans*=1.-alpha;
    }
    vec3 rgb=sum+bg*trans;
    rgb*=1.-.32*dot(st-.5,st-.5);
    imageStore(outputColor,i,vec4(pow(1.-exp(-p.exposure*rgb),vec3(1./2.2)),1));
}
#endif
