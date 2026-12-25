// The original VS stays bound for all three draws. These signatures mirror
// Minecraft 1.26.71.1 SM5 (including its packed lightmap and fog registers).
static const char* nativeLightCode=R"(
#ifdef AUTO_TERRAIN
#if LAYOUT >= 2 || defined(NEWB) || defined(COMBINED_MODEL)
#define MODEL_END 7
#else
#define MODEL_END 11
#endif
#elif LAYOUT >= 2
struct Terrain {
 float4 pos:SV_Position;
 float4 color:COLOR0;
 #if LAYOUT == 2
 float4 d1:DATA1; float4 d2:DATA2; float4 d3:DATA3;
 float4 fog:COLOR2; float3 local:POSITION3; float4 atlasUV:TEXCOORD0;
 #else
 float4 d2:DATA2; float4 d3:DATA3; float4 d4:DATA4; float4 d5:DATA5;
 float4 fog:COLOR2; float4 d6:DATA6; float3 local:POSITION3;
 float2 flags:TEXCOORD2; float4 atlasUV:TEXCOORD0; float3 transformed:POSITION2;
 #endif
};
#define MODEL_END 7
#else
#define MODEL_END 11
struct Terrain {
 float4 pos:SV_Position;
 #ifdef CUTOUT
 float4 extra:COLOR1;
 #endif
 float4 color:COLOR0;
 float2 flags:TEXCOORD2;
 float2 lightmap:TEXCOORD1;
 float4 fog:COLOR2;
 float2 uv:TEXCOORD0;
 float3 world:TEXCOORD3;
 #ifdef CUTOUT
 float4 extra2:COLOR3;
 #endif
};
#endif
struct Sky {float4 pos:SV_Position;float4 color:COLOR0;float2 uv:TEXCOORD0;float3 world:TEXCOORD3;};
struct Axis {float4 dir:TEXCOORD0;};
// The native instanced VS builds world XYZ from three dot products.
// Preserve the exact input register order of both terrain layouts.
Axis instanceOrigin(float4 color:COLOR0,float3 pos:POSITION0,float2 uv:TEXCOORD0,
                    float2 light:TEXCOORD1,float4 x:TEXCOORD7,float4 y:TEXCOORD6,float4 z:TEXCOORD5){
 Axis o;o.dir=float4(x.w,y.w,z.w,1);return o;
}
[maxvertexcount(1)]
void firstOrigin(triangle Axis t[3],uint id:SV_PrimitiveID,inout PointStream<Axis> stream){
 if(id==0)stream.Append(t[0]);
}
// Bedrock uses turns measured from noon. East is positive world X.
float4 fromPhase(float timeOfDay) {
 float theta=frac(timeOfDay)*6.28318530718;
 float3 n=float3(-sin(theta),cos(theta),0);
 float tilt=radians(ds_sun_tilt),yaw=radians(ds_azimuth-90);
 n.yz=float2(n.y*cos(tilt),n.y*sin(tilt));
 n.xz=float2(n.x*cos(yaw)-n.z*sin(yaw),n.z*cos(yaw)+n.x*sin(yaw));
 if(abs(n.y)<.000001)n.y=0;
 float gain=smoothstep(.002,.16,abs(n.y))*(n.y<0?moonGain:1);
 if(n.y<0)n=-n;
 if(n.y<.17){ n.xz=normalize(n.xz)*sqrt(1-.17*.17); n.y=.17; }
 return float4(n,gain);
}
[maxvertexcount(1)]
void celestial(triangle Sky t[3],uint id:SV_PrimitiveID,inout PointStream<Axis> stream){
 if(id!=0)return;
 float3 n=cross(t[1].world-t[0].world,t[2].world-t[0].world);
 if(dot(n,n)<1e-9)return;
 Axis a;
 // Orient the quad normal outward. The moon uses a tile in the phase atlas.
 n=normalize(n)*(dot(n,t[0].world)<0?-1:1);
 float2 span=max(abs(t[1].uv-t[0].uv),abs(t[2].uv-t[0].uv));
 if(max(span.x,span.y)<.75)n=-n;
 // Stock Sky lacks the uniform. Recover the same phase from the quad.
 if(dot(n.xy,n.xy)<.5)return;
 a.dir=fromPhase(atan2(-n.x,n.y)/6.28318530718);
 stream.Append(a);
}
// NXS passes local disc coordinates through COLOR0. The endpoints of the
// longest UV edge are opposite corners. Average before perspective divide
// so an offscreen disc or one crossing the horizon still has a valid center.
struct Disc {float4 pos:SV_Position;float3 local:COLOR0;float2 uv:TEXCOORD0;float3 clip:COLOR1;};
[maxvertexcount(1)]
void projectedCelestial(triangle Disc t[3],uint id:SV_PrimitiveID,inout PointStream<Axis> stream){
 if(id!=0)return;
 float2 ab=abs(t[0].uv-t[1].uv),ac=abs(t[0].uv-t[2].uv),bc=abs(t[1].uv-t[2].uv);
 float2 span=max(ab,max(ac,bc));
 float4 sum=all(ab==span)?t[0].pos+t[1].pos:
            all(ac==span)?t[0].pos+t[2].pos:t[1].pos+t[2].pos;
 Axis a;
 // A moon tile occupies one fourth by one half of the atlas.
 a.dir=float4(sum.xyw*(max(span.x,span.y)<.75?-1:1),-2);
 stream.Append(a);
}
// track reads only the first register at b9. The terrain stages read the
// resulting complete packet at b9, with the previous sun and texel phase.
cbuffer Light:register(b9){
 float4 direction,chunkOrigin,cameraDelta,phase,previousDirection;
}
cbuffer History:register(b10){
 float4 lastLight,lastOrigin,lastDelta,lastPhase;
 float4 previousFields[5],lastCamera[3];
}
#ifdef NEWB
cbuffer NativeModel:register(b11){float4 modelColumns[25];}
// Invert the three independent projection rows before perspective
// division. XYW avoids the precision loss of nonlinear scene depth.
float3 unprojectNewb(float4 clip){
 float3 a=modelColumns[0].xyw,b=modelColumns[1].xyw,c=modelColumns[2].xyw;
 float3 p=clip.xyw-modelColumns[3].xyw;
 float det=dot(a,cross(b,c));
 if(abs(det)<1e-8){
  a=modelColumns[0].xyz;b=modelColumns[1].xyz;c=modelColumns[2].xyz;
  p=clip.xyz-modelColumns[3].xyz;
  det=dot(a,cross(b,c));
 }
 return float3(dot(p,cross(b,c)),dot(p,cross(c,a)),dot(p,cross(a,b)))/det;
}
[maxvertexcount(3)]
void newbSurface(triangle Terrain t[3],inout TriangleStream<Terrain> stream){
 [unroll] for(int j=0;j<3;j++){
  Terrain v=t[j];
  v.world.xyz=unprojectNewb(v.pos);
  stream.Append(v);
 }
}
#else
cbuffer NativeModel:register(b11){float4 modelColumns[12];}
#endif
cbuffer NativeProjection:register(b13){float4 projColumns[4];}
cbuffer BedrockClock:register(b12){float4 GameTimeOfDay;}
RWStructuredBuffer<float4> tracked:register(u0);
// Continuous orthonormal basis on the upper hemisphere. Switching a
// reference axis near the horizon rotated the entire shadow texel grid.
float3 shadowRight(float3 L){
 return float3(1,0,0)-L.x/(1+L.y)*(L+float3(0,1,0));
}
float3 project(float3 p,float3 L){
 float3 right=shadowRight(L);
 return float3(dot(p,right)/ds_shadow_distance,dot(p,cross(L,right))/ds_shadow_distance,.5-dot(p,L)/384);
}
[numthreads(1,1,1)]
void track(){
 float4 origin=modelColumns[MODEL_END];
 // A section translation is sectionOrigin - camera. Reduce each origin
 // separately before subtraction to keep the low bits when draw order
 // switches between distant chunks. +Z travel decreases the model Z.
 bool valid=abs(origin.w-1)<.001 && all(abs(origin.xyz)<65536);
 bool paired=valid && lastOrigin.w>.5;
 float3 travel=0;
 if(paired){
  float3 now=frac(-origin.xyz/16.0);
  float3 prev=frac(-lastOrigin.xyz/16.0);
  float3 raw=(now-prev)*16.0;
  // The two possible directions meet at half a section. Pick the
  // equivalent step closest to recent motion, with at most two blocks
  // of influence. Never smooth the measured delta or move on a stop.
  float3 prediction=lastDelta.w>.5?clamp(lastDelta.xyz,-2.0,2.0):0;
  travel=raw-16.0*round((raw-prediction)/16.0);
 }
 float time=GameTimeOfDay.x;
 float4 light=time>=0 && time<=1 ? fromPhase(time) : direction;
 if(light.w<-1){
  // Recover the celestial ray from the combined terrain view-projection.
  // Translation and depth are irrelevant for a direction at infinity.
  bool delayed=time==-2;
  float3 a0=delayed?lastCamera[0].xyz:projColumns[0].xyw;
  float3 a1=delayed?lastCamera[1].xyz:projColumns[1].xyw;
  float3 a2=delayed?lastCamera[2].xyz:projColumns[2].xyw;
  float det=dot(a0,cross(a1,a2));
  float3 ray=float3(dot(light.xyz,cross(a1,a2)),dot(light.xyz,cross(a2,a0)),
                    dot(light.xyz,cross(a0,a1)))*sign(det);
  light=lastLight;
  if(dot(light.xyz,light.xyz)<.5)light=fromPhase(0);
  if(abs(det)>1e-8 && dot(ray.xy,ray.xy)>1e-10 && all(isfinite(ray)))
   light=fromPhase(atan2(-ray.x,ray.y)/6.28318530718);
 }
 #ifdef NEWB_CLOCK
 time=modelColumns[NEWB_CLOCK].x;
 if(time>=0 && time<=1){
  float theta=time*6.28318530718;
  // SunMoon projects the visible disc at theta + pi/2, then rotates YZ and XZ.
  float3 v=float3(-sin(theta),cos(theta),0);
  bool night=v.y<0;
  if(night)v=-v;
  float tilt=radians((night?-28.0:31.0)+ds_sun_tilt);
  float yaw=radians((night?17.0:15.0)+ds_azimuth-90);
  v.yz=float2(v.y*cos(tilt),v.y*sin(tilt));
  v.xz=float2(v.x*cos(yaw)-v.z*sin(yaw),v.z*cos(yaw)+v.x*sin(yaw));
  float gain=smoothstep(.002,.16,v.y)*(night?moonGain:1);
  v.y=max(v.y,.17);
  light=float4(normalize(v),gain);
 }
 #endif
 float3 L=normalize(light.xyz);
 if(length(L-lastLight.xyz)<.00004)L=lastLight.xyz;
 // Keep the residual in light clip space. +Z moves along the second
 // light axis. Only the final depth lookup flips Y for D3D texture space.
 float2 texels=(project(travel,L).xy+lastPhase.xy)*(MAP_SIZE*.5);
 float2 snapped=paired?(texels-round(texels))/(MAP_SIZE*.5):0;
 tracked[0]=float4(L,light.w);
 tracked[1]=valid?float4(origin.xyz,1):0;
 tracked[2]=float4(travel,paired?1:0);
 tracked[3]=float4(snapped,lastPhase.xy);
 tracked[4]=lastLight;
 tracked[5]=float4(time,0,0,0);
 tracked[6]=float4(light.w,0,0,0);
 // Use the projection axis, also when the camera rotation is folded into VP.
 // Along that axis D3D depth = A + B/w. Sort endpoints for reversed Z.
 float3 w=float3(projColumns[0].w,projColumns[1].w,projColumns[2].w);
 float3 z=float3(projColumns[0].z,projColumns[1].z,projColumns[2].z);
 float A=dot(z,w)/max(dot(w,w),1e-12);
 float B=projColumns[3].z-A*projColumns[3].w;
 float a=abs(B)/max(abs(A),1e-12), b=abs(B)/max(abs(1-A),1e-12);
 float nearZ=min(a,b),farZ=max(a,b);
 bool usable=dot(w,w)>.00001 && nearZ>0 && farZ>nearZ && nearZ<1e6;
 tracked[7]=float4(usable?nearZ:.05,0,0,0);
 tracked[8]=float4(usable?min(farZ,1e7):512,0,0,0);
 tracked[9]=float4(projColumns[0].xyw,0);
 tracked[10]=float4(projColumns[1].xyw,0);
 tracked[11]=float4(projColumns[2].xyw,0);

}
)" R"(
// The frame delta belongs to the first submitted section. Other sections
// must use that same camera origin in BOTH maps and receiver lookups.
// Remove only the residual translation, keeping block heights, slopes
// and the section's integer displacement intact. b11 is empty for batches.
float3 sectionDrift(){
 float4 model=modelColumns[MODEL_END];
 float3 delta=model.xyz-chunkOrigin.xyz;
 float3 error=delta-16*round(delta/16);
 // Correct float rounding only. A translated submesh may legitimately
 // start a block away from the section grid, including during loading.
 return chunkOrigin.w>.5 && abs(model.w-1)<.001 && all(abs(error)<.001) ? error : 0;
}
#if LAYOUT >= 2
float3 worldAt(Terrain i){
 #if LAYOUT == 3
 return i.transformed;
 #else
 return modelColumns[4].xyz*i.local.x + modelColumns[5].xyz*i.local.y +
        modelColumns[6].xyz*i.local.z + modelColumns[7].xyz;
 #endif
}
#ifdef AUTO_TERRAIN
float2 uvAt(Terrain i){return i.uv.xy;}
float2 lightAt(Terrain i){return i.uv.zw;}
#else
float2 uvAt(Terrain i){return i.atlasUV.xy;}
float2 lightAt(Terrain i){return i.atlasUV.zw;}
#endif
#else
float3 worldAt(Terrain i){return i.world.xyz;}
float2 uvAt(Terrain i){return i.uv.xy;}
float2 lightAt(Terrain i){return i.lightmap.xy;}
#endif
// The key identifies the section relative to the camera's current grid cell.
// Keep it as an exact integer in a float so SO needs just 16 bytes/vertex.
float3 gridOffset(float3 origin){return frac(-origin/16)*16;}
uint sectionKey(float3 model,float3 anchor){
 float3 index=round((model+gridOffset(anchor))/16);
 if(any(abs(index)>3) || !all(isfinite(index)))return 0;
 uint3 k=uint3(index+4);
 return k.x+8*k.y+64*k.z;
}
struct Cast {float4 pos:SV_Position;float2 uv:TEXCOORD0;float4 mesh:TEXCOORD1;};
[maxvertexcount(3)]
void caster(triangle Terrain t[3], inout TriangleStream<Cast> stream){
 float3 drift=sectionDrift();
 [unroll] for(int i=0;i<3;i++){
  #ifdef NEWB
  float3 casterPosition=unprojectNewb(t[i].pos);
  #else
  float3 casterPosition=worldAt(t[i]);
  #endif
  Cast o;o.pos=float4(project(casterPosition-drift,direction.xyz),1);o.pos.xy+=phase.xy;o.uv=uvAt(t[i]);
  float4 model=modelColumns[MODEL_END];
  o.mesh=float4(casterPosition-drift,abs(model.w-1)<.001 && chunkOrigin.w>.5?
               sectionKey(model.xyz,chunkOrigin.xyz):0);
  stream.Append(o);
 }
}
)" R"(
float4 markSection(float4 model:POSITION):SV_Position{
 uint key=sectionKey(model.xyz,chunkOrigin.xyz);
 float2 pixel=float2(key%32,key/32)+.5;
 return float4(pixel*float2(2.0/32,-2.0/16)+float2(-1,1),0,1);
}
uint markPixel():SV_Target{return 1;}
Texture2D<uint> liveSections:register(t0);
Texture2D<uint4> visibleWorld:register(t2);
cbuffer MeshCamera:register(b8){float4 meshCamera[8];}
bool exposed(float3 p){
 float4 view=mul(float4(p,1),float4x4(meshCamera[4],meshCamera[5],meshCamera[6],meshCamera[7]));
 float4 clip=mul(view,float4x4(meshCamera[0],meshCamera[1],meshCamera[2],meshCamera[3]));
 if(clip.w<=.001 || any(abs(clip.xy)>=clip.w))return false;
 uint w,h;
 visibleWorld.GetDimensions(w,h);
 float2 uv=clip.xy/clip.w*float2(.5,-.5)+.5;
 uint4 sampleAt=visibleWorld.Load(int3(uv*float2(w,h),0));
 // Only trust an opaque terrain sample further along the same camera ray.
 if(!sampleAt.w || (sampleAt.w&0x80000000u))return false;
 float3 seen=asfloat(sampleAt.xyz);
 return length(seen)>length(p)+.15;
}
float4 meshVertex(float4 v:POSITION):TEXCOORD0{return v;}
[maxvertexcount(3)]
void replayMesh(triangle float4 v[3]:TEXCOORD0,inout TriangleStream<Cast> stream){
 uint tag=(uint)v[0].w, age=tag/512, key=tag%512;
 if(!key || age>=48 || cameraDelta.w<.5 || dot(cameraDelta.xyz,cameraDelta.xyz)>4 ||
    chunkOrigin.w<.5 || lastOrigin.w<.5)return;
 float3 index=float3(key%8,(key/8)%8,key/64)-4;
 float3 origin=index*16-gridOffset(lastOrigin.xyz)-cameraDelta.xyz;
 key=sectionKey(origin,chunkOrigin.xyz);
 if(!key || liveSections.Load(int3(key%32,key/32,0)))return;
 float3 center=(v[0].xyz+v[1].xyz+v[2].xyz)/3-cameraDelta.xyz;
 if(dot(center,center)>32*32 || !all(isfinite(center)) || exposed(center))return;
 [unroll] for(int j=0;j<3;j++){
  Cast o;
  o.mesh=float4(v[j].xyz-cameraDelta.xyz,key+512*(age+1));
  o.pos=float4(project(o.mesh.xyz,direction.xyz),1);
  o.pos.xy+=phase.xy;
  o.uv=0;
  stream.Append(o);
 }
}
Texture2D<float4> atlas:register(t1);SamplerState texSampler:register(s1);
// Shadow-space derivatives at grazing angles can select a transparent
// atlas mip even for the interior of a leaf.
void cut(Cast i){clip(atlas.SampleLevel(texSampler,i.uv,0).a-.5);}
Texture2D<float> depthMap:register(t9);
Texture2D<uint> blockerCache:register(t10);
Texture2D<uint> tileBounds:register(t11);
RWTexture2D<uint> markTiles:register(u2);
float tap(int2 p,float d,float2 groundRange){
 float clearance=(d-depthMap.Load(int3(p,0)))*384;
 return 1-smoothstep(groundRange.x,groundRange.y,clearance);
}
float exposureAt(Terrain i){
 float sky=lerp(1,smoothstep(.12,.90,lightAt(i).y),ds_cave_fade);
 float torch=1-ds_light_fade*smoothstep(.35,.95,lightAt(i).x);
 #ifdef NO_FOG
 return sky*torch;
 #else
 return sky*torch*(1-ds_fog_fade*saturate(i.fog.a));
 #endif
}
[earlydepthstencil]
float2 exposureMask(Terrain i):SV_Target{
 #ifdef CUTOUT
 return float2(exposureAt(i),1);
 #else
 return float2(exposureAt(i),0);
 #endif
}
float4 dimColor(float3 lit,float weight){
 float3 tint=float3(ds_tint_red,ds_tint_green,ds_tint_blue);
 return float4(1-(1-lit)*(1-tint)*ds_strength*weight,1);
}
static const int cacheSide=min(MAP_SIZE,1024);
static const int cacheOffset=(MAP_SIZE-cacheSide)/2;
float historyWeight(float3 world,float3 n,bool cutout){
 return !cutout && n.y>=.998 ? 1-smoothstep(256,576,dot(world,world)) : 0;
}
float3 transmission(float3 q,float3 n,float3 L,bool cutout,float history){
 // Compare the receiver plane at each texel center instead of pushing
 // the whole caster away from its contact edge with slope-scaled bias.
 float3 right=shadowRight(L);
 float facing=dot(n,L);
 // Measure separation perpendicular to the ground. A fixed light-ray
 // bias loses most of its effective height when the sun is low.
 float flat=cutout?0:smoothstep(.96,.999,n.y);
 float2 groundRange=lerp(float2(.012,.020),float2(.016,.030)/max(facing,.035),flat);
 groundRange*=ds_depth_bias/.85;
 // The plane has no finite slope in light space when the ray runs
 // along a wall. Move the lookup just outside that face instead.
 float slope=smoothstep(.04,.20,abs(facing));
 float texel=2.0*ds_shadow_distance/MAP_SIZE;
 float2 normalXY=float2(dot(n,right),dot(n,cross(L,right)));
 q.xy+=normalXY*((1-slope)*2.0/MAP_SIZE);
 float2 gradient=normalXY*float2(1,-1)*texel*slope/
                 (facing<0?min(facing,-.04):max(facing,.04));
 float2 center=(q.xy*float2(.5,-.5)+.5)*MAP_SIZE-.5;
 int2 cell=int2(floor(center+.5));
 float2 f=center-cell;
 // Contiguous taps keep thin casters in the filter. Weights reach zero
 // at the footprint edge, including when the nearest cell changes.
 float radius=clamp(.65+ds_shadow_softness,.9,2.5);
 const int span=ds_shadow_softness>.85?2:1;
 int2 local=cell-cacheOffset;
 bool inside=all(local>=span)&&all(local<cacheSide-span);
 if(!inside)history=0;
 // The footprint is narrower than one tile, so its four corners
 // identify every tile touched by the filter.
 [branch]if(inside){
  int2 lo=(local-span)>>3,hi=(local+span)>>3;
  uint bound=max(max(tileBounds.Load(int3(lo,0)),tileBounds.Load(int3(hi,0))),
                 max(tileBounds.Load(int3(lo.x,hi.y,0)),tileBounds.Load(int3(hi.x,lo.y,0))));
  // Mesh replay leaves both cache views unbound (zero).
  // UINT_MAX indicates a tile containing retained geometry.
  if(bound==0)history=0;
  [branch]if(bound!=0 && bound!=0xffffffffu){
   history=0;
   // On horizontal faces the receiver-plane test is exactly a height
   // difference. Keep a conservative margin for floating-point rounding.
   if(n.y==1 && n.x==0 && n.z==0 && L.y>=.2){
    float h=dot(q.xy,normalXY)*ds_shadow_distance+(.5-q.z)*384*L.y;
    if(asfloat(bound)+.001 < 1024+h+groundRange.x*L.y)return 1;
   }
  }
 }
 // Each coordinate occurs in every row or column of the footprint.
 float2 weights[5],offsets[5];
 [unroll] for(int j=0;j<=2*span;j++){
  float2 offset=(j-span)-f;
  float2 w=saturate(1-abs(offset)/radius);
  weights[j]=w*(w*(3-2*w));
  offsets[j]=offset;
 }
 [branch]if(history<=0){
  float lit=0,norm=0;
  [unroll] for(int v=0;v<=2*span;v++) [unroll] for(int u=0;u<=2*span;u++){
   float2 offset=float2(offsets[u].x,offsets[v].y);
   float d=q.z+dot(gradient,offset)/384;
   float w=weights[u].x*weights[v].y;
   lit+=w*tap(cell+int2(u,v)-span,d,groundRange);
   norm+=w;
  }
  return lit/norm;
 }
 float total=0, sum=0;
 [unroll] for(int y=0;y<=2*span;y++){
  // Fresh texels have age zero. Skip all history blending for a fresh
  // row while keeping the per-tap merge for partially missing casters.
  uint row[5],ages=0;
  [unroll] for(int k=0;k<=2*span;k++){
   row[k]=blockerCache.Load(int3(local+int2(k,y)-span,0));
   ages|=row[k];
  }
  float visible[5],depth[5];
  [unroll] for(int x=0;x<=2*span;x++){
   float2 offset=float2(offsets[x].x,offsets[y].y);
   depth[x]=q.z+dot(gradient,offset)/384;
   visible[x]=tap(cell+int2(x,y)-span,depth[x],groundRange);
  }
  [branch]if(ages>>24){
   [unroll] for(int t=0;t<=2*span;t++){
    uint packed=row[t],age=packed>>24;
    float height=(depth[t]-(packed&0xffffff)/16777215.0)*384*L.y;
    float held=age?history*smoothstep(.06,.14,height)*(1-smoothstep(12,21,(float)age)):0;
    visible[t]=min(visible[t],1-held);
   }
  }
  [unroll] for(int i=0;i<=2*span;i++){
   float weight=weights[i].x*weights[y].y;
   total+=weight*visible[i];
   sum+=weight;
  }
 }
 return total/sum;
}
float3 surfaceLight(float3 q,float3 n,float3 L,bool cutout,float history){
 float cosine=dot(n,L);
 // Retain ambient fill on exposed sides. A blocker removes the direct
 // component even on a grazing face. Foliage receives from both sides.
 float side=cutout?0:(1-smoothstep(-.30,.30,cosine))*(1-saturate(n.y));
 float back=cutout?0:1-smoothstep(-.25,0,cosine);
 if(back>=1)return .18;
 float3 visible=transmission(q,n,L,cutout,history);
 return lerp(visible*(1-.82*side),.18,back);
}
[earlydepthstencil]
float4 receive(Terrain i):SV_Target{
 // Use the previous map while the native depth buffer is still bound.
 // A missing section transform costs one frame of camera compensation.
 if(dot(previousDirection.xyz,previousDirection.xyz)<.5)discard;
 float3 L=previousDirection.xyz;
 float3 q=project(worldAt(i)-sectionDrift()+cameraDelta.xyz,L);
 q.xy+=phase.zw;
 float3 n=cross(ddx(worldAt(i)),ddy(worldAt(i)));
 n*=rsqrt(max(dot(n,n),1e-12));
 // Orient the geometric normal toward the camera.
 if(dot(n,worldAt(i))>0)n=-n;
 float weight=(1-smoothstep(ds_fade_start,.99,max(abs(q.x),abs(q.y))))*exposureAt(i);
 weight*=previousDirection.w;
 if(weight<.001 || q.z<=0 || q.z>=1)discard;
 #ifdef CUTOUT
 clip(atlas.Sample(texSampler,uvAt(i)).a-.5);
 #endif
 #ifdef CUTOUT
 float3 lit=surfaceLight(q,n,L,true,0);
 #else
 float history=cameraDelta.w>.5 && dot(cameraDelta.xyz,cameraDelta.xyz)<4 ?
               historyWeight(worldAt(i),n,false):0;
 float3 lit=surfaceLight(q,n,L,false,history);
 #endif
 clip((1-lit.x)*weight-.004);
 return dimColor(lit,weight);
}
)" R"(
// The central cache uses 24 bits of light-space depth and 8 bits of age.
// A cleared map means no observation. Only real caster draws reset age.
uint cachedDepth(int2 cell,float fresh){
 uint raw=fresh<1 ? (uint)round(fresh*16777215) : 0;
 float3 change=direction.xyz-previousDirection.xyz;
 if(cameraDelta.w<.5 || dot(cameraDelta.xyz,cameraDelta.xyz)>4 ||
    dot(change,change)>.000004 || previousDirection.w<.01)return raw;
 // The projection snaps to whole texels as the camera moves. Undo this
 // frame's translation before looking up the old blocker, including jumps.
 float3 L=direction.xyz;
 int2 old;
 float projectedDepth;
 [branch]if(all(change==0)){
  // With the same light basis every texel moves by the same snapped offset.
  float3 shift=project(cameraDelta.xyz,L);
  old=cell-cacheOffset+int2(floor((shift.xy+phase.zw-phase.xy)*float2(.5,-.5)*MAP_SIZE+.5));
  projectedDepth=shift.z;
 }else{
  float2 xy=((cell+.5)/MAP_SIZE-.5)*float2(2,-2)-phase.xy;
  float3 right=shadowRight(L);
  float3 plane=(xy.x*right+xy.y*cross(L,right))*ds_shadow_distance;
  float3 q=project(plane+cameraDelta.xyz,previousDirection.xyz);
  old=int2(floor(((q.xy+phase.zw)*float2(.5,-.5)+.5)*MAP_SIZE))-cacheOffset;
  projectedDepth=q.z;
 }
 if(any(old<0) || any(old>=cacheSide))return raw;
 uint sampleData=blockerCache.Load(int3(old,0));
 uint age=sampleData>>24;
 if(!sampleData || age>=20)return raw;
 float depth=(sampleData&0xffffff)/16777215.0;
 float newDepth=.5+(depth-projectedDepth)/dot(L,previousDirection.xyz);
 if(newDepth<=0 || newDepth>=1 || fresh-newDepth<.08/384)return raw;
 return ((age+1)<<24) | (uint)round(newDepth*16777215);
}
RWTexture2D<uint> nextCache:register(u3);
groupshared uint highest;
[numthreads(8,8,1)]
void retainBlocker(uint3 id:SV_DispatchThreadID,uint3 tile:SV_GroupID,uint lane:SV_GroupIndex){
 if(lane==0)highest=0;
 GroupMemoryBarrierWithGroupSync();
 int2 cell=int2(id.xy)+cacheOffset;
 float fresh=depthMap.Load(int3(cell,0));
 uint packed=cachedDepth(cell,fresh);
 nextCache[id.xy]=packed;
 // Adding 1024 makes projected heights positive, so unsigned comparison
 // preserves their order. Height is bounded by 2*shadow distance + 192.
 float3 axis=shadowRight(direction.xyz);
 float2 texelXY=((cell+.5)/MAP_SIZE-.5)*float2(2,-2);
 float h=dot(texelXY,float2(axis.y,cross(direction.xyz,axis).y))*ds_shadow_distance+
         (.5-fresh)*384*direction.y;
 InterlockedMax(highest,(packed>>24)?0xffffffffu:asuint(1024+h));
 GroupMemoryBarrierWithGroupSync();
 if(lane==0)markTiles[tile.xy]=highest;
}
// Record the visible surface once. Keep XYZ at full precision. The last
// word holds three signed normal components, exposure and a cutout flag.
[earlydepthstencil]
uint4 recordSurface(Terrain i,out float sceneZ:SV_Target1):SV_Target0{
 sceneZ=i.pos.z;
 float3 n=cross(ddx(worldAt(i)),ddy(worldAt(i)));
 n*=rsqrt(max(dot(n,n),1e-12));
 if(dot(n,worldAt(i))>0)n=-n;
 float exposure=exposureAt(i);
 uint3 packed=uint3(round(clamp(n,-1,1)*127)+128);
 uint w=packed.x|(packed.y<<8)|(packed.z<<16)|(uint(round(exposure*127))<<24);
 #ifdef CUTOUT
 clip(atlas.Sample(texSampler,uvAt(i)).a-.5);
 w|=0x80000000u;
 #endif
 return uint4(asuint(worldAt(i)-sectionDrift()),w);
}
Texture2D<uint4> surfaces:register(t12);
Texture2D<float> receiverZ:register(t13);
float4 shadeSurface(float4 pos:SV_Position,out float sceneZ:SV_Depth):SV_Target{
 // Only apply the recorded terrain's shading if it still owns the pixel.
 // The original scene depth attachment is bound with read-only EQUAL.
 sceneZ=receiverZ.Load(int3(int2(pos.xy),0));
 uint4 s=surfaces.Load(int3(int2(pos.xy),0));
 uint exposure=(s.w>>24)&127;
 if(exposure==0)discard;
 bool cutout=(s.w>>31)!=0;
 float3 world=asfloat(s.xyz);
 float3 n=float3(s.w&255,(s.w>>8)&255,(s.w>>16)&255)-128;
 n*=rsqrt(max(dot(n,n),1e-12));
 float3 L=direction.xyz;
 float3 q=project(world,L);q.xy+=phase.xy;
 float weight=(exposure/127.0)*(1-smoothstep(ds_fade_start,.99,max(abs(q.x),abs(q.y))));
 weight*=direction.w;
 if(weight<.001||q.z<=0||q.z>=1)discard;
 float3 lit=surfaceLight(q,n,L,cutout,historyWeight(world,n,cutout));
 clip((1-lit.x)*weight-.004);
 return dimColor(lit,weight);
}
)";
