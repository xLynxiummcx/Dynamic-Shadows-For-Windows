// D3D clip space uses z in [0,1]. Bedrock uploads the images of the
// basis vectors consecutively, including translation in the fourth slot.
static constexpr const char* sceneLightCode=R"(
cbuffer SceneCamera:register(b5){float4 camera[64];}
cbuffer SceneConfig:register(b6){uint splitView,jitterIndex,reversedDepth,unused;}
RWStructuredBuffer<float4> matrices:register(u1);
cbuffer SceneInverse:register(b7){float4 inverseRows[4];}
#ifdef MULTISAMPLE
Texture2DMS<float> sceneDepth:register(t12);
Texture2DMS<float2> sceneExposure:register(t13);
#define READ_SCENE(tex,p) tex.Load(p,0)
#else
Texture2D<float> sceneDepth:register(t12);
Texture2D<float2> sceneExposure:register(t13);
#define READ_SCENE(tex,p) tex.Load(int3(p,0))
#endif
float4 cofactors(float4 a,float4 b,float4 c){
 return float4(dot(a.yzw,cross(b.yzw,c.yzw)),-dot(a.xzw,cross(b.xzw,c.xzw)),
               dot(a.xyw,cross(b.xyw,c.xyw)),-dot(a.xyz,cross(b.xyz,c.xyz)));
}
[numthreads(1,1,1)]
void makeMatrices(){
 float4x4 P=float4x4(camera[0],camera[1],camera[2],camera[3]);
 if(jitterIndex!=0) P[2].xy+=camera[jitterIndex].xy*float2(1,-1);
 if(splitView!=0)P=mul(float4x4(camera[4],camera[5],camera[6],camera[7]),P);
 float4 x=cofactors(P[1],P[2],P[3]);
 float4 y=-cofactors(P[0],P[2],P[3]);
 float4 z=cofactors(P[0],P[1],P[3]);
 float4 w=-cofactors(P[0],P[1],P[2]);
 float det=dot(P[0],x);
 float scale=abs(det)>1e-12?rcp(det):0;
 matrices[8]=x*scale; matrices[9]=y*scale;
 matrices[10]=z*scale; matrices[11]=w*scale;
 float3 L=direction.xyz;
 float3 right=shadowRight(L),up=cross(L,right);
 [unroll]for(int j=0;j<3;j++){
  matrices[j]=float4(right[j]/ds_shadow_distance,up[j]/ds_shadow_distance,-L[j]/384,0);
 }
 matrices[3]=float4(phase.xy,.5,1);
 matrices[4]=float4(1,0,0,0);matrices[5]=float4(0,1,0,0);
 matrices[6]=float4(0,0,1,0);matrices[7]=float4(0,0,0,1);
}
float3 scenePoint(int2 p,float depth,float2 extent){
 float4 clip=float4((p+.5)/extent*float2(2,-2)+float2(-1,1),depth,1);
 float4 h=float4(dot(clip,inverseRows[0]),dot(clip,inverseRows[1]),
                 dot(clip,inverseRows[2]),dot(clip,inverseRows[3]));
 return h.xyz/(abs(h.w)>1e-9?h.w:1e-9);
}
float3 tangentAt(int2 p,int2 stepDir,float3 center,float2 extent){
 int2 a=clamp(p-stepDir,0,int2(extent)-1),b=clamp(p+stepDir,0,int2(extent)-1);
 float3 u=center-scenePoint(a,READ_SCENE(sceneDepth,a),extent);
 float3 v=scenePoint(b,READ_SCENE(sceneDepth,b),extent)-center;
 if(all(a==p))return v;
 if(all(b==p))return u;
 return dot(u,u)<dot(v,v)?u:v;
}
float4 shadeScene(float4 pos:SV_Position):SV_Target{
 int2 p=int2(pos.xy);
 float depth=READ_SCENE(sceneDepth,p);
 if(reversedDepth?depth<=0:depth>=1)discard;
 #ifdef MULTISAMPLE
 uint w,h,samples;sceneDepth.GetDimensions(w,h,samples);
 #else
 uint w,h;sceneDepth.GetDimensions(w,h);
 #endif
 float2 extent=float2(w,h);
 float3 world=scenePoint(p,depth,extent);
 float3 L=direction.xyz;
 float3 q=project(world,L);q.xy+=phase.xy;
 float2 mask=READ_SCENE(sceneExposure,p);
 float weight=direction.w*mask.x*(1-smoothstep(ds_fade_start,.99,max(abs(q.x),abs(q.y))));
 if(!all(isfinite(world)) || weight<.001 || q.z<=0 || q.z>=1)discard;
 float3 n=cross(tangentAt(p,int2(1,0),world,extent),tangentAt(p,int2(0,1),world,extent));
 if(dot(n,n)<1e-20)discard;
 n=normalize(n);
 if(dot(n,world)>0)n=-n;
 // Snap nearly axial normals to suppress depth quantization on blocks.
 if(max(abs(n.x),max(abs(n.y),abs(n.z)))>.998)n=round(n);
 float3 lit=surfaceLight(q,n,L,mask.y>.5,historyWeight(world,n,mask.y>.5));
 clip((1-lit.x)*weight-.004);
 return dimColor(lit,weight);
}
)";

