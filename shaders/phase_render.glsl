#include "skip.glsl"
// March up to the water surface in eye-depth units. Diagnostics integrate
// through the surface so exchange below the waterline remains visible.
void compositePhases(ivec2 q){
    mat3 axes=camera();
    vec3 eye=target+axes[2]*(u.distanceToTarget*96.);
    vec3 dir=ray(vec2(q),axes);
    vec3 inv=mix(vec3(-1),vec3(1),greaterThanEqual(dir,vec3(0)))/max(abs(dir),vec3(.000001));
    vec3 a=-eye*inv,b=(vec3(size)-eye)*inv;
    vec3 lo=min(a,b),hi=max(a,b);
    float start=max(0.,max(lo.x,max(lo.y,lo.z)));
    float end=min(hi.x,min(hi.y,hi.z));
    float depth=imageLoad(surface,q).x;
    vec3 base=pow(imageLoad(result,q).rgb,vec3(2.2));
    vec3 orange=vec3(1.,.24,.04);
    if(u.mode==0){
        if(depth>0.)end=min(end,depth);
        base*=depth>0.?.74:.32;
        vec3 point=eye+dir*(depth>0.?depth:-eye.y/min(-.001,dir.y));
        vec3 d=point-burner();
        float power=textureLod(airTex,burner()/vec3(size),0).w;
        base+=orange*.36*power/(1.+.014*dot(d,d));
    }else base=vec3(.004,.009,.017)+(depth>0.?base*.046:vec3(0));
    float jitter=fract(52.982*fract(dot(vec2(q),vec2(.06711056,.00583715))));
    vec3 sum=vec3(0);
    float trans=1.;
    const float stepSize=.76;
    int left=0;
    for(float t=start;t<end && trans>.005;t+=stepSize){
        if(u.mode==0 && left--==0){
            if(emptySegment(eye+dir*(t+4.*stepSize))){
                for(int j=1;j<8;j++)t+=stepSize;
                left=0;
                continue;
            }
            left=7;
        }
        float ds=min(stepSize,end-t);
        vec3 p=eye+dir*(t+jitter*ds);
        vec3 uv=p/vec3(size);
        vec4 s=textureLod(atmosphereTex,uv,0);
        float rate=textureLod(airTex,uv,0).w;
        vec3 light=vec3(0),scatter;
        float extinction=0.;
        if(u.mode==0){
            if(max(max(s.x,s.w),rate)<.00002)continue;
            float fire=rate*smoothstep(.35,.92,s.y);
            float steam=.36*s.w*u.optical.x, smoke=.39*s.x;
            float fade=smoothstep(0.,10.,min(min(p.x,96.-p.x),min(p.z,64.-p.z)))*(1.-smoothstep(61.,80.,p.y));
            extinction=(steam+smoke)*fade;
            float heat=smoothstep(.58,1.95,s.y);
            light=fire*vec3(1.,.085+.45*heat,.006+.10*heat*heat)*(.049+.32*heat);
            vec4 above=textureLod(atmosphereTex,uv+vec3(-3,6,2)/vec3(size),0);
            float key=exp(-6.*above.w-1.6*above.x-1.1*s.w);
            vec3 cloud=mix(vec3(.07,.115,.19),vec3(.84,.94,1.),key);
            scatter=(steam*cloud+smoke*vec3(.105,.123,.145))/max(.00001,extinction);
            scatter+=orange*.24*fire;
        }else if(u.mode==1){
            extinction=s.w*2.5;
            scatter=vec3(.12,.83,1.1);
        }else if(u.mode==2){
            extinction=s.y*.09;
            scatter=mix(vec3(.09,.06,.81),vec3(1.7,.32,.017),smoothstep(.18,1.9,s.y));
        }else if(u.mode==3){
            extinction=rate*.23;
            scatter=vec3(1.3,.44,.035);
        }else{
            ivec3 cell=clamp(ivec3(p),ivec3(0),size-1);
            extinction=u.mode==4?imageLoad(transfer,cell).x*12.:length(imageLoad(exchangeField,cell).xyz)*.15;
            scatter=u.mode==4?vec3(.05,1.2,.72):vec3(.89,.26,1.4);
        }
        float through=exp(-ds*extinction);
        sum+=trans*(scatter*(1.-through)+light*ds);
        trans*=through;
    }
    vec3 color=1.-exp(-1.35*(base*trans+sum));
    imageStore(result,q,vec4(pow(color,vec3(1./2.2)),1));
}
