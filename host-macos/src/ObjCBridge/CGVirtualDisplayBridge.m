#import "CGVirtualDisplayBridge.h"
#import <objc/runtime.h>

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
    double _refreshRate;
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
                                hiDPI:(BOOL)hiDPI
                             serialNo:(uint32_t)serialNo {
    self = [super init];
    if (!self) return nil;
    if (![D2XVirtualDisplay isAvailable]) return nil;

    Class descCls = NSClassFromString(@"CGVirtualDisplayDescriptor");
    Class dispCls = NSClassFromString(@"CGVirtualDisplay");

    CGVirtualDisplayDescriptor *desc = [[descCls alloc] init];
    desc.name = name;
    desc.maxPixelsWide = 4096;
    desc.maxPixelsHigh = 2560;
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

    if (![self updateModeWidth:width height:height refreshRate:refreshRate hiDPI:hiDPI]) {
        _display = nil;
        _displayID = 0;
        return nil;
    }
    return self;
}

- (BOOL)updateModeWidth:(uint32_t)width
                 height:(uint32_t)height
            refreshRate:(double)refreshRate
                  hiDPI:(BOOL)hiDPI {
    if (!_display) return NO;
    Class setCls = NSClassFromString(@"CGVirtualDisplaySettings");
    Class modeCls = NSClassFromString(@"CGVirtualDisplayMode");

    uint32_t w = width > 0 ? width : 1920;
    uint32_t h = height > 0 ? height : 1080;
    double hz = refreshRate > 0.0 ? refreshRate : 60.0;

    CGVirtualDisplayMode *mode = [[modeCls alloc] initWithWidth:w height:h refreshRate:hz];
    CGVirtualDisplaySettings *settings = [[setCls alloc] init];
    settings.hiDPI = hiDPI ? 1 : 0;
    settings.modes = @[mode];

    BOOL ok = [(CGVirtualDisplay *)_display applySettings:settings];
    if (ok) {
        _width = w;
        _height = h;
        _refreshRate = hz;
        _hiDPI = hiDPI;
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
- (double)refreshRate { return _refreshRate; }
- (BOOL)hiDPI { return _hiDPI; }

@end
