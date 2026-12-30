// Pure decision code. No permission checks, process enumeration or actions.
#pragma once
#import <Foundation/Foundation.h>
#define CT_NAME @"Xbox Wireless Controller"
#import "target.h"
#define BT_EXE BT_APP @"/Contents/MacOS/BluetoothUIServer"

@interface CTNode : NSObject
@property(copy) NSString *role, *subrole, *text;
@property(copy) NSArray<CTNode *> *children;
@property BOOL enabled, checked, incomplete;
@property NSRect frame;
@property id element;
@property CTNode *primary, *cancel;
@end
@implementation CTNode
@end

static NSString *ct_normal(NSString *text) {
    if(![text isKindOfClass:NSString.class])return @"";
    NSMutableArray *words=[NSMutableArray array];
    for(NSString *word in [text componentsSeparatedByCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet])
        if(word.length)[words addObject:word];
    return [words componentsJoinedByString:@" "];
}
// Use the system's own translations as a set. Never pick a button by
// title alone or combine a heading in one language with buttons in another.
static NSArray *ct_phrases(void) {
    NSString *dir=BT_APP @"/Contents/Resources/";
    NSDictionary *local=[NSDictionary dictionaryWithContentsOfFile:[dir stringByAppendingString:@"Localizable.loctable"]];
    NSDictionary *smp=[NSDictionary dictionaryWithContentsOfFile:[dir stringByAppendingString:@"JustWorksWindowControllerSMP.loctable"]];
    NSMutableArray *result=[NSMutableArray array];
    for(NSString *lang in local) {
        NSDictionary *l=local[lang], *s=smp[lang];
        if(![l isKindOfClass:NSDictionary.class])continue;
        NSString *heading=l[@"keyPairingRequest"], *ok=l[@"kBTUIServerPairButton"], *no=l[@"kBTUIServerCancelButton"];
        if(!heading.length || !ok.length || !no.length || [ok isEqual:no])continue;
        NSMutableSet *body=[NSMutableSet set];
        if(l[@"kBTUIServerJustWorksTextField"])[body addObject:ct_normal(l[@"kBTUIServerJustWorksTextField"])];
        if([s isKindOfClass:NSDictionary.class] && s[@"100381.title"])[body addObject:ct_normal(s[@"100381.title"])];
        if([lang isEqual:@"en"])[body addObject:@"To connect to the device, click Connect to complete the connection process. To reject the connection with the device, click Cancel."];
        [result addObject:@[ct_normal(heading),ct_normal(ok),ct_normal(no),body]];
    }
    return result;
}
static BOOL ct_row(CTNode *a,CTNode *b) {
    NSRect x=a.frame,y=b.frame;
    double gap=MAX(NSMinX(x),NSMinX(y))-MIN(NSMaxX(x),NSMaxX(y));
    return a!=b && a.enabled && b.enabled && x.size.width>0 && y.size.width>0 &&
        x.size.height>0 && y.size.height>0 && gap>=0 && gap<=90 &&
        fabs(NSMidY(x)-NSMidY(y))<=MIN(x.size.height,y.size.height)*.5;
}
static NSString *ct_classify(NSString *text,NSArray *p) {
    if([text isEqual:CT_NAME])return @"name";
    if([text isEqual:p[0]])return @"heading";
    if([text isEqual:[p[0] stringByAppendingFormat:@" %@",CT_NAME]] ||
       [text isEqual:[p[0] stringByAppendingString:CT_NAME]])return @"heading+name";
    if([p[3] containsObject:text])return @"body";
    if([text isEqual:p[1]])return @"connect";
    if([text isEqual:p[2]])return @"cancel";
    return nil;
}
static CTNode *ct_choose(NSArray<CTNode *> *windows,NSString *name,BOOL apple,BOOL fresh,
                         BOOL active,BOOL connecting,double age,NSArray *phrases) {
    if(!apple || !fresh || !active || !connecting || !(age>=0 && age<60) ||
       windows.count!=1 || ![name isEqual:CT_NAME])return nil;
    CTNode *window=windows.firstObject;
    CTNode *ok=window.primary,*no=nil;
    if(![window.role isEqual:@"AXWindow"] || ![ok.role isEqual:@"AXButton"])return nil;
    NSMutableArray<CTNode *> *pending=[NSMutableArray arrayWithObject:window];
    NSMutableArray *labels=[NSMutableArray array];
    int count=0, buttons=0, boxes=0;
    BOOL row=NO;
    while(pending.count) {
        if(++count>96)return nil;
        CTNode *node=pending.lastObject; [pending removeLastObject];
        if(node.incomplete)return nil;
        if(node==window || [node.role isEqual:@"AXGroup"]) {
            if([node.children containsObject:ok]) {
                for(CTNode *other in node.children)
                    if(other!=ok && [other.role isEqual:@"AXButton"]) { no=other; row=YES; }
            }
            [pending addObjectsFromArray:node.children ?: @[]]; continue;
        }
        if(node.children.count)return nil;
        if([node.role isEqual:@"AXButton"])buttons++;
        else if([node.role isEqual:@"AXCheckBox"]) {
            if(node.checked || ++boxes>1)return nil;
        } else if([node.role isEqual:@"AXStaticText"]) {
            if(!node.text.length)return nil;
            [labels addObject:ct_normal(node.text)];
        } else if(![node.role isEqual:@"AXImage"])return nil;
    }
    // Missing AXCancelButton is normal without an Escape binding. If present
    // it must agree with the sole sibling, even when the label is right.
    if(!row || buttons!=2 || (window.cancel && window.cancel!=no) || !ct_row(ok,no))return nil;
    NSString *primary=ct_normal(ok.text),*cancel=ct_normal(no.text);
    for(NSArray *p in phrases) {
        if(![primary isEqual:p[1]] || ![cancel isEqual:p[2]])continue;
        BOOL named=NO,headed=NO,known=YES;
        for(NSString *text in labels) {
            NSString *kind=ct_classify(text,p);
            if([kind isEqual:@"name"])named=YES;
            else if([kind isEqual:@"heading"])headed=YES;
            else if([kind isEqual:@"heading+name"])named=headed=YES;
            else if(![kind isEqual:@"body"]) { known=NO; break; }
        }
        if(known && named && headed)return ok;
    }
    return nil;
}

