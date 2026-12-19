// The iOS build, the half that talks to the system: window, the layer that is drawn into, touch, pads, sound, the life of the app.
// src/main_ios.cpp is the game's half. build_ios.sh puts both together with ios/Info.plist.
#define GLES_SILENCE_DEPRECATION 1
#import <UIKit/UIKit.h>
#include <atomic>
#import <QuartzCore/QuartzCore.h>
#import <OpenGLES/EAGL.h>
#import <OpenGLES/EAGLDrawable.h>
#import <OpenGLES/ES3/gl.h>
#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#import <GameController/GameController.h>
#include <sys/utsname.h>
#include "shell.h"

static EAGLContext *context;
static CAEAGLLayer *drawn;
static AudioComponentInstance speaker;
static BOOL soundWanted, seen;                                  // the game has its sounds; the app is in front
static UIViewController *page;

// ---------------------------------------------------------------- for the game's thread
int shellContext(void) {
    context = [[EAGLContext alloc] initWithAPI:kEAGLRenderingAPIOpenGLES3];
    return context && [EAGLContext setCurrentContext:context];
}
int shellStorage(unsigned rb, int *w, int *h) {
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    if (!drawn || ![context renderbufferStorage:GL_RENDERBUFFER fromDrawable:drawn]) return 0;
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, w);
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_HEIGHT, h);
    return 1;
}
int shellPresent(unsigned rb) {
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    return [context presentRenderbuffer:GL_RENDERBUFFER];
}
int shellHeat(void) { return (int)NSProcessInfo.processInfo.thermalState; }
void shellSorry(const char *title, const char *text) {
    NSString *t = @(title), *x = @(text);
    dispatch_async(dispatch_get_main_queue(), ^{
        UIAlertController *a = [UIAlertController alertControllerWithTitle:t message:x preferredStyle:UIAlertControllerStyleAlert];
        [a addAction:[UIAlertAction actionWithTitle:@"退出" style:UIAlertActionStyleDefault handler:^(UIAlertAction *b) { exit(0); }]];
        [page presentViewController:a animated:YES completion:nil];
    });
}
void shellLeave(void) { dispatch_async(dispatch_get_main_queue(), ^{ exit(0); }); }       // the player chose to quit: iOS has no such thing, so the app just ends

// ---------------------------------------------------------------- sound
static std::atomic<int> gaps{0};
static double lastTime = -1, lastFrames = 0;
int shellSoundGaps(void) { return gaps.exchange(0); }
static OSStatus feed(void *, AudioUnitRenderActionFlags *, const AudioTimeStamp *ts, UInt32, UInt32 frames, AudioBufferList *io) {
    if (ts && (ts->mFlags & kAudioTimeStampSampleTimeValid)) {   // a piece that came too late shows as a jump in the time of the next one
        if (lastTime >= 0 && ts->mSampleTime - lastTime > lastFrames * 1.5 + 1) gaps++;
        lastTime = ts->mSampleTime; lastFrames = frames;
    }
    tavernMix((int16_t *)io->mBuffers[0].mData, (int)frames);
    return noErr;
}
static void loud(BOOL on) {                                     // main thread
    if (!on || !soundWanted || !seen) { if (speaker) AudioOutputUnitStop(speaker); lastTime = -1; return; }
    AVAudioSession *s = AVAudioSession.sharedInstance;
    if (!speaker) {
        [s setCategory:AVAudioSessionCategorySoloAmbient error:nil];        // silent when the phone is set to silent, as games are
        [s setPreferredSampleRate:48000 error:nil];
        [s setPreferredIOBufferDuration:.02 error:nil];          // more room when the whole chip is busy loading
        AudioComponentDescription d = {kAudioUnitType_Output, kAudioUnitSubType_RemoteIO, kAudioUnitManufacturer_Apple, 0, 0};
        AudioComponent c = AudioComponentFindNext(NULL, &d);
        if (!c || AudioComponentInstanceNew(c, &speaker)) { speaker = NULL; tavernNote("no sound output"); return; }
        AudioStreamBasicDescription f = {48000, kAudioFormatLinearPCM, kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked, 4, 1, 4, 2, 16, 0};
        AudioUnitSetProperty(speaker, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f, sizeof f);
        UInt32 most = 4096;                                     // with the screen off the system asks for more at a time
        AudioUnitSetProperty(speaker, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &most, sizeof most);
        AURenderCallbackStruct cb = {feed, NULL};
        AudioUnitSetProperty(speaker, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof cb);
        if (AudioUnitInitialize(speaker)) { AudioComponentInstanceDispose(speaker); speaker = NULL; tavernNote("sound output did not start"); return; }
    }
    [s setActive:YES error:nil];
    const OSStatus e = AudioOutputUnitStart(speaker);
    char t[160];
    snprintf(t, sizeof t, "sound: %.0f a second, %.1f ms at a time, %s", s.sampleRate, s.IOBufferDuration * 1000, e ? "did not start" : "on");
    tavernNote(t);
}
void shellSound(int on) { dispatch_async(dispatch_get_main_queue(), ^{ soundWanted = on; loud(on); }); }

