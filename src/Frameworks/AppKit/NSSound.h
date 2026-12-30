/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <Foundation/NSBundle.h>

NS_ASSUME_NONNULL_BEGIN


@interface NSSound : NSObject {
#ifdef __linux__
    NSString *_path, *_name;
    int _player;
    float _volume;
    BOOL _paused, _stopped;
    id _delegate;
#endif
}

+ (NSArray *)soundUnfilteredFileTypes;

+ (NSSound *)soundNamed:(NSString *)name;

- (id)initWithContentsOfFile:(NSString *)path byReference:(BOOL)byReference;
- (id)initWithContentsOfURL:(NSURL *)url byReference:(BOOL)byReference;
- (BOOL)setName:(NSString *)name;

- (BOOL)play;
- (BOOL)pause;
- (BOOL)resume;
- (BOOL)stop;

#ifdef __linux__
- (nullable NSString *)name;
- (BOOL)isPlaying;
- (float)volume;
- (void)setVolume:(float)volume;
- (nullable id)delegate;
- (void)setDelegate:(nullable id)delegate;
#endif

@end

#ifdef __linux__
@interface NSObject (NSSoundDelegate)
- (void)sound:(NSSound *)sound didFinishPlaying:(BOOL)finished;
@end

// the person's choices from Settings > Sound, in the global preferences
#define ArgonAlertSoundKey @"com.apple.sound.beep.sound"
#define ArgonAlertVolumeKey @"com.apple.sound.beep.volume"
#define ArgonEffectsKey @"com.apple.sound.uiaudio.enabled"
#define ArgonVolumeFeedbackKey @"com.apple.sound.beep.feedback"
#define ArgonStartupSoundKey @"ArgonStartupSound"
#define ArgonUsualAlert @"Nudge"

@interface NSSound (ArgonSounds)
// the names to choose from, those in ~/.local/share/sounds included
+ (NSArray *)argonAlertNames;
+ (NSString *)argonAlertName;
+ (void)argonPlayAlert;
// what the desktop itself plays: Move to Trash, Empty Trash, Screenshot, Volume, Power, Mail Sent. Silent when switched off
+ (void)argonPlayEffect:(NSString *)name;
// for a notification: a file, or one of our names or of the freedesktop sound naming specification
+ (void)argonPlayFile:(nullable NSString *)file orName:(nullable NSString *)name;
+ (BOOL)argonChoice:(NSString *)key;
@end
#endif

@interface NSBundle (NSSound)
- (NSString *)pathForSoundResource:(NSString *)sound;
@end


NS_ASSUME_NONNULL_END
