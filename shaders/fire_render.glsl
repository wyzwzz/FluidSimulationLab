layout(binding=13,rgba16f) uniform image2D hdr;
layout(binding=14,rgba16f) uniform image2D glow;
layout(binding=15) uniform sampler2D hdrTex;
layout(binding=16) uniform sampler2D glowTex;

#ifdef PASS_display
const vec3 warm=vec3(1.,.18,.018);

// Split firewood stacked in two crossed layers. The same segments cast contact shadows.
void logSegment(int j,out vec3 a,out vec3 b,out float radius){
    float index=float(j%3)-1.;
    float angle=(j<3?.38:1.95)+.09*sin(j*5.);
    vec3 dir=vec3(cos(angle),0.,sin(angle));
    vec3 offset=vec3(-dir.z,0.,dir.x)*index*(j<3?.078:.072);
    radius=.034+.003*cos(j*3.7);
    vec3 middle=vec3(.5,j<3?radius:.096,.5)+offset;
    a=middle-dir*(.19+.023*cos(5.*j));
    b=middle+dir*(.18+.022*sin(4.*j));
    if(j>=3){a.y-=.008*sin(4.*j);b.y+=.008*sin(4.*j);}
}
float woodNoise(vec2 q){
    vec2 f=fract(q);
    f=f*f*(3.-2.*f);
    vec2 i=floor(q);
    vec4 a=vec4(0,1,127,128)+i.x+127.*i.y;
    vec4 v=fract(sin(a)*43758.54);
    return mix(mix(v.x,v.y,f.x),mix(v.z,v.w,f.x),f.y);
}
// Intersect finite solid cylinders, including both end caps.
void cylinder(vec3 ro,vec3 rd,vec3 a,vec3 b,float radius,int material,
              inout float stop,inout vec3 bg){
    vec3 v=normalize(b-a),q=ro-a;
    float len=length(b-a),u=dot(v,q),k=dot(v,rd);
    vec3 d=rd-k*v,r=q-u*v;
    float A=max(dot(d,d),1e-7),B=dot(d,r),C=dot(r,r)-radius*radius;
    float disc=B*B-A*C;
    if(disc<0.)return;
    float t=(-B-sqrt(disc))/A;
    float axial=u+t*k;
    bool cap=axial<0.||axial>len;
    if(cap){
        if(abs(k)<1e-6)return;
        t=(clamp(axial,0.,len)-u)/k;
        if(dot(r+t*d,r+t*d)>radius*radius)return;
    }
    if(t<0.||t>=stop)return;
    stop=t;
    vec3 pos=ro+rd*t;
    vec3 normal=cap?(k>0.?-v:v):normalize(r+t*d);
    float firelight=textureLod(predictedTex,pos,0).z;
    float key=.12+.6*max(dot(normal,sun()),0.);
    float rim=pow(1.-abs(dot(normal,rd)),3.);
    vec3 albedo=vec3(.14,.17,.21);
    vec3 coals=vec3(0);
    if(material==0){
        vec3 tangent=normalize(cross(v,vec3(0,1,0)));
        float angle=atan(dot(r+t*d,tangent),dot(r+t*d,cross(tangent,v)));
        vec2 uv=vec2(angle*6.,axial*55.);
        float cracks=woodNoise(uv)+.42*woodNoise(uv*2.7)+.18*woodNoise(uv*6.);
        float rings=cos(820.*length(r+t*d)+cracks*2.);
        float charred=1.-smoothstep(.055,.165,length(pos.xz-.5));
        float bark=.24+.50*cracks+.21*sin(28.*angle+4.*cracks);
        albedo=cap?vec3(.25,.112,.046)*(.7+.15*rings+.21*cracks):vec3(.077,.03,.011)*bark;
        albedo*=1.-.89*charred;
        float seam=1.-smoothstep(.015,.10,abs(cracks-.65));
        coals=vec3(1.,.054,.002)*firelight*charred*(.13+.86*seam)*(.45+cracks);
    }
    if(material==2)albedo=vec3(.95,.69,.40);
    if(material==3)albedo=vec3(.04,.02,.01);
    if(material==1)firelight*=.23;
    bg=albedo*(key+warm*firelight*(material==2?.75:2.1))+.022*rim+coals;
    if(material==0)bg*=smoothstep(-.004,.04,pos.y);
    if(material==1)bg+=vec3(.38,.46,.65)*pow(max(0.,dot(reflect(rd,normal),sun())),18.);
}
vec3 surroundings(vec3 ro,vec3 rd,inout float stop){
    vec3 sky=vec3(.001,.002,.006)+vec3(.005,.006,.014)*smoothstep(-.45,.3,rd.y);
    if(rd.y<-.001){
        vec3 pos=ro-ro.y/rd.y*rd;
        vec2 q=pos.xz-.5;
        float r=length(q);
        vec2 cell=abs(fract(q*10.+.5)-.5);
        float grid=1.-smoothstep(.004,.021,min(cell.x,cell.y));
        vec3 base=vec3(.008,.013,.022)+grid*vec3(.004,.007,.011);
        float ring=1.-smoothstep(.001,.003,abs(r-.44));
        base+=vec3(.032,.041,.064)*ring;
        vec3 s=pos-burner();
        float intensity=textureLod(predictedTex,clamp(pos,vec3(0),vec3(1)),0).z;
        base+=warm*.54*intensity*exp(-3.*dot(s,s));
        if(scene()==0 && r<.42){
            for(int j=0;j<6;j++){
                vec3 a,b;float radius;
                logSegment(j,a,b,radius);
                vec2 ab=b.xz-a.xz;
                vec2 ap=pos.xz-a.xz;
                float d=length(ap-ab*clamp(dot(ap,ab)/dot(ab,ab),0.,1.));
                base*=mix(j<3?.10:.53,1.,smoothstep(.013,.09,d));
            }
        }
        if(scene()==2)base*=smoothstep(.055,.115,r);
        sky=mix(base,sky,smoothstep(.4,1.,r));
    }
    vec3 src=burner();
    if(scene()==0){
        for(int j=0;j<6;j++){
            vec3 a,b;float radius;
            logSegment(j,a,b,radius);
            cylinder(ro,rd,a,b,radius,0,stop,sky);
        }
    }else if(scene()==1){
        vec3 v=axisJet();
        cylinder(ro,rd,src-v*.26,src-v*.039,.038,1,stop,sky);
        for(int k=0;k<4;k++){
            vec3 a=src-v*(.105+.026*k);
            cylinder(ro,rd,a,a-.013*v,.041,3,stop,sky);
        }
        cylinder(ro,rd,src-v*.094,src-v*.041,.052,1,stop,sky);
        cylinder(ro,rd,src-v*.044,src-v*.027,.046,3,stop,sky);
    }else{
        cylinder(ro,rd,vec3(.5,0,.5),vec3(.5,.018,.5),.096,1,stop,sky);
        cylinder(ro,rd,vec3(.5,0,.5),vec3(.5,.285,.5),.071,2,stop,sky);
        cylinder(ro,rd,vec3(.5,.285,.5),src,.005,3,stop,sky);
    }
    return sky;
}

