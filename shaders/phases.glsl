// Gas and FLIP use the same cell coordinates. Atmosphere = soot, heat,
// fuel, vapour mass. Water particles carry their remaining mass in .w.
layout(binding=15,rgba32f) uniform image3D atmosphere;
layout(binding=16,rgba32f) uniform image3D plume;
layout(binding=17,rgba32f) uniform image3D air;
layout(binding=18,rgba32f) uniform image3D drift;
layout(binding=19,rgba32f) uniform image3D exchangeField;
layout(binding=20,rgba32f) uniform image3D transfer;
layout(binding=21,r32f) uniform image3D gasRhs;
layout(binding=22,r32f) uniform image3D gasPressure;
layout(binding=23,r32f) uniform image3D gasScratch;
layout(binding=24) uniform sampler3D atmosphereTex;
layout(binding=25) uniform sampler3D airTex;
bool linked(){return (u.flags&1)!=0;}
bool held(){return (u.flags&2)!=0;}
vec3 airAt(ivec3 c){return inside(c)?imageLoad(air,c).xyz:vec3(0);}
vec3 airCurl(ivec3 c){
    vec3 dx=airAt(c+X)-airAt(c-X);
    vec3 dy=airAt(c+Y)-airAt(c-Y);
    vec3 dz=airAt(c+Z)-airAt(c-Z);
    return .5*vec3(dy.z-dz.y,dz.x-dx.z,dx.y-dy.x);
}
float curlSize(ivec3 c){return imageLoad(gasScratch,clamp(c,ivec3(0),size-1)).x;}
vec3 vapourSpeed(ivec3 c){
    if(!inside(c))return vec3(0);
    vec3 v=airAt(c);
    // Positive slip lets bubbles rise through submerged cells.
    if(c.y<size.y-1)v.y+=9.+(linked() && readSum(c,6)>0?30.:0.);
    return v;
}
vec3 backFaces(ivec3 c){
    return vec3(airAt(c-X).x,vapourSpeed(c-Y).y,airAt(c-Z).z);
}
// Limit total outgoing vapour flux at the donor, so each shared face
// moves exactly the same amount out of one cell and into its neighbour.
float outflowLimit(ivec3 c){
    vec3 outSpeed=max(vapourSpeed(c),0.)+max(-backFaces(c),0.);
    return 1./max(1.,u.dt*dot(outSpeed,vec3(1)));
}
float donor(ivec3 c){
    return inside(c)?imageLoad(atmosphere,c).w*imageLoad(gasRhs,c).x:0.;
}
float transportVapour(ivec3 c){
    vec3 plus=vapourSpeed(c),minus=backFaces(c);
    float self=donor(c);
    vec3 flux=minus*mix(vec3(self),vec3(donor(c-X),donor(c-Y),donor(c-Z)),greaterThan(minus,vec3(0)))
             -plus*mix(vec3(donor(c+X),donor(c+Y),donor(c+Z)),vec3(self),greaterThan(plus,vec3(0)));
    return max(0.,imageLoad(atmosphere,c).w+u.dt*dot(flux,vec3(1)));
}
vec3 burner(){
    if(u.preset==0)return vec3(68,4,32);
    if(u.preset==1)return vec3(48,2,32);
    return vec3(48,14,32);
}
void interact(ivec3 c){
    vec3 p=vec3(c)+.5;
    float dt=u.dt;
    vec3 centerVelocity=.5*(airAt(c)+vec3(airAt(c-X).x,airAt(c-Y).y,airAt(c-Z).z));
    vec3 back=clamp(p-centerVelocity*dt,vec3(.5),vec3(size)-.5);
    vec3 s=textureLod(atmosphereTex,back/vec3(size),0).xyz;
    float vent=smoothstep(67.,80.,p.y);
    s*=exp(-dt*(vec3(.84,1.64,.55)+vent*10.));
    float steam=transportVapour(c)*exp(-.62*dt);
    float escaped=steam*(1.-exp(-12.*vent*dt));
    steam-=escaped;

    // Three unsteady jets over a fuel bed, or a submerged heating nozzle.
    vec3 offset=p-burner();
    float source=0.;
    for(int j=-1;j<=1;j++){
        vec3 d=offset-vec3(j*7.,0.,3.*sin(j*2.));
        d/=vec3(3.8,2.7,4.1);
        source+=exp(-dot(d,d))*(.82+.42*sin(u.time*12.+float(j)*4.));
    }
    if(u.preset==2)source=exp(-dot(offset,offset)/31.);
    source*=u.power;
    float liquidMass=float(readSum(c,6))/65536.;
    float wet=linked()?clamp(liquidMass/6.,0.,1.):0.;
    float exposed=1.-smoothstep(.03,.6,wet);
    float feed=source*exposed;
    if(u.preset!=2){
        s.z+=max(0.,1.2-s.z)*(1.-exp(-45.*feed*dt));
        s.y=max(s.y,.85*smoothstep(.025,.24,feed));
    }else s.y+=source*dt*24.;

    // The same evaporated amount funds vapour and debits the original
    // particles in gather, before their positions change. No dry-cell source.
    const float latent=2.;
    float boil=max(s.y-.025,0.)*(1.-exp(-dt*35.*wet*u.evaporation));
    float fraction=liquidMass>0.?min(1.,boil/(latent*liquidMass)):0.;

    float evaporated=liquidMass*fraction;
    s.y=max(0.,s.y-latent*evaporated);
    steam+=evaporated;
    float reaction=exposed*smoothstep(.31,.56,s.y)*exp(-.85*steam);
    float burnt=s.z*(1.-exp(-dt*4.5*reaction));
    s.z-=burnt;
    s.x=min(3.,s.x+.19*burnt);
    s.y=min(4.,s.y+2.4*burnt);
    imageStore(plume,c,vec4(s,steam));
    imageStore(transfer,c,vec4(evaporated,burnt/dt,latent*evaporated,liquidMass));

    // Face drag uses reduced mass, so the two impulses cancel before
    // the independent pressure projections and boundary constraints.
    vec3 gas=textureLod(airTex,back/vec3(size),0).xyz*exp(-dt*.35);
    vec3 grad=vec3(curlSize(c+X)-curlSize(c-X),curlSize(c+Y)-curlSize(c-Y),curlSize(c+Z)-curlSize(c-Z));
    gas+=dt*8.*cross(grad/max(.0001,length(grad)),airCurl(c))*smoothstep(.02,.5,s.y+steam);
    vec3 jet=vec3(.46*sin(.62*p.z+7.*u.time),1.+.31*cos(.47*p.x+10.*u.time),.44*cos(.57*p.x+5.*u.time));
    gas+=dt*vec3(0,42.*s.y+100.*min(steam,1.),0);
    gas+=jet*min(24.,evaporated*96.);
    gas=mix(gas,jet*(u.preset==2?115.:39.),1.-exp(-dt*32.*(u.preset==2?source:feed)));
    vec4 water=imageLoad(newMAC,c);
    vec3 faceMass=vec3(readSum(c,3),readSum(c,4),readSum(c,5))/4096.;
    const float airMass=.75;
    vec3 impulse=(gas-water.xyz)*(1.-exp(-dt*u.dragRate))*airMass*faceMass/(airMass+faceMass);
    if(!linked() || held())impulse=vec3(0);
    vec3 openFace=vec3(lessThan(c,size-1));
    impulse*=openFace;
    gas-=impulse/airMass;
    water.xyz+=impulse/max(faceMass,vec3(.0001));
    imageStore(newMAC,c,water);
    imageStore(exchangeField,c,vec4(impulse,fraction));
    imageStore(drift,c,vec4(clamp(gas,vec3(-130),vec3(130))*openFace,escaped));
}
vec3 driftAt(ivec3 c){return inside(c)?imageLoad(drift,c).xyz:vec3(0);}
void gasDiv(ivec3 c){
    vec3 v=driftAt(c)-vec3(driftAt(c-X).x,driftAt(c-Y).y,driftAt(c-Z).z);
    imageStore(gasRhs,c,vec4(dot(v,vec3(1))));
}
float pressureAt(ivec3 c){return imageLoad(gasPressure,clamp(c,ivec3(0),size-1)).x;}
void solveAir(ivec3 c){
    float sum=pressureAt(c-X)+pressureAt(c+X)+pressureAt(c-Y)+pressureAt(c+Y)+pressureAt(c-Z)+pressureAt(c+Z);
    float val=mix(pressureAt(c),(sum-imageLoad(gasRhs,c).x)/6.,.88);
    imageStore(gasScratch,c,vec4(val));
}
void projectAir(ivec3 c){
    vec3 v=driftAt(c)+(pressureAt(c)-vec3(pressureAt(c+X),pressureAt(c+Y),pressureAt(c+Z)));
    imageStore(air,c,vec4(v,imageLoad(transfer,c).y));
    imageStore(atmosphere,c,imageLoad(plume,c));
}
#include "phase_render.glsl"
