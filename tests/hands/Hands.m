// What only real fingers on a real screen show: the system's selection, its keyboard and its sheets, and the app going away and coming back. Run by scripts/app.sh hands.
#import <XCTest/XCTest.h>

@interface Hands : XCTestCase
@end
@implementation Hands {
  XCUIApplication *_app;
}
- (void)setUp {
  self.continueAfterFailure = NO;
  NSDictionary *its = NSProcessInfo.processInfo.environment;
  _app = [XCUIApplication new];
  _app.launchEnvironment =
      @{@"READ_LIBRARY": [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString], @"READ_ADD": its[@"READ_BOOKS"], @"READ_TESTING": @"1"};
  [_app launch];
}
- (XCUIElement *)called:(NSString *)name {
  return [[_app descendantsMatchingType:XCUIElementTypeAny] matchingPredicate:[NSPredicate predicateWithFormat:@"label BEGINSWITH %@", name]].firstMatch;
}
- (void)press:(NSString *)name {
  XCUIElement *e = [self called:name];
  XCTAssert([e waitForExistenceWithTimeout:16], @"nothing is called %@", name);
  [e tap];
}
- (XCUICoordinate *)at:(CGFloat)x:(CGFloat)y {
  return [_app coordinateWithNormalizedOffset:CGVectorMake(x, y)];
}
- (void)picture:(NSString *)name {
  NSString *folder = NSProcessInfo.processInfo.environment[@"READ_PICTURES"];
  if (folder.length) [XCUIScreen.mainScreen.screenshot.PNGRepresentation writeToFile:[folder stringByAppendingFormat:@"/%@.png", name] atomically:YES];
}
- (void)opened {
  [self press:@"The Lantern Road"];
  XCTAssert([[self called:@"The Spare Room"] waitForNonExistenceWithTimeout:8]);
  sleep(1);
  [[self at:.8:.5] pressForDuration:.05 thenDragToCoordinate:[self at:.2:.5]]; // off the title, onto words
  sleep(1);
}

- (void)testAWordIsSelectedWithTheSystemsHandles {
  [self opened];
  [[self at:.5:.45] pressForDuration:.8];
  [self picture:@"1-word"];
  XCTAssert([[self called:@"Copy"] waitForExistenceWithTimeout:4]);
  [self press:@"Look Up"], sleep(8), [self picture:@"2-look-up"];
  [_app terminate];
}
// The words lie under a view of the system's, which once kept every tap on them for itself.
- (void)testEveryTapOnTheWordsCounts {
  [self opened];
  for (int i = 0; i < 3; i++) {
    [[self at:.5:.3 + .15 * i] tap];                             // the middle: the controls come, and go
    XCTAssert([[self called:@"Appearance"] waitForExistenceWithTimeout:3]);
    [[self at:.5:.4] tap];
    XCTAssert([[self called:@"Appearance"] waitForNonExistenceWithTimeout:3]);
  }
  [[self at:.5:.45] doubleTap];                                  // two are two: they come and go, and no word is selected
  sleep(1);
  XCTAssert(![self called:@"Copy"].exists && ![self called:@"Appearance"].exists);
  for (int i = 0; i < 4; i++) [[self at:.9:.45] tap];            // the side: a page each
  [[self at:.5:.5] tap];
  XCTAssert([[self called:@"Appearance"] waitForExistenceWithTimeout:3]);
  [self picture:@"13-four-pages-on"];
}
- (void)testTheSheetIsPulledDownAndTheFieldStandsOnTheKeyboard {
  [self opened];
  [[self at:.5:.5] tap];
  [self press:@"Appearance"];
  XCTAssert([[self called:@"Line spacing"] waitForExistenceWithTimeout:4]);
  sleep(1), [self picture:@"11-appearance"];
  [[self at:.62:.72] pressForDuration:.05 thenDragToCoordinate:[self at:.62:.97]]; // on its sliders
  XCTAssert([[self called:@"Line spacing"] waitForNonExistenceWithTimeout:4]);
  [self press:@"Library"];
  [self press:@"Titles, authors"];
  sleep(1), [self picture:@"12-search"];
  XCUIElement *keys = _app.keyboards.firstMatch, *field = [self called:@"Titles, authors"];
  if (keys.exists && keys.frame.size.height > 100) XCTAssertEqualWithAccuracy(CGRectGetMaxY(field.frame), CGRectGetMinY(keys.frame) - 10, 24);
}
- (void)testAHandleIsDraggedAndThePageStays {
  [self opened];
  [[self at:.5:.45] pressForDuration:.8];
  XCTAssert([[self called:@"Copy"] waitForExistenceWithTimeout:4]);
  [[self at:.582:.463] pressForDuration:.2 thenDragToCoordinate:[self at:.8:.6]];   // the one at the word's end
  sleep(1), [self picture:@"10-dragged"];
  XCTAssert([[self called:@"Copy"] waitForExistenceWithTimeout:4]);
}
- (void)testWordsAreSharedAndTranslated {
  [self opened];
  [[self at:.5:.45] pressForDuration:.8];
  [self press:@"Share"], sleep(8), [self picture:@"3-share"];
  [[self at:.5:.05] tap], sleep(1);
  [[self at:.5:.45] pressForDuration:.8];
  [self press:@"Translate"], sleep(8), [self picture:@"4-translate"];
  [_app terminate];
}
- (void)testATapBesideASelectionOnlyPutsItAway {
  [self opened];
  [[self at:.5:.45] pressForDuration:.8];
  XCTAssert([[self called:@"Copy"] waitForExistenceWithTimeout:4]);
  [[self at:.5:.8] tap];
  XCTAssert([[self called:@"Copy"] waitForNonExistenceWithTimeout:4]);
  XCTAssert(![self called:@"Contents"].exists);
  [[self at:.5:.8] tap];
  XCTAssert([[self called:@"Contents"] waitForExistenceWithTimeout:4]);
  [self picture:@"5-controls"];
}
- (void)testWordsAreTypedAndFound {
  [self press:@"Titles, authors"];
  XCTAssert([_app.keyboards.firstMatch waitForExistenceWithTimeout:8]);
  for (NSString *key in @[@"q", @"u", @"i", @"l", @"l", @"o", @"n"]) [_app.keys[key] tap];
  sleep(2), [self picture:@"6-typed"];
  XCTAssert([[self called:@"The Lantern Road"] waitForExistenceWithTimeout:8]);
}
- (void)testGoneAndBackItIsWhereItWas {
  [self opened];
  [XCUIDevice.sharedDevice pressButton:XCUIDeviceButtonHome];
  XCTAssert([_app waitForState:XCUIApplicationStateRunningBackground timeout:8] || _app.state == XCUIApplicationStateRunningBackgroundSuspended);
  sleep(4), [_app activate], sleep(1);
  [self picture:@"7-back"];
  XCTAssert(![self called:@"The Spare Room"].exists);
}
- (void)testTheSystemsPickersOpen {
  [self press:@"Add books"];
  XCTAssert([_app.navigationBars.firstMatch waitForExistenceWithTimeout:32]);
  sleep(2), [self picture:@"8-files"];
}
- (void)testACoverIsPicked {
  XCUIElement *book = [self called:@"Tide Tables"];
  XCTAssert([book waitForExistenceWithTimeout:16]);
  [book pressForDuration:.8];
  [self press:@"Details"], [self press:@"Change cover"], sleep(8), [self picture:@"9-photos"];
}

