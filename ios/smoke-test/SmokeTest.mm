// Uses SPARK3D on a simulated iPad the way a person would, and saves a picture after each step.
// The pictures are for people to look at. The test itself only fails when the app stops.
#import <XCTest/XCTest.h>

@interface SmokeTest : XCTestCase
@end

@implementation SmokeTest {
    XCUIApplication* _app;
}

- (void)setUp {
    self.continueAfterFailure = NO;
    _app = [[XCUIApplication alloc] initWithBundleIdentifier:@"org.spark3d.app"];
    _app.launchEnvironment = @{@"QT_LOGGING_RULES": @"qt.qpa.input.events=true;qt.quick.handler*=true;qt.quick.touch*=true;qt.quick.pointer*=true;qt.pointer*=true"};
    [_app launch];
    [NSThread sleepForTimeInterval:15];
}

- (void)save:(NSString*)name {
    [NSThread sleepForTimeInterval:2];
    XCTAssertEqual(_app.state, XCUIApplicationStateRunningForeground, @"SPARK3D stopped before %@", name);
    // A simulated iPad shares the Mac's /tmp.
    NSString* folder = @"/tmp/spark3d-smoke-test";
    [NSFileManager.defaultManager createDirectoryAtPath:folder
                            withIntermediateDirectories:YES
                                             attributes:nil
                                                  error:nil];
    NSString* file = [folder stringByAppendingPathComponent:[name stringByAppendingString:@".png"]];
    XCTAssertTrue([XCUIScreen.mainScreen.screenshot.PNGRepresentation writeToFile:file atomically:YES]);
}

- (XCUICoordinate*)at:(CGFloat)x y:(CGFloat)y {
    return [_app coordinateWithNormalizedOffset:CGVectorMake(x, y)];
}

/// A point given by its distance from the top right corner, where the panel buttons are.
- (XCUICoordinate*)fromTopRight:(CGFloat)left y:(CGFloat)down {
    return [[self at:1.0 y:0.0] coordinateWithOffset:CGVectorMake(-left, down)];
}

- (void)testTouchAndRotation {
    [self save:@"1-portrait"];
    XCUIDevice.sharedDevice.orientation = UIDeviceOrientationLandscapeLeft;
    [self save:@"2-landscape"];
    // Before anything is selected, because the arrow on a selected face takes touches too.
    NSLog(@"PINCH1 %f x %f", _app.frame.size.width, _app.frame.size.height);
    [_app pinchWithScale:1.6 velocity:1.0];
    NSLog(@"PINCH2");
    [self save:@"3-first-pinch"];
    NSLog(@"PINCH3");
    [_app pinchWithScale:4.0 velocity:4.0];
    NSLog(@"PINCH4");
    [self save:@"3-pinched"];
    [[self at:0.5 y:0.5] tap];
    [self save:@"4-face-tapped"];
    [[self at:0.45 y:0.6] pressForDuration:0.0 thenDragToCoordinate:[self at:0.6 y:0.55]];
    [self save:@"5-turned"];
    [[self fromTopRight:167.0 y:64.0] tap];
    [self save:@"6-history"];
    [[self fromTopRight:47.0 y:64.0] tap];
    [self save:@"7-desktop"];
}

@end
