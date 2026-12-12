#import <AppKit/AppKit.h>
#include <string.h>
#import <CoreGraphics/CoreGraphics.h>
#import <fcntl.h>
#import <limits.h>
#import <signal.h>
#import <unistd.h>

static volatile sig_atomic_t interrupted;

static void markInterrupted(int signalNumber)
{
    interrupted = signalNumber;
}

static NSTimeInterval uptime(void)
{
    return NSProcessInfo.processInfo.systemUptime;
}

static void pollWorkspace(void)
{
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
}

static CGSize visibleWindowSize(pid_t pid)
{
    NSArray *windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
        kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
    for (NSDictionary *window in windows) {
        if ([window[(__bridge NSString *)kCGWindowOwnerPID] intValue] != pid
            || [window[(__bridge NSString *)kCGWindowLayer] intValue] != 0) {
            continue;
        }
        NSDictionary *values = window[(__bridge NSString *)kCGWindowBounds];
        CGRect bounds;
        if (values && CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)values, &bounds)
            && bounds.size.width >= 400 && bounds.size.height >= 250) {
            return bounds.size;
        }
    }
    return CGSizeZero;
}

static BOOL verifyWindow(NSRunningApplication *app)
{
    const NSTimeInterval deadline = uptime() + 20;
    NSTimeInterval visibleSince = 0;
    while (!app.terminated && !interrupted && uptime() < deadline) {
        const CGSize size = app.finishedLaunching ? visibleWindowSize(app.processIdentifier) : CGSizeZero;
        if (CGSizeEqualToSize(size, CGSizeZero)) {
            visibleSince = 0;
        } else if (!visibleSince) {
            visibleSince = uptime();
        } else if (uptime() - visibleSince >= 4) {
            printf("PID %d had a visible %.0f × %.0f window for four seconds.\n",
                   app.processIdentifier, size.width, size.height);
            return YES;
        }
        pollWorkspace();
    }
    return NO;
}

static BOOL waitForExit(NSRunningApplication *app)
{
    const NSTimeInterval deadline = uptime() + 5;
    while (!app.terminated && uptime() < deadline) {
        pollWorkspace();
    }
    return app.terminated;
}

static BOOL closeTestApp(NSRunningApplication *app)
{
    const pid_t pid = app.processIdentifier;
    const BOOL requested = !app.terminated && [app terminate];
    if (waitForExit(app)) {
        if (requested) {
            printf("PID %d quit normally.\n", pid);
        } else {
            fprintf(stderr, "PID %d exited before it could be asked to quit.\n", pid);
        }
        return requested;
    }
    fprintf(stderr, "PID %d did not quit within five seconds. Forcing this test instance to exit.\n", pid);
    [app forceTerminate];
    if (waitForExit(app)) {
        fprintf(stderr, "PID %d has exited.\n", pid);
    } else {
        fprintf(stderr, "PID %d could not be shut down.\n", pid);
    }
    return NO;
}

static NSRunningApplication *openApplication(NSURL *url, NSURL *project, NSWorkspaceOpenConfiguration *configuration)
{
    __block NSRunningApplication *testApp = nil;
    __block NSError *launchError = nil;
    __block BOOL launchReturned = NO;
    void (^completed)(NSRunningApplication *, NSError *) = ^(NSRunningApplication *app, NSError *error) {
        dispatch_async(dispatch_get_main_queue(), ^{
            testApp = app;
            launchError = error;
            launchReturned = YES;
        });
    };
    if (project) {
        [NSWorkspace.sharedWorkspace openURLs:@[project] withApplicationAtURL:url
                                 configuration:configuration completionHandler:completed];
    } else {
        [NSWorkspace.sharedWorkspace openApplicationAtURL:url configuration:configuration completionHandler:completed];
    }
    const NSTimeInterval deadline = uptime() + 30;
    // Even after interruption, finish the launch request so we can close the returned instance.
    while (!launchReturned && uptime() < deadline) {
        pollWorkspace();
    }
    if (!testApp) {
        if (launchReturned && launchError) {
            fprintf(stderr, "Launch Services failed to open the app (%s).\n",
                    launchError.localizedDescription.UTF8String);
        } else {
            fputs("Launch Services did not return a test instance.\n", stderr);
        }
    }
    return testApp;
}