// Not a test: the prototype, used as somebody would, to be filmed (next/film.sh).
- (void)mark:(NSString *)what {
  FILE *f = fopen([NSProcessInfo.processInfo.environment[@"READ_FILM"] UTF8String], "a");
  if (f) fprintf(f, "%s %.3f\n", what.UTF8String, NSDate.date.timeIntervalSince1970), fclose(f);
}
- (void)says:(NSString *)words {                               // on its keys, as a thumb does
  XCTAssert([_app.keyboards.firstMatch waitForExistenceWithTimeout:8]);
  NSMutableDictionary<NSString *, XCUICoordinate *> *keys = [NSMutableDictionary new];
  for (NSUInteger i = 0; i < words.length; i++) {
    NSString *k = [words substringWithRange:NSMakeRange(i, 1)];
    if (keys[k]) continue;
    CGRect r = _app.keys[[k isEqual:@" "] ? @"space" : k].frame;
    keys[k] = [[_app coordinateWithNormalizedOffset:CGVectorMake(0, 0)] coordinateWithOffset:CGVectorMake(CGRectGetMidX(r), CGRectGetMidY(r))];
  }
  [self mark:@"types"];
  for (NSUInteger i = 0; i < words.length; i++) [keys[[words substringWithRange:NSMakeRange(i, 1)]] tap];
  [self mark:@"typed"];
}
- (void)testFilm {
  if (!NSProcessInfo.processInfo.environment[@"READ_FILM"]) return;
  [_app terminate];
  _app = [[XCUIApplication alloc] initWithBundleIdentifier:@"network.aza.read.next"];
  [_app launch];
  XCTAssert([[self called:@"Metamorphosis"] waitForExistenceWithTimeout:30]), sleep(4);
  [_app terminate], [_app launch], sleep(2);
  NSArray *all = @[@[@"letter", @"where she lies about the letter", @"She dared not"], @[@"bug", @"he wakes up as a bug", @"One morning"], @[@"snake", @"the snake comes down the bell rope", @"“It is a swamp"]];
  for (NSArray *one in all) {
    [self mark:[one[0] stringByAppendingString:@" from"]];
    sleep(1);
    [self press:@"A title, or what"];
    usleep(700000), [self picture:[one[0] stringByAppendingString:@"-1"]];
    [self says:one[1]];
    XCTAssert([[self called:one[2]] waitForExistenceWithTimeout:6]);
    usleep(1300000), [self picture:[one[0] stringByAppendingString:@"-2"]];
    [[self called:one[2]] tap];
    sleep(3), [self picture:[one[0] stringByAppendingString:@"-3"]];
    [self mark:[one[0] stringByAppendingString:@" to"]];
    [[self at:.5:.5] tap];
    [self press:@"Library"], sleep(2);
    if ([self called:@"Close search"].exists) [self press:@"Close search"], sleep(1);
  }
}
@end