// A warm incandescent ramp in linear HDR. Both heat and current fuel burn are required.
vec3 radiance(vec4 gas,vec3 pos){
    float heat=gas.y;
    float strength=gas.w*smoothstep(.43,1.03,heat);
    float t=smoothstep(.67,2.04,heat);
    vec3 color=vec3(1.,.015+.47*t*t,.001+.098*t*t*t*t);
    if(scene()==2)color=mix(vec3(.045,.21,1.4),color,smoothstep(.303,.345,pos.y));
    if(scene()==1)color=mix(vec3(.08,.25,1.2),color,smoothstep(-.015,.068,dot(pos-burner(),axisJet())));
    return color*strength*(5.+48.*t);
}
void main(){
    ivec2 i=ivec2(gl_GlobalInvocationID.xy);
    vec2 st=(vec2(i)+.5)/vec2(imageSize(hdr));
    mat3 cam=camera();
    vec3 ro=center+cam[2]*p.distance;
    vec3 rd=normalize(cam*vec3((st-.5)*vec2(2,-2)*fovScale,-1.));
    vec2 hit=box(ro,rd);
    float start=max(0.,hit.x),stop=hit.y;
    vec3 bg=surroundings(ro,rd,stop);
    if(p.mode!=0)bg*=.19;
    float ds=h*.73;
    float jitter=fract(52.982*fract(dot(vec2(i),vec2(.06711056,.00583715))));
    float trans=1.;
    vec3 sum=vec3(0);
    int left=0;
    for(float t=start;t<stop&&trans>.004;t+=ds){
        if(p.mode==0 && left--==0){
            if(emptySegment((ro+rd*(t+4.*ds))*n)){
                for(int j=1;j<8;j++)t+=ds;
                left=0;
                continue;
            }
            left=7;
        }
        float stepLen=min(ds,stop-t);
        vec3 pos=ro+rd*(t+jitter*stepLen);
        vec4 gas=textureLod(dyeTex,pos,0);
        if(max(max(gas.x,gas.y),max(gas.z,gas.w))<.00015)continue;
        if(p.mode==0||p.mode==5){
            vec4 lit=textureLod(predictedTex,pos,0);
            float tau=lit.y*p.extinction*stepLen;
            float through=exp(-tau);
            vec3 scatter=vec3(.018,.024,.032)+lit.x*vec3(.112,.118,.125);
            scatter+=warm*lit.z*.33;
            vec3 emission=radiance(gas,pos)*stepLen;
            if(p.mode==0)sum+=trans*((1.-through)*scatter+emission*sqrt(through));
            else sum+=emission;
            if(p.mode==0)trans*=through;
        }else{
            float density=p.mode==1?gas.z:p.mode==2?gas.y*.35:p.mode==3?gas.w*.33:gas.x;
            vec3 c=p.mode==1?vec3(.05,.84,.89):p.mode==2?mix(vec3(.15,.04,.62),vec3(1.7,.37,.025),clamp(gas.y*.5,0.,1.)):
                   p.mode==3?vec3(1.5,.54,.025):vec3(.65,.76,.89);
            float alpha=1.-exp(-density*stepLen*16.);
            sum+=trans*alpha*c;
            trans*=1.-alpha;
        }
    }
    imageStore(hdr,i,vec4(sum+trans*bg,1));
}
#elif defined(PASS_bloom)
void main(){
    ivec2 i=ivec2(gl_GlobalInvocationID.xy);
    vec2 st=(vec2(i)+.5)/vec2(imageSize(glow));
    vec2 texel=1./vec2(imageSize(hdr));
    vec3 sum=vec3(0);
    for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++){
        vec3 c=textureLod(hdrTex,st+texel*vec2(x,y)*3.,0).rgb;
        sum+=c*smoothstep(.55,2.,max(c.r,max(c.g,c.b)));
    }
    imageStore(glow,i,vec4(sum/9.,1));
}
#else
void main(){
    ivec2 i=ivec2(gl_GlobalInvocationID.xy);
    vec2 st=(vec2(i)+.5)/vec2(imageSize(outputColor));
    vec3 c=texelFetch(hdrTex,i,0).rgb;
    if(p.mode==0&&p.bloom>0.){
        vec3 halo=vec3(0);
        float weights=0.;
        for(int y=-3;y<=3;y++)for(int x=-3;x<=3;x++){
            vec2 q=vec2(x,y);
            float weight=exp(-.26*dot(q,q));
            halo+=weight*(.64*textureLod(glowTex,st+q*.007,0).rgb+
                         .36*textureLod(glowTex,st+q*.021,0).rgb);
            weights+=weight;
        }
        c+=p.bloom*halo/weights;
    }
    c*=p.exposure*(1.-.45*dot(st-.5,st-.5));
    imageStore(outputColor,i,vec4(pow(1.-exp(-c),vec3(1./2.2)),1));
}
#endif
