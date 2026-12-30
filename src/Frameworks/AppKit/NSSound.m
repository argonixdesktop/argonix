/* Copyright (c) 2006-2008 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSSound.h>
#import <Foundation/NSString.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSPathUtilities.h>
#import <Foundation/NSEnumerator.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSMutableDictionary.h>
#import <AppKit/NSRaise.h>

#ifdef __linux__
#import <AppKit/NSSound.h>
#import <Foundation/Foundation.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

// PipeWire's player does the work, one process for each sound: it reads all the usual kinds of files, a program that
// only beeps now and then holds no connection, and a server that hangs holds up nobody

extern char **environ;
static NSMutableDictionary *sSounds;
#define SOUNDS @"/System/Library/Sounds"

static NSArray *soundTypes(void) { return @[ @"wav", @"flac", @"oga", @"ogg", @"opus", @"mp3", @"aiff", @"aif", @"au" ]; }

static NSString *ownSounds(void)
{
    const char *data = getenv("XDG_DATA_HOME");

    return [(data && *data == '/' ? [NSString stringWithUTF8String:data] : [NSHomeDirectory() stringByAppendingPathComponent:@".local/share"])
        stringByAppendingPathComponent:@"sounds"];
}

static NSString *soundIn(NSString *folder, NSString *name)
{
    if ([name length] == 0 || [name rangeOfString:@"/"].location != NSNotFound)
        return nil;
    for (NSString *type in soundTypes()) {
        NSString *path = [folder stringByAppendingPathComponent:[name stringByAppendingPathExtension:type]];
        if (access([path fileSystemRepresentation], R_OK) == 0)
            return path;
    }
    return nil;
}

static NSString *systemSound(NSString *name) { return soundIn(ownSounds(), name) ?: soundIn(SOUNDS, name); }

static id choice(NSString *key)
{
    CFPreferencesAppSynchronize(kCFPreferencesAnyApplication);
    return [(id)CFPreferencesCopyAppValue((CFStringRef)key, kCFPreferencesAnyApplication) autorelease];
}

// as loud as the alert volume says. Heard loudness goes about with the cube, as for the volume of the output
static float alertVolume(void)
{
    id v = choice(ArgonAlertVolumeKey);
    float level = [v respondsToSelector:@selector(floatValue)] ? [v floatValue] : 1;

    return isfinite(level) ? powf(MIN(1, MAX(0, level)), 3) : 1;
}

// the process that plays, 0 when there is none
static pid_t startPlayer(NSString *path, float volume, NSString *role)
{
    const char *root = getenv("ARGON_ROOT");
    char level[48], kind[64];
    posix_spawnattr_t attr;
    sigset_t none, usual;
    pid_t pid = 0;
    int error;

    if (![path hasPrefix:@"/"] || !(volume > 0))
        return 0;
    // the player does not know this layout of /System
    if (root && ([path hasPrefix:@"/System/"] || [path hasPrefix:@"/Library/"] || [path hasPrefix:@"/Applications/"]))
        path = [[NSString stringWithUTF8String:root] stringByAppendingString:path];
    // a point whatever the language
    snprintf(level, sizeof(level), "--volume=%d.%03d", volume >= 1 ? 1 : 0, volume >= 1 ? 0 : MAX(1, (int)(volume * 1000)));
    snprintf(kind, sizeof(kind), "--media-role=%s", [role UTF8String]);
    char *argv[] = { "pw-play", (char *)[path fileSystemRepresentation], level, kind, "--latency=30ms", NULL };
    posix_spawnattr_init(&attr);
    sigemptyset(&none);
    sigemptyset(&usual);
    sigaddset(&usual, SIGTERM);
    sigaddset(&usual, SIGPIPE);
    posix_spawnattr_setsigmask(&attr, &none);
    posix_spawnattr_setsigdefault(&attr, &usual);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    error = posix_spawnp(&pid, argv[0], NULL, &attr, argv, environ);
    posix_spawnattr_destroy(&attr);
    return error == 0 ? pid : 0;
}

static void playOnce(NSString *path, float volume, NSString *role)
{
    pid_t pid = startPlayer(path, volume, role);

    if (pid > 0)
        dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{ while (waitpid(pid, NULL, 0) < 0 && errno == EINTR); });
}

static double now(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

@implementation NSSound

+ (NSArray *)soundUnfilteredFileTypes { return soundTypes(); }

+ (NSSound *)soundNamed:(NSString *)name
{
    if ([name length] == 0)
        return nil;
    @synchronized(self) {
        NSSound *sound = [sSounds objectForKey:name];
        NSString *path;

        if (sound != nil)
            return [[sound retain] autorelease];
        path = [name isAbsolutePath] ? nil : [[NSBundle mainBundle] pathForSoundResource:name] ?: systemSound(name);
        if (path == nil && [[name pathExtension] length])
            path = [[NSBundle mainBundle] pathForResource:name ofType:nil] ?: systemSound([name stringByDeletingPathExtension]);
        if (path == nil)
            return nil;
        sound = [[[NSSound alloc] initWithContentsOfFile:path byReference:YES] autorelease];
        [sound setName:name];
        return sound;
    }
}

- (id)initWithContentsOfURL:(NSURL *)url byReference:(BOOL)byReference
{
    return [self initWithContentsOfFile:[url isFileURL] ? [url path] : nil byReference:byReference];
}

- (id)initWithContentsOfFile:(NSString *)path byReference:(BOOL)byReference
{
    self = [super init];
    if (self == nil)
        return nil;
    _volume = 1;
    if (![path isAbsolutePath] && [path length])
        path = [[[NSFileManager defaultManager] currentDirectoryPath] stringByAppendingPathComponent:path];
    if ([path length] == 0 || access([path fileSystemRepresentation], R_OK) != 0) {
        [self release];
        return nil;
    }
    _path = [path copy];
    return self;
}

- (void)dealloc
{
    [_path release];
    [_name release];
    [super dealloc];
}

- (NSString *)name { return _name; }

- (BOOL)setName:(NSString *)name
{
    @synchronized([NSSound class]) {
        NSSound *other = name ? [sSounds objectForKey:name] : nil;

        if (other != nil && other != self)
            return NO;
        [[self retain] autorelease];
        if (_name)
            [sSounds removeObjectForKey:_name];
        [_name release];
        _name = [name copy];
        if (sSounds == nil)
            sSounds = [[NSMutableDictionary alloc] init];
        if (_name)
            [sSounds setObject:self forKey:_name];
    }
    return YES;
}

- (float)volume { return _volume; }
- (void)setVolume:(float)volume { _volume = isfinite(volume) ? MIN(1, MAX(0, volume)) : 1; }
- (id)delegate { return _delegate; }
- (void)setDelegate:(id)delegate { _delegate = delegate; }
- (BOOL)isPlaying { return _player > 0 && !_paused; }

// it stays until the sound has ended, whoever let go of it
- (BOOL)play
{
    pid_t pid;

    if (_player > 0)
        return NO;
    pid = startPlayer(_path, _volume, @"Music");
    if (pid <= 0)
        return NO;
    _player = pid;
    _paused = _stopped = NO;
    [self retain];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        siginfo_t info;
        // left unreaped until the number is forgotten, so that a signal never reaches a stranger
        while (waitid(P_PID, pid, &info, WEXITED | WNOWAIT) < 0 && errno == EINTR);
        dispatch_async(dispatch_get_main_queue(), ^{
            int status = 0;
            BOOL whole = !_stopped;

            _player = 0;
            _paused = NO;
            waitpid(pid, &status, 0);
            if ([_delegate respondsToSelector:@selector(sound:didFinishPlaying:)])
                [_delegate sound:self didFinishPlaying:whole && WIFEXITED(status) && WEXITSTATUS(status) == 0];
            [self release];
        });
    });
    return YES;
}

- (BOOL)pause
{
    if (_player <= 0 || _paused || kill(_player, SIGSTOP) != 0)
        return NO;
    return _paused = YES;
}

- (BOOL)resume
{
    if (_player <= 0 || !_paused || kill(_player, SIGCONT) != 0)
        return NO;
    _paused = NO;
    return YES;
}

- (BOOL)stop
{
    if (_player <= 0 || _stopped)
        return NO;
    _stopped = YES;
    kill(_player, SIGTERM);
    kill(_player, SIGCONT);
    return YES;
}

@end

@implementation NSSound (ArgonSounds)

+ (NSArray *)argonAlertNames
{
    NSMutableArray *names = [NSMutableArray array];

    for (NSString *folder in @[ SOUNDS, ownSounds() ])
        for (NSString *file in [[NSFileManager defaultManager] contentsOfDirectoryAtPath:folder error:NULL]) {
            NSString *name = [file stringByDeletingPathExtension];
            if ([soundTypes() containsObject:[[file pathExtension] lowercaseString]] && ![file hasPrefix:@"."] && ![names containsObject:name])
                [names addObject:name];
        }
    [names sortUsingSelector:@selector(caseInsensitiveCompare:)];
    return names;
}

+ (NSString *)argonAlertName
{
    id name = choice(ArgonAlertSoundKey);

    return [name isKindOfClass:[NSString class]] && systemSound(name) ? name : ArgonUsualAlert;
}

// a held key beeps on, but not faster than one can hear
+ (void)argonPlayAlert
{
    static double last;

    if (now() - last < .15)
        return;
    last = now();
    playOnce(systemSound([self argonAlertName]), alertVolume(), @"Notification");
}

+ (BOOL)argonChoice:(NSString *)key
{
    id v = choice(key);

    return [v respondsToSelector:@selector(boolValue)] ? [v boolValue] : YES;
}

+ (void)argonPlayEffect:(NSString *)name
{
    if ([self argonChoice:ArgonEffectsKey])
        playOnce(soundIn(SOUNDS @"/Effects", name), alertVolume(), @"Notification");
}

+ (void)argonPlayFile:(NSString *)file orName:(NSString *)name
{
    static NSDictionary *known;
    NSString *path = nil, *part;

    if ([file hasPrefix:@"file:"])
        file = [[NSURL URLWithString:file] path];
    if ([file hasPrefix:@"/"] && access([file fileSystemRepresentation], R_OK) == 0)
        path = file;
    else if ([name length] == 0)
        return;
    // the first words of the names in the freedesktop specification
    if (known == nil)
        known = [@{ @"message-new-email": @"Mail Received", @"message-sent-email": @"Mail Sent", @"alarm": @"Reminder", @"appointment": @"Reminder",
                    @"trash-empty": @"Empty Trash", @"camera-shutter": @"Screenshot", @"screen-capture": @"Screenshot", @"audio-volume": @"Volume",
                    @"power-plug": @"Power", @"power-unplug": @"Power", @"bell": @"", @"dialog-error": @"", @"dialog-warning": @"" } copy];
    for (part = name; path == nil && [part length];) {
        NSString *ours = [known objectForKey:part];
        NSRange dash;

        if (ours != nil) {
            path = [ours length] ? soundIn(SOUNDS @"/Effects", ours) : systemSound([self argonAlertName]);
            break;
        }
        dash = [part rangeOfString:@"-" options:NSBackwardsSearch];
        if (dash.location == NSNotFound)
            break;
        part = [part substringToIndex:dash.location];
    }
    playOnce(path ?: systemSound(name) ?: soundIn(SOUNDS @"/Effects", @"Notification"), alertVolume(), @"Notification");
}

@end
#else
static NSMutableDictionary* sSounds = nil;

@implementation NSSound

+(NSArray *)soundUnfilteredFileTypes {
// _soundUnfilteredFileTypes is implemented in a category in the platform 
   if([self respondsToSelector:@selector(_soundUnfilteredFileTypes)])
    return [self performSelector:@selector(_soundUnfilteredFileTypes)];
   
   return nil;
}

+(NSSound *)soundNamed:(NSString *)name {
	
	if (sSounds == nil) {
		sSounds = [[NSMutableDictionary dictionaryWithCapacity: 10] retain];
	}
	
	NSSound* sound = [sSounds objectForKey: name];
	if (sound == nil) {
		@synchronized(sSounds) {
			// Look for the sound in the bundle
			// FIXME: We really have to search in other places too, like the docs say

			NSArray *types = [NSSound soundUnfilteredFileTypes];
			NSString *type;
			NSEnumerator *enumerator = [types objectEnumerator];
			while ((sound == nil) && (type = [enumerator nextObject]))
			{
				if ([[NSBundle mainBundle] pathForResource:name ofType:type]) {
					sound =  [[[NSSound alloc] initWithContentsOfFile:[[NSBundle mainBundle] pathForResource:name ofType:type] byReference:NO] autorelease];
					// Store it for quick access if asked again
					[sSounds setObject: sound forKey: name];
				}
			}	
		}
	}
	return sound;
}
-(id)initWithContentsOfURL:(NSURL *)url byReference:(BOOL)byReference {
    self = [super init];
    return self;
}

- (id)initWithContentsOfFile:(NSString *)path byReference:(BOOL)byReference {
    self = [super init];
   return self;
}

-(BOOL)setName:(NSString *)name {
   NSUnimplementedMethod();
   return NO;
}

-(BOOL)play {
   NSUnimplementedMethod();
   return NO;
}

-(BOOL)pause {
   NSUnimplementedMethod();
   return NO;
}

-(BOOL)resume {
   NSUnimplementedMethod();
   return NO;
}

-(BOOL)stop {
   NSUnimplementedMethod();
   return NO;
}

@end

#endif

@implementation NSBundle(NSSound)

-(NSString *)pathForSoundResource:(NSString *)name {
   NSArray *types=[NSSound soundUnfilteredFileTypes];
   NSInteger      i,count=[types count];

   for(i=0;i<count;i++){
    NSString *type=[types objectAtIndex:i];
    NSString *path=[self pathForResource:name ofType:type];

    if(path!=nil)
     return path;
   }

   return nil;
}

@end

