#ifndef CGVirtualDisplayBridge_h
#define CGVirtualDisplayBridge_h

#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import "XrMediaCoreBridge.h"

NS_ASSUME_NONNULL_BEGIN

@interface D2XVirtualDisplay : NSObject

@property (nonatomic, readonly) CGDirectDisplayID displayID;
@property (nonatomic, readonly) uint32_t width;
@property (nonatomic, readonly) uint32_t height;
@property (nonatomic, readonly) uint32_t logicalWidth;
@property (nonatomic, readonly) uint32_t logicalHeight;
@property (nonatomic, readonly) double refreshRate;
@property (nonatomic, readonly) uint32_t dpiPercent;
@property (nonatomic, readonly) BOOL hiDPI;

+ (BOOL)isAvailable;

- (nullable instancetype)initWithName:(NSString *)name
                                width:(uint32_t)width
                               height:(uint32_t)height
                          refreshRate:(double)refreshRate
                           dpiPercent:(uint32_t)dpiPercent
                             serialNo:(uint32_t)serialNo;

- (BOOL)updateModeWidth:(uint32_t)width
                 height:(uint32_t)height
            refreshRate:(double)refreshRate
             dpiPercent:(uint32_t)dpiPercent;

- (void)invalidate;

@end

NS_ASSUME_NONNULL_END

#endif
