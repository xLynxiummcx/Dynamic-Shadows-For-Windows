// Terrain camera and model matrices use Bedrock's float4 column order.
// b2 is the first terrain draw's camera so every caster uses one clock.
static constexpr char light12[]=R"(
cbuffer Camera:register(b0){ float4 m[12]; }
cbuffer Anchor:register(b2){ float4 a[64]; }
cbuffer Celestial:register(b3){float4 phase;}
cbuffer Params:register(b1){
    float4 fixedLight; // xyz unit direction, w intensity
    float4 tuning;     // radius, softness, bias, start of distance fade
    float4 tint;       // rgb, moon gain
    float4 sun;        // yaw, tilt, clock index, reversed depth
    uint split, jitter, modelBase, useClock, anchorIndex, mapSize;
}
Texture2D<float> scene:register(t0);
Texture2D<float> shadow:register(t1);
Texture2D<float4> atlas:register(t2);
SamplerState linearSampler:register(s0);
float4 light(){
    if(!useClock)return fixedLight;
    float theta;
    if(useClock==1){
        float time=a[uint(sun.z)].x;
        if(!(time>=0&&time<=1))return fixedLight;
        theta=frac(time)*6.2831853;
    }else if(useClock==3)theta=sun.z; // completed sky sample
    else if(phase.w==1&&isfinite(phase.x))theta=phase.x;
    else if(useClock==4)theta=sun.z; // degenerate draw, recent sample
    else return fixedLight;
    float3 n=float3(-sin(theta),cos(theta)*cos(sun.y),cos(theta)*sin(sun.y));
    n.xz=float2(n.x*cos(sun.x)-n.z*sin(sun.x),n.z*cos(sun.x)+n.x*sin(sun.x));
    float gain=smoothstep(.002,.16,abs(n.y))*(n.y<0?tint.w:1);
    if(n.y<0)n=-n;
    if(n.y<.17){n.xz=normalize(n.xz)*sqrt(1-.17*.17);n.y=.17;}
    return float4(n,gain*fixedLight.w);
}
struct Quad {float3 world:TEXCOORD0;float2 uv:TEXCOORD1;};
Quad discVS(float3 p:POSITION0,float2 uv:TEXCOORD0
#ifdef INSTANCED
,float4 x:TEXCOORD7,float4 y:TEXCOORD6,float4 z:TEXCOORD5
#endif
){
    Quad o;o.uv=uv;
#ifdef INSTANCED
    float4 v=float4(p,1);
    o.world=float3(dot(x,v),dot(y,v),dot(z,v));
#else
    o.world=(m[4]*p.x+m[5]*p.y+m[6]*p.z+m[7]).xyz;
#endif
    return o;
}
struct Point {float4 pos:SV_Position;float4 value:TEXCOORD0;};
[maxvertexcount(1)]
void discGS(triangle Quad t[3],uint id:SV_PrimitiveID,inout PointStream<Point> output){
    if(id!=0)return;
    float3 n=cross(t[1].world-t[0].world,t[2].world-t[0].world);
    if(dot(n,n)<1e-10)return;
    n=normalize(n)*(dot(n,t[0].world)<0?-1:1);
    float2 span=max(abs(t[1].uv-t[0].uv),abs(t[2].uv-t[0].uv));
    if(max(span.x,span.y)<.75)n=-n;
    if(!all(isfinite(n))||dot(n.xy,n.xy)<.5)return;
    Point p;p.pos=float4(0,0,.5,1);p.value=float4(atan2(-n.x,n.y),0,0,1);
    output.Append(p);
}
float4 discPS(Point p):SV_Target{return p.value;}
float3 lightRight(float3 n){
    return float3(1-n.x*n.x/(1+n.y),-n.x,-n.z*n.x/(1+n.y));
}
float2 gridOffset(float3 x,float3 y){
    // Keep one texel grid for the whole pass. Different section origins
    // differ by multiples of 16. Instanced draws have no model in b0.
    if(anchorIndex && abs(a[anchorIndex].w-1)<.001){
        float3 origin=frac(a[anchorIndex].xyz/16)*16;
        float2 grid=float2(dot(origin,x),dot(origin,y))*(.5*mapSize/tuning.x);
        return (round(grid)-grid)*(2.0/mapSize);
    }
    return 0;
}
float3 projectLight(float3 p,float3 n){
    float3 x=lightRight(n),y=cross(n,x);
    return float3(float2(dot(p,x),dot(p,y))/tuning.x+gridOffset(x,y),.5-dot(p,n)/512);
}
struct Caster {float4 pos:SV_Position;float2 uv:TEXCOORD0;};
Caster castShadow(float3 p:POSITION0,float2 uv:TEXCOORD0
#ifdef INSTANCED
,float4 x:TEXCOORD7,float4 y:TEXCOORD6,float4 z:TEXCOORD5
#endif
){
#ifdef INSTANCED
    float4 v=float4(p,1);
    float3 world=float3(dot(x,v),dot(y,v),dot(z,v));
#else
    uint i=modelBase;
    float3 world=(m[i]*p.x+m[i+1]*p.y+m[i+2]*p.z+m[i+3]).xyz;
#endif
    Caster o;o.pos=float4(projectLight(world,light().xyz),1);o.uv=uv;return o;
}
void cutout(Caster input){ clip(atlas.SampleLevel(linearSampler,input.uv,0).a-.5); }

