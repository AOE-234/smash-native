// The stage hosts a bottom-up Core Animation tree in a full-bleed, 16:9 view.
// It borrows the guide's announcements, dots and page actions for accessibility.
#pragma once
#import "ctrl_stage_mac.h"
#import "ctrl_guide_mac.h"

enum { GV_PLAYER=200, GV_ROW=220, GV_CONNECT=280, GV_DONE, GV_HELP, GV_DETAILS };
static NSString *const playerNamesKey = @"ControllerPlayerNames";
static NSString *const playerHistoryKey = @"ControllerRecentNames";
static NSArray *playerNames;
static NSString *playerName(int player) {
    if(!playerNames)playerNames=[NSUserDefaults.standardUserDefaults stringArrayForKey:playerNamesKey] ?: @[];
    NSArray *names = playerNames;
    return player>0 && player<=names.count ? names[player-1] : @"";
}
static void playerSetName(int player, NSString *name) {
    if (player<1 || player>8) return;
    NSUserDefaults *prefs=NSUserDefaults.standardUserDefaults;
    NSMutableArray *names=[[prefs stringArrayForKey:playerNamesKey] mutableCopy] ?: [NSMutableArray new];
    while(names.count<8) [names addObject:@""];
    names[player-1]=name ?: @"";
    playerNames=[names copy]; [prefs setObject:playerNames forKey:playerNamesKey];
    if (name.length) {
        NSMutableArray *history=[[prefs stringArrayForKey:playerHistoryKey] mutableCopy] ?: [NSMutableArray new];
        if (![history containsObject:name]) [history addObject:name];
        while (history.count>32) [history removeObjectAtIndex:0];
        [prefs setObject:history forKey:playerHistoryKey];
    }
}
static void playerCycle(int player,int by) {
    NSMutableArray *names=[NSMutableArray arrayWithObject:@""];
    [names addObjectsFromArray:[NSUserDefaults.standardUserDefaults stringArrayForKey:playerHistoryKey] ?: @[]];
    NSUInteger i=[names indexOfObject:playerName(player)];
    playerSetName(player,names[((i==NSNotFound?0:i)+names.count+by)%names.count]);
}
static int playerModels(const ctrl_guide *g,CSPlayer out[8],NSMutableArray *keep,const void **owners) {
    int n=0; unsigned occupied=0;
    for (int p=1;p<=8;p++) {
        const cg_met *m=NULL;
        for(int j=0;j<CG_MET;j++) if(g->met[j].here && g->met[j].pad.player==p) {m=&g->met[j];break;}
        if(!m && !(g->lost & (1u<<(p-1))))continue;
        if(!m) { occupied|=1u<<(p-1);out[n++]=(CSPlayer){.kind=g->missing[p-1],.seat=p,.age=2,.lost=YES};continue;}
        occupied|=1u<<(p-1);
        const cg_pad *d=&m->pad;
        NSString *name=playerName(p); [keep addObject:name];
        CSPlayer v={.kind=d->kind,.seat=p,.name=name,.keys=d->held,.row=m->row,.editing=m->edit,
            .age=m->state==CG_NEW?-1:g->now-m->joined,.waiting=m->blocked,.lt=d->lt,.rt=d->rt,
            .lx=d->axes[0]/32767.,.ly=-d->axes[1]/32767.,.rx=d->axes[2]/32767.,.ry=-d->axes[3]/32767.,
            .response=d->held?1:csUnit(1-(g->now-m->activity)/.19),
            .hold=m->done?csUnit((g->now-m->done)/.8):0,
            .connectHold=m->bumper>0?m->direction*csUnit((g->now-m->bumper)/.8):0,
            .reassign=m->top && cg_can_again(g)?csUnit(g->now-m->top):0};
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
    int _n; CSPlayer _players[8]; const void *_owners[8]; NSMutableArray *_names;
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
        _names=[NSMutableArray new];
    }
    [_names removeAllObjects]; memset(_owners,0,sizeof _owners);
    _n=playerModels(g,_players,_names,_owners);
    int page=g->mode==CG_CONNECT?15:0;
    const CSPlayer *shown=_players;
    if(g->mode==CG_TEST) for(int i=0;i<_n;i++) if(_owners[i]==g->owner) {shown=_players+i; page=5;}
    _stage.radio=g->radio;
    [_stage show:shown count:page==5?1:_n page:page time:g->now-g->began arrival:g->now-g->arrival start:g->sweep?g->now-g->sweep:-1];
}
- (void)drawRect:(NSRect)r { if(g->page)[super drawRect:r]; }
- (NSString *)turns {
    if(g->page) return [super turns];
    pad_kind k=self.lead;
    if(g->mode==CG_TEST)return @"Test any button. Hold the bottom button to finish or one shoulder button to connect a controller.";
    if(g->mode==CG_CONNECT) {
        NSArray *labels=@[@"Xbox",@"PlayStation",@"Switch Pro",@"Joy-Con",@"Switch 2 Pro",@"Joy-Con 2"];
        return [NSString stringWithFormat:@"%@. Left or right to choose. Right button for %@. Bottom button to return.",labels[g->radio.focus],g->radio.focus?@"steps":@"Mac Bluetooth settings"];
    }
    if(k==PAD_KEYBOARD)return @"Turn on a controller. Use the arrow keys for help or Return to play.";
    return [NSString stringWithFormat:@" Press %s for My player. Press %s to play.%@",pad_spoken(k,0,PG_X),pad_spoken(k,0,PG_PLUS),cg_can_again(g)?@" Hold the top button to change player order.":@""];
}
- (NSString *)spoken {
    if(g->page)return [super spoken];
    NSMutableString *s=[NSMutableString stringWithString:self.turns];
    for(int i=0;i<_n;i++) {
        CSPlayer v=_players[i];
        [s appendFormat:@" %s. ",cg_name_aloud(v.kind)];
        if(v.age<0)[s appendString:v.connecting?@"Connecting.":@"Press any button."];
        else [s appendFormat:@"Player %d %@. %@",v.seat,v.name?:@"",v.lost?@"Away.":v.editing?[self spotLabel:GV_ROW+5*i+v.row]:v.waiting?@"Waiting.":@""];
    }
    if(g->mode==CG_CONNECT && g->radio.state==PAIR_READY)[s appendFormat:@" %s connected.",cg_name_aloud(g->radio.kind)];
    if(g->radio.failed || g->radio.state==PAIR_FAILED)[s appendString:@" Click Connect in Mac Bluetooth settings or use a cable."];
    if(g->air)[s appendFormat:@" %s.",cg_no_air[g->air-1]];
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
    if(![_announced isEqual:words]) {
        _announced=words; [self aloud:words]; NSAccessibilityPostNotification(self,NSAccessibilityLayoutChangedNotification);
    }
}
- (NSString *)spotLabel:(int)i {
    if(i>=GV_CARD && i<GV_CARD+CG_WAYS && !g->page) {
        int way=i-GV_CARD;
        return [NSString stringWithFormat:@"%s. %s %@",cg_ways[way].name,cg_ways[way].aloud,
            way>=4?@"until the lights move, then let go.":way==2?@"until the light flashes, then click Connect in Mac Bluetooth settings.":@"until the lights flash."];
    }
    if(i==GV_DETAILS)return g->radio.focus?@"Open steps":@"Open Mac Bluetooth settings";
    if(i==GV_DONE)return @"Done";
    if(i==GV_HELP)return @"Controller help";
    if(i==GV_CONNECT)return @"Connect a controller";
    if(i>=GV_ROW && i<GV_ROW+40)return @[@"Name",@"Player #",@"My controller",@"Connect a controller",@"Leave"][(i-GV_ROW)%5];
    if(i>=GV_PLAYER && i<GV_PLAYER+8)return [NSString stringWithFormat:@"My player, P%d",_players[i-GV_PLAYER].seat];
    return [super spotLabel:i];
}
- (NSRect)spotRect:(int)i {
    if(g->page && i<GV_PLAYER)return [super spotRect:i];
    CGFloat k=NSWidth(self.bounds)/1920;
    NSRect r=NSMakeRect(0,0,1920,1080);
    if(i==GV_PLAY)r=NSMakeRect(980,850,940,230);
    else if(i==GV_DETAILS)r=NSMakeRect(1340,789,510,90);
    else if(i==GV_DONE)r=g->mode==CG_CONNECT?NSMakeRect(1340,880,300,100):NSMakeRect(1450,850,470,230);
    else if(i==GV_HELP||i==GV_CONNECT)r=NSMakeRect(0,850,940,230);
    else if(i>=GV_PLAYER && i<GV_ROW+40) {
        int index=i<GV_ROW?i-GV_PLAYER:(i-GV_ROW)/5;
        CSLayout l=csLayout(_n,index,NO);
        r=NSMakeRect(l.left,l.y,l.w,l.h);
        if(i>=GV_ROW) {
            int row=(i-GV_ROW)%5;
            r.origin.y+=(_n>4?(l.y?106:119):271)+row*(_n>4?52:84); r.size.height=_n>4?51:83;
        }
    } else if(i>=GV_CARD && i<GV_CARD+6) {
        int col=(int[]){3,2,0,1,5,4}[i-GV_CARD]; r=NSMakeRect(96+284*col,240,284,565);
    }
    return NSMakeRect(r.origin.x*k,r.origin.y*k,r.size.width*k,r.size.height*k);
}
- (NSArray *)accessibilityChildren {
    if(g->page)return [super accessibilityChildren];
    NSMutableArray *a=[NSMutableArray new];
    void (^add)(int)=^(int item){ GuideSpot *spot=[GuideSpot new];spot->card=self;spot->item=item;[a addObject:spot]; };
    add(-1);
    if(g->mode==CG_TEST) { add(GV_CONNECT);add(GV_DONE); }
    else {
        if(g->mode==CG_CONNECT||!_n) for(int i=0;i<6;i++) add(GV_CARD+i);
        else for(int i=0;i<_n;i++) if(_owners[i] && _players[i].age>=0) {
            if(_players[i].editing) for(int j=0;j<CG_ROWS;j++)add(GV_ROW+5*i+j);
            add(GV_PLAYER+i);
        }
        if(g->mode==CG_CONNECT)add(GV_DETAILS);
        add(g->mode==CG_CONNECT?GV_DONE:GV_PLAY); add(GV_HELP);
    }
    return a;
}
- (int)itemAt:(NSPoint)p {
    if(g->page)return [super itemAt:p];
    if(!g->mode && _n && NSPointInRect(p,[self spotRect:GV_HELP])) {
        for(int i=0;i<_n;i++)if(_owners[i] && _players[i].age>=0 && _owners[i]==g->used)return GV_PLAYER+i;
        for(int i=0;i<_n;i++)if(_owners[i] && _players[i].age>=0)return GV_PLAYER+i;
    }
    for(GuideSpot *s in self.accessibilityChildren) if(s->item>=0 && NSPointInRect(p,[self spotRect:s->item]))return s->item;
    return -1;
}
- (const void *)ownerAt:(int)i { return _owners[i]; }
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
    c.accessibilityElement=YES;c.accessibilityRole=NSAccessibilityGroupRole;c.accessibilityLabel=@"Controller guide";
    PlayerScrim *v=[[PlayerScrim alloc]initWithFrame:bounds];v.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;
    v.wantsLayer=YES;v.layer.backgroundColor=csInk().CGColor;v.card=c;[v addSubview:c];[v place];
    v.accessibilityElement=YES;v.accessibilityRole=NSAccessibilityGroupRole;v.accessibilityLabel=@"Controller guide";return v;
}
