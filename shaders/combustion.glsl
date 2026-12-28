// Unitless premixed gas model. RGBA = soot density, excess heat, fuel, burnt fuel/second.
// Low two bits select the two independently switchable sources.
layout(binding=17,r32f) uniform image3D hearth;
int scene(){return p.emit>>2;}
bool feeding(){return (p.emit&1)!=0;}
bool pilot(){return (p.emit&2)!=0;}
vec3 burner(){
    if(scene()==1)return vec3(.265,.245,.5);
    if(scene()==2)return vec3(.5,.32,.5);
    return vec3(.5,.105,.5);
}
vec3 axisJet(){return normalize(vec3(1.,.41,0.));}

float fuelSource(vec3 x){
    vec3 q=x-burner();
    if(scene()==1){
        float along=dot(q,axisJet());
        q=(q-axisJet()*along)/.031+axisJet()*along/.05;
        return exp(-dot(q,q))*(.85+.15*sin(24.*p.time));
    }
    if(scene()==2){
        q/=vec3(.016,.025,.016);
        return exp(-dot(q,q));
    }
    // Independently fluctuating pockets over the wood bed.
    if(abs(q.y)>.09||dot(q.xz,q.xz)>.043)return 0.;
    float v=.32*exp(-dot(q,q)*680.);
    for(int j=0;j<6;++j){
        float a=1.047198*j;
        float w=p.time*(5.2+.71*j)+j*2.9;
        vec3 b=q-vec3(cos(a),.12*sin(w*.7),sin(a))*(.084+.013*cos(w));
        b/=vec3(.033,.024,.033);
        v+=exp(-dot(b,b))*(.63+.44*sin(w)+.24*cos(2.93*w));
    }
    return max(v,0.);
}

vec3 fireVelocity(ivec3 i,vec3 x,vec3 confine){
    vec3 s=imageLoad(dye,i).xyz;
    vec3 accel=vec3(p.wind,p.lift*s.y-.035*s.x,0);
    accel+=p.swirl*smoothstep(.02,.3,s.y)*confine;
    vec3 v=provisional(i)+p.dt*accel;
    if(feeding()){
        float t=p.time;
        vec3 jet=vec3(.3*sin(8.*t+37.*x.z),1.+.33*cos(11.*t+49.*x.x),.29*cos(6.4*t+49.*x.x));
        if(scene()==1)jet=axisJet()*(1.1+.08*cos(17.*t));
        if(scene()==2)jet=vec3(.06*sin(7.*t),1.,.03*cos(5.*t));
        v=mix(v,p.jet*jet,1.-exp(-p.dt*72.*fuelSource(x)));
    }
    return v;
}
float temperature(ivec3 i){return imageLoad(dye,clamp(i,ivec3(0),ivec3(n-1))).y;}

vec4 react(ivec3 i,vec3 x){
    vec3 s=imageLoad(dye,i).xyz;
    // Bounded heat exchange with the six neighbours before ignition.
    float nearHeat=temperature(i-X)+temperature(i+X)+temperature(i-Y)+
                   temperature(i+Y)+temperature(i-Z)+temperature(i+Z);
    s.y=mix(s.y,nearHeat/6.,1.-exp(-10.*p.dt));
    float src=fuelSource(x);
    float brush=p.stroke!=0?brushWeight(x):0.;
    float feed=(feeding()?src:0.)+brush;
    s.z+=max(0.,p.supply-s.z)*(1.-exp(-p.dt*35.*feed));
    // The brush supplies a local spark even when the pilot is disabled.
    float spark=(pilot()&&feeding()?src:0.)+brush;
    s.y=max(s.y,.77*smoothstep(.02,.28,spark));
    // A stationary, finite-capacity burner retains part of the combustion heat.
    // It cools even during cutoff. A cold source cannot ignite itself.
    float solidHeat=imageLoad(hearth,i).r*exp(-p.cooling*.80*p.dt);
    float contact=smoothstep(.015,.17,src);
    s.y=max(s.y,solidHeat*contact);
    float activation=smoothstep(p.ignition,p.ignition+.20,s.y);
    float consumed=s.z*(1.-exp(-p.rate*activation*p.dt));
    s.z-=consumed;
    s.x=min(3.,s.x+p.soot*consumed);
    float released=p.heatRelease*consumed;
    float stored=min(max(0.,1.14-solidHeat),.33*contact*released);
    imageStore(hearth,i,vec4(solidHeat+stored));
    s.y=min(4.,s.y+released-stored);
    return vec4(s,consumed/p.dt);
}
