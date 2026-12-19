#import "CGVirtualDisplayBridge.h"
#import <objc/runtime.h>
#import <math.h>
#import <unistd.h>

@interface CGVirtualDisplayMode : NSObject
- (instancetype)initWithWidth:(unsigned int)w height:(unsigned int)h refreshRate:(double)hz;
@end

@interface CGVirtualDisplaySettings : NSObject
@property (nonatomic) unsigned int hiDPI;
@property (nonatomic, copy) NSArray<CGVirtualDisplayMode *> *modes;
@end

@interface CGVirtualDisplayDescriptor : NSObject
@property (nonatomic, copy) NSString *name;
@property (nonatomic) unsigned int maxPixelsWide;
@property (nonatomic) unsigned int maxPixelsHigh;
@property (nonatomic) CGSize sizeInMillimeters;
@property (nonatomic) unsigned int productID;
@property (nonatomic) unsigned int vendorID;
@property (nonatomic) unsigned int serialNum;
@property (nonatomic, strong) dispatch_queue_t queue;
@end

@interface CGVirtualDisplay : NSObject
@property (nonatomic, readonly) CGDirectDisplayID displayID;
- (instancetype)initWithDescriptor:(CGVirtualDisplayDescriptor *)descriptor;
- (BOOL)applySettings:(CGVirtualDisplaySettings *)settings;
@end

@implementation D2XVirtualDisplay {
    id _display;
    CGDirectDisplayID _displayID;
    uint32_t _width;
    uint32_t _height;
    uint32_t _logicalWidth;
    uint32_t _logicalHeight;
    double _refreshRate;
    uint32_t _dpiPercent;
    BOOL _hiDPI;
}

+ (BOOL)isAvailable {
    return NSClassFromString(@"CGVirtualDisplay") != nil &&
           NSClassFromString(@"CGVirtualDisplayDescriptor") != nil &&
           NSClassFromString(@"CGVirtualDisplaySettings") != nil &&
           NSClassFromString(@"CGVirtualDisplayMode") != nil;
}

- (nullable instancetype)initWithName:(NSString *)name
                                width:(uint32_t)width
                               height:(uint32_t)height
                          refreshRate:(double)refreshRate
                           dpiPercent:(uint32_t)dpiPercent
                             serialNo:(uint32_t)serialNo {
    self = [super init];
    if (!self) return nil;
    if (![D2XVirtualDisplay isAvailable]) return nil;

    Class descCls = NSClassFromString(@"CGVirtualDisplayDescriptor");
    Class dispCls = NSClassFromString(@"CGVirtualDisplay");

    CGVirtualDisplayDescriptor *desc = [[descCls alloc] init];
    desc.name = name;
    // Allow up to 8K (7680x4320) 2x Retina backing framebuffers so 2560x1600 and 3840x2160
    // virtual displays support full fractional Retina HiDPI modes (125%, 150%, 175%, 200%).
    desc.maxPixelsWide = 7680;
    desc.maxPixelsHigh = 4320;
    desc.sizeInMillimeters = CGSizeMake(600.0, 340.0);
    desc.productID = 0xD201;
    desc.vendorID = 0xD200;
    desc.serialNum = serialNo;
    desc.queue = dispatch_get_main_queue();

    CGVirtualDisplay *disp = [[dispCls alloc] initWithDescriptor:desc];
    if (!disp || disp.displayID == 0) {
        return nil;
    }

    _display = disp;
    _displayID = disp.displayID;

    if (![self updateModeWidth:width height:height refreshRate:refreshRate dpiPercent:dpiPercent]) {
        _display = nil;
        _displayID = 0;
        return nil;
    }
    return self;
}

- (BOOL)activateMatchingDisplayModeForPointsWidth:(uint32_t)ptW
                                     pointsHeight:(uint32_t)ptH
                                            hiDPI:(BOOL)wantHiDPI {
    if (_displayID == 0) return NO;
    const size_t targetPxW = wantHiDPI ? (size_t)(ptW * 2u) : (size_t)ptW;
    const size_t targetPxH = wantHiDPI ? (size_t)(ptH * 2u) : (size_t)ptH;
    NSDictionary *opts = @{ (__bridge NSString *)kCGDisplayShowDuplicateLowResolutionModes : @YES };

    for (int attempt = 0; attempt < 8; ++attempt) {
        CFArrayRef modesRef = CGDisplayCopyAllDisplayModes(_displayID, (__bridge CFDictionaryRef)opts);
        if (modesRef) {
            CFIndex count = CFArrayGetCount(modesRef);
            CGDisplayModeRef exactMode = NULL;
            for (CFIndex i = 0; i < count; ++i) {
                CGDisplayModeRef m = (CGDisplayModeRef)CFArrayGetValueAtIndex(modesRef, i);
                if (!m) continue;
                if (CGDisplayModeGetWidth(m) == (size_t)ptW &&
                    CGDisplayModeGetHeight(m) == (size_t)ptH &&
                    CGDisplayModeGetPixelWidth(m) == targetPxW &&
                    CGDisplayModeGetPixelHeight(m) == targetPxH) {
                    exactMode = m;
                    break;
                }
            }
            if (exactMode != NULL) {
                CGDisplayConfigRef cfg = NULL;
                BOOL switched = NO;
                if (CGBeginDisplayConfiguration(&cfg) == kCGErrorSuccess && cfg != NULL) {
                    if (CGConfigureDisplayWithDisplayMode(cfg, _displayID, exactMode, NULL) == kCGErrorSuccess) {
                        switched = (CGCompleteDisplayConfiguration(cfg, kCGConfigureForSession) == kCGErrorSuccess);
                    } else {
                        CGCancelDisplayConfiguration(cfg);
                    }
                }
                CFRelease(modesRef);
                if (switched) return YES;
            } else {
                CFRelease(modesRef);
            }
        }
        usleep(25000);
    }
    return NO;
}

