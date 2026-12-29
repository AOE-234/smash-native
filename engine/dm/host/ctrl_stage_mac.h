// Controller guide and offscreen proof sheets share the same layer tree.
// Coordinates are 1920 x 1080, measured down from the top. The host owns time,
// device identity, assignment, press suppression, and the name keyboard.
#pragma once
#import "ctrl_art_mac.h"

typedef struct {
    pad_kind kind;
    int seat;                     // one based, stays with the player when the screen reflows
    uint64_t keys;                // physical positions in dm_input order, before letter remap
    double lx, ly, rx, ry;        // normalized, down positive
    double lt, rt;                // normalized, or 0/1 on digital pads
    double response, age;         // response envelope and seconds since joining, negative while waiting
    BOOL editing, lost, waiting, test, connecting;
    double connectHold;            // signed fraction, left negative and right positive
    double hold, reassign;        // [0,1] for Done or Change player order
    int row;
    double hit[4];                // face key release envelopes in physical order
    __unsafe_unretained NSString *name;
} CSPlayer;

static inline CGFloat csMix(CGFloat a, CGFloat b, CGFloat t) { return a+(b-a)*t; }
static inline double csUnit(double v) { return fmin(1,fmax(0,v)); }
static inline double csEase(double t) { return 1-pow(1-csUnit(t),3); }
static inline NSColor *csRGB(unsigned h) { return ART_HEX(h); }
static inline NSColor *csA(NSColor *color, CGFloat a) { return [color colorWithAlphaComponent:csUnit(a)]; }
static inline NSColor *csInk(void) { return csRGB(0x0a0b12); }
static inline NSColor *csGold(void) { return csRGB(0xffd529); }
static inline CGContextRef csContext(void) { return NSGraphicsContext.currentContext.CGContext; }
static inline void csSave(void) { CGContextSaveGState(csContext()); }
static inline void csRestore(void) { CGContextRestoreGState(csContext()); }
static inline void csRect(NSRect r, NSColor *color) { [color setFill]; NSRectFillUsingOperation(r, NSCompositingOperationSourceOver); }
static inline NSBezierPath *csPath(NSPoint *points,int count) {
    NSBezierPath *p=[NSBezierPath bezierPath];
    [p appendBezierPathWithPoints:points count:count]; [p closePath]; return p;
}
static void csQuad(NSColor *color, CGFloat a,CGFloat b,CGFloat c,CGFloat d,CGFloat e,CGFloat f,CGFloat g,CGFloat h) {
    NSPoint q[]={{a,b},{c,d},{e,f},{g,h}}; [color setFill]; [csPath(q,4) fill];
}
static void csDot(NSPoint pt,CGFloat radius,NSColor *color) { [color setFill]; [art_disc(pt,radius) fill]; }
static void csGlow(CGFloat x,CGFloat y,CGFloat r,NSColor *color,CGFloat alpha) {
    NSGradient *g=[[NSGradient alloc] initWithColors:@[csA(color,alpha),csA(color,.48*alpha),csA(color,.12*alpha),csA(color,0)]];
    [g drawFromCenter:NSMakePoint(x,y) radius:0 toCenter:NSMakePoint(x,y) radius:r options:0];
}
static void csGradient(NSRect r,NSColor *a,NSColor *b,CGFloat angle) {
    [[[NSGradient alloc] initWithStartingColor:a endingColor:b] drawInRect:r angle:angle];
}
static void csShadow(CGFloat y,CGFloat blur,NSColor *color) {
    NSShadow *shadow=[NSShadow new]; shadow.shadowColor=color;
    shadow.shadowBlurRadius=blur; shadow.shadowOffset=NSMakeSize(0,-y); [shadow set];
}
// Use actual cap height for the optical center. Alignment 0 = left, .5 = center, 1 = right.
static void csType(NSString *s,CGFloat x,CGFloat y,CGFloat size,CGFloat width,CGFloat align,
                   NSColor *ink,BOOL display,CGFloat skew,CGFloat stroke) {
    NSFont *font=display ? [NSFont fontWithName:@"Arial-Black" size:size] : [NSFont systemFontOfSize:size weight:NSFontWeightBold];
    NSDictionary *attrs=@{NSFontAttributeName:font,NSForegroundColorAttributeName:ink,NSKernAttributeName:@(-size*(display?(stroke?.001:.04):.026))};
    NSAttributedString *str=[[NSAttributedString alloc] initWithString:s attributes:attrs];
    CTLineRef line=CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)str);
    double w=CTLineGetTypographicBounds(line,NULL,NULL,NULL);
    double scale=fmin(1,width/fmax(1,w));
    CGContextRef c=csContext(); csSave(); CGContextTranslateCTM(c,x-w*scale*align,y+font.capHeight*.5);
    CGContextScaleCTM(c,scale,-1);
    CGContextSetTextMatrix(c,CGAffineTransformMake(1,0,skew,1,-font.capHeight*.5*skew,0));
    if(stroke>0) {
        CGContextSetLineJoin(c,kCGLineJoinRound);
        NSMutableAttributedString *edge=[str mutableCopy];
        [edge addAttributes:@{NSStrokeColorAttributeName:csInk(),NSStrokeWidthAttributeName:@(180*stroke/size)}
                      range:NSMakeRange(0,s.length)];
        CTLineRef border=CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)edge);
        CGContextSetTextPosition(c,0,0); CTLineDraw(border,c); CFRelease(border);
    }
    CGContextSetTextDrawingMode(c,kCGTextFill); CGContextSetTextPosition(c,0,0); CTLineDraw(line,c);
    csRestore(); CFRelease(line);
}
static void csWord(NSString *s,CGFloat x,CGFloat y,CGFloat size,CGFloat limit,CGFloat align,NSColor *ink) {
    csType(s,x,y,size,limit,align,ink,NO,0,0);
}
static id csRaster(NSSize size,CGFloat scale,void (^paint)(void)) {
    int w=ceil(size.width*scale), h=ceil(size.height*scale);
    CGColorSpaceRef space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c=CGBitmapContextCreate(NULL,w,h,8,0,space,kCGImageAlphaPremultipliedFirst|kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(space); if (!c) return nil;
    CGContextTranslateCTM(c,0,h); CGContextScaleCTM(c,w/size.width,-h/size.height);
    [NSGraphicsContext saveGraphicsState];
    NSGraphicsContext.currentContext=[NSGraphicsContext graphicsContextWithCGContext:c flipped:YES];
    paint();
    [NSGraphicsContext restoreGraphicsState];
    CGImageRef image=CGBitmapContextCreateImage(c); CGContextRelease(c);
    return CFBridgingRelease(image);
}

static const unsigned csPalette[8][4]={
    // hot edge, field, shadow, reflected light
    {0xff9f52,0xf31829,0x860735,0xff9f91},{0x58dbff,0x1365ed,0x19277f,0x8ad7ff},
    {0xfff393,0xffc509,0xc96903,0xffec71},{0x7cffa8,0x09b76b,0x00604f,0x90ffac},
    {0xffdc69,0xff7917,0xa92e18,0xffc679},{0x99fff6,0x0dc5d9,0x045789,0x88fbff},
    {0xffb6de,0xf4429a,0x86124f,0xffa7dc},{0xce97ff,0x8843e4,0x361875,0xe0aeff}
};
static NSColor *csTint(int seat,int index) { return csRGB(csPalette[seat-1][index]); }

// The folds and speed lines radiate from the same point behind the controller.
// This texture is stretched with the lane, independent of the photo and type.
static void csField(int seat,BOOL bright,int rows,int columns,int edges) {
    double w=columns>=3?610:1120, h=rows==2?428:880, cut=columns>=3?57:94;
    double extend=columns==4 && edges ? 432./532 : 1;
    double inset=cut*(1-extend), gap=5*extend;
    NSPoint edge[]={{2*cut-inset+gap,0},{w-inset-gap,0},{w-2*cut+inset-gap,h},{inset+gap,h}};
    if(edges&1)edge[0].x=edge[3].x=-30;
    if(edges&2)edge[1].x=edge[2].x=w+30;
    NSBezierPath *p=csPath(edge,4);
    csSave(); [p addClip]; NSRect r=NSMakeRect(0,0,w,h);
    NSColor *a=csTint(seat,0), *b=csTint(seat,1), *d=csTint(seat,2), *white=NSColor.whiteColor;
    [[[NSGradient alloc] initWithColors:@[a,b,b,d]] drawInRect:r angle:78];
    csGlow(w*.49,h*.54,w*.61,a,.67);
    csQuad(csA(d,.26),0,0,w*.34,0,w*.66,h,0,h);
    csQuad(csA(d,.43),0,h*.78,w,h*.96,w,h,0,h);
    csQuad(csA(white,.14),0,h*.17,w,h*.76,w,h*.81,0,h*.46);
    csQuad(csA(white,.13),w*.42,0,w*.92,0,w*.47,h,w*.4,h);
    csQuad(csA(d,.23),w,0,w,.32*h,0,h*.94,0,h*.89);
    csQuad(csA(white,.09),w,.34*h,w,.65*h,0,h*.79,0,h*.74);
    // A coarse printed fade, mostly in the corners.
    NSBezierPath *dots=[NSBezierPath bezierPath];
    for (int j=0;j<h/10+1;j++) for(int i=0;i<w/12+1;i++){
        double x=i*12+(j%2)*6, y=j*10;
        double r=3.9*csUnit((hypot(x/w-.48,y/h-.54)-.32)*4);
        if(r>.5) [dots appendBezierPathWithOvalInRect:NSMakeRect(x-r,y-r,2*r,2*r)];
    }
    [csA(d,.28) setFill]; [dots fill];
    double x=w*.46, y=h*.57;
    for(int i=0;i<73;i++){
        double theta=i*2.399963, dx=cos(theta)*w,dy=sin(theta)*h;
        double t=.27+.34*fabs(sin(i*7.27)), spread=i%3?1.2:5;
        NSPoint ray[]={{x+dx*t,y+dy*t},{x+dx-spread*sin(theta),y+dy+spread*cos(theta)},
                       {x+dx+spread*sin(theta),y+dy-spread*cos(theta)}};
        [csA(i%4?white:d,(bright?.29:.09)*(i%3?1:.54)) setFill]; [csPath(ray,3) fill];
    }
    if(bright) {
        csGlow(x,y,w*.53,white,.58);
        art_edge(p,csA(a,.65),35); art_edge(p,white,13);
    } else {
        csRect(r,csA(csInk(),.11)); art_edge(p,box_white(.45),5);
    }
    csRestore();
}

// Build once for each distinct state, move or fade the layers on input.
// A paused scene needs no display link. For the offline driver render the
// model tree directly, with the same explicit times used for the live host.
@interface CSStage : NSObject
@property(nonatomic,readonly) CALayer *root;
@property(nonatomic,readonly) CGFloat density;
@property(nonatomic) pair_display radio;
- (instancetype)initWithScale:(CGFloat)scale;
- (void)show:(const CSPlayer *)players count:(int)n page:(int)page time:(double)now
     arrival:(double)arrival start:(double)start;
@end
@implementation CSStage {
    NSCache<NSString *,id> *_sprites;
    NSMutableArray<CALayer *> *_layers;
    NSUInteger _cursor;
    BOOL _dim, _small;
}
- (instancetype)initWithScale:(CGFloat)scale {
    if((self=[super init])) {
        _density=scale; _root=[CALayer layer]; _root.frame=CGRectMake(0,0,1920,1080);
        _root.masksToBounds=YES; _root.backgroundColor=csInk().CGColor;
        art_load(); _sprites=[NSCache new]; _sprites.totalCostLimit=192*1024*1024; _sprites.countLimit=240; _layers=[NSMutableArray array];
    }
    return self;
}
- (CALayer *)put:(NSString *)key frame:(NSRect)r opacity:(double)opacity
            size:(NSSize)size paint:(void (^)(void))draw {
    if(opacity<=0 || NSIsEmptyRect(r)) return nil;
    id sprite=[_sprites objectForKey:key];
    if(!sprite) { sprite=csRaster(size,_density,draw); if(!sprite) return nil; [_sprites setObject:sprite forKey:key cost:ceil(size.width*_density)*ceil(size.height*_density)*4]; }
    if(_cursor==_layers.count) {
        CALayer *newLayer=[CALayer layer]; [_root addSublayer:newLayer]; [_layers addObject:newLayer];
    }
    CALayer *l=_layers[_cursor++]; l.hidden=NO;
    if(l.contents!=sprite) l.contents=sprite;
    l.opacity=csUnit(opacity);
    l.frame=CGRectMake(r.origin.x,1080-NSMaxY(r),r.size.width,r.size.height);
    return l;
}
- (void)field:(CSPlayer)p x:(double)x y:(double)y w:(double)w h:(double)h
         cols:(int)cols rows:(int)rows opacity:(double)alpha {
    double sw=cols>=3?610:1120, cut=cols>=3?57:94, sh=rows==2?428:880;
    double pad=cut*w/(sw-2*cut);
    int edges=(x<=97?1:0)|(x+w>=1823?2:0);
    // Extend overscan by compensating the texture cut, keeping the inner seams parallel.
    if(cols==4) {
        if(edges&1){w+=100;x-=100;}
        if(edges&2)w+=100;
        pad=cut*w/(sw-2*cut);
    }
    for(int i=0;i<2;i++){
        double amount=i?p.response:1;
        NSString *key=[NSString stringWithFormat:@"field-%d-%d-%d-%d-%d",p.seat,i,cols,rows,edges];
        [self put:key frame:NSMakeRect(x-pad,y,w+2*pad,h) opacity:alpha*amount size:NSMakeSize(sw,sh)
            paint:^{csField(p.seat,i,rows,cols,edges);}];
    }
}
- (void)number:(CSPlayer)p x:(double)x y:(double)y scale:(double)s opacity:(double)alpha {
    NSString *text=[NSString stringWithFormat:@"P%d",p.seat];
    NSString *key=[@"number-" stringByAppendingString:text];
    [self put:key frame:NSMakeRect(x-159*s,y-103*s,318*s,206*s) opacity:alpha size:NSMakeSize(318,206) paint:^{
        csType(text,157,110,182,259,.5,csInk(),YES,.20,12);
        csType(text,157,98,182,259,.5,NSColor.whiteColor,YES,.20,10);
    }];
}
- (void)name:(NSString *)name x:(double)x y:(double)y width:(double)w scale:(double)s opacity:(double)alpha {
    if(!name.length) return;
    NSString *key=[@"name-" stringByAppendingString:name];
    CGFloat size=MIN(w,MAX(MIN(150,260*s),([name sizeWithAttributes:@{NSFontAttributeName:[NSFont boldSystemFontOfSize:64]}].width+94)*s));
    CGFloat a=size/s;
    [self put:[NSString stringWithFormat:@"%@-%.0f",key,a] frame:NSMakeRect(x-size/2,y-55*s,size,110*s)
        opacity:alpha size:NSMakeSize(a,110) paint:^{
        csQuad(csInk(),24,17,a,4,a-23,94,0,106);
        csType(name,a*.5,54,63,a-55,.5,NSColor.whiteColor,NO,.11,0);
    }];
}
// Pad overlays share the guide's pixel measurements. Body, sticks, shoulder
// caps and every button are independent. Keep space for both shadows.
// Smooth only the silhouette. Erode the original mask by two source pixels,
// soften it, and sample edge color from opaque pixels farther inside.
static CGImageRef csSony(void) {
    static CGImageRef clean; static dispatch_once_t once;
    dispatch_once(&once,^{
        art_load();
        const int w=914,h=602; if(!art_kept[ART_SONY][0])return;
        CGColorSpaceRef rgb=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef c=CGBitmapContextCreate(NULL,w,h,8,4*w,rgb,kCGImageAlphaPremultipliedLast|kCGBitmapByteOrder32Big);
        CGColorSpaceRelease(rgb); if(!c)return;
        CGContextDrawImage(c,CGRectMake(0,0,w,h),art_kept[ART_SONY][0]);
        uint8_t *pixels=CGBitmapContextGetData(c);
        NSData *original=[NSData dataWithBytes:pixels length:w*h*4];
        const uint8_t *src=original.bytes;
        NSMutableData *inner=[NSMutableData dataWithLength:w*h];
        uint8_t *mask=inner.mutableBytes;
        for(int y=2;y<h-2;y++)for(int x=2;x<w-2;x++){
            int m=255;
            for(int dy=-2;dy<=2;dy++) for(int dx=-2;dx<=2;dx++)
                if(dx*dx+dy*dy<=5)m=MIN(m,src[4*((y+dy)*w+x+dx)+3]);
            mask[y*w+x]=m;
        }
        const int weights[]={1,4,6,4,1};
        for(int y=0;y<h;y++)for(int x=0;x<w;x++){
            int i=y*w+x, sum=0, sx=0, sy=0;
            for(int dy=-2;dy<=2;dy++) for(int dx=-2;dx<=2;dx++){
                if((unsigned)(y+dy)>=h||(unsigned)(x+dx)>=w)continue;
                int a=mask[i+dy*w+dx]*weights[dy+2]*weights[dx+2];
                sum+=a; sx+=a*dx; sy+=a*dy;
            }
            if(sum==255*256)continue;
            int opacity=(sum+128)/256;
            double length=MAX(hypot(sx,sy),1);
            int u=MAX(0,MIN(w-1,x+(int)round(3*sx/length)));
            int v=MAX(0,MIN(h-1,y+(int)round(3*sy/length)));
            for(int j=0;j<3;j++)pixels[4*i+j]=src[4*(v*w+u)+j]*opacity/255;
            pixels[4*i+3]=opacity;
        }
        // Subpixel outer edge of the long white grips. Average along the
        // contour, rather than blurring across it and making the shell fuzzy.
        for(int side=0;side<2;side++) {
            double edge[602]={0};
            for(int y=69;y<540;y++)for(int x=0;x<135;x++)
                edge[y]+=1-src[4*(y*w+(side?w-x-1:x))+3]/255.;
            for(int y=82;y<=522;y++) {
                double fit=0;
                for(int d=-11;d<=11;d++)fit+=edge[y+d]*(12-abs(d))/144.;
                fit+=2;
                double amount=csUnit((y-82)/23.)*csUnit((522-y)/23.);
                int inner=MIN(133,(int)ceil(fit)+4);
                int sample=4*(y*w+(side?w-inner-1:inner));
                for(int x=0;x<=inner;x++) {
                    int a=4*(y*w+(side?w-x-1:x));
                    double opacity=csUnit((x-fit+1.25)/1.5);
                    for(int j=0;j<4;j++)pixels[a+j]=round(csMix(pixels[a+j],src[sample+j]*opacity,amount));
                }
            }
        }
        clean=CGBitmapContextCreateImage(c); CGContextRelease(c);
    }); return clean;
}
static void csPhoto(art_put p) {
    if(p.n!=ART_SONY||!csSony()){art_draw(p);return;}
    csSave(); CGContextTranslateCTM(csContext(),p.r.origin.x,NSMaxY(p.r));
    CGContextScaleCTM(csContext(),1,-1);
    CGContextSetInterpolationQuality(csContext(),kCGInterpolationHigh);
    CGContextDrawImage(csContext(),(CGRect){CGPointZero,p.r.size},csSony()); csRestore();
}
static void csShell(int n,int seat) {
    const art_cut *cut=art_cuts+n;
    art_put p={n,NSMakeRect(130,130,cut->w,cut->h)};
    csSave();
    csShadow(31,66,csA(csInk(),.42)); csPhoto(p); csRestore();
    csSave(); csShadow(9,13,csA(csInk(),.43)); csPhoto(p); csRestore();
    if(n==ART_J2_PAIR||n==ART_J2_L||n==ART_J2_R) {
        for(int j=0;j<2;j++) {
            double r=art_r(p,AT_STICK+j); if(!r)continue;
            art_edge(art_disc(art_at(p,AT_STICK+j),r*1.05),csA(csInk(),.4),r*.14);
        }
    }
    if(n==ART_SONY) {
        csSave(); CGContextTranslateCTM(csContext(),130,130);
        for(int i=0;i<2;i++) {
            csSave(); if(i){CGContextTranslateCTM(csContext(),914,0);CGContextScaleCTM(csContext(),-1,1);}
            NSBezierPath *rim=[NSBezierPath bezierPath];
            [rim moveToPoint:NSMakePoint(269,40)];
            [rim curveToPoint:NSMakePoint(287,151) controlPoint1:NSMakePoint(265,56) controlPoint2:NSMakePoint(280,131)];
            rim.lineCapStyle=NSLineCapStyleRound;
            csShadow(0,9,csTint(seat,1)); art_edge(rim,csTint(seat,1),8);
            csRestore();
        }
        csRestore();
    }
}
static void csSymbol(NSString *text,NSPoint c,CGFloat radius,NSColor *ink) {
    CGFloat r=radius*.49;
    if([text isEqual:@"○"]) { art_edge(art_disc(c,r),ink,r*.25); return; }
    if([text isEqual:@"□"]) { art_edge(art_rr(NSMakeRect(c.x-r,c.y-r,r*2,r*2),1),ink,r*.23); return; }
    if([text isEqual:@"△"]) {
        NSPoint tri[]={{c.x,c.y-r*1.15},{c.x-r*1.2,c.y+r*.85},{c.x+r*1.2,c.y+r*.85}};
        art_edge(csPath(tri,3),ink,r*.24); return;
    }
    if([text isEqual:@"≡"]) {
        for(int i=-1;i<=1;i++) csRect(NSMakeRect(c.x-r*1.05,c.y+r*i*.74-r*.14,r*2.1,.28*r),ink);
        return;
    }
    csWord(text,c.x,c.y,radius*1.53,radius*1.56,.5,ink);
}
static NSString *csFace(int n,int f) {
    if(n==ART_XBOX) return @[@"B",@"A",@"Y",@"X"][f];
    if(n==ART_SONY) return @[@"○",@"×",@"△",@"□"][f];
    if(n==ART_J1_L||n==ART_J2_L||n==ART_J1_R||n==ART_J2_R) return @[@"▶",@"▼",@"▲",@"◀"][f];
    return @[@"A",@"B",@"X",@"Y"][f];
}
static void csPressed(int n,int f,int seat) {
    static const int xbox[]={0xfa3830,0x74ea36,0xffd11b,0x16bcff}, sony[]={0xf23932,0x3763ed,0x04a977,0xe83990};
    NSPoint c={120,120}; BOOL letter=n!=ART_SONY && n!=ART_XBOX;
    NSColor *tint=csTint(seat,3), *key=letter?NSColor.whiteColor:csRGB((n==ART_XBOX?xbox:sony)[f]);
    csGlow(120,120,119,tint,.84); csGlow(120,120,95,key,.77);
    csSave(); csShadow(5,6,csA(csInk(),.7)); csDot(c,42,csInk()); csRestore();
    csSave(); [art_disc(c,39) addClip];
    csGradient(NSMakeRect(80,80,80,80),key,[key blendedColorWithFraction:letter?.16:.55 ofColor:csInk()],90);
    csGlow(117,108,49,key,.69); csGlow(117,78,35,NSColor.whiteColor,.51);
    csRestore();
    art_edge(art_disc(c,37),n==ART_SONY?csInk():NSColor.whiteColor,3.8);
    csSave(); if(!letter) csShadow(1,3,csA(csInk(),.54));
    NSString *sign=csFace(n,f);
    if(n==ART_J1_R||n==ART_J2_R) {
        CGContextTranslateCTM(csContext(),120,120); CGContextRotateCTM(csContext(),M_PI_2); c=NSZeroPoint;
        sign=@[@"X",@"A",@"Y",@"B"][f];
    }
    csSymbol(sign,c,36,letter?csInk():NSColor.whiteColor); csRestore();
}
- (void)stick:(CSPlayer)p art:(art_put)art right:(int)right alpha:(double)alpha {
    int loc=right?AT_RSTICK:AT_STICK, n=art.n;
    double dx=right?p.rx:p.lx,dy=right?p.ry:p.ly;
    BOOL click=(p.keys&(right?DM_BTN_RS:DM_BTN_LS))!=0;
    double v=hypot(dx,dy); if((v<.02&&!click)||!art_cuts[n].at[loc].r) return;
    NSPoint c=art_at(art,loc); double r=art_r(art,loc)*(n==ART_XBOX?.90:1);
    double sx=c.x+dx*r*.45/fmax(v,1), sy=c.y+dy*r*.45/fmax(v,1);
    NSColor *tint=csTint(p.seat,3);
    // Darken the photographed bowl in place. The cap casts its shadow away from travel.
    [self put:@"well" frame:NSMakeRect(c.x-r*1.18,c.y-r*1.18,r*2.36,r*2.36) opacity:alpha
        size:NSMakeSize(144,144) paint:^{
            csDot(NSMakePoint(72,72),71,csA(csInk(),.35));
            csGlow(72,72,70,csInk(),.39);
    }];
    [self put:@"cap-shadow" frame:NSMakeRect(sx-1.47*r-dx*r*.14,sy-1.47*r-dy*r*.14,2.94*r,2.94*r)
        opacity:alpha size:NSMakeSize(176,176) paint:^{
        csSave();csShadow(0,10,NSColor.blackColor);csDot(NSMakePoint(88,88),57,csA(csInk(),.78));csRestore();
    }];
    double rr=click?r*.89:r;
    [self put:[NSString stringWithFormat:@"cap%d-%d-%d-%d",n,p.seat,right,click]
        frame:NSMakeRect(sx-rr*1.4,sy-rr*1.4,2.8*rr,2.8*rr) opacity:alpha size:NSMakeSize(168,168) paint:^{
        NSPoint o={84,84}; csSave(); csShadow(6,11,csInk()); csDot(o,60,csInk()); csRestore();
        csSave(); [art_disc(o,60) addClip]; double k=60/r;
        art_draw((art_put){n,NSMakeRect(84+(art.r.origin.x-c.x)*k,84+(art.r.origin.y-c.y)*k,art.r.size.width*k,art.r.size.height*k)});
        csDot(o,60,csA(tint,click?.55:.12)); csRestore();
        art_edge(art_disc(o,59),click?NSColor.whiteColor:tint,2.6);
    }];
}
// Mirror the lip on the right. Each curve starts on the actual outer shoulder.
// The opaque photo covers its lower edge. A pull fills from the grip inward.
static void csLip(int n,int seat,double pull,BOOL bumper) {
    NSColor *tint=csTint(seat,3);
    NSBezierPath *curve=[NSBezierPath bezierPath];
    double ht=(n==ART_J1_PAIR||n==ART_J2_PAIR?11:19)*(1-.51*pull);
    if (bumper) {
        [curve moveToPoint:NSMakePoint(51,116)];
        [curve curveToPoint:NSMakePoint(182,83) controlPoint1:NSMakePoint(79,92) controlPoint2:NSMakePoint(140,82)];
        curve.lineCapStyle=NSLineCapStyleRound;
        csShadow(0,15,tint); art_edge(curve,tint,13); art_edge(curve,NSColor.whiteColor,4); return;
    }
    [curve moveToPoint:NSMakePoint(38,137)];
    [curve curveToPoint:NSMakePoint(165,72-ht) controlPoint1:NSMakePoint(65,84-ht*.55) controlPoint2:NSMakePoint(126,72-ht)];
    [curve curveToPoint:NSMakePoint(199,85) controlPoint1:NSMakePoint(186,72-ht) controlPoint2:NSMakePoint(194,77)];
    [curve lineToPoint:NSMakePoint(199,145)]; [curve lineToPoint:NSMakePoint(38,145)]; [curve closePath];
    csSave(); if(pull>0)csShadow(0,15,tint);
    [csRGB(n==ART_SONY?0x1b1d24:n==ART_PRO2?0xaaaab4:0x303136) setFill]; [curve fill]; csRestore();
    csSave(); [curve addClip]; csGradient(NSMakeRect(0,50,237,76),box_white(.10),box_white(0),90);
    if(pull>0) csGradient(NSMakeRect(38,25,161*pull,130),NSColor.whiteColor,tint,90);
    csRestore();
}
- (void)shoulders:(CSPlayer)p art:(art_put)art alpha:(double)alpha bumpers:(BOOL)bumper {
    int n=art.n;
    for(int i=0;i<2;i++){
        double pull=i?p.rt:p.lt;
        if(pull<=0 && (p.keys&(i?DM_BTN_ZR:DM_BTN_ZL))) pull=1;
        if(bumper && !(p.keys&(i?DM_BTN_R:DM_BTN_L))) continue;
        if(pad_kind_sideways(p.kind)) {
            if(!bumper) continue;
            NSPoint c=art_at(art,i?AT_R:AT_L); double w=art.r.size.width*.145;
            [self put:@"rail" frame:NSMakeRect(c.x-w*.5,c.y-.06*w,w,.12*w) opacity:alpha size:NSMakeSize(100,12) paint:^{
                [NSColor.whiteColor setFill]; [art_rr(NSMakeRect(0,0,100,12),6) fill];
            }]; continue;
        }
        double k=art.r.size.width/art_cuts[n].w;
        double left=n==ART_SONY?112:n==ART_J1_PAIR?31:n==ART_J2_PAIR?46:n==ART_XBOX?134:n==ART_PRO2?95:118;
        double span=n==ART_SONY?118:n==ART_J2_PAIR?151:n==ART_PRO2?146:156;
        double w=span/161*k, x=i?NSMaxX(art.r)-(left+span)*k:art.r.origin.x+left*k;
        double y=art.r.origin.y+(n==ART_SONY?4:n==ART_J2_PAIR?5:0)*k;
        int steps=round(csUnit(pull)*32);
        [self put:[NSString stringWithFormat:@"lip%d-%d-%d-%d-%d",n,p.seat,i,bumper,bumper?0:steps]
            frame:NSMakeRect(x-38*w,y-72*w,237*w,158*w) opacity:alpha size:NSMakeSize(237,158) paint:^{
            if(i) { CGContextTranslateCTM(csContext(),237,0); CGContextScaleCTM(csContext(),-1,1); }
            csLip(n,p.seat,steps/32.,bumper);
        }];
    }
}
- (void)pad:(CSPlayer)p box:(NSRect)box opacity:(double)alpha {
    int n=art_of(p.kind); if(n<0)n=ART_XBOX; // generic reference silhouette, use positional glyphs
    art_put art=art_fit(n,box); double k=art.r.size.width/art_cuts[n].w;
    [self shoulders:p art:art alpha:alpha bumpers:NO];
    NSRect padded=NSInsetRect(art.r,-130*k,-130*k);
    [self put:[NSString stringWithFormat:@"body%d-%d",n,n==ART_SONY?p.seat:0] frame:padded opacity:alpha
        size:NSMakeSize(art_cuts[n].w+260,art_cuts[n].h+260) paint:^{csShell(n,p.seat);}];
    [self shoulders:p art:art alpha:alpha bumpers:YES];
    for(int i=0;i<2;i++) [self stick:p art:art right:i alpha:alpha];
    for(int f=0;f<4;f++){
        double hit=fmax(p.hit[f],(p.keys>>f)&1); if(hit<=0) continue;
        NSPoint center=art_at(art,AT_RIGHT+f);
        double d=art_r(art,AT_RIGHT+f)*6*(1+(.12+.28*csUnit((650-art.r.size.width)/360))*hit);
        [self put:[NSString stringWithFormat:@"press%d-%d-%d",n,p.seat,f] frame:NSMakeRect(center.x-d/2,center.y-d/2,d,d)
            opacity:alpha*hit size:NSMakeSize(240,240) paint:^{csPressed(n,f,p.seat);}];
    }
    if (!pad_kind_sideways(p.kind)) {
        double u=n==ART_XBOX?.364:n==ART_SONY?.186:n==ART_J1_PAIR?.213:n==ART_J2_PAIR?.208:.347;
        double v=n==ART_SONY?.284:n==ART_J2_PAIR?.512:n==ART_J1_PAIR?.535:.519;
        for(int i=0;i<4;i++) if(p.keys&(DM_BTN_LEFT<<i)) {
            double a=M_PI+i*M_PI_2, r=art.r.size.width*(n==ART_J1_PAIR||n==ART_J2_PAIR?.094:.052);
            double x=art.r.origin.x+art.r.size.width*u+r*cos(a), y=art.r.origin.y+art.r.size.height*v+r*sin(a);
            double side=1.85*r;
            [self put:[NSString stringWithFormat:@"arm%d-%d-%d",p.seat,n,i]
                frame:NSMakeRect(x-side*.5,y-side*.5,side,side) opacity:alpha size:NSMakeSize(100,100) paint:^{
                CGContextTranslateCTM(csContext(),50,50); CGContextRotateCTM(csContext(),a);
                NSColor *tint=csTint(p.seat,3);
                NSBezierPath *shape=(n==ART_J1_PAIR||n==ART_J2_PAIR)?art_disc(NSZeroPoint,26):art_rr(NSMakeRect(-28,-20,57,40),7);
                csSave(); csShadow(0,13,tint); [csA(tint,.32) setFill]; [shape fill]; csRestore();
                csSave(); [shape addClip]; csGradient(shape.bounds,csA(tint,.78),csA(tint,.12),-90-a*180/M_PI);
                csGlow(-14,-9,38,NSColor.whiteColor,.32); csRestore(); art_edge(shape,tint,2);
            }];
        }
    }
    BOOL minus=p.kind==PAD_JOYCON_L||p.kind==PAD_JOYCON2_L;
    BOOL pressing=(p.keys&(minus?DM_BTN_MINUS:DM_BTN_PLUS))!=0;
    if(!p.test && !p.lost && p.age>=0 && !pressing) {
        NSPoint c=art_at(art,AT_PAUSE);
        NSString *symbol=csStart(p.kind);
        double radius=MAX(_small?14:16,art_r(art,AT_PAUSE)*1.18);
        if(_small)radius=n==ART_J1_PAIR||n==ART_J2_PAIR?12:MAX(14,radius*1.22);
        // The waiting cap replaces the photographed key, even during arrival.
        // Sony prints the legend above its key. Cover both, and the Pro rims.
        BOOL dim=_dim;
        if(dim && n==ART_SONY) { c.y-=8*k; radius=MAX(radius,35*k); }
        if(dim && (n==ART_PRO || n==ART_PRO2)) radius=MAX(radius,(n==ART_PRO?31:24)*k);
        NSString *key=[(dim?@"start-wait-":@"start-") stringByAppendingString:symbol];
        [self put:key frame:NSMakeRect(c.x-2*radius,c.y-2*radius,4*radius,4*radius)
            opacity:dim && alpha>0?1:alpha size:NSMakeSize(108,108) paint:^{
            NSPoint o={54,54};
            NSColor *ink=dim?csRGB(0x090a12):csInk();
            if(!dim)csGlow(54,54,53,csGold(),.72);
            csDot(o,29,ink);csDot(o,26,dim?csRGB(0x78641c):csGold());
            if(dim && minus)csRect(NSMakeRect(42,51,24,6),ink);
            else if(symbol.length==1)csSymbol(symbol,o,24,ink);
            else csWord(symbol,54,54,16,44,.5,ink);
        }];
    }
    for(int i=0;i<2;i++) if(p.keys&(i?DM_BTN_PLUS:DM_BTN_MINUS)){
        NSPoint c=art_at(art,AT_PAUSE); if(!i&&!pad_kind_sideways(p.kind)) c.x=2*NSMidX(art.r)-c.x;
        [self marker:p.seat at:c radius:art_r(art,AT_PAUSE)*1.45 label:i?(n==ART_XBOX||n==ART_SONY?@"≡":@"+"):(n==ART_XBOX?@"▣":@"−") opacity:alpha];
    }
}
- (void)marker:(int)seat at:(NSPoint)at radius:(double)r label:(NSString *)text opacity:(double)alpha {
    [self put:[NSString stringWithFormat:@"dot%d-%@",seat,text] frame:NSMakeRect(at.x-3*r,at.y-3*r,6*r,6*r)
        opacity:alpha size:NSMakeSize(180,180) paint:^{
        NSPoint o={90,90}; csGlow(90,90,90,csTint(seat,3),1);
        csDot(o,32,csInk()); csDot(o,28,csTint(seat,3)); csSymbol(text,o,26,csInk());
    }];
}

static CGFloat csKey(NSString *s,double x,double y,double h,NSColor *paper,NSColor *ink) {
    BOOL phrase=s.length>1;
    double w=phrase?h*2.28:h;
    [paper setFill]; [art_rr(NSMakeRect(x,y-h/2,w,h),phrase?h*.25:h*.5) fill];
    if(phrase) csWord(s,x+w*.5,y,h*.55,w*.84,.5,ink);
    else csSymbol(s,NSMakePoint(x+w/2,y),h/2,ink);
    return x+w+15;
}
static NSString *csStart(pad_kind k) {
    if(k==PAD_XBOX||k==PAD_GENERIC)return @"≡";
    if(k==PAD_PS4||k==PAD_PLAYSTATION)return @"≡";
    if(k==PAD_X360||k==PAD_PS3||k==PAD_OTHER)return @"Start";
    return (k==PAD_JOYCON_L||k==PAD_JOYCON2_L)?@"−":@"+";
}
static void csFooterBase(void) {
    csQuad(NSColor.whiteColor,0,60,1920,1,1920,300,0,300);
    csQuad(csInk(),0,76,1920,10,1920,300,0,300);
    for(int i=0;i<70;i++)csQuad(box_white(.033),i*21,80,i*21+7,80,i*21-101,300,i*21-108,300);
}
static void csYellow(void) {
    NSPoint v[]={{153,64},{1150,33},{1150,300},{0,300}};
    csSave(); [csPath(v,4) addClip];
    csGradient(NSMakeRect(0,0,1150,300),csRGB(0xffed54),csRGB(0xffae09),72);
    csQuad(box_white(.22),0,76,1150,0,1150,36,0,214);
    csQuad(csA(csRGB(0xff8b0d),.32),0,296,1150,170,1150,300,0,300);
    csRestore();
    for(int j=0;j<3;j++){
        int x=846+j*33; csQuad(csA(csInk(),.88-.25*j),x,110,x+21,110,x+48,154,x+25,154);
        csQuad(csA(csInk(),.88-.25*j),x+25,154,x+48,154,x+4,198,x-19,198);
    }
}
static void csHoldRing(NSPoint c,double radius,double fraction,NSColor *color) {
    art_edge(art_disc(c,radius),box_white(.30),4);
    if(fraction<=0)return;
    NSBezierPath *p=[NSBezierPath bezierPath];
    [p appendBezierPathWithArcWithCenter:c radius:radius startAngle:-90 endAngle:-90+360*csUnit(fraction) clockwise:NO];
    p.lineCapStyle=NSLineCapStyleRound;
    art_edge(p,color,6);
}
static void csPosition(NSPoint c, int pos, double r) {
    for(int i=0;i<4;i++){
        double a=i*M_PI_2;
        NSPoint pt={c.x+cos(a)*r,c.y+sin(a)*r};
        if(i==pos)csDot(pt,r*.59,NSColor.whiteColor);
        else art_edge(art_disc(pt,r*.42),NSColor.whiteColor,3);
    }
}
static void csMiniPad(void) {
    csSave(); CGContextTranslateCTM(csContext(),1200,117);
    NSBezierPath *p=[NSBezierPath bezierPath];
    [p moveToPoint:NSMakePoint(22,4)]; [p lineToPoint:NSMakePoint(105,4)];
    [p curveToPoint:NSMakePoint(129,65) controlPoint1:NSMakePoint(121,4) controlPoint2:NSMakePoint(129,46)];
    [p curveToPoint:NSMakePoint(102,72) controlPoint1:NSMakePoint(129,85) controlPoint2:NSMakePoint(113,85)];
    [p lineToPoint:NSMakePoint(88,55)];[p lineToPoint:NSMakePoint(41,55)];[p lineToPoint:NSMakePoint(26,72)];
    [p curveToPoint:NSMakePoint(0,65) controlPoint1:NSMakePoint(13,85) controlPoint2:NSMakePoint(-1,85)];
    [p curveToPoint:NSMakePoint(22,4) controlPoint1:NSMakePoint(1,46) controlPoint2:NSMakePoint(6,4)];
    [csInk() setFill];[p fill];
    csDot(NSMakePoint(74,25),10,csGold());
    csRect(NSMakeRect(21,27,22,6),box_white(.78));csRect(NSMakeRect(29,19,6,22),box_white(.78));
    for(int j=0;j<4;j++)csDot(NSMakePoint(104+10*cos(j*M_PI_2),29+10*sin(j*M_PI_2)),3.7,box_white(.82));
    csRestore();
}
- (void)footer:(const CSPlayer *)players count:(int)count alpha:(double)alpha start:(double)start {
    NSMutableOrderedSet *tops=[NSMutableOrderedSet orderedSet],*starts=[NSMutableOrderedSet orderedSet],*families=[NSMutableOrderedSet orderedSet];
    NSMutableArray *blockers=[NSMutableArray array];
    double reassign=0; NSString *top=nil;
    for(int i=0;i<count;i++) {
        CSPlayer p=players[i]; if(p.lost||p.age<0)continue;
        pad_kind k=p.kind;
        NSString *glyph=pad_kind_sideways(k)||k==PAD_OTHER?@"position":csFace(art_of(k)==-1?ART_XBOX:art_of(k),2);
        [tops addObject:glyph]; if(p.reassign>reassign)top=glyph;
        [starts addObject:csStart(k)];[families addObject:@(k)];
        if(p.editing||p.waiting||p.age<1)[blockers addObject:[NSString stringWithFormat:@"P%d",p.seat]];
        reassign=MAX(reassign,p.reassign);
    }
    BOOL many=families.count>2;
    double yy=796+255*(1-alpha);
    [self put:@"foot" frame:NSMakeRect(0,yy,1920,300) opacity:alpha size:NSMakeSize(1920,300) paint:^{csFooterBase();}];
    double hit=start<0?0:csEase(start/.11);
    [self put:@"yellow" frame:NSMakeRect(864-65*hit,yy,1150+65*hit,300) opacity:alpha*(_dim?.45:1)
        size:NSMakeSize(1150,300) paint:^{csYellow();}];
    NSString *key=[NSString stringWithFormat:@"legend-%@/%@-%d-%@-%d-%d-%@",tops,starts,many,blockers,_dim,(int)(reassign*60),top];
    [self put:key frame:NSMakeRect(0,yy,1920,300) opacity:alpha size:NSMakeSize(1920,300) paint:^{
        double x=118;
        if(reassign>0){
            if([top isEqual:@"position"])csPosition(NSMakePoint(x+29.5,158),3,19);
            else csKey(top,x,158,59,NSColor.whiteColor,csInk());
            csHoldRing(NSMakePoint(x+29.5,158),42,reassign,csGold());
            csWord(@"Change player order",x+99,158,51,631,0,NSColor.whiteColor);
        } else {
            if(many){csPosition(NSMakePoint(152,158),3,23);x=207;}
            else for(NSString *s in tops) {
                if([s isEqual:@"position"]){csPosition(NSMakePoint(x+30,158),3,20);x+=79;}
                else x=csKey(s,x,158,62,NSColor.whiteColor,csInk());
            }
            csWord(@"My player",x+16,158,54,400,0,NSColor.whiteColor);
        }
        if(blockers.count)csType([blockers componentsJoinedByString:@"  "],1330,157,62,276,1,NSColor.whiteColor,YES,.17,4);
        else if(many)csMiniPad();
        else {
            double width=0; for(NSString *s in starts)width+=s.length>1?161:79;
            x=1345-width;
            for(NSString *s in starts)x=csKey(s,x,154,64,csInk(),NSColor.whiteColor);
        }
        csType(@"PLAY",1369,154,119,286,0,csInk(),YES,.205,0);
    }];
}
- (void)joinPulse:(CSPlayer)p box:(NSRect)box {
    if(p.age<0||p.age>.57) return;
    double t=csUnit(p.age/.57),r=box.size.width*(.1+.66*csEase(t));
    int art=art_of(p.kind); if(art<0)art=ART_XBOX;
    NSPoint c=art_at(art_fit(art,box),AT_BOTTOM);
    double x=csMix(c.x,NSMidX(box),csEase(t)), y=csMix(c.y,NSMidY(box),csEase(t));
    [self put:@"ring" frame:NSMakeRect(x-r,y-r,2*r,2*r) opacity:pow(1-t,1.75) size:NSMakeSize(640,640) paint:^{
        NSPoint o={320,320}; art_edge(art_disc(o,303),box_white(.84),9); art_edge(art_disc(o,282),box_white(.62),2);
        for(int i=0;i<16;i++){
            double a=i*M_PI/8,dx=cos(a),dy=sin(a);
            csQuad(box_white(.76),320+dx*225,320+dy*225,320+dx*287-dy*3,320+dy*287+dx*3,
                320+dx*320,320+dy*320,320+dx*287+dy*3,320+dy*287-dx*3);
        }
    }];
}
// Measure the visible slots against the safe area. The diagonal passes
// through each boundary at the height of the shoulders.
typedef struct { double left,w,y,h,x,cy,sw,sh,bx,by,bs,nx,ny,nw,ns; } CSLayout;
static CSLayout csLayout(int n,int i,BOOL name) {
    if(n==1)return (CSLayout){0,1920,0,885,1330,451,798,535,name?362:486,400,1.70,737,411,287,1.04};
    double mid=480+960*i;
    if(n==2)return (CSLayout){960*i,960,0,885,mid,537,712,478,mid-(name?155:0),149,.94,mid+144,157,324,1};
    if(n==3){
        mid=320+640*i;
        return (CSLayout){640*i,640,0,885,mid+(1-i)*30-10,462,454,306,mid+26,166,.93,mid-23,715,396,.83};
    }
    int col=i%4; mid=312+432*col;
    double top=i<4?0:433;
    if(n==4)return (CSLayout){mid-216,432,0,885,mid-10,name?476:501,367,257,mid+24,name?188:217,1.17,mid-32,718,331,.81};
    return (CSLayout){mid-216,432,top,427,mid-13,top+(i>=4?262:271),296,202,
        mid+(name?-69:18),top+96,.46,mid+87,top+95,176,.57};
}
static CSLayout csMove(CSLayout a, CSLayout b, double t) {
#define BETWEEN(k) csMix(a.k,b.k,t)
    return (CSLayout){BETWEEN(left),BETWEEN(w),BETWEEN(y),BETWEEN(h),BETWEEN(x),BETWEEN(cy),BETWEEN(sw),BETWEEN(sh),
                      BETWEEN(bx),BETWEEN(by),BETWEEN(bs),BETWEEN(nx),BETWEEN(ny),BETWEEN(nw),BETWEEN(ns)};
#undef BETWEEN
}
- (void)lineup:(const CSPlayer *)players count:(int)n page:(int)page arrival:(double)arrival start:(double)start {
    _small=n>4; _dim=NO;
    BOOL loss=NO;
    for(int i=0;i<n;i++){
        CSPlayer p=players[i];loss|=p.lost;
        _dim|=p.editing||p.waiting||(p.age>=0&&p.age<1);
    }
    if(loss) [self put:@"paused" frame:NSMakeRect(0,0,1920,1080) opacity:.25 size:NSMakeSize(1920,1080) paint:^{
        csGradient(NSMakeRect(0,0,1920,1080),csRGB(0x4f7287),csRGB(0x223e4f),90);
        csQuad(csRGB(0x8d9688),0,680,1920,660,1920,875,0,875);
    }];
    if(n>=5&&n<8) {
        // Quiet, vacant lanes preserve the geometry for the next arrival.
        for(int i=n;i<8;i++){
            CSLayout s=csLayout(n,i,NO);
            CSPlayer vacant={.seat=i+1};
            [self field:vacant x:s.left y:s.y w:s.w h:s.h cols:4 rows:2 opacity:.12];
        }
    }
    // Paint the incoming player first. The departing edge of the previous
    // panel uncovers the face keys while the new shell stays in its place.
    for(int i=n-1;i>=0;i--){
        CSPlayer p=players[i]; BOOL fresh=i==n-1 && n>1;
        CSLayout l=csLayout(n,i,p.name.length>0);
        double move=csEase(arrival/.38);
        if(n>=2&&n<=5&&!fresh&&move<1){
            CSLayout prev=csLayout(n-1,i,p.name.length>0);
            l=csMove(prev,l,move);
            if(n==2) {
                double rise=csEase(arrival/.094);
                l.by=csMix(prev.by,149,rise);l.ny=csMix(prev.ny,157,rise);
                l.bs=csMix(prev.bs,.94,rise);
                l.bx=csMix(prev.bx,l.bx,rise);l.nx=csMix(prev.nx,l.nx,rise);
            }
        }
        double alpha=fresh?csEase(arrival/.09):n==1?csEase(arrival/.23):1;
        double strength=p.lost?.35:p.age<0?.44:n==1?.44+.56*csEase(p.age/.23):1;
        [self field:p x:l.left y:l.y w:l.w h:l.h cols:MIN(n,4) rows:n>4?2:1 opacity:alpha*strength];
        if(p.editing){[self edit:p layout:l count:n];continue;}
        double jump=p.age<0?0:sin(M_PI*csUnit(p.age/.36));
        double pulse=1+.024*p.response+.07*jump;
        if(fresh)pulse=(.92+.08*csEase(arrival/.22))*(1+.024*p.response);
        if(n==1)l.x=csMix(960,l.x,csEase(p.age/.32));
        if(n==1 && p.age<0) { l.cy=355; l.sw=706; l.sh=459; }
        l.cy-=p.response*(n>4?3:6);
        NSRect box=NSMakeRect(l.x-l.sw*pulse/2,l.cy-l.sh*pulse/2,l.sw*pulse,l.sh*pulse);
        if(p.age>=0 && !(p.lost && n>=3)) {
            CSPlayer ring=p;if(i>0)ring.age-=.06;
            [self joinPulse:ring box:box];
            double stamp=csUnit((p.age-(i?.12:.105))/.20);
            [self number:p x:p.lost?l.bx-49:l.bx y:l.by scale:l.bs*(1+.24*(1-csEase(stamp))) opacity:alpha*csEase(stamp)];
            double nameAlpha=n==3&&i<2?csUnit((fabs(l.ny-435)-210)/62):1;
            if(n==5&&i<4&&move<1) {
                // Fold to a point below the shell, open above it. This avoids
                // crossing the photographed keys as the second row opens.
                double fold=csUnit(fabs(move-.47)/.42);
                if(move<.47) {
                    l.nx=l.x;
                    l.ny=l.cy+.5*l.sh+78;
                } else {
                    l.nx=l.bx+157; l.ny=l.by;
                }
                l.ns*=fold*fold;
            }
            if(!p.lost&&l.ns>.09)[self name:p.name x:l.nx y:l.ny width:l.nw scale:l.ns opacity:alpha*nameAlpha*csEase(stamp)];
        }
        if(p.age<0||p.lost){
            double w=n>=4?330:n==3?444:p.lost?424:745, y=n>4?l.y+94:n==4?174:p.lost?154:n==1?712:162;
            if (p.lost && n>=3) { w=n==3?370:297; y=l.y+(n>4?96:146); }
            double x=n==1?960-w/2:p.lost&&n==2?l.x-40:n==3?l.x-w/2+47:l.x-w/2+(n>=4?39:0);
            [self put:[NSString stringWithFormat:@"message%d-%d-%.0f-%d",p.lost,p.seat,w,p.connecting] frame:NSMakeRect(x,y-54,w,108)
                opacity:alpha size:NSMakeSize(w,108) paint:^{
                csQuad(csInk(),31,8,w,0,w-31,100,0,108);
                csWord(p.lost?(n>=3?[NSString stringWithFormat:@"P%d  Away",p.seat]:@"Turn on a controller"):p.connecting?@"Connecting":@"Press any button",w*.5,54,52,w-62,.5,NSColor.whiteColor);
            }];
        }
        [self pad:p box:box opacity:alpha*(p.lost?.4:1)];
    }
    double ready=0;
    for(int i=0;i<n;i++) if(!players[i].lost) ready=MAX(ready,csEase(players[i].age/.30));
    [self footer:players count:n alpha:ready start:start];
    if(start>=0) {
        double t=csUnit((start-.12)/.45); t=t*t*(3-2*t);
        [self put:@"exit" frame:NSMakeRect(-2680+t*2680,0,2680,1080) opacity:1 size:NSMakeSize(2680,1080) paint:^{
            csQuad(csGold(),0,0,2680,0,2060,1080,0,1080);
            csQuad(csInk(),0,0,2560,0,1940,1080,0,1080);
        }];
    }
}
static void csLocalKey(pad_kind kind,int f,double x,double y,double r) {
    if(pad_kind_sideways(kind)||kind==PAD_OTHER){csPosition(NSMakePoint(x,y),f,r*.69);return;}
    NSString *glyph=csFace(art_of(kind)<0?ART_XBOX:art_of(kind),f);
    csDot(NSMakePoint(x,y),r,NSColor.whiteColor);csSymbol(glyph,NSMakePoint(x,y),r,csInk());
}
- (void)edit:(CSPlayer)p layout:(CSLayout)l count:(int)n {
    BOOL tiny=n>4, slim=n>=3;
    double mid=l.left+l.w/2, top=l.y;
    double w=tiny?334:slim?363:666, h=tiny?47:76, step=tiny?52:84;
    double first=top+(tiny?(top>0?106:119):271), s=tiny?31:slim?35:46;
    double bx=tiny?mid-51:slim?mid-53:mid-168;
    [self number:p x:bx y:top+(tiny?(top>0?56:73):146) scale:tiny?.355:slim?.64:.91 opacity:1];
    if(!tiny){
        p.test=YES;
        [self pad:p box:NSMakeRect(mid+(slim?48:36),slim?84:77,slim?164:259,slim?127:174) opacity:1];
    }
    NSString *key=[NSString stringWithFormat:@"edit-%d-%d-%d-%@-%d-%d",n,p.seat,p.kind,p.name,p.row,top>0];
    [self put:key frame:NSMakeRect(mid-442,top,884,tiny?392:801) opacity:1 size:NSMakeSize(884,tiny?392:801) paint:^{
        NSArray *options=@[@"Name",@"Player #",@"My controller",@"Connect a controller",@"Leave"];
        for(int j=0;j<CG_ROWS;j++){
            double x=442-w*.5+(tiny?42-14*j:slim?14-10*j:4-17*j);
            double y=first-top+j*step,cut=tiny?11:19;
            NSColor *ink=j==p.row?csInk():NSColor.whiteColor;
            csQuad(csInk(),x+cut,y,x+w,y,x+w-cut,y+h,x,y+h);
            if(j==p.row)csQuad(csGold(),x+cut-4,y-5,x+w-4,y-5,x+w-cut-4,y+h-6,x-4,y+h-6);
            double ty=y+h/2-2;
            csWord(options[j],x+(slim?23:41),ty,s,j<2?w*.40:w-81,0,ink);
            if(j<2){
                csWord(@"‹",x+w*.50,ty,s*1.35,27,.5,ink);
                csWord(!j?(p.name.length?p.name:@"＋"):[NSString stringWithFormat:@"P%d",p.seat],x+w*.705,ty,s,w*.29,.5,ink);
                csWord(@"›",x+w*.90,ty,s*1.35,27,.5,ink);
            }else if(j==2||j==3)csWord(@"›",x+w-45,ty,s*1.4,28,.5,ink);
        }
        double y=tiny?(top>0?57:73):733;
        double dx=tiny?487:slim?421:477;
        csSave();csShadow(2,5,csInk());
        if(!tiny) {
            double cx=slim?236:139;
            csLocalKey(p.kind,0,cx,y,slim?22:26);
            csWord(@"Choose",cx+(slim?34:45),y,slim?34:40,slim?137:197,0,NSColor.whiteColor);
        }
        csLocalKey(p.kind,1,dx,y,tiny?18:slim?22:26);
        csWord(@"Done",dx+(tiny?28:slim?34:44),y,tiny?31:slim?34:40,128,0,NSColor.whiteColor);
        csRestore();
    }];
}
- (void)controls:(CSPlayer)p {
    BOOL ps=pad_kind_make(p.kind)==PAD_PLAYSTATION, side=pad_kind_sideways(p.kind);
    BOOL nx=p.kind<=PAD_JOYCON2_R, byLetter=pad_kind_by_letters(p.kind,dm_pad_letters());
    int model=art_of(p.kind); if(model<0)model=ART_XBOX;
    p.test=YES;
    NSColor *accent=csRGB(ps?0x1057c8:0xc50a25);
    [self put:[NSString stringWithFormat:@"controls%d",p.seat] frame:NSMakeRect(0,0,1920,1080) opacity:1 size:NSMakeSize(1920,1080) paint:^{
        csGradient(NSMakeRect(0,0,1920,1080),csRGB(0xfdfdff),csRGB(0xcbd2dc),90);
        csQuad(box_white(.48),0,131,1920,694,1920,920,0,217);
        csQuad(box_white(.47),0,867,1920,211,1920,393,0,892);
        csQuad(csTint(p.seat,1),0,0,1920,0,1920,131,0,183);
        csQuad(csInk(),0,0,905,0,788,177,0,201);
        csType(@"My controller",119,110,77,613,0,NSColor.whiteColor,YES,.15,0);
        csType([NSString stringWithFormat:@"P%d",p.seat],1740,89,66,139,.5,NSColor.whiteColor,YES,.18,7);
        csWord(@"Default controls",1551,87,36,343,1,NSColor.whiteColor);
    }];
    NSRect box=NSMakeRect(519,269,882,529);
    [self pad:p box:box opacity:1];
    // Split out each action so a changed key never re-rasterizes the entire diagram.
    uint64_t buttons[]={DM_BTN_ZL,DM_BTN_L,DM_BTN_LS,DM_BTN_LEFT|DM_BTN_UP|DM_BTN_RIGHT|DM_BTN_DOWN,
        DM_BTN_PLUS,DM_BTN_ZR,DM_BTN_R,DM_BTN_X|DM_BTN_Y,DM_BTN_A,DM_BTN_B,DM_BTN_RS};
    int ys[]={55,149,243,337,431,55,149,243,337,431,525};
    for(int i=0;i<11;i++) {
        int y=ys[i]; BOOL left=i<5;
        BOOL highlight=(p.keys&buttons[i])!=0 || (i==0&&p.lt>.02) || (i==5&&p.rt>.02)
            || (i==2&&hypot(p.lx,p.ly)>.02) || (i==10&&hypot(p.rx,p.ry)>.02);
        NSPoint end[]={{762,72},{730,93},{698,229},{0},{0},{1158,74},{1189,98},{0},{0},{0},{1128,346}};
        NSPoint sony[]={{720,77},{700,95},{777,335},{0},{0},{1200,77},{1214,92},{0},{0},{0},{1135,335}};
        NSPoint pin=ps?sony[i]:end[i];
        if(nx) {
            if(side && (i==0||i==3||i==5||i==10)) continue;
            pin=NSZeroPoint;
            if(i==2||i==10||i==1||i==6) {
                pin=art_at(art_fit(model,box),i==2?AT_STICK:i==10?AT_RSTICK:i==1?AT_L:AT_R);
                pin.y-=194;
            }
            if(side && i==4) highlight=(p.keys&CG_CLOSE(p.kind))!=0;
        }
        NSRect r=NSMakeRect(left?0:1090,y-45,830,90);
        if(pin.x) r=NSUnionRect(r,NSMakeRect(pin.x-12,pin.y-12,24,24));
        [self put:[NSString stringWithFormat:@"action%d-%d-%d-%d",i,highlight,p.kind,byLetter] frame:NSOffsetRect(r,0,194)
            opacity:1 size:r.size paint:^{
            CGContextTranslateCTM(csContext(),-r.origin.x,-r.origin.y);
            NSArray *actions=@[@"Shield",@"Grab",@"Move",@"Taunt",@"Pause",@"Shield",@"Grab",@"Jump",@"Attack",@"Special",@"Smash attack"];
            NSArray *caps=ps?@[@"L2",@"L1",@"L stick",@"✚",@"≡",@"R2",@"R1",@"△",@"○",@"×",@"R stick"]:
                @[@"LT",@"LB",@"L stick",@"✚",@"≡",@"RT",@"RB",@"Y",@"B",@"A",@"R stick"];
            if(nx) caps=@[@"ZL",side?@"SL":@"L",side?@"Stick":@"L stick",@"✚",csStart(p.kind),@"ZR",side?@"SR":@"R",
                csFace(model,2),csFace(model,0),csFace(model,1),@"R stick"];
            if(byLetter && (i==8||i==9)) actions=@[@"Shield",@"Grab",@"Move",@"Taunt",@"Pause",@"Shield",@"Grab",@"Jump",@"Special",@"Attack",@"Smash attack"];
            if(side && i==6) actions=@[@"",@"Grab",@"Move",@"",@"Pause",@"",@"Shield",@"Jump",@"Attack",@"Special",@""];
            NSColor *ink=highlight?accent:csInk();
            if(pin.x) {
                NSBezierPath *lead=[NSBezierPath bezierPath];
                [lead moveToPoint:NSMakePoint(left?451:1426,y)];
                [lead lineToPoint:NSMakePoint(left?516:1385,y)];
                [lead lineToPoint:NSMakePoint(left?591:1301,pin.y)];
                [lead lineToPoint:pin];
                art_edge(lead,box_white(.84),7); art_edge(lead,csA(ink,highlight?1:.52),highlight?4:2);
                csDot(pin,6,NSColor.whiteColor); csDot(pin,4,ink);
            }
            double x=left?390:1487;
            NSString *s=i==4?csStart(p.kind):caps[i]; BOOL two=s.length>1;
            BOOL positions=side || p.kind==PAD_OTHER;
            if(positions && i>=7 && i<=9) {
                csDot(NSMakePoint(x,y),33,ink); csPosition(NSMakePoint(x,y),i==7?3:i-8,17);
            } else if(two) {
                double w=s.length>2?136:98;
                x+=(left?-1:1)*(w-98)/2;
                [ink setFill];[art_rr(NSMakeRect(x-w/2,y-29,w,58),13) fill];csWord(s,x,y,35,w-12,.5,NSColor.whiteColor);
            }
            else { csDot(NSMakePoint(x,y),31,ink); csSymbol(s,NSMakePoint(x,y),28,NSColor.whiteColor); }
            if(i==7 && positions) { csDot(NSMakePoint(x+70,y),33,ink); csPosition(NSMakePoint(x+70,y),2,17); }
            else if(i==7){ csDot(NSMakePoint(x+70,y),31,ink);csSymbol(csFace(model,3),NSMakePoint(x+70,y),28,NSColor.whiteColor); }
            csWord(actions[i],left?(i==2?282:313):i==7?1608:i==10?1592:1556,y,45,left?(i==2?177:212):i==7?196:i==10?225:265,left?1:0,ink);
        }];
    }
    [self put:[NSString stringWithFormat:@"testhelp%d",p.kind] frame:NSMakeRect(0,796,1920,300) opacity:1 size:NSMakeSize(1920,300) paint:^{
        csFooterBase();
        double x=csKey(nx?(side?@"SL":@"L"):ps?@"L1":@"LB",119,162,49,NSColor.whiteColor,csInk());
        x=csKey(nx?(side?@"SR":@"R"):ps?@"R1":@"RB",x,162,49,NSColor.whiteColor,csInk());
        for(int j=0;j<2;j++){
            double tx=j?1653:x+16;
            csWord(@"Hold",tx,135,30,135,0,box_white(.75));
            csWord(j?@"Done":@"Connect a controller",tx,184,46,j?164:536,0,NSColor.whiteColor);
        }
        if(side || p.kind==PAD_OTHER)csPosition(NSMakePoint(1566.5,162),1,20);
        else csKey(csFace(model,1),1535,162,63,NSColor.whiteColor,csInk());
        csHoldRing(NSMakePoint(1566.5,162),45,0,csGold());
    }];
    if(p.connectHold!=0 && ((p.keys&(DM_BTN_L|DM_BTN_R))!=(DM_BTN_L|DM_BTN_R))) {
        int step=round(64*csUnit(fabs(p.connectHold)));
        [self put:[NSString stringWithFormat:@"connect-%d",step]
            frame:NSMakeRect(p.connectHold<0?102:229,914,146,88) opacity:1 size:NSMakeSize(146,88) paint:^{
            NSBezierPath *track=art_rr(NSMakeRect(7,9,132,70),20);
            art_edge(track,box_white(.26),4);
            CGFloat length=2*(132+70)-8*20+2*M_PI*20,dash[]={length*(step+.001)/64,2*length};
            [track setLineDash:dash count:2 phase:0];art_edge(track,csGold(),5);
        }];
    }
    if(p.hold>0){
        int step=(int)round(96*csUnit(p.hold));
        [self put:[NSString stringWithFormat:@"hold%d",step] frame:NSMakeRect(1511.5,903,110,110)
            opacity:1 size:NSMakeSize(110,110) paint:^{csHoldRing(NSMakePoint(55,55),45,step/96.,csGold());}];
    }
}
- (void)empty:(double)alpha time:(double)time {
    [self put:@"intro" frame:NSMakeRect(0,0,1920,1080) opacity:alpha size:NSMakeSize(1920,1080) paint:^{
        csGradient(NSMakeRect(0,0,1920,1080),csRGB(0xf8fafd),csRGB(0xd4dbe6),86);
        csQuad(box_white(.53),0,20,1920,685,1920,817,0,337);
        csQuad(box_white(.37),0,870,1920,102,1920,393,0,942);
        csQuad(csRGB(0xe41227),0,0,1920,0,1920,134,0,201);
        csQuad(csInk(),0,0,1458,0,1336,196,0,233);
        csType(@"Turn on a controller",116,120,96,1177,0,NSColor.whiteColor,YES,.16,0);
        csQuad(NSColor.whiteColor,0,792,1920,738,1920,1080,0,1080);
        csQuad(csInk(),0,806,1920,752,1920,1080,0,1080);
    }];
    int face[]={ART_XBOX,ART_SONY,ART_PRO,ART_J1_PAIR,ART_PRO2,ART_J2_PAIR};
    int side[]={ART_XBOX_TOP,ART_SONY,ART_PRO_TOP,ART_J1_RAIL,ART_PRO2_TOP,ART_J2_RAIL};
    double widths[]={310,310,310,186,310,172},x=96;
    for(int i=0;i<6;i++){
        int n=face[i], view=side[i];
        double w=widths[i],h=w*art_cuts[n].h/art_cuts[n].w;
        double age=fmod(MAX(0,time-8)+36-6*i,36);
        double rise=time<8+6*i?0:csUnit(age/.25)*csUnit((6.25-age)/.25);
        [self put:[NSString stringWithFormat:@"intro%d",i] frame:NSMakeRect(x-68,496-h/2-68-18*rise,w+136,h+136)
            opacity:alpha size:NSMakeSize(w+136,h+136) paint:^{
            csShadow(8,14,csA(csInk(),.33));csPhoto((art_put){n,NSMakeRect(68,68,w,h)});
        }];
        x+=w+26;
        if(!rise)continue;
        [self put:[NSString stringWithFormat:@"help%d",i] frame:NSMakeRect(0,799,1920,280) opacity:alpha*rise
            size:NSMakeSize(1920,280) paint:^{
            art_put picture=art_fit(view,NSMakeRect(107,34,590,169));
            if(i==1) {
                // Keep the PS and Create buttons together in the enlarged detail.
                picture=art_part(view,NSMakeRect(132,16,540,217),.38,.299,.88);
            }
            csSave();[art_rr(NSMakeRect(106,10,600,222),16) addClip];csPhoto(picture);
            for(int j=0;j<1+(i==1);j++){
                NSPoint c=art_at(picture,j?AT_HOME:AT_HOLD);
                art_edge(art_disc(c,29),csInk(),13); art_edge(art_disc(c,29),csGold(),8);
            }
            csRestore();
            csWord(i>=4?@"Hold until the lights move":i<2?@"Hold until the light flashes":@"Hold until the lights flash",784,91,63,1030,0,csGold());
            csWord(i==0?@"Then click Connect in Mac Bluetooth settings":i==1?@"PS + Create on PS5, PS + Share on PS4":@"Then let go",784,168,44,1030,0,NSColor.whiteColor);
        }];
    }
}
- (void)connections:(double)alpha {
    pair_display v=self.radio;
    NSString *key=[NSString stringWithFormat:@"connect-page-%d-%d-%d-%d-%d-%u-%d",v.focus,v.air,v.state,v.kind,v.failed,v.connected,v.hand];
    [self put:key frame:NSMakeRect(0,0,1920,1080) opacity:alpha size:NSMakeSize(1920,1080) paint:^{
        csGradient(NSMakeRect(0,0,1920,1080),csRGB(0xf8fafd),csRGB(0xc8ced8),86);
        csQuad(box_white(.46),0,0,1920,685,1920,817,0,337);
        csQuad(box_white(.31),0,870,1920,102,1920,393,0,942);
        csQuad(csRGB(0xe41227),0,0,1920,0,1920,134,0,201);
        csQuad(csInk(),0,0,1352,0,1230,196,0,233);
        csType(@"Connect a controller",116,120,96,1177,0,NSColor.whiteColor,YES,.16,0);
        NSString *status=@"Looking for controllers";
        if(v.state==PAIR_FAILED || (v.failed && !v.count)) status=@"Couldn’t connect";
        else if(v.state==PAIR_READY)status=[NSString stringWithFormat:@"%s connected",cg_name(v.kind)];
        else if(v.count) status=[NSString stringWithFormat:@"Connecting  ·  %s",cg_name(v.kind)];
        if(v.air)status=@"Bluetooth unavailable";
        csWord(status,1800,80,37,407,1,NSColor.whiteColor);
        int face[]={ART_XBOX,ART_SONY,ART_PRO,ART_J1_PAIR,ART_PRO2,ART_J2_PAIR};
        int side[]={ART_XBOX_TOP,ART_SONY,ART_PRO_TOP,ART_J1_RAIL,ART_PRO2_TOP,ART_J2_RAIL};
        NSArray *labels=@[@"Xbox",@"PlayStation",@"Switch Pro",@"Joy-Con",@"Switch 2 Pro",@"Joy-Con 2"];
        for(int i=0;i<6;i++) {
            double x=244+i*284+(i>=4?36:0);
            if(i==v.focus) {
                csQuad(csGold(),x-124,247,x+149,239,x+125,556,x-149,564);
                csQuad(csInk(),x-124,247,x+149,239,x+148,247,x-125,255);
            }
            art_put photo=art_fit(face[i],NSMakeRect(x-121,288,242,180));
            art_draw_raised(photo,1);
            csWord(labels[i],x,525,39,250,.5,csInk());
            if(v.connected & (1u<<i)) {
                csDot(NSMakePoint(x+96,297),26,csInk()); csWord(@"✓",x+96,297,33,40,.5,csGold());
            }
        }
        csQuad(csInk(),0,604,1920,546,1920,1080,0,1080);
        for(int i=0;i<6;i++) {
            double x=244+i*284+(i>=4?36:0);
            art_put photo=art_fit(side[i],NSMakeRect(x-124,638,248,144));
            art_draw(photo);
            for(int j=0;j<1+(i==1);j++) {
                NSPoint o=art_at(photo,j?AT_HOME:AT_HOLD);
                art_edge(art_disc(o,16),csInk(),10); art_edge(art_disc(o,16),csGold(),6);
            }
        }
        NSString *hold=v.focus<2?@"Hold until the light flashes":v.focus<4?@"Hold until the lights flash":@"Hold until the lights move";
        NSString *next=v.focus==0?@"Then click Connect in Mac Bluetooth settings or use a cable":v.focus==1?@"PS + Create on PS5, PS + Share on PS4":@"Then let go";
        if(v.failed || v.state==PAIR_FAILED)next=@"Click Connect in Mac Bluetooth settings or use a cable";
        if(v.air)next=@(cg_no_air[v.air-1]);
        csWord(hold,111,837,46,1189,0,csGold());
        csWord(next,111,913,39,1197,0,NSColor.whiteColor);
        csRect(NSMakeRect(1340,806,2,149),box_white(.32));
        csLocalKey(v.hand,0,1416,837,24);
        csWord(v.focus?@"Open steps":@"Mac Bluetooth",1464,837,41,337,0,csGold());
        csLocalKey(v.hand,1,1416,913,24);
        csWord(@"Back",1464,913,36,117,0,NSColor.whiteColor);
        csWord(@"‹    ›",1718,909,64,148,.5,csGold());
    }];
}
- (void)show:(const CSPlayer *)players count:(int)n page:(int)page time:(double)now
     arrival:(double)arrival start:(double)start {
    [CATransaction begin]; [CATransaction setDisableActions:YES]; _cursor=0;
    if(page==15)[self connections:1];
    else if(!n) [self empty:1 time:self.radio.air || self.radio.failed?0:now];
    else if(page==5||page==8) [self controls:players[page==8 && n>1?1:0]];
    else {
        if(n==1&&arrival<.28) [self empty:1-csEase(arrival/.28) time:now-arrival];
        [self lineup:players count:n page:page arrival:arrival start:start];
    }
    pair_display v=self.radio;
    if(page!=15 && start<0 && (v.air || v.failed || v.state==PAIR_FAILED)) {
        NSString *line=v.air ? @(cg_no_air[v.air-1]) : @"Click Connect in Mac Bluetooth settings or use a cable";
        if(n && page!=5 && page!=8) {
            [self put:[@"band-" stringByAppendingString:line] frame:NSMakeRect(0,976,895,70) opacity:1 size:NSMakeSize(895,70) paint:^{
                csWord(line,118,28,31,764,0,csGold());
            }];
        } else if(!n) {
            [self put:line frame:NSMakeRect(0,885,1920,82) opacity:1 size:NSMakeSize(1920,82) paint:^{
                csRect(NSMakeRect(0,0,1920,82),csInk()); csWord(line,960,36,36,1675,.5,csGold());
            }];
        }
    }
    while(_cursor<_layers.count) { CALayer *l=_layers[_cursor++]; l.hidden=YES;l.contents=nil; }
    [CATransaction commit];
}
@end
