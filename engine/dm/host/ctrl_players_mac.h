// The stage hosts a bottom-up Core Animation tree in a full-bleed, 16:9 view.
// It borrows the guide's announcements, dots and page actions for accessibility.
#pragma once
#import "ctrl_stage_mac.h"
#import "ctrl_guide_mac.h"

enum { GV_CONTROLS=200, GV_CONNECT, GV_DETAILS, GV_SETUP };
static int playerModels(const ctrl_guide *g,CSPlayer out[8],const void **owners) {
    int n=0; unsigned occupied=0;
    for (int p=1;p<=8;p++) {
        const cg_met *m=NULL;
        for(int j=0;j<CG_MET;j++) if(g->met[j].here && g->met[j].pad.player==p) {m=&g->met[j];break;}
        if(!m && !(g->lost & (1u<<(p-1))))continue;
        if(!m) { occupied|=1u<<(p-1);out[n++]=(CSPlayer){.kind=g->missing[p-1],.seat=p,.age=2,.lost=YES};continue;}
        occupied|=1u<<(p-1);
        const cg_pad *d=&m->pad;
        CSPlayer v={.kind=d->kind,.seat=p,.keys=d->held,
            .age=m->state==CG_NEW?-1:g->now-m->joined,.lt=d->lt,.rt=d->rt,
            .lx=d->axes[0]/32767.,.ly=-d->axes[1]/32767.,.rx=d->axes[2]/32767.,.ry=-d->axes[3]/32767.,
            .response=d->held?1:csUnit(1-(g->now-m->activity)/.19),
            .hold=m->done?csUnit((g->now-m->done)/.8):0,
        };
        for(int j=0;j<4;j++) if(m->hit[j]) v.hit[j]=csUnit(1-(g->now-m->hit[j])/.19);
        owners[n]=m->who; out[n++]=v;
    }
    for(int j=0;j<CG_MET && n<8;j++) {
        const cg_met *m=&g->met[j]; if(!m->here || m->pad.player) continue;
        int slot=__builtin_ctz(~occupied); occupied|=1u<<slot;
        owners[n]=m->who; out[n++]=(CSPlayer){.kind=m->pad.kind,.seat=slot+1,.age=-1};
    }
    for(int j=0;j<g->radio.count && n<8;j++) {
        int slot=__builtin_ctz(~occupied); occupied|=1u<<slot;
        out[n++]=(CSPlayer){.kind=g->radio.pending[j],.seat=slot+1,.age=-1,.connecting=YES};
    }
    return n;
}
@interface PlayerCanvas : NSView @end
@implementation PlayerCanvas
- (NSView *)hitTest:(NSPoint)p { (void)p; return nil; }
@end
@interface PlayerCard : GuideCard
@property(nonatomic,strong) CSStage *stage;
@property(nonatomic,strong) PlayerCanvas *canvas;
- (void)refresh;
@end
@implementation PlayerCard {
    int _n; CSPlayer _players[8]; const void *_owners[8];
    NSString *_announced;
}
- (void)layout {
    [super layout];
    if(!_stage)return;
    [CATransaction begin]; [CATransaction setDisableActions:YES];
    _canvas.frame=self.bounds;
    _stage.root.position=CGPointMake(NSMidX(self.bounds),NSMidY(self.bounds));
    _stage.root.affineTransform=CGAffineTransformMakeScale(NSWidth(self.bounds)/1920.,NSHeight(self.bounds)/1080.);
    [CATransaction commit];
}
- (void)refresh {
    if(!g || g->page) return;
    if(!_stage) {
        _stage=[[CSStage alloc] initWithScale:2];
        _canvas=[[PlayerCanvas alloc] initWithFrame:self.bounds]; _canvas.wantsLayer=YES;
        [_canvas.layer addSublayer:_stage.root]; [self addSubview:_canvas]; self.needsLayout=YES;
    }
    memset(_owners,0,sizeof _owners);
    _n=playerModels(g,_players,_owners);
    int page=g->mode==CG_CONNECT?CG_CONNECT:CG_LINEUP;
    const CSPlayer *shown=_players;
    if(g->mode==CG_TEST) for(int i=0;i<_n;i++) if(_owners[i]==g->owner) {shown=_players+i; page=CG_TEST;}
    _stage.radio=g->radio;
    [_stage show:shown count:page==CG_TEST?1:_n page:page time:g->now-g->began arrival:g->now-g->arrival start:g->sweep?g->now-g->sweep:-1];
}
- (void)drawRect:(NSRect)r { if(g->page)[super drawRect:r]; }
- (NSString *)spoken {
    if(g->page)return [super spoken];
    pad_kind k=self.lead;
    if(g->mode==CG_TEST) {
        cg_met const *m=NULL;
        for(int i=0;i<CG_MET;i++)if(g->met[i].here && g->met[i].who==g->owner)m=&g->met[i];
        if(m)k=m->pad.kind;
        return [NSString stringWithFormat:@"Controls.%@ Hold %s to go back.",[self plays:k],pad_spoken(k,self.letters,PG_B)];
    }
    if(g->mode==CG_CONNECT) {
        pair_display v=g->radio;
        NSMutableString *s=[NSMutableString stringWithFormat:@"Connect a controller. %@. %s: ",csStatus(v),cg_cards[v.focus]];
        if(!v.air && !v.count && !v.failed && v.state!=PAIR_FAILED && v.state!=PAIR_READY)[s appendFormat:@"%s. ",cg_hint[v.focus]];
        [s appendFormat:@"%@. Press %s for more help, %s to go back.",csInstruction(v),pad_spoken(k,self.letters,PG_A),pad_spoken(k,self.letters,PG_B)];
        if(v.setup)[s appendFormat:@" Press %s for one-time setup.",pad_spoken(k,self.letters,PG_Y)];
        return s;
    }
    NSMutableArray *ready=[NSMutableArray new]; NSMutableString *s=[NSMutableString new];
    if(!_n)[s appendString:@"Controllers. Turn on a controller."];
    for(int i=0;i<_n;i++) {
        CSPlayer p=_players[i]; NSString *kind=@(cg_name_aloud(p.kind));
        if(p.lost)[s appendFormat:@"%@ disconnected, turn back on. ",kind];
        else if(p.age<0)[s appendFormat:@"%@. %@. ",kind,p.connecting?@"Connecting":@"Press a button"];
        else [ready addObject:kind];
    }
    if(ready.count) {
        [s appendFormat:ready.count==1?@"%lu controller ready. %@.":@"%lu controllers ready. %@.",(unsigned long)ready.count,[ready componentsJoinedByString:@", "]];
        [s appendFormat:@" Press %s for controls. Press %s to connect a controller. Press %s to play.",
            pad_spoken(k,self.letters,PG_X),pad_spoken(k,self.letters,PG_Y),pad_spoken(k,self.letters,PG_A)];
    }
    if(g->air || g->radio.manual || g->radio.refresh || g->radio.failed || g->radio.state==PAIR_FAILED)
        [s appendFormat:@" %@.",csInstruction(g->radio)];
    return s;
}
- (void)opened { [self refresh]; [self noted]; [self aloud:self.spoken]; _announced=self.spoken; }
- (void)changed {
    BOOL help=g->page!=0;
    if(help!=_canvas.hidden || !_stage) {
        _canvas.hidden=help; [(BoxScrim *)self.superview place]; self.needsLayout=YES; self.needsDisplay=YES;
    }
    if(help) { _announced=nil; [super changed]; return; }
    [self refresh];
    NSString *words=self.spoken;
    BOOL notified=[self announceChanges];
    if(![_announced isEqual:words]) {
        _announced=words; if(!notified || g->mode)[self aloud:words]; NSAccessibilityPostNotification(self,NSAccessibilityLayoutChangedNotification);
    }
}
- (NSString *)spotLabel:(int)i {
    if(i>=GV_CARD && i<GV_CARD+6)return @(cg_cards[i-GV_CARD]);
    if(i==GV_DETAILS)return @"More help";
    if(i==GV_SETUP)return @"One-time setup";
    if(i==GV_CONTROLS)return @"Controls";
    if(i==GV_CONNECT)return @"Connect";
    return [super spotLabel:i];
}
- (NSRect)spotRect:(int)i {
    if(g->page)return [super spotRect:i];
    CGFloat k=NSWidth(self.bounds)/1920;
    NSRect r=NSMakeRect(0,0,1920,1080);
    if(i==GV_PLAY)r=NSMakeRect(980,850,940,230);
    else if(i==GV_SETUP)r=NSMakeRect(96,961,1740,94);
    else if(i==GV_DETAILS)r=NSMakeRect(1340,789,510,90);
    else if(i==GV_DONE)r=g->mode==CG_CONNECT?NSMakeRect(1340,880,480,80):NSMakeRect(1450,850,470,230);
    else if(i==GV_CONTROLS)r=NSMakeRect(65,872,375,155);
    else if(i==GV_CONNECT)r=NSMakeRect(450,872,424,155);
    else if(i>=GV_CARD && i<GV_CARD+6) {
        int col=i-GV_CARD; r=NSMakeRect(102+284*col+(col>=4?36:0),240,284,540);
    }
    return NSMakeRect(r.origin.x*k,r.origin.y*k,r.size.width*k,r.size.height*k);
}
- (NSArray *)accessibilityChildren {
    if(g->page)return [super accessibilityChildren];
    NSMutableArray *a=[NSMutableArray new];
    void (^add)(int)=^(int item){ GuideSpot *spot=[GuideSpot new];spot->card=self;spot->item=item;[a addObject:spot]; };
    add(-1);
    if(g->mode==CG_TEST)add(GV_DONE);
    else if(g->mode==CG_CONNECT) {
        for(int i=0;i<6;i++)add(GV_CARD+i);
        add(GV_DETAILS); add(GV_DONE); if(g->radio.setup)add(GV_SETUP);
    } else {
        BOOL live=NO, lost=NO;
        for(int i=0;i<_n;i++) { lost|=_players[i].lost; live|=!_players[i].lost && _players[i].age>=0; }
        if(live)add(GV_CONTROLS);
        if(live || lost) { add(GV_CONNECT); add(GV_PLAY); }
    }
    return a;
}
- (int)itemAt:(NSPoint)p {
    if(g->page)return [super itemAt:p];
    for(GuideSpot *s in self.accessibilityChildren)if(s->item>=0 && NSPointInRect(p,[self spotRect:s->item]))return s->item;
    return -1;
}
@end
@interface PlayerScrim : BoxScrim @end
@implementation PlayerScrim
- (void)place {
    PlayerCard *c=(PlayerCard *)self.card; if(!c)return;
    if(c->g->page) { [super place]; return; }
    CGFloat k=MIN(NSWidth(self.bounds)/1920,NSHeight(self.bounds)/1080);
    c.frame=NSMakeRect(NSMidX(self.bounds)-960*k,NSMidY(self.bounds)-540*k,1920*k,1080*k);
    c.k=k;
}
@end
static BoxScrim *players_view(NSRect bounds,const ctrl_guide *g,NSArray *symbols,int letters,void (^pick)(int)) {
    PlayerCard *c=[[PlayerCard alloc]initWithFrame:NSZeroRect]; c->g=g; c.symbols=symbols; c.letters=letters; c.picked=pick;
    c.accessibilityElement=YES;c.accessibilityRole=NSAccessibilityGroupRole;c.accessibilityLabel=@"Controllers";
    PlayerScrim *v=[[PlayerScrim alloc]initWithFrame:bounds];v.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;
    v.wantsLayer=YES;v.layer.backgroundColor=csInk().CGColor;v.card=c;[v addSubview:c];[v place];
    v.accessibilityElement=YES;v.accessibilityRole=NSAccessibilityGroupRole;v.accessibilityLabel=@"Controllers";return v;
}
