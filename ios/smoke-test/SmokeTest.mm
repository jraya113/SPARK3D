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

- (void)testTouchAndRotation {
    [self save:@"1-portrait"];
    XCUIDevice.sharedDevice.orientation = UIDeviceOrientationLandscapeLeft;
    [self save:@"2-landscape"];
    [[self at:0.5 y:0.5] tap];
    [self save:@"3-face-tapped"];
    [_app pinchWithScale:1.6 velocity:1.0];
    [self save:@"4-pinched"];
    [[self at:0.45 y:0.6] pressForDuration:0.0 thenDragToCoordinate:[self at:0.6 y:0.55]];
    [self save:@"5-turned"];
}

@end