static void saveOpenDiagnostics(NSRunningApplication *app, NSURL *project, NSData *statusData)
{
    NSString *root = NSProcessInfo.processInfo.environment[@"OPENCDC_MACOS_CHECK_DIAGNOSTICS"];
    if (!root.length)
        return;
    // Each failed open owns a new directory; never overwrite an earlier run.
    NSString *directory = [root stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSError *error = nil;
    if (![NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES
        attributes:@{NSFilePosixPermissions: @0700} error:&error]) {
        fprintf(stderr, "Could not save native diagnostics: %s\n", error.localizedDescription.UTF8String);
        return;
    }
    NSDictionary *record = @{@"pid": @(app.processIdentifier), @"project": project.path,
                              @"interrupted": @(interrupted), @"terminated": @(app.terminated)};
    NSData *metadata = [NSJSONSerialization dataWithJSONObject:record options:NSJSONWritingPrettyPrinted error:NULL];
    BOOL saved = [metadata writeToFile:[directory stringByAppendingPathComponent:@"open.json"]
                            options:NSDataWritingAtomic error:NULL];
    if (statusData)
        saved &= [statusData writeToFile:[directory stringByAppendingPathComponent:@"status.json"]
                                  options:NSDataWritingAtomic error:NULL];
    // Sample only the checker-owned application, while it is still alive.
    // Failure or timeout remains a failed open, never an authorization action.
    if (!interrupted && !app.terminated) {
        NSString *logPath = [directory stringByAppendingPathComponent:@"sample.log"];
        if ([NSFileManager.defaultManager createFileAtPath:logPath contents:nil attributes:nil]) {
            NSFileHandle *log = [NSFileHandle fileHandleForWritingAtPath:logPath];
            NSTask *sample = [[NSTask alloc] init];
            sample.executableURL = [NSURL fileURLWithPath:@"/usr/bin/sample"];
            sample.arguments = @[[NSString stringWithFormat:@"%d", app.processIdentifier], @"2", @"1", @"-file",
                                 [directory stringByAppendingPathComponent:@"sample.txt"]];
            sample.standardOutput = log;
            sample.standardError = log;
            if ([sample launchAndReturnError:&error]) {
                const NSTimeInterval deadline = uptime() + 5;
                while (sample.running && !interrupted && uptime() < deadline)
                    pollWorkspace();
                if (sample.running)
                    [sample terminate];
            } else {
                fprintf(stderr, "Could not sample native wait: %s\n", error.localizedDescription.UTF8String);
            }
            [log closeFile];
        }
    }
    fprintf(stderr, "Native open diagnostics%s: %s\n", saved ? "" : " (incomplete)", directory.UTF8String);
}

static BOOL verifyProject(NSRunningApplication *app, NSURL *project, NSString *receipt, BOOL interactive)
{
    const NSTimeInterval deadline = uptime() + (interactive ? 120 : 20);
    NSTimeInterval nextStatusCheck = 0;
    NSString *previousStatus = nil;
    NSString *expected = project.path.stringByStandardizingPath.precomposedStringWithCanonicalMapping;
    while (!app.terminated && !interrupted && uptime() < deadline) {
        NSString *opened = [NSString stringWithContentsOfFile:receipt encoding:NSUTF8StringEncoding error:NULL];
        if ([opened.stringByStandardizingPath.precomposedStringWithCanonicalMapping isEqualToString:expected]) {
            printf("PID %d analyzed %s from a Launch Services file-open event.\n",
                   app.processIdentifier, project.lastPathComponent.UTF8String);
            return YES;
        }
        if (interactive && uptime() >= nextStatusCheck) {
            nextStatusCheck = uptime() + 0.25;
            NSData *data = [NSData dataWithContentsOfFile:[receipt stringByAppendingString:@".status.json"]];
            id status = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL] : nil;
            if ([status isKindOfClass:NSDictionary.class]) {
                NSString *phase = [status[@"phase"] isKindOfClass:NSString.class] ? status[@"phase"] : @"unknown";
                NSString *input = [status[@"waitingInput"] isKindOfClass:NSString.class] ? status[@"waitingInput"] : @"";
                NSString *current = [NSString stringWithFormat:@"%@\n%@", phase, input];
                if (![current isEqualToString:previousStatus]) {
                    fprintf(stderr, "Native file-open phase: %s.\n", phase.UTF8String);
                    if (input.length)
                        fprintf(stderr, "Waiting for project input: %s\n", input.UTF8String);
                    previousStatus = current;
                }
            }
        }
        pollWorkspace();
    }
    fprintf(stderr, "PID %d did not analyze %s.\n", app.processIdentifier, project.lastPathComponent.UTF8String);
    NSData *statusData = [NSData dataWithContentsOfFile:[receipt stringByAppendingString:@".status.json"]];
    id status = statusData ? [NSJSONSerialization JSONObjectWithData:statusData options:0 error:NULL] : nil;
    if ([status isKindOfClass:NSDictionary.class]) {
        id phase = status[@"phase"];
        id waiting = status[@"waitingInput"];
        if ([phase isKindOfClass:NSString.class])
            fprintf(stderr, "Last native file-open phase: %s.\n", [phase UTF8String]);
        if ([waiting isKindOfClass:NSString.class] && [waiting length])
            fprintf(stderr, "Waiting for project input: %s\n", [waiting UTF8String]);
    }
    saveOpenDiagnostics(app, project, statusData);
    return NO;
}