// Only AX vocabulary and classifications go on the wire. Raw text stays
// local for exact comparisons between two consecutive complete captures.
static NSString *ct_role(NSString *value) {
    if(!value.length)return @"-";
    if(value.length>48 || ![value hasPrefix:@"AX"] ||
       [value rangeOfCharacterFromSet:NSCharacterSet.letterCharacterSet.invertedSet].location!=NSNotFound)return @"unknown";
    return value;
}
static void ct_describe(CTNode *n,CTNode *w,NSArray *phrases,NSMutableString *out,int depth) {
    if(depth>9 || out.length>12000)return;
    NSString *kind=@"-";
    if(n.text) {
        NSString *normal=ct_normal(n.text);
        kind=nil;
        for(NSArray *p in phrases)if((kind=ct_classify(normal,p)))break;
        if(!kind)kind=[NSString stringWithFormat:@"other,%lu characters",(unsigned long)n.text.length];
    }
    [out appendFormat:@"%d %@/%@ enabled=%d size=%.0fx%.0f text=%@%@%@%@%@; ",depth,
        ct_role(n.role),ct_role(n.subrole),n.enabled,n.frame.size.width,n.frame.size.height,kind,
        n==w.primary?@" default":@"",n==w.cancel?@" cancel":@"",n.checked?@" checked":@"",n.incomplete?@" incomplete":@""];
    for(CTNode *child in n.children)ct_describe(child,w,phrases,out,depth+1);
}
static NSString *ct_report(CTNode *window,NSArray *phrases) {
    NSMutableString *out=[NSMutableString string];
    if(window)ct_describe(window,window,phrases,out,0);
    return out.length?out:@"no readable tree";
}
static BOOL ct_same(CTNode *a,CTNode *b) {
    if(!a || !b || ![a.role isEqual:b.role] || ![(a.subrole ?: @"") isEqual:(b.subrole ?: @"")] ||
       ![ct_normal(a.text) isEqual:ct_normal(b.text)] || !NSEqualRects(a.frame,b.frame) ||
       a.enabled!=b.enabled || a.checked!=b.checked || a.children.count!=b.children.count ||
       (a.element && ![a.element isEqual:b.element]) || (a.cancel!=nil)!=(b.cancel!=nil))return NO;
    for(NSUInteger i=0;i<a.children.count;i++)if(!ct_same(a.children[i],b.children[i]))return NO;
    return YES;
}

typedef NS_ENUM(int,CTSample) { CTUnavailable, CTWrongOwner, CTEmpty, CTMultiple, CTPartial, CTComplete };
typedef struct { BOOL armed, previous; double badSince; char reason; } CTWatch;
// Keep observing ambiguous samples for the entire request, including late
// windows. A hard 60-second limit always wins.
static char ct_step(CTWatch *w,CTSample sample,double age,BOOL equal) {
    if(age>=60)return w->reason ?: 'T';
    if(sample==CTMultiple)return 'M';
    if(sample!=CTWrongOwner)w->badSince=0;
    if(sample!=CTComplete)w->previous=NO;
    if(sample==CTWrongOwner) {
        if(!w->badSince)w->badSince=age+1;
        if(age+1-w->badSince>=2)return 'S';
        w->reason='S'; return 0;
    }
    if(sample==CTUnavailable) { w->reason='I'; return 0; }
    if(!w->armed) {
        if(sample==CTEmpty) { w->armed=YES; w->reason='T'; return 'R'; }
        w->reason='O'; return 0;
    }
    if(sample==CTPartial)w->reason='U';
    if(sample!=CTComplete)return 0;
    w->reason='U';
    if(w->previous && equal)return '?';
    w->previous=YES; return 0;
}
