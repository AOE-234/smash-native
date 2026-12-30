// Both clients show the same small nonactivating panel in the Settings Space.
// Copying a path must not switch back to the game's full-screen Space.
#pragma once
#import <AppKit/AppKit.h>
#import "target.h"

@interface CTSetupView : NSView
@property(copy) void (^finish)(void);
@end
@implementation CTSetupView
- (BOOL)isFlipped { return YES; }
- (BOOL)mouseDownCanMoveWindow { return YES; }
- (void)drawRect:(NSRect)dirty {
    [[NSColor colorWithSRGBRed:.08 green:.09 blue:.12 alpha:1] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:self.bounds xRadius:18 yRadius:18] fill];
}
- (NSTextField *)line:(NSString *)text y:(CGFloat)y size:(CGFloat)size bold:(BOOL)bold {
    NSTextField *label=[NSTextField labelWithString:text];
    label.font=[NSFont systemFontOfSize:size weight:bold?NSFontWeightSemibold:NSFontWeightRegular];
    label.textColor=bold?NSColor.whiteColor:[NSColor colorWithWhite:.84 alpha:1];
    [label sizeToFit]; label.frameOrigin=NSMakePoint(18,y);
    [self addSubview:label];
    return label;
}
- (instancetype)init {
    if((self=[super initWithFrame:NSMakeRect(0,0,344,428)])) {
        self.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
        [self line:@"One-time Mac setup" y:17 size:22 bold:YES];
        [self line:@"System Settings › Privacy & Security" y:51 size:14 bold:NO];
        [self line:@"System & App Protection Override" y:71 size:15 bold:YES];
        [self line:@"1  Click +, then Recently Requested." y:111 size:16 bold:YES];
        [self line:@"2  Select Controller Helper." y:142 size:16 bold:YES];
        NSTextField *choice=[self line:@"3  Click Choose Apps." y:173 size:20 bold:YES];
        choice.textColor=[NSColor colorWithSRGBRed:1 green:.82 blue:.27 alpha:1];
        [self line:@"Not Override System Protections." y:200 size:16 bold:YES];
        [self line:@"4  Click Copy path below, then +." y:238 size:16 bold:YES];
        [self line:@"Press ⇧⌘G, paste, press Return, click Add." y:262 size:14 bold:NO];
        [self line:@"5  Change Ask First to Always." y:307 size:16 bold:YES];
        [self line:@"Needed even if you allowed it for today." y:331 size:14 bold:NO];
        NSButton *copy=[NSButton buttonWithTitle:@"Copy path" target:self action:@selector(copyPath:)];
        NSButton *done=[NSButton buttonWithTitle:@"Done" target:self action:@selector(done:)];
        copy.frame=NSMakeRect(13,379,160,38); done.frame=NSMakeRect(177,379,154,38);
        copy.toolTip=BT_APP;
        [self addSubview:copy]; [self addSubview:done];
    }
    return self;
}
- (void)copyPath:(NSButton *)sender {
    NSPasteboard *board=NSPasteboard.generalPasteboard;
    [board clearContents];
    sender.title=[board setString:BT_APP forType:NSPasteboardTypeString]?@"Copied":@"Try again";
}
- (void)done:(NSButton *)sender { if(_finish)_finish(); }
@end

@interface CTSetupGuide : NSObject
- (void)present:(void (^)(void))returned;
- (void)cancel;
@end
@implementation CTSetupGuide {
    NSPanel *_panel;
    void (^_returned)(void);
}
- (void)cancel {
    [NSNotificationCenter.defaultCenter removeObserver:self];
    [_panel orderOut:nil]; _panel=nil; _returned=nil;
}
- (void)back:(NSNotification *)note {
    void (^returned)(void)=_returned;
    [self cancel];
    if(returned)returned();
}
- (void)present:(void (^)(void))returned {
    [self cancel];
    _returned=[returned copy];
    CTSetupView *view=[CTSetupView new];
    _panel=[[NSPanel alloc] initWithContentRect:view.bounds styleMask:NSWindowStyleMaskNonactivatingPanel|NSWindowStyleMaskBorderless
                                      backing:NSBackingStoreBuffered defer:NO];
    _panel.contentView=view; _panel.opaque=NO; _panel.backgroundColor=NSColor.clearColor;
    _panel.hasShadow=YES; _panel.movableByWindowBackground=YES;
    _panel.hidesOnDeactivate=NO; _panel.level=NSFloatingWindowLevel;
    _panel.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary;
    NSRect frame=(NSApp.mainWindow.screen ?: NSScreen.mainScreen).visibleFrame;
    [_panel setFrameTopLeftPoint:NSMakePoint(NSMinX(frame)+12,NSMaxY(frame)-24)];
    __weak CTSetupGuide *weak=self;
    view.finish=^{
        [weak back:nil];
        [NSApp activate];
    };
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(back:) name:NSApplicationDidBecomeActiveNotification object:NSApp];
    [_panel orderFrontRegardless];
    // If the URL cannot open, the pane's full name and Done still work.
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility"]];
}
@end
