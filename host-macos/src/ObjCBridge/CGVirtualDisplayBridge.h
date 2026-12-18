#ifndef CGVirtualDisplayBridge_h
#define CGVirtualDisplayBridge_h

#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>

NS_ASSUME_NONNULL_BEGIN

@interface D2XVirtualDisplay : NSObject

@property (nonatomic, readonly) CGDirectDisplayID displayID;
@property (nonatomic, readonly) uint32_t width;
@property (nonatomic, readonly) uint32_t height;
@property (nonatomic, readonly) double refreshRate;
@property (nonatomic, readonly) BOOL hiDPI;

+ (BOOL)isAvailable;

- (nullable instancetype)initWithName:(NSString *)name
                                width:(uint32_t)width
                               height:(uint32_t)height
                          refreshRate:(double)refreshRate
                                hiDPI:(BOOL)hiDPI
                             serialNo:(uint32_t)serialNo;

- (BOOL)updateModeWidth:(uint32_t)width
                 height:(uint32_t)height
            refreshRate:(double)refreshRate
                  hiDPI:(BOOL)hiDPI;

- (void)invalidate;

@end

NS_ASSUME_NONNULL_END

#endif
