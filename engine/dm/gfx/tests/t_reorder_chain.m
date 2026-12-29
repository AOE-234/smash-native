// A hand-written command chain through the production mtl_exec: a submission that draws into the render target it inherited is cut into segments like any other.
#include "../nvn/nvn_mtl.m"
void *front_metal_layer(void) { return NULL; }
module_t *module_of(const void *p) { (void)p; return NULL; }
module_t *g_mod; int g_nmod;
void svc_thread_dump(void) {}
uint64_t now_ns(void) { return bp_now(); }
static int fail, count;
#define EXPECT(n,w,v) do { uint64_t a=(w), b=(v); count++; \
    printf("%s expected %llu → got %llu %s\n",n,(unsigned long long)a,(unsigned long long)b,a==b?"✓":"✗"); fail+=a!=b; } while(0)
typedef struct { uint8_t *p; size_t n; int width; } chain;
static chain make_chain(void) {
    chain c={0}; if(posix_memalign((void **)&c.p,getpagesize(),65536)) exit(1);
    memset(c.p,0,65536); mtl_pool_add(c.p,65536); return c;
}
static void emit(chain *c, unsigned op, const void *a, size_t n) {
    size_t sz=(8+n+7)&~7ull; if(c->n+sz>65536) exit(1);
    op_hdr h={op,(uint32_t)sz}; memcpy(c->p+c->n,&h,8);
    if(n) memcpy(c->p+c->n+8,a,n); c->n+=sz;
}
static tex_t texture(unsigned w, unsigned levels, int depth) {
    static uint64_t ser=5000; tex_t t={.magic=MAGIC('T', 'E', 'X', 0), .serial =ser, .off=(int64_t)(ser-5000)<<20}; ser++;   // own storage offset: textures of one description on one (null) pool at one offset are one shared texture (g_alias)
    t.d.width=t.d.height=w;
    t.d.depth=t.d.samples=1; t.d.levels=levels; t.d.target=NVN_TEXTURE_TARGET_2D;
    t.d.format=depth?NVN_FORMAT_DEPTH32F_STENCIL8:NVN_FORMAT_RGBA8; return t;
}
static void rt(chain *c, const tex_t *t, unsigned lv, const tex_t *ds) {
    p_set_rt r={.n=1,.depth=ds}; r.color[0]=t;
    r.has_cview[0]=1; r.cview[0].set_levels=1; r.cview[0].base_level=lv; r.cview[0].nlevels=1;
    emit(c,OP_SET_RT,&r,sizeof r);
    p_viewports v={.n=1}; v.v[0][2]=v.v[0][3]=MAX(t->d.width>>lv,1u); emit(c,OP_VIEWPORTS,&v,sizeof v);
    c->width=(int)v.v[0][2];
    // The clear's scissor covers the base size, compatible with the existing scissor_full; each draw then explicitly takes the actual mip size.
    p_scissor sc={0,0,(int)t->d.width,(int)t->d.height}; emit(c,OP_SCISSOR,&sc,sizeof sc);
}
static void clear(chain *c, const tex_t *t, unsigned lv, const tex_t *ds, int red, int green, int blue) {
    rt(c,t,lv,ds); p_clear_color b={.index=0,.mask=15,.rgba={red,green,blue,1}}; emit(c,OP_CLEAR_COLOR,&b,sizeof b);
    if(ds) { p_clear_ds d={.depth=1,.depth_mask=1,.stencil=2,.stencil_mask=255}; emit(c,OP_CLEAR_DS,&d,sizeof d); }
}
static prog_t pg[2];
static void draw_prog(chain *c, int p, int tid) {
    p_bind_program b={&pg[p],3}; emit(c,OP_BIND_PROGRAM,&b,sizeof b);
    if(tid) { p_bind_handles h={.stage=1,.first=0,.n=1}; h.h[0]=tid; emit(c,OP_BIND_TEX,&h,sizeof h); }
    p_scissor sc={0,0,c->width,c->width}; emit(c,OP_SCISSOR,&sc,sizeof sc);
    p_draw d={NVN_DRAW_PRIMITIVE_TRIANGLES,0,3}; emit(c,OP_DRAW,&d,sizeof d);
}
static void uniform_pixels(const char *name, const uint8_t *b, uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha) {
    uint8_t want[4]={red,green,blue,alpha}; unsigned bad=0;
    for(int k=0;k<64;k++) bad+=memcmp(b+4*k,want,4)!=0; EXPECT(name,0,bad);
}
// A submission that draws into the render target it inherited: its draws before its first target change count toward the segment cut (sub_cut). The count used to start at
// that first change, so a submission of cut_draws() draws into the inherited target and then a target change made no cut there
static void inherited_target_case(void) {
    tex_t a=texture(8,1,0),b=texture(8,1,0); chain setup=make_chain(),c=make_chain();
    clear(&setup,&a,0,NULL,0,0,0); draw_prog(&setup,0,0); emit(&setup,OP_END,NULL,0);
    state_reset(); memset(&R,0,sizeof R); mtl_sub_begin(); mtl_exec(setup.p);
    EXPECT("inherited target: the setup submission completed",1,mtl_wait(mtl_sub_commit(),5000000000ull));
    uint64_t cuts=mtl_cut_count(); c.width=8;
    for(int i=0;i<cut_draws();i++) draw_prog(&c,i&1,0);   // no OP_SET_RT: the target is the one the setup submission left
    rt(&c,&b,0,NULL); draw_prog(&c,1,0); emit(&c,OP_END,NULL,0);
    mtl_sub_begin(); mtl_exec(c.p);
    EXPECT("inherited target: one segment cut at the target change after cut_draws() draws",1,mtl_cut_count()-cuts);
    id<MTLBuffer> out=[g_dev newBufferWithLength:256 options:MTLResourceStorageModeShared]; if(!out) exit(1);
    [blit() copyFromTexture:tex_mtl(&a) sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0) sourceSize:MTLSizeMake(8,8,1)
      toBuffer:out destinationOffset:0 destinationBytesPerRow:32 destinationBytesPerImage:256];
    EXPECT("inherited target: the segmented submission completed",1,mtl_wait(mtl_sub_commit(),5000000000ull));
    EXPECT("inherited target: no error in commit feedback",0,mtl_last_commit_error());
    uniform_pixels("inherited target: the last draw into it (blue)",out.contents,0,0,255,255);
    mtl_pool_del(setup.p); free(setup.p); mtl_pool_del(c.p); free(c.p);
}
int main(void) { @autoreleasepool {
    setvbuf(stdout,NULL,_IONBF,0);
    mtl_init();
    NSError *err=nil; id<MTLLibrary> lib=[g_dev newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;\n"
      "vertex float4 v(uint n [[vertex_id]]){float2 p[3]={float2(-1,-1),float2(3,-1),float2(-1,3)};return float4(p[n],0,1);}\n"
      "fragment float4 red(){return float4(1,0,0,1);} fragment float4 blue(){return float4(0,0,1,1);}\n"
      options:nil error:&err];
    if(!lib) { fprintf(stderr,"%s\n",err.localizedDescription.UTF8String); return 2; }
    NSString *fn[2]={@"red",@"blue"};
    for(int i=0;i<2;i++) { NvProg *p=[NvProg new]; p->sh[0]=[NvShader new]; p->sh[0]->fn=[lib newFunctionWithName:@"v"];
        p->sh[1]=[NvShader new]; NvShader *f=p->sh[1]; f->fn=[lib newFunctionWithName:fn[i]]; f->stage=1;
        pg[i].serial=4000+i; serial_put(pg[i].serial,p); }
    printf("CASE inherited_target\n"); inherited_target_case();
    printf("== %d checks, %d failed ==\n",count,fail); return fail!=0;
} }