static int checkLaunch(NSURL *url, NSURL *coldProject, NSURL *warmProject, NSString *receipt, BOOL interactive)
{
    NSString *bundleIdentifier = [NSBundle bundleWithURL:url].bundleIdentifier;
    if (!bundleIdentifier.length) {
        fputs("The application has no bundle identifier.\n", stderr);
        return 2;
    }
    if ([NSRunningApplication runningApplicationsWithBundleIdentifier:bundleIdentifier].count) {
        fputs("An application with this bundle identifier is already running. Startup check skipped.\n", stderr);
        return 2;
    }
    if (interrupted)
        return 128 + interrupted;

    NSWorkspaceOpenConfiguration *configuration = NSWorkspaceOpenConfiguration.configuration;
    configuration.createsNewApplicationInstance = YES;
    configuration.activates = interactive;
    configuration.addsToRecentItems = NO;
    configuration.promptsUserIfNeeded = interactive;
    if (interactive) {
        fputs("Interactive native verification: OpenCDC will activate. Resolve access prompts or use Choose Project Folder manually.\n"
              "The checker never approves prompts. Each project has up to 120 seconds; Ctrl-C closes only the test instance.\n", stderr);
    }
    if (receipt)
        configuration.arguments = @[@"--project-file-open-native-test", receipt];
    NSRunningApplication *testApp = openApplication(url, coldProject, configuration);
    if (!testApp)
        return 1;

    printf("Checking startup of PID %d.\n", testApp.processIdentifier);
    fflush(stdout);
    BOOL projectsVerified = YES;
    if (receipt) {
        projectsVerified = verifyProject(testApp, coldProject, receipt, interactive);
        if (projectsVerified && !interrupted) {
            configuration.createsNewApplicationInstance = NO;
            NSRunningApplication *running = openApplication(url, warmProject, configuration);
            if (running && running.processIdentifier != testApp.processIdentifier) {
                fputs("Launch Services opened an additional instance for the second project.\n", stderr);
                if ([running.bundleURL.URLByResolvingSymlinksInPath isEqual:url.URLByResolvingSymlinksInPath])
                    closeTestApp(running);
                projectsVerified = NO;
            } else {
                projectsVerified = running && verifyProject(testApp, warmProject, receipt, interactive);
            }
        }
    }
    const BOOL visible = projectsVerified && verifyWindow(testApp);
    if (projectsVerified && !visible && !interrupted) {
        fprintf(stderr, "PID %d did not keep a visible main window for four seconds.\n",
                testApp.processIdentifier);
    }
    const BOOL closed = closeTestApp(testApp);
    if (interrupted) {
        fputs("Startup check interrupted.\n", stderr);
        return 128 + interrupted;
    }
    return visible && closed ? 0 : 1;
}

int main(int argc, const char *argv[])
{
    const BOOL interactive = argc == 6 && strcmp(argv[5], "--interactive") == 0;
    if (argc != 2 && argc != 5 && !interactive) {
        fputs("Usage: check-app-launch APP [COLD_PROJECT WARM_PROJECT RECEIPT [--interactive]]\n", stderr);
        return 2;
    }
    @autoreleasepool {
        struct sigaction action = { .sa_handler = markInterrupted };
        sigemptyset(&action.sa_mask);
        sigaction(SIGHUP, &action, NULL);
        sigaction(SIGINT, &action, NULL);
        sigaction(SIGTERM, &action, NULL);

        char tempDirectory[PATH_MAX];
        size_t length = confstr(_CS_DARWIN_USER_TEMP_DIR, tempDirectory, sizeof(tempDirectory));
        if (!length || length > sizeof(tempDirectory)) {
            fputs("Could not locate the macOS user temporary directory.\n", stderr);
            return 2;
        }
        // Retain one lock file so overlapping checks always lock the same inode.
        NSString *lockPath = [@(tempDirectory) stringByAppendingPathComponent:@"opencdc-app-launch.lock"];
        int lock = open(lockPath.fileSystemRepresentation, O_CREAT | O_EXLOCK | O_NONBLOCK | O_NOFOLLOW, 0600);
        if (lock < 0) {
            perror("Could not lock the macOS startup check");
            return 2;
        }
        NSURL *url = [NSURL fileURLWithFileSystemRepresentation:argv[1] isDirectory:YES relativeToURL:nil];
        NSURL *cold = argc >= 5 ? [NSURL fileURLWithFileSystemRepresentation:argv[2] isDirectory:NO relativeToURL:nil] : nil;
        NSURL *warm = argc >= 5 ? [NSURL fileURLWithFileSystemRepresentation:argv[3] isDirectory:NO relativeToURL:nil] : nil;
        NSString *receipt = argc >= 5 ? @(argv[4]) : nil;
        const int result = checkLaunch(url, cold, warm, receipt, interactive);
        close(lock);
        return result;
    }
}
