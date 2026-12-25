// D3D clip space uses z in [0,1]. Bedrock uploads the images of the
// basis vectors consecutively, including translation in the fourth slot.
static constexpr const char* sceneLightCode=R"(
cbuffer SceneCamera:register(b5){float4 camera[64];}
cbuffer SceneConfig:register(b6){uint splitView,jitterIndex,reversedDepth,hasExposure;}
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
// A one-pixel step changes only one screen coordinate and depth. Apply
// those two inverse-camera columns to the homogeneous center, preserving
// the comparison of neighbor distances in world space at discontinuities.
float3 tangentAt(int2 p,int2 stepDir,int2 extent,float a,float b,float centerW,float4 stepH,float4 depthH){
 float3 u=stepH.xyz+a*depthH.xyz;
 float3 v=stepH.xyz+b*depthH.xyz;
 float wa=centerW-(stepH.w+a*depthH.w);
 float wb=centerW+(stepH.w+b*depthH.w);
 bool prev=dot(u,u)*wb*wb<dot(v,v)*wa*wa;
 if(any(p-stepDir<0))prev=false;
 if(any(p+stepDir>=extent))prev=true;
 float w=prev?wa:wb;
 return (prev?u:v)/(abs(w)>1e-9?w:1e-9);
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
 float2 stepNdc=float2(2,-2)/extent;
 float4 clipPos=float4((p+.5)/extent*float2(2,-2)+float2(-1,1),depth,1);
 float4 hPos=float4(dot(clipPos,inverseRows[0]),dot(clipPos,inverseRows[1]),
                    dot(clipPos,inverseRows[2]),dot(clipPos,inverseRows[3]));
 hPos.w=abs(hPos.w)>1e-9?hPos.w:1e-9;
 float3 world=hPos.xyz/hPos.w;
 float3 L=direction.xyz;
 float3 q=project(world,L);q.xy+=phase.xy;
 float2 mask=float2(1,0);
 [branch]if(hasExposure)mask=READ_SCENE(sceneExposure,p);
 float weight=direction.w*mask.x*(1-smoothstep(ds_fade_start,.99,max(abs(q.x),abs(q.y))));
 if(!all(isfinite(world)) || weight<.001 || q.z<=0 || q.z>=1)discard;
 float4 dx=float4(inverseRows[0].x,inverseRows[1].x,inverseRows[2].x,inverseRows[3].x)*stepNdc.x;
 float4 dy=float4(inverseRows[0].y,inverseRows[1].y,inverseRows[2].y,inverseRows[3].y)*stepNdc.y;
 float4 dz=float4(inverseRows[0].z,inverseRows[1].z,inverseRows[2].z,inverseRows[3].z);
 // (H + delta).xyz / (H.w + delta.w) - world simplifies to
 // (delta.xyz - world * delta.w) / (H.w + delta.w).
 dx.xyz-=world*dx.w;dy.xyz-=world*dy.w;dz.xyz-=world*dz.w;
 float2 a=depth-float2(READ_SCENE(sceneDepth,p-int2(1,0)),READ_SCENE(sceneDepth,p-int2(0,1)));
 float2 b=float2(READ_SCENE(sceneDepth,p+int2(1,0)),READ_SCENE(sceneDepth,p+int2(0,1)))-depth;
 float3 n;
 // On a continuous plane both differences give the same tangent
 // direction. Keep the full distance comparison at every discontinuity.
 [branch]if(all(a==b)&&all(p>0)&&all(p+1<int2(w,h))&&
            all(abs(float2(dx.w,dy.w)+a*dz.w)<abs(hPos.w))){
  n=cross(dx.xyz+a.x*dz.xyz,dy.xyz+a.y*dz.xyz)/(hPos.w*hPos.w);
 }else{
  n=cross(tangentAt(p,int2(1,0),int2(w,h),a.x,b.x,hPos.w,dx,dz),
          tangentAt(p,int2(0,1),int2(w,h),a.y,b.y,hPos.w,dy,dz));
 }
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

