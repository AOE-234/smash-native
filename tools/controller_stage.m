// Headless proof sheets and a deterministic silent demonstration. Run from the
// project root with assets/guide present. No NSApplication or window.
// clang -O1 -fobjc-arc -Wall -Wno-unused-function -Iengine/dm/host -framework Cocoa -framework QuartzCore -framework ImageIO tools/controller_stage.m -o build/stage
// build/stage OUTPUT_DIR [PAGE (0 = all)] [SCALE (2 = 4K)]
// build/stage frames OUTPUT_DIR FRAME...   (640 px storyboard)
// build/stage help OUTPUT_DIR SECOND...    (640 px pairing sequence)
// build/stage film | ffmpeg -f rawvideo -pixel_format bgra -video_size 1920x1080 -framerate 60 -i pipe:0 -an -vf scale=out_color_matrix=bt709 -c:v libx264 -pix_fmt yuv420p -colorspace bt709 -color_primaries bt709 -color_trc bt709 -crf 15 -preset fast -threads 5 -movflags +faststart -n OUTPUT.mp4
#import "ctrl_stage_mac.h"
#include <stdio.h>
static CSPlayer player(int seat,pad_kind k,NSString *name) {
    return (CSPlayer){.seat=seat,.kind=k,.age=4,.name=name};
}
static void still(CSStage *scene,int page) {
    CSPlayer p[8]={player(1,PAD_XBOX,@"the player"),player(2,PAD_PLAYSTATION,@"Sam"),player(3,PAD_PRO,@"Mia")};
    int n=2;
    p[0].lx=.87;p[0].ly=-.55;p[0].rt=.54;p[0].keys=DM_BTN_B;p[0].response=1;
    scene.radio=(pair_display){.hand=PAD_XBOX};
    if(page==2||page==9) {
        n=4;
        NSArray *names=@[@"the player",@"Sam",@"Jacqueline",@"Noah"];
        for(int i=0;i<n;i++) {
            p[i]=player(i+1,page==9&&i==2?PAD_PRO:PAD_XBOX,page==2?names[i]:nil);
            p[i].response=1;p[i].keys=1<<((i+1)%4);
        }
        p[0].lx=-.88;p[0].ly=-.35;p[0].rt=.6;p[1].ry=.93;p[1].keys|=DM_BTN_L;
        p[2].keys|=DM_BTN_RIGHT;p[3].lt=1;p[3].rx=-.91;
        if(page==9) {
            p[0]=player(1,PAD_XBOX,nil); p[2]=player(3,PAD_PRO,nil);
            p[0].editing=p[2].editing=YES;p[2].row=1;
            p[1].keys=DM_BTN_Y|DM_BTN_L;
        }
    }
    if(page==3||page==10||page==20) {
        n=8;
        pad_kind kinds[]={PAD_XBOX,PAD_PLAYSTATION,PAD_PRO,PAD_JOYCONS,PAD_JOYCON_L,PAD_PRO2,PAD_JOYCONS2,PAD_JOYCON2_R};
        for(int i=0;i<n;i++)p[i]=player(i+1,kinds[i],nil);
        p[0].name=@"the player";p[2].name=@"Mia";p[5].name=@"Noah";
        p[0].response=1;p[0].keys=DM_BTN_B;p[0].lx=-.9;
        p[3].response=1;p[3].keys=DM_BTN_Y;p[4].response=1;p[4].lx=.89;
        if(page==10||page==20){p[7].editing=YES;p[7].row=page==20?CG_LINK:CG_CONTROLS;}
        else {p[7].response=1;p[7].keys=DM_BTN_A;}
    }
    if(page==4||page==7||page==15)n=0;
    if(page==5){p[0].keys=DM_BTN_A;p[0].rt=1;p[0].hold=0;}
    if(page==6){p[0]=player(1,PAD_XBOX,@"the player");p[0].editing=YES;p[1].response=1;p[1].keys=DM_BTN_Y;p[1].rx=.9;p[1].ry=-.23;}
    if(page==8){p[1].connectHold=-.64;p[1].keys=DM_BTN_Y|DM_BTN_L;p[1].rx=.87;p[1].ry=-.53;p[1].rt=.64;}
    if(page==11){p[0]=player(1,PAD_XBOX,@"the player");p[0].keys=DM_BTN_X;p[0].reassign=.67;p[0].response=1;p[1].lost=YES;}
    if(page==12)n=1;
    if(page==13){n=3;p[2].age=-1;p[2].name=nil;}
    if(page==14){p[0]=player(1,PAD_XBOX,@"the player");p[1].keys=DM_BTN_B;p[1].response=1;p[1].waiting=YES;}
    if(page>=16 && page<=18) {
        scene.radio=(pair_display){.hand=PAD_XBOX,.focus=1,.kind=PAD_PLAYSTATION,.state=page==16?PAIR_TRYING:page==17?PAIR_READY:PAIR_FAILED,
                                  .count=page==16,.connected=page==17?3:1,.failed=page==18};
        page=15;
    } else if(page==19) {
        p[1].connecting=YES; p[1].age=-1; p[1].name=nil;
    }
    [scene show:p count:n page:page time:page==7?9:0 arrival:5 start:-1];
}
static NSArray *titles(void) {
    return @[@"1 Two players",@"2 Four Xbox controllers",@"3 Eight players",@"4 Turn on a controller",@"5 My controller",@"6 My name and place",
        @"4b Help after eight seconds",@"5b My controller - P2",@"6b Two menus",@"6c P8 editing",
        @"8 Lost in a fight",@"9 One player",@"10 Before the first press",@"11 Waiting for P2",@"12 Connect a controller",@"12b Connecting",@"12c Connected",@"12d Could not connect",@"13 Connecting in lineup",@"14 P8 connecting menu"];
}
static int draw(CSStage *scene,NSString *out,BOOL video) {
    int w=round(1920*scene.density),h=round(1080*scene.density);
    CGColorSpaceRef space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c=CGBitmapContextCreate(NULL,w,h,8,4*w,space,kCGImageAlphaPremultipliedFirst|kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(space); if(!c)return 1;
    CGContextScaleCTM(c,scene.density,scene.density);
    [scene.root renderInContext:c]; BOOL ok=NO;
    if(video) ok=fwrite(CGBitmapContextGetData(c),4,w*h,stdout)==w*h;
    else {
        CGImageRef picture=CGBitmapContextCreateImage(c);
        CGImageDestinationRef dest=CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:out],CFSTR("public.png"),1,NULL);
        if(dest) { CGImageDestinationAddImage(dest,picture,NULL);ok=CGImageDestinationFinalize(dest);CFRelease(dest); }
        CGImageRelease(picture);
    }
    CGContextRelease(c); return ok?0:1;
}
static double windowPower(double t,double a,double b) {
    if(t<a||t>b+.19)return 0;
    return t<=b?1:1-csEase((t-b)/.19);
}
static void face(CSPlayer *p,int i,double t,double a,double b) {
    if(t>=a && t<=b)p->keys|=1u<<i;
    p->hit[i]=MAX(p->hit[i],windowPower(t,a,b));
}
static void demo(CSStage *stage,int frame) {
    double t=frame/60.;
    CSPlayer p[]={player(1,PAD_XBOX,@"the player"),player(2,PAD_PLAYSTATION,@"Sam"),player(3,PAD_PRO,@"Mia"),
        player(4,PAD_JOYCONS,@"Noah"), player(5,PAD_XBOX,nil)};
    double arrivals[]={1.3,5.5,8,10.1,12.2};
    int n=0;
    for(int i=0;i<5;i++) {
        if(t>=arrivals[i])n++;
        p[i].age=t-(i?arrivals[i]:2.1);
        face(p+i,1,t,i?arrivals[i]:2.1,(i?arrivals[i]:2.1)+.50);
    }
    double since=n?t-arrivals[n-1]:0;
    face(p,3,t,3.13,3.38); face(p,0,t,3.51,3.85);
    face(p,1,t,7.71,8.37); face(p,3,t,9.51,9.85);
    double motion=csUnit((t-2.48)*6)*csUnit((6.14-t)*5)+csUnit((t-7.5)*6)*csUnit((8.87-t)*5)
        +csUnit((t-11.76)*6)*csUnit((13.34-t)*5);
    p[0].lx=motion*cos(3.62*t); p[0].ly=motion*sin(3.62*t);
    p[0].rx=sin(t*4.5)*csUnit((t-3.3)*7)*csUnit((4.4-t)*6);
    p[0].rt=csUnit((t-3.64)*2)*csUnit((4.55-t)*3);
    if(t>=4.52&&t<4.92)p[0].keys|=DM_BTN_UP;
    if(t>=4.92&&t<5.26)p[0].keys|=DM_BTN_L;
    if(t>=6.85&&t<7.26)p[0].keys|=DM_BTN_RIGHT;
    if(t>=8.9&&t<9.41)p[0].keys|=DM_BTN_R;
    if(t>=23.4)p[0].keys|=DM_BTN_PLUS;
    face(p+1,3,t,6.14,6.64);face(p+1,0,t,6.85,7.15);
    face(p+1,3,t,9.03,9.34);face(p+1,1,t,10.62,11.16);
    double m=csUnit((t-6.)*5)*csUnit((7.14-t)*5)+csUnit((t-9.7)*6)*csUnit((10.58-t)*5);
    p[1].rx=m*sin(t*4.1);p[1].ry=m*cos(t*4.1);
    p[1].lt=csUnit((t-7.2)*3)*csUnit((7.99-t)*4);
    face(p+2,0,t,8.63,9.13);face(p+2,3,t,11.14,11.68);
    p[2].lx=csUnit((t-8.66)*4)*csUnit((10.33-t)*4)*cos(t*5.);
    p[2].ly=csUnit((t-8.66)*4)*csUnit((10.33-t)*4)*sin(t*5.);
    if(t>=11.8&&t<12.56)p[2].keys|=DM_BTN_R;
    face(p+3,0,t,11.29,11.74);face(p+4,3,t,13.05,13.5);
    face(p,2,t,14,14.23);
    p[0].editing=(t>=14.25&&t<15.9)||(t>=21.1&&t<21.87);
    p[0].row=t<14.79?0:t<15.12?1:2;
    if(t>=15.68&&t<15.9)p[0].keys|=DM_BTN_A;
    if(t>=21.71&&t<21.87)p[0].keys|=DM_BTN_B;
    int page=(t>=15.9&&t<21.1)?5:0;
    if(t>=16.47&&t<19.54){
        // Tap every control, including both exit gestures and Menu. No hold.
        double u=t-16.47;
        unsigned seq[]={DM_BTN_B,DM_BTN_A,DM_BTN_X,DM_BTN_Y,DM_BTN_L,DM_BTN_R,DM_BTN_PLUS,DM_BTN_MINUS,
            DM_BTN_LEFT,DM_BTN_UP,DM_BTN_RIGHT,DM_BTN_DOWN,DM_BTN_LS,DM_BTN_RS,DM_BTN_R|DM_BTN_L};
        p[0].keys|=seq[MIN(14,(int)(u*5))];
        if(p[0].keys==DM_BTN_L||p[0].keys==DM_BTN_R)p[0].connectHold=(p[0].keys==DM_BTN_L?-1:1)*fmod(u,.2)/.8;
        if(p[0].keys==DM_BTN_B)p[0].hold=fmod(u,.2)/.8;
        p[0].lx=.9*cos(u*4);p[0].ly=.9*sin(u*4);p[0].rx=.85*sin(u*5);p[0].ry=.85*cos(u*5);
        p[0].lt=csUnit(sin(u*4));p[0].rt=csUnit(-sin(u*4));
    }
    if(t>=20.3&&t<21.1){p[0].keys|=DM_BTN_B;p[0].hold=csUnit((t-20.3)/.8);}
    for(int i=0;i<n;i++) {
        CSPlayer *q=p+i;
        double power=fmax(fmax(hypot(q->lx,q->ly),hypot(q->rx,q->ry)),MAX(q->lt,q->rt));
        for(int j=0;j<4;j++)power=fmax(power,q->hit[j]);
        q->response=q->keys?1:csUnit(power);
    }
    [stage show:p count:n page:page time:t arrival:since start:t-23.4];
}
int main(int argc,char **argv) { @autoreleasepool {
    if(argc<2)return 2;
    if(!strcmp(argv[1],"help")) {
        if(argc<4)return 2;
        CSStage *stage=[[CSStage alloc]initWithScale:1./3.];
        for(int i=3;i<argc;i++) @autoreleasepool {
            double t=atof(argv[i]);if(!isfinite(t)||t<0||t>1000)return 2;
            [stage show:NULL count:0 page:4 time:t arrival:0 start:-1];
            NSString *name=[@(argv[2]) stringByAppendingPathComponent:[NSString stringWithFormat:@"help-%05.1f.png",t]];
            if(draw(stage,name,NO))return 1;
        }
        return 0;
    }
    if(!strcmp(argv[1],"film")||!strcmp(argv[1],"frames")) {
        BOOL video=!strcmp(argv[1],"film");
        if(!video&&argc<4)return 2;
        CSStage *stage=[[CSStage alloc]initWithScale:video?1:.3333333333];
        for(int i=video?0:3;i<(video?1452:argc);i++) @autoreleasepool {
            int f=video?i:atoi(argv[i]);
            demo(stage,f);
            NSString *name=video?nil:[@(argv[2]) stringByAppendingPathComponent:[NSString stringWithFormat:@"f%03d.png",f]];
            if(draw(stage,name,video))return 1;
        }
        return 0;
    }
    NSArray *pages=titles();
    double scale=argc>3?atof(argv[3]):2;
    if(!isfinite(scale)||scale<.2||scale>2|| (argc>2 && (atoi(argv[2])<0 || atoi(argv[2])>(int)pages.count)))return 2;
    CSStage *scene=[[CSStage alloc]initWithScale:scale];
    for(int i=1;i<=pages.count;i++) @autoreleasepool {
        if(argc>2 && atoi(argv[2]) && atoi(argv[2])!=i)continue;
        still(scene,i);
        if(draw(scene,[@(argv[1]) stringByAppendingPathComponent:[pages[i-1] stringByAppendingPathExtension:@"png"]],NO))return 1;
    }
    return 0;
}}
