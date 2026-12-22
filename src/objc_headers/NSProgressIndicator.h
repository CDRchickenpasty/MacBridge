/*
 * NSProgressIndicator.h — minimal determinate/indeterminate progress bar.
 * Wave 3 T3 header; implementation T4 is blocked on owner signoff.
 */
#ifndef MB_OBJC_NSPROGRESSINDICATOR_H
#define MB_OBJC_NSPROGRESSINDICATOR_H

#import "NSView.h"

@interface NSProgressIndicator : NSView
- (void)setIndeterminate:(BOOL)flag;
- (BOOL)isIndeterminate;
- (void)setDoubleValue:(double)value;
- (double)doubleValue;
- (void)setMinValue:(double)value;
- (double)minValue;
- (void)setMaxValue:(double)value;
- (double)maxValue;
- (void)startAnimation:(id)sender;
- (void)stopAnimation:(id)sender;
@end

#endif /* MB_OBJC_NSPROGRESSINDICATOR_H */