- (BOOL)updateModeWidth:(uint32_t)width
                 height:(uint32_t)height
            refreshRate:(double)refreshRate
             dpiPercent:(uint32_t)dpiPercent {
    if (!_display) return NO;
    Class setCls = NSClassFromString(@"CGVirtualDisplaySettings");
    Class modeCls = NSClassFromString(@"CGVirtualDisplayMode");

    uint32_t targetW = ((width > 0 ? width : 1920u) + 1u) & ~1u;
    uint32_t targetH = ((height > 0 ? height : 1080u) + 1u) & ~1u;
    if (targetW < 640u) targetW = 640u;
    if (targetW > 4096u) targetW = 4096u;
    if (targetH < 480u) targetH = 480u;
    if (targetH > 2560u) targetH = 2560u;

    uint32_t effDpi = (dpiPercent == 0u) ? 150u : dpiPercent;
    if (effDpi < 100u) effDpi = 100u;
    if (effDpi > 250u) effDpi = 250u;

    double hz = refreshRate > 0.0 ? refreshRate : 60.0;
    BOOL useHiDpi = (effDpi > 100u);
    uint32_t ptW = targetW;
    uint32_t ptH = targetH;

    NSMutableArray<CGVirtualDisplayMode *> *modeList = [NSMutableArray arrayWithCapacity:3];
    if (useHiDpi) {
        double scale = (double)effDpi / 100.0;
        uint32_t rawPtW = (uint32_t)llround((double)targetW / scale);
        uint32_t rawPtH = (uint32_t)llround((double)targetH / scale);
        if (rawPtW < 640u) rawPtW = 640u;
        if (rawPtW > 3840u) rawPtW = 3840u;
        if (rawPtH < 360u) rawPtH = 360u;
        if (rawPtH > 2160u) rawPtH = 2160u;
        ptW = (rawPtW + 1u) & ~1u;
        ptH = (rawPtH + 1u) & ~1u;

        // Register both the logical point size and 2x Retina backing size so macOS WindowServer
        // synthesizes the exact 2x HiDPI CGDisplayMode pair (ptW x ptH @ 2*ptW x 2*ptH).
        CGVirtualDisplayMode *mLogical = [[modeCls alloc] initWithWidth:ptW height:ptH refreshRate:hz];
        CGVirtualDisplayMode *mBacking = [[modeCls alloc] initWithWidth:(ptW * 2u) height:(ptH * 2u) refreshRate:hz];
        [modeList addObject:mLogical];
        [modeList addObject:mBacking];
    } else {
        CGVirtualDisplayMode *m1x = [[modeCls alloc] initWithWidth:ptW height:ptH refreshRate:hz];
        [modeList addObject:m1x];
    }

    CGVirtualDisplaySettings *settings = [[setCls alloc] init];
    settings.hiDPI = useHiDpi ? 1 : 0;
    settings.modes = modeList;

    BOOL ok = [(CGVirtualDisplay *)_display applySettings:settings];
    if (ok) {
        [self activateMatchingDisplayModeForPointsWidth:ptW pointsHeight:ptH hiDPI:useHiDpi];
        _width = targetW;
        _height = targetH;
        _logicalWidth = ptW;
        _logicalHeight = ptH;
        _refreshRate = hz;
        _dpiPercent = effDpi;
        _hiDPI = useHiDpi;
    }
    return ok;
}

- (void)invalidate {
    _display = nil;
    _displayID = 0;
}

- (CGDirectDisplayID)displayID { return _displayID; }
- (uint32_t)width { return _width; }
- (uint32_t)height { return _height; }
- (uint32_t)logicalWidth { return _logicalWidth; }
- (uint32_t)logicalHeight { return _logicalHeight; }
- (double)refreshRate { return _refreshRate; }
- (uint32_t)dpiPercent { return _dpiPercent; }
- (BOOL)hiDPI { return _hiDPI; }

@end