float4 cof(float4 v,float4 b,float4 c){
    return float4(dot(v.yzw,cross(b.yzw,c.yzw)),-dot(v.xzw,cross(b.xzw,c.xzw)),
                  dot(v.xyw,cross(b.xyw,c.xyw)),-dot(v.xyz,cross(b.xyz,c.xyz)));
}
struct Screen {
    float4 pos:SV_Position;
    nointerpolation float4 ix:TEXCOORD0;
    nointerpolation float4 iy:TEXCOORD1;
    nointerpolation float4 iz:TEXCOORD2;
    nointerpolation float4 iw:TEXCOORD3;
    nointerpolation float4 dir:TEXCOORD4;
    noperspective float2 ndc:TEXCOORD5;
    nointerpolation float4 right:TEXCOORD6;
    nointerpolation float4 up:TEXCOORD7;
};
Screen fullscreen(uint id:SV_VertexID){
    Screen o;
    o.pos=float4(id==1?3:-1,id==2?3:-1,0,1);
    o.ndc=o.pos.xy;
    float4x4 P=float4x4(a[0],a[1],a[2],a[3]);
    if(jitter)P[2].xy+=a[jitter].xy*float2(1,-1);
    if(split)P=mul(float4x4(a[4],a[5],a[6],a[7]),P);
    o.ix=cof(P[1],P[2],P[3]);
    o.iy=-cof(P[0],P[2],P[3]);
    o.iz=cof(P[0],P[1],P[3]);
    o.iw=-cof(P[0],P[1],P[2]);
    o.dir=light();
    float3 x=lightRight(o.dir.xyz),y=cross(o.dir.xyz,x);
    float2 offset=gridOffset(x,y);
    o.right=float4(x,offset.x);o.up=float4(y,offset.y);
    return o;
}
float localSlope(int2 p,int2 stepDir,float d){
    float prev=scene.Load(int3(p-stepDir,0));
    float next=scene.Load(int3(p+stepDir,0));
    return abs(d-prev)<abs(next-d)?d-prev:next-d;
}
float4 resolveShadow(Screen i,out float visible,int span){
    int2 p=int2(i.pos.xy);
    float d=scene.Load(int3(p,0));
    // Depth texels are target-relative, but the inverse camera expects
    // viewport-relative coordinates, including at reduced render scale.
    float4 clipPos=float4(i.ndc,d,1);
    float div=dot(clipPos,i.iw);
    float2 dx=ddx_fine(i.ndc),dy=ddy_fine(i.ndc);
    visible=d;
    [branch]if((sun.w?d<=0:d>=1)||abs(div)<1e-12||i.dir.w<=0)discard;
    float3 world=float3(dot(clipPos,i.ix),dot(clipPos,i.iy),dot(clipPos,i.iz))/div;
    float2 xy=float2(dot(world,i.right.xyz),dot(world,i.up.xyz))/tuning.x;
    float3 q=float3(xy+float2(i.right.w,i.up.w),.5-dot(world,i.dir.xyz)/512);
    [branch]if(!all(isfinite(q))||any(abs(q.xy)>=1)||q.z<=0||q.z>=1)discard;
    // Use the closer depth on each axis rather than taking derivatives
    // across a ledge. Differentiate the homogeneous inverse projection.
    float2 dz=float2(localSlope(p,int2(1,0),d),localSlope(p,int2(0,1),d));
    float3 vx=float3(i.ix.x,i.iy.x,i.iz.x)-world*i.iw.x;
    float3 vy=float3(i.ix.y,i.iy.y,i.iz.y)-world*i.iw.y;
    float3 vz=float3(i.ix.z,i.iy.z,i.iz.z)-world*i.iw.z;
    float3 normal=cross(vx*dx.x+vz*dz.x,vy*dy.y+vz*dz.y);
    normal*=rsqrt(max(dot(normal,normal),1e-24));
    if(dot(normal,vz)*div*(sun.w?-1:1)>0)normal=-normal;
    if(max(abs(normal.x),max(abs(normal.y),abs(normal.z)))>.998)normal=round(normal);
    // Depth-test the replay against the game's original, per-sample depth.
    // Allow for subpixel sample positions on sloping faces.
    float tolerance=1.2e-7+min(.5*(abs(dz.x)+abs(dz.y)),.0001);
    visible=saturate(d+(sun.w?tolerance:-tolerance));
    float size=mapSize;
    float3 L=i.dir.xyz;
    float facing=dot(normal,L);
    // Back-facing walls already have ambient shading. Grazing projections
    // have no reliable depth gradient and cause moving dark bands.
    float direct=smoothstep(.04,.20,facing);
    [branch]if(direct<=0)discard;
    float2 axes=float2(dot(normal,i.right.xyz),dot(normal,i.up.xyz));
    float texel=2*tuning.x/size;
    float2 slope=axes*float2(1,-1)*texel*smoothstep(.04,.17,abs(facing))/
                 (facing<0?min(facing,-.04):max(facing,.04));
    float2 center=(q.xy*float2(.5,-.5)+.5)*size-.5;
    int2 cell=int2(floor(center+.5));
    float2 fraction=center-cell;
    float fade=1-smoothstep(tuning.w,1,max(abs(q.x),abs(q.y)));
    float bias=tuning.z*(.012/.85)/max(abs(facing),.17);
    // Taper the weights to zero as taps enter and leave the footprint.
    float radius=clamp(.65+tuning.y,.9,2.5);
    // The 2D filter is separable. Compute weights and slope offsets once
    // per row/column, including the clipped footprint at the map boundary.
    float2 weights[5],offsets[5];
    float2 total=0;
    [unroll]for(int j=0;j<=2*span;j++){
        float2 delta=float(j-span)-fraction;
        int2 pos=cell+(j-span);
        weights[j]=(1-smoothstep(0,radius,abs(delta)))*float2(pos>=0)*float2(pos<int(mapSize));
        offsets[j]=slope*delta;
        total+=weights[j];
    }
    float occlusion=0;
    [unroll]for(int y=0;y<=2*span;y++)[unroll]for(int x=0;x<=2*span;x++){
        float depth=shadow.Load(int3(cell+int2(x-span,y-span),0));
        float separation=(q.z-depth)*512+(offsets[x].x+offsets[y].y);
        occlusion+=weights[x].x*weights[y].y*smoothstep(bias,bias*1.8,separation);
    }
    if(occlusion==0)discard;
    return float4(tint.rgb,saturate(i.dir.w*direct*fade*occlusion/max(total.x*total.y,1e-6)));
}
float4 shade(Screen i,out float visible:SV_Depth):SV_Target{return resolveShadow(i,visible,1);}
float4 shadeWide(Screen i,out float visible:SV_Depth):SV_Target{return resolveShadow(i,visible,2);}
)";