// ---------------------------------------------------------------- pads
static void padRead(GCExtendedGamepad *q) {
    int b = 0;
    if (q.buttonA.pressed) b |= PAD_A;
    if (q.buttonB.pressed) b |= PAD_B;
    if (q.buttonX.pressed) b |= PAD_X;
    if (q.buttonY.pressed) b |= PAD_Y;
    if (q.leftShoulder.pressed) b |= PAD_L;
    if (q.rightShoulder.pressed) b |= PAD_R;
    if (q.leftTrigger.pressed) b |= PAD_ZL;
    if (q.rightTrigger.pressed) b |= PAD_ZR;
    if (q.buttonMenu.pressed) b |= PAD_PLUS;
    if (q.buttonOptions.pressed) b |= PAD_MINUS;
    if (q.leftThumbstickButton.pressed) b |= PAD_LS;
    if (q.rightThumbstickButton.pressed) b |= PAD_RS;
    if (q.dpad.left.pressed) b |= PAD_LEFT;
    if (q.dpad.right.pressed) b |= PAD_RIGHT;
    if (q.dpad.up.pressed) b |= PAD_UP;
    if (q.dpad.down.pressed) b |= PAD_DOWN;
    const float a[8] = {q.leftThumbstick.xAxis.value, -q.leftThumbstick.yAxis.value, q.rightThumbstick.xAxis.value, -q.rightThumbstick.yAxis.value, 0, 0, q.leftTrigger.value, q.rightTrigger.value};
    tavernPad(b, a);
}
static void pads(void) {
    for (GCController *c in GCController.controllers)
        if (c.extendedGamepad) c.extendedGamepad.valueChangedHandler = ^(GCExtendedGamepad *q, GCControllerElement *e) { padRead(q); };
}

// ---------------------------------------------------------------- the view drawn into
@interface OTView : UIView
@end
@implementation OTView {
    NSMutableDictionary<NSValue *, NSNumber *> *ids;           // fingers on the glass and their numbers
    int next;
}
+ (Class)layerClass { return CAEAGLLayer.class; }
- (instancetype)initWithFrame:(CGRect)f {
    if ((self = [super initWithFrame:f])) {
        CAEAGLLayer *l = (CAEAGLLayer *)self.layer;
        l.opaque = YES;
        l.drawableProperties = @{kEAGLDrawablePropertyRetainedBacking: @NO, kEAGLDrawablePropertyColorFormat: kEAGLColorFormatRGBA8};
        self.multipleTouchEnabled = YES;
        ids = [NSMutableDictionary dictionary];
        drawn = l;
    }
    return self;
}
static std::atomic<int> maxLines{1080};                     // the chosen picture quality says how many lines are worth their cost
static __weak UIView *theView;
void shellLines(int most) {
    if (maxLines.exchange(most) == most) return;
    dispatch_async(dispatch_get_main_queue(), ^{ [theView setNeedsLayout]; });
}
- (void)layoutSubviews {
    [super layoutSubviews];
    theView = self;
    const CGSize b = self.bounds.size;
    if (b.width < 1 || b.height < 1) return;
    const CGFloat most = self.window.screen ? self.window.screen.nativeScale : UIScreen.mainScreen.nativeScale;
    const int lines = maxLines;
    const CGFloat s = lines > 0 ? MIN(most, lines / b.height) : most;
    if (fabs(self.contentScaleFactor - s) > .001) self.contentScaleFactor = s;
    tavernWindow((int)lround(b.width * s), (int)lround(b.height * s));
}
- (void)fingers:(NSSet<UITouch *> *)set what:(int)what {
    const CGFloat k = self.contentScaleFactor;
    for (UITouch *t in set) {
        NSValue *key = [NSValue valueWithNonretainedObject:t];
        NSNumber *n = ids[key];
        if (!n) { if (what) continue; n = @(next++ & 0xFFFF); ids[key] = n; }
        const CGPoint p = [t locationInView:self];
        tavernTouch(what, n.intValue, (float)(p.x * k), (float)(p.y * k));
        if (what == 2) [ids removeObjectForKey:key];
    }
}
- (void)touchesBegan:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { [self fingers:t what:0]; }
- (void)touchesMoved:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { [self fingers:t what:1]; }
- (void)touchesEnded:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { [self fingers:t what:2]; }
- (void)touchesCancelled:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { [ids removeAllObjects]; tavernTouch(3, 0, 0, 0); }
@end

