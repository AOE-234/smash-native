#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>
static _Atomic int g_n; static uintptr_t (*was)(id,SEL,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
static uintptr_t spy(id o,SEL c,uintptr_t x,uintptr_t y,uintptr_t z,uintptr_t u,uintptr_t v,uintptr_t w){ g_n++; return was(o,c,x,y,z,u,v,w); }
static id<MTLDevice> d; static id<MTL4ComputeCommandEncoder> e; static id<MTLBuffer> b;
static int bw(int f){ return f>=130&&f<=153?4:1; } static int bs(int f){ if(f<20)return 1; if(f<53)return 2; if(f<103)return 4; if(f<120)return 8; if(f<130)return 16; if(f==130||f==131||f==140||f==141)return 8; return 16; }
// type 2 2D, 3 array, 5 cube, 7 3D; copy the whole level
static int one(int f,int W,int H,int D,int mips,int lvl,int usage,int type,int off){ int k=g_n; int B=bw(f); MTLTextureDescriptor*t=[MTLTextureDescriptor new]; t.textureType=type;t.pixelFormat=f;t.width=W;t.height=H;if(type==7)t.depth=D;if(type==3)t.arrayLength=2;t.mipmapLevelCount=mips;t.usage=usage;t.storageMode=2; id<MTLTexture> x=[d newTextureWithDescriptor:t]; if(!x)return 0;
 int w=MAX(1,W>>lvl),h=MAX(1,H>>lvl),z=MAX(1,D>>lvl); int r=(w+B-1)/B*bs(f),im=r*((h+B-1)/B); [e copyFromBuffer:b sourceOffset:off sourceBytesPerRow:r sourceBytesPerImage:im sourceSize:MTLSizeMake(w,h,type==7?z:1) toTexture:x destinationSlice:0 destinationLevel:lvl destinationOrigin:MTLOriginMake(0,0,0)]; return g_n-k; }
static void warm(void){ static const struct{int f,B,S;}F[]={{10,1,1},{30,1,2},{70,1,4},{140,4,8},{152,4,16}};
 for(int c=0;c<5;c++){ int B=F[c].B,S=F[c].S,k=g_n; 
  for(int y=1;y<=33;y++)for(int x=1;x<=33;x++)for(int o=0;o<2;o++){ MTLTextureDescriptor*t=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:F[c].f width:64*B height:64*B mipmapped:NO]; t.storageMode=2; static id<MTLTexture> big; static int bf; if(bf!=c+1){big=[d newTextureWithDescriptor:t];bf=c+1;} id<MTLTexture> own=nil; if(B==1){t.width=x;t.height=y;own=[d newTextureWithDescriptor:t];} for(int kk=0;kk<(own?2:1);kk++)[e copyFromBuffer:b sourceOffset:o?S:0 sourceBytesPerRow:x*S sourceBytesPerImage:x*y*S sourceSize:MTLSizeMake(x*B,y*B,1) toTexture:kk?own:big destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)]; }
  for(int l=1;l<6;l++)for(int y=1;y<=4;y++)for(int x=1;x<=4;x++)for(int o=0;o<2;o++)one(F[c].f,x<<l,y<<l,1,l+1,l,1,2,o?S:0);
  if(B==1)for(int x=1;x<=33;x++)for(int o=0;o<2;o++)one(F[c].f,x,x,x,1,0,1,7,o?S:0); printf("  warm format %d: +%d\n",F[c].f,g_n-k); } }
int main(int c,char**v){ @autoreleasepool { d=MTLCreateSystemDefaultDevice(); Method m=class_getInstanceMethod(NSClassFromString(@"MTLCompiler"),sel_registerName("compileBuiltinRequestInternal:compilerTask:completionHandler:")); was=(void*)method_getImplementation(m); method_setImplementation(m,(IMP)spy);
 id<MTL4CommandAllocator> al=[d newCommandAllocator]; id<MTL4CommandBuffer> cb=[d newCommandBuffer]; [cb beginCommandBufferWithAllocator:al]; e=[cb computeCommandEncoder]; b=[d newBufferWithLength:64<<20 options:MTLResourceStorageModePrivate]; warm(); printf("warm %d\n",g_n);
 FILE*fi=fopen(v[1],"r"),*fo=c>2?fopen(v[2],"w"):NULL; int f,t,W,H,D,m1,l,lines=0,need=0,more=0; int byf[200]={0};
 while(fscanf(fi,"%d %d %d %d %d %d %d",&f,&t,&W,&H,&D,&m1,&l)==7){ @autoreleasepool { lines++; int q=0; for(int u=0;u<2;u++)for(int o=0;o<2;o++)q+=one(f,W,H,D,m1,l,u&&f<130&&f!=71&&f!=81&&!(f>=40&&f<=43)?3:1,t,o?bs(f):0); if(q){need++;more+=q;byf[f]+=q;if(fo)fprintf(fo,"%d\t%d\t%d\t%d\t%d\t%d\t%d\n",f,t,W,H,D,m1,l);} } }
 printf("%d copies: %d need %d programs not there:",lines,need,more); for(int i=0;i<200;i++)if(byf[i])printf(" fmt%d:%d",i,byf[i]); printf("\n"); if(fo)fclose(fo);
 [e endEncoding]; [cb endCommandBuffer]; } }