// ---------------------------------------------------------------- the page: the view inside the part of the screen that is safe from the camera and round corners
@interface OTPage : UIViewController
@end
@implementation OTPage {
    OTView *game;
}
- (void)loadView {
    UIView *v = [[UIView alloc] initWithFrame:CGRectZero];
    v.backgroundColor = UIColor.blackColor;
    game = [[OTView alloc] initWithFrame:CGRectZero];
    [v addSubview:game];
    self.view = v;
}
- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    const UIEdgeInsets s = self.view.safeAreaInsets;
    game.frame = CGRectInset(self.view.bounds, MAX(s.left, s.right), 0);
}
- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures { return UIRectEdgeAll; }
- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskLandscape; }
@end

@interface OTTick : NSObject
@end
@implementation OTTick
- (void)tick:(CADisplayLink *)l { tavernTick(); }
@end

static void start(void) {
    static BOOL once;
    if (once) return;
    once = YES;
    static OTTick *ticker;
    ticker = [OTTick new];
    CADisplayLink *l = [CADisplayLink displayLinkWithTarget:ticker selector:@selector(tick:)];
    l.preferredFramesPerSecond = 60;                            // also on screens that could do more: the phone stays cooler
    [l addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    NSNotificationCenter *c = NSNotificationCenter.defaultCenter;
    [c addObserverForName:GCControllerDidConnectNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) { pads(); tavernNote("pad connected"); }];
    [c addObserverForName:GCControllerDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) { const float a[8] = {}; tavernPad(0, a); }];
    [c addObserverForName:AVAudioSessionInterruptionNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) {
        const BOOL began = [n.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue] == AVAudioSessionInterruptionTypeBegan;
        tavernNote(began ? "sound interrupted" : "sound may go on");
        loud(!began);
    }];
    pads();
    NSArray<NSString *> *a = NSProcessInfo.processInfo.arguments;
    NSMutableArray<NSString *> *rest = [NSMutableArray array];
    for (NSUInteger i = 1; i < a.count; i++) [rest addObject:a[i]];
    if (NSString *more = NSProcessInfo.processInfo.environment[@"TAVERN_ARGS"]) [rest addObject:more];
    struct utsname u;
    uname(&u);
    NSProcessInfo *p = NSProcessInfo.processInfo;
    NSString *about = [NSString stringWithFormat:@"%s, iOS %@, %lu cores, %llu MB", u.machine, UIDevice.currentDevice.systemVersion, (unsigned long)p.activeProcessorCount, p.physicalMemory >> 20];
    NSString *docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    for (NSString *n in @[@"tavern.pak", @"tavern.rules", @"brain.net"]) {   // half a gigabyte that is on the computer anyway stays out of the iCloud backup
        NSURL *u = [NSURL fileURLWithPath:[docs stringByAppendingPathComponent:n]];
        if ([u checkResourceIsReachableAndReturnError:nil]) [u setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
    }
    tavernStart(docs.UTF8String, NSBundle.mainBundle.bundlePath.UTF8String, [rest componentsJoinedByString:@" "].UTF8String, about.UTF8String);
}

// ---------------------------------------------------------------- the life of the app
@interface OTScene : UIResponder <UIWindowSceneDelegate>
@property(strong, nonatomic) UIWindow *window;
@end
@implementation OTScene
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)s options:(UISceneConnectionOptions *)o {
    self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
    page = [OTPage new];
    self.window.rootViewController = page;
    [self.window makeKeyAndVisible];
    start();
}
- (void)sceneDidBecomeActive:(UIScene *)s { seen = YES; tavernAway(0); loud(YES); }
- (void)sceneWillResignActive:(UIScene *)s { seen = NO; loud(NO); tavernAway(1); }
- (void)sceneDidEnterBackground:(UIScene *)s { seen = NO; tavernAway(1); }
@end

@interface OTApp : UIResponder <UIApplicationDelegate>
@end
@implementation OTApp
- (UISceneConfiguration *)application:(UIApplication *)a configurationForConnectingSceneSession:(UISceneSession *)s options:(UISceneConnectionOptions *)o {
    UISceneConfiguration *c = [[UISceneConfiguration alloc] initWithName:@"Default" sessionRole:s.role];
    c.delegateClass = OTScene.class;
    return c;
}
@end

int main(int argc, char *argv[]) {
    @autoreleasepool { return UIApplicationMain(argc, argv, nil, NSStringFromClass(OTApp.class)); }
}
