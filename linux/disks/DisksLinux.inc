// DisksLinux.inc - Disks on Linux: argonix-disks knows the drives and changes them, this asks what to do. Part of the DisksView in main.m
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define GB 1e9

// runs argonix-disks beside the window. DONE comes back on the main thread with what it said, or why it did not work
static void ask(NSArray *args, void (^done)(NSString *said, NSString *why))
{
    NSString *root = [[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix";
    NSTask *task = [[NSTask alloc] init];
    NSPipe *out = [NSPipe pipe], *err = [NSPipe pipe];

    [task setLaunchPath:[root stringByAppendingPathComponent:@"bin/argonix-disks"]];
    [task setArguments:args];
    [task setStandardOutput:out];
    [task setStandardError:err];
    done = [done copy];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        NSString *said = nil, *why = nil;

        @try {
            [task launch];
            NSData *o = [[out fileHandleForReading] readDataToEndOfFile], *e = [[err fileHandleForReading] readDataToEndOfFile];
            [task waitUntilExit];
            said = [[NSString alloc] initWithData:o encoding:NSUTF8StringEncoding];
            if ([task terminationStatus] != 0)
                why = [[[[[NSString alloc] initWithData:e encoding:NSUTF8StringEncoding] autorelease] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]] copy];
        } @catch (NSException *e) {
            why = [[e reason] copy];
        }
        [task release];
        [pool release];
        dispatch_async(dispatch_get_main_queue(), ^{
            done(said ?: @"", why);
            [said release];
            [why release];
            [done release];
        });
    });
}

// runs a copy that takes a while. STEP hears how far it is, both blocks run on the main thread. Closing what comes back stops it
static NSFileHandle *copying(NSArray *args, void (^step)(NSString *what, double done, double all), void (^end)(int status, NSString *why))
{
    NSString *root = [[NSProcessInfo processInfo] environment][@"ARGON_ROOT"] ?: @"/usr/lib/argonix";
    NSTask *task = [[NSTask alloc] init];
    NSPipe *in = [NSPipe pipe], *out = [NSPipe pipe], *err = [NSPipe pipe];

    [task setLaunchPath:[root stringByAppendingPathComponent:@"bin/argonix-disks"]];
    [task setArguments:args];
    [task setStandardInput:in];
    [task setStandardOutput:out];
    [task setStandardError:err];
    step = [step copy];
    end = [end copy];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        NSString *why = nil;
        int status = 1;

        @try {
            NSMutableData *rest = [NSMutableData data];

            [task launch];
            for (;;) {
                NSAutoreleasePool *inner = [[NSAutoreleasePool alloc] init];
                NSData *d = [[out fileHandleForReading] availableData];
                NSUInteger length = [d length];

                [rest appendData:d];
                NSString *said = [[[NSString alloc] initWithData:rest encoding:NSUTF8StringEncoding] autorelease];
                NSArray *lines = [said componentsSeparatedByString:@"\n"];
                // the last whole line is the newest, one that is cut short waits for its end
                if ([lines count] > 1) {
                    NSArray *w = [lines[[lines count] - 2] componentsSeparatedByString:@" "];

                    [rest setData:[[lines lastObject] dataUsingEncoding:NSUTF8StringEncoding]];
                    if ([w count] == 3) {
                        NSString *what = [w[0] copy];
                        double done = [w[1] doubleValue], all = [w[2] doubleValue];

                        dispatch_async(dispatch_get_main_queue(), ^{
                            step(what, done, all);
                            [what release];
                        });
                    }
                }
                [inner release];
                if (length == 0)
                    break;
            }
            NSData *e = [[err fileHandleForReading] readDataToEndOfFile];
            [task waitUntilExit];
            status = [task terminationStatus];
            why = [[[[[NSString alloc] initWithData:e encoding:NSUTF8StringEncoding] autorelease] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]] copy];
        } @catch (NSException *e) {
            why = [[e reason] copy];
        }
        [task release];
        [pool release];
        dispatch_async(dispatch_get_main_queue(), ^{
            end(status, why ?: @"");
            [why release];
            [step release];
            [end release];
        });
    });
    return [in fileHandleForWriting];
}

static NSArray *formats(void)
{
    return @[ @[ @"btrfs", NSLocalizedString(@"btrfs, for Argonix and Linux", @"") ], @[ @"exfat", NSLocalizedString(@"exFAT, for every computer", @"") ],
              @[ @"vfat", NSLocalizedString(@"FAT32, for every computer and older devices", @"") ], @[ @"ntfs", NSLocalizedString(@"NTFS, for Windows", @"") ],
              @[ @"ext4", NSLocalizedString(@"ext4, for Linux", @"") ] ];
}

static NSString *formatName(NSString *f, BOOL encrypted)
{
    NSDictionary *names = @{ @"vfat": @"FAT32", @"exfat": @"exFAT", @"ntfs": @"NTFS", @"crypto_LUKS": NSLocalizedString(@"Encrypted", @""), @"iso9660": @"ISO 9660", @"": NSLocalizedString(@"Unformatted", @"") };
    NSString *n = names[f] ?: f;

    return encrypted && ![f isEqualToString:@"crypto_LUKS"] ? [NSString stringWithFormat:NSLocalizedString(@"%@, encrypted", @""), n] : n;
}

static NSString *typeName(NSString *guid)
{
    NSDictionary *names = @{ @"c12a7328-f81f-11d2-ba4b-00a0c93ec93b": @"EFI System", @"0fc63daf-8483-4772-8e79-3d69d8477de4": @"Linux filesystem",
        @"ebd0a0a2-b9e5-4433-87c0-68b6b72699c7": @"Basic data", @"e3c9e316-0b5c-4db8-817d-f92df00215ae": @"Microsoft reserved", @"0657fd6d-a4ab-43c4-84e5-0933c84b4f4f": @"Linux swap",
        @"de94bba4-06d1-4d40-a16a-bfd50179d6ac": @"Windows recovery", @"7c3457ef-0000-11aa-aa11-00306543ecac": @"Apple APFS", @"48465300-0000-11aa-aa11-00306543ecac": @"Apple HFS+",
        @"0x83": @"Linux", @"0x7": @"NTFS, exFAT", @"0xc": @"FAT32", @"0xb": @"FAT32", @"0xef": @"EFI System", @"0x82": @"Linux swap", @"0x5": @"Extended", @"0xf": @"Extended" };

    return names[[guid lowercaseString]] ?: [guid length] > 0 ? guid : NSLocalizedString(@"None", @"");
}

static NSString *text(NSDictionary *d, NSString *key)
{
    id v = d[key];
    return [v isKindOfClass:[NSString class]] ? v : @"";
}
static double number(NSDictionary *d, NSString *key)
{
    id v = d[key];
    return [v isKindOfClass:[NSNumber class]] ? [v doubleValue] : 0;
}

static Volume *volumeFrom(NSDictionary *j)
{
    Volume *v = [[[Volume alloc] init] autorelease];
    NSString *label = text(j, @"label"), *mount = text(j, @"mount"), *type = text(j, @"type");

    v->bsd = [text(j, @"device") copy];
    v->format = [text(j, @"format") copy];
    v->fs = [formatName(v->format, number(j, @"encrypted") != 0) copy];
    v->type = [typeName(type) copy];
    v->typeGUID = [type length] > 0 ? [type copy] : nil;
    v->uuid = [text(j, @"uuid") length] > 0 ? [text(j, @"uuid") copy] : nil;
    v->mount = [mount length] > 0 ? [mount copy] : nil;
    v->size = number(j, @"size");
    v->offset = number(j, @"offset");
    v->used = number(j, @"used");
    v->system = number(j, @"system") != 0;
    v->boot = [mount isEqualToString:@"/"];
    v->container = number(j, @"container") != 0;
    v->name = [([label length] > 0 ? label : v->boot ? @"Argonix" : [v->type isEqualToString:@"EFI System"] ? @"EFI" : v->bsd) copy];
    v->color = colorFor(v->fs, v->boot, v->name);
    return v;
}

static Disk *diskFrom(NSDictionary *j)
{
    Disk *d = [[[Disk alloc] init] autorelease];
    NSString *bus = text(j, @"bus"), *table = text(j, @"table"), *name = text(j, @"name");
    NSMutableArray *map = [NSMutableArray array];

    d->bsd = [text(j, @"device") copy];
    d->image = number(j, @"image") != 0;
    d->size = number(j, @"size");
    d->blockSize = 512;
    d->removable = number(j, @"removable") != 0;
    d->system = number(j, @"system") != 0;
    d->readonly = number(j, @"readonly") != 0;
    d->internal = !d->image && !d->removable && ![bus isEqualToString:@"usb"] && ![bus isEqualToString:@"sdio"];
    d->bus = [(d->image ? NSLocalizedString(@"Disk image", @"") : [bus isEqualToString:@"usb"] ? @"USB" : [bus isEqualToString:@"sdio"] ? NSLocalizedString(@"SD card", @"")
               : [d->bsd hasPrefix:@"nvme"] ? @"NVMe" : [d->bsd hasPrefix:@"sd"] ? @"SATA" : [d->bsd hasPrefix:@"vd"] ? @"VirtIO" : NSLocalizedString(@"Internal", @"")) copy];
    d->scheme = [([table isEqualToString:@"gpt"] ? NSLocalizedString(@"GUID Partition Map", @"") : [table isEqualToString:@"dos"] ? NSLocalizedString(@"Master Boot Record", @"") : NSLocalizedString(@"None", @"")) copy];
    d->table = [table length] > 0;
    d->name = [([name length] > 0 ? name : d->image ? [text(j, @"file") lastPathComponent] : d->bsd) copy];
    d->vols = [[NSMutableArray alloc] init];
    for (NSDictionary *v in j[@"volumes"])
        [d->vols addObject:volumeFrom(v)];
    // the free space lies between them, in the order of the drive
    [map addObjectsFromArray:d->vols];
    for (NSDictionary *f in j[@"free"]) {
        Volume *v = [[[Volume alloc] init] autorelease];

        v->empty = YES;
        v->name = [NSLocalizedString(@"Free Space", @"") copy];
        v->fs = [@"" copy];
        v->size = number(f, @"size");
        v->offset = number(f, @"offset");
        v->color = PDDark() ? 0x55555a : 0xb9b5b1;
        [map addObject:v];
    }
    [map sortUsingComparator:^NSComparisonResult(Volume *a, Volume *b) { return a->offset < b->offset ? NSOrderedAscending : a->offset > b->offset ? NSOrderedDescending : NSOrderedSame; }];
    d->map = [map retain];
    return d;
}

// the drive as a bar to choose a volume or free space from, for the Partition sheet
@interface PartitionBar : NSView {
@public
    Disk *disk;
    Volume *chosen;
    void (^changed)(void);
}
@end

@implementation PartitionBar

- (void)dealloc
{
    [disk release];
    [changed release];
    [super dealloc];
}

- (BOOL)isFlipped
{
    return YES;
}

// small ones stay wide enough to be hit
- (NSArray *)widths
{
    double w = NSWidth([self bounds]), least = 14, rest = w, sum = 0;
    NSMutableArray *a = [NSMutableArray array];

    for (Volume *v in disk->map) {
        if (v->size / MAX(disk->size, 1) * w < least)
            rest -= least;
        else
            sum += v->size;
    }
    for (Volume *v in disk->map)
        [a addObject:@(v->size / MAX(disk->size, 1) * w < least ? least : rest * v->size / MAX(sum, 1))];
    return a;
}

- (void)drawRect:(NSRect)dirty
{
    NSRect b = [self bounds];
    NSArray *widths = [self widths];
    CGFloat x = 0;

    [NSGraphicsContext saveGraphicsState];
    [[NSBezierPath bezierPathWithRoundedRect:b xRadius:8 yRadius:8] addClip];
    for (NSUInteger i = 0; i < [widths count]; i++) {
        Volume *v = disk->map[i];
        CGFloat w = [widths[i] doubleValue];
        NSRect r = NSMakeRect(x, 0, w - 1, NSHeight(b));
        NSDictionary *a = PDText(PDFont(@"Inter-SemiBold", 11), [NSColor whiteColor]), *s = PDText(PDFont(@"Inter-Regular", 10.5), PDAlpha([NSColor whiteColor], .85));

        [PDAlpha(PDFixed(v->color), v == chosen ? 1 : .55) setFill];
        NSRectFillUsingOperation(r, NSCompositeSourceOver);
        if (w > 70) {
            NSString *n = PDFitted(v->name, a, w - 14), *z = PDFitted(PDBytes(v->size), s, w - 14);
            [n drawAtPoint:NSMakePoint(x + (w - [n sizeWithAttributes:a].width) / 2, NSMidY(b) - 16) withAttributes:a];
            [z drawAtPoint:NSMakePoint(x + (w - [z sizeWithAttributes:s].width) / 2, NSMidY(b) + 1) withAttributes:s];
        }
        x += w;
    }
    [NSGraphicsContext restoreGraphicsState];
}

- (void)mouseDown:(NSEvent *)event
{
    CGFloat x = [self convertPoint:[event locationInWindow] fromView:nil].x;
    NSArray *widths = [self widths];

    for (NSUInteger i = 0; i < [widths count]; i++) {
        if ((x -= [widths[i] doubleValue]) < 0) {
            chosen = disk->map[i];
            break;
        }
    }
    [self setNeedsDisplay:YES];
    if (changed != nil)
        changed();
}

@end

static NSTextField *label(NSView *in, NSString *t, NSRect r, BOOL right)
{
    NSTextField *f = [[[NSTextField alloc] initWithFrame:r] autorelease];

    [f setEditable:NO];
    [f setSelectable:NO];
    [f setBezeled:NO];
    [f setBordered:NO];
    [f setDrawsBackground:NO];
    [f setFont:PDFont(@"Inter-Regular", 12)];
    [f setAlignment:right ? NSRightTextAlignment : NSLeftTextAlignment];
    [f setStringValue:t];
    [in addSubview:f];
    return f;
}
static NSTextField *field(NSView *in, NSString *t, NSRect r)
{
    NSTextField *f = [[[NSTextField alloc] initWithFrame:r] autorelease];

    [f setFont:PDFont(@"Inter-Regular", 12.5)];
    [f setStringValue:t];
    [in addSubview:f];
    return f;
}
static NSPopUpButton *formatMenu(NSView *in, NSString *now, NSRect r)
{
    NSPopUpButton *p = [[[NSPopUpButton alloc] initWithFrame:r pullsDown:NO] autorelease];

    for (NSArray *f in formats()) {
        [p addItemWithTitle:f[1]];
        [[p lastItem] setRepresentedObject:f[0]];
        if ([f[0] isEqualToString:now])
            [p selectItem:[p lastItem]];
    }
    [in addSubview:p];
    return p;
}
static NSString *sizeText(double n)
{
    return [NSString stringWithFormat:@"%.*f", n < 100 * GB ? 2 : 1, floor(n / GB * 100) / 100];
}

@implementation DisksView (Linux)

- (void)reload
{
    if (_loading)
        return;
    _loading = YES;
    [self retain];
    ask(@[ @"list" ], ^(NSString *said, NSString *why) {
        NSArray *j = why == nil ? [NSJSONSerialization JSONObjectWithData:[said dataUsingEncoding:NSUTF8StringEncoding] options:0 error:NULL] : nil;

        _loading = NO;
        // said once, the list is asked for again every few seconds
        if (![j isKindOfClass:[NSArray class]] && !_told && !_asking) {
            _told = YES;
            [self tell:NSLocalizedString(@"The drives could not be read", @"") text:[why length] > 0 ? why : NSLocalizedString(@"argonix-disks gave no answer.", @"")];
        }
        // while a sheet is open the drives under it stay the ones it was asked about
        if ([j isKindOfClass:[NSArray class]] && ![_seen isEqualToString:said] && !_asking) {
            [_seen release];
            _seen = [said copy];
            [self take:j];
        }
        [self release];
    });
}

- (void)take:(NSArray *)list
{
    NSString *was = [_selected isKindOfClass:[Disk class]] ? ((Disk *)_selected)->bsd : _selected != nil ? ((Volume *)_selected)->bsd : nil;
    id first = nil;

    was = [[was retain] autorelease];
    _selected = nil;
    [_rows removeAllObjects];
    [_partRows removeAllObjects];
    [_disks removeAllObjects];
    for (NSDictionary *j in list) {
        Disk *d = diskFrom(j);

        [_disks addObject:d];
        if ([d->bsd isEqualToString:was])
            _selected = d;
        for (Volume *v in d->vols) {
            // a drive without partitions has the same name as its volume, the drive was found first then
            if ([v->bsd isEqualToString:was] && _selected == nil)
                _selected = v;
            if (v->boot)
                first = v;
        }
    }
    if (_selected == nil)
        _selected = first ?: [_disks firstObject];
    [self setNeedsDisplay:YES];
}

- (void)tell:(NSString *)title text:(NSString *)why
{
    [PDSheet showInView:self icon:@"disks" title:title message:why field:nil mono:nil buttons:@[ NSLocalizedString(@"OK", @"") ] styles:@[ @"go" ] done:nil];
}

- (BOOL)busy
{
    return _busy;
}

// does something with a drive, under a sheet that stays until it is done
- (void)doing:(NSString *)what args:(NSArray *)args failed:(NSString *)failed then:(void (^)(NSString *said))then
{
    PDSheet *s = [PDSheet showInView:self icon:@"disks" title:what message:NSLocalizedString(@"This can take a while. Leave the drive connected.", @"") field:nil mono:nil buttons:@[] styles:@[] done:nil];

    _busy = YES;
    then = [then copy];
    [self retain];
    ask(args, ^(NSString *said, NSString *why) {
        _busy = NO;
        [s dismiss];
        [_seen release];
        _seen = nil;
        [self reload];
        // who puts the password window away wants nothing more said
        if (why != nil && [why rangeOfString:@"dismissed"].location == NSNotFound)
            [self tell:failed text:why];
        else if (why == nil && then != nil)
            then([said stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]]);
        [then release];
        [self release];
    });
}

- (void)mount:(Volume *)v
{
    if (!_busy)
        [self doing:[NSString stringWithFormat:NSLocalizedString(@"Mounting “%@”…", @""), v->name] args:@[ @"mount", v->bsd ]
             failed:[NSString stringWithFormat:NSLocalizedString(@"“%@” couldn’t be mounted.", @""), v->name] then:nil];
}

- (void)unmount:(Volume *)v
{
    if (!_busy && !v->system)
        [self doing:[NSString stringWithFormat:NSLocalizedString(@"Unmounting “%@”…", @""), v->name] args:@[ @"unmount", v->bsd ]
             failed:[NSString stringWithFormat:NSLocalizedString(@"“%@” couldn’t be unmounted.", @""), v->name] then:nil];
}

- (IBAction)toggleMount:(id)sender
{
    if ([_selected isKindOfClass:[Volume class]]) {
        Volume *v = _selected;
        v->mount != nil ? [self unmount:v] : [self mount:v];
    } else if (_selected != nil && !_busy) {
        Disk *d = _selected;
        [self doing:[NSString stringWithFormat:NSLocalizedString(@"Ejecting “%@”…", @""), d->name] args:@[ @"eject", d->bsd ]
             failed:[NSString stringWithFormat:NSLocalizedString(@"“%@” couldn’t be ejected.", @""), d->name] then:nil];
    }
}

// what can be done with the selection
- (BOOL)canCheck
{
    Volume *v = [_selected isKindOfClass:[Volume class]] ? _selected : nil;
    NSArray *known = @[ @"btrfs", @"ext4", @"ext3", @"ext2", @"vfat", @"exfat", @"ntfs", @"xfs", @"f2fs" ];

    return v != nil && [known containsObject:v->format] && (!v->system || [v->format isEqualToString:@"btrfs"]);
}
- (BOOL)canErase
{
    Volume *v = [_selected isKindOfClass:[Volume class]] ? _selected : nil;
    Disk *d = v != nil ? [self diskOf:v] : _selected;

    return d != nil && !d->readonly && !(v != nil ? v->system || v->container : d->system);
}
- (BOOL)canPartition
{
    Disk *d = [_selected isKindOfClass:[Volume class]] ? [self diskOf:_selected] : _selected;

    return d != nil && d->table && !d->readonly && [d->map count] > 0;
}

- (void)checked:(Volume *)v repair:(BOOL)repair
{
    NSString *name = [[v->name retain] autorelease], *device = [[v->bsd retain] autorelease];
    BOOL btrfs = [v->format isEqualToString:@"btrfs"];

    [self doing:[NSString stringWithFormat:repair ? NSLocalizedString(@"Repairing “%@”…", @"") : NSLocalizedString(@"Checking “%@”…", @""), name] args:@[ repair ? @"repair" : @"check", device ]
         failed:[NSString stringWithFormat:repair ? NSLocalizedString(@"“%@” couldn’t be repaired.", @"") : NSLocalizedString(@"“%@” couldn’t be checked.", @""), name] then:^(NSString *said) {
        if ([said isEqualToString:@"good"]) {
            [self tell:[NSString stringWithFormat:NSLocalizedString(@"“%@” appears to be OK.", @""), name]
                  text:repair ? NSLocalizedString(@"The damage was repaired.", @"") : NSLocalizedString(@"No damage was found.", @"")];
        } else if (repair || btrfs) {
            [self tell:[NSString stringWithFormat:NSLocalizedString(@"“%@” is damaged.", @""), name]
                  text:NSLocalizedString(@"Copy the files you need to another drive, then erase this one.", @"")];
        } else {
            [PDSheet showInView:self icon:@"disks" title:[NSString stringWithFormat:NSLocalizedString(@"“%@” is damaged.", @""), name]
                        message:NSLocalizedString(@"Copy files you cannot lose to another drive before you repair it, if you still can.", @"") field:nil mono:nil
                        buttons:@[ NSLocalizedString(@"Cancel", @""), NSLocalizedString(@"Repair", @"") ] styles:@[ @"", @"go" ] done:^(NSInteger i, NSString *f) {
                if (i != 1)
                    return;
                for (Disk *d in _disks) {
                    for (Volume *now in d->vols) {
                        if ([now->bsd isEqualToString:device]) {
                            [self checked:now repair:YES];
                            return;
                        }
                    }
                }
            }];
        }
    }];
}

- (IBAction)check:(id)sender
{
    if (![self taken] && [self canCheck])
        [self checked:_selected repair:NO];
}

// something is open already, or being done
- (BOOL)taken
{
    return _busy || _asking || [PDSheet openInView:self];
}

- (PDSheet *)question:(NSString *)title text:(NSString *)says form:(NSView *)form buttons:(NSArray *)buttons styles:(NSArray *)styles then:(void (^)(NSInteger button))then
{
    _asking = YES;
    return [PDSheet showInView:self icon:@"disks" title:title message:says form:form buttons:buttons styles:styles done:^(NSInteger i, NSString *f) {
        _asking = NO;
        then(i);
    }];
}

- (IBAction)erase:(id)sender
{
    Volume *v = [_selected isKindOfClass:[Volume class]] ? _selected : nil;
    Disk *d = v == nil ? _selected : nil;
    NSString *device = v != nil ? v->bsd : d != nil ? d->bsd : nil, *name = v != nil ? v->name : d != nil ? d->name : nil;
    NSView *form = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 340, d != nil ? 104 : 68)] autorelease];
    CGFloat y = NSHeight([form frame]) - 28;
    NSPopUpButton *map = nil;

    if ([self taken] || ![self canErase])
        return;
    BOOL known = v != nil && [[formats() valueForKey:@"firstObject"] containsObject:v->format];
    label(form, NSLocalizedString(@"Name:", @""), NSMakeRect(0, y + 3, 70, 18), YES);
    NSTextField *called = field(form, v != nil && ![v->name isEqualToString:v->bsd] ? v->name : NSLocalizedString(@"Untitled", @""), NSMakeRect(78, y, 262, 24));
    y -= 36;
    label(form, NSLocalizedString(@"Format:", @""), NSMakeRect(0, y + 5, 70, 18), YES);
    NSPopUpButton *format = formatMenu(form, known ? v->format : d != nil && !d->internal ? @"exfat" : @"btrfs", NSMakeRect(78, y, 262, 26));
    if (d != nil) {
        y -= 36;
        label(form, NSLocalizedString(@"Scheme:", @""), NSMakeRect(0, y + 5, 70, 18), YES);
        map = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(78, y, 262, 26) pullsDown:NO] autorelease];
        [map addItemWithTitle:NSLocalizedString(@"GUID Partition Map", @"")];
        [map addItemWithTitle:NSLocalizedString(@"Master Boot Record", @"")];
        [form addSubview:map];
    }
    NSString *says = [NSString stringWithFormat:d != nil ? NSLocalizedString(@"Everything on the whole drive (%@, %@) is deleted, with all its volumes. This cannot be undone.", @"")
                                                             : NSLocalizedString(@"Everything on this volume (%@, %@) is deleted. This cannot be undone.", @""), PDBytes(v != nil ? v->size : d->size), device];
    // Return does not erase, it takes a click
    [self question:[NSString stringWithFormat:NSLocalizedString(@"Erase “%@”?", @""), name] text:says form:form
           buttons:@[ NSLocalizedString(@"Cancel", @""), NSLocalizedString(@"Erase", @"") ] styles:@[ @"", @"danger" ] then:^(NSInteger b) {
        if (b != 1)
            return;
        NSMutableArray *args = [NSMutableArray arrayWithObjects:@"erase", device, [[format selectedItem] representedObject], [called stringValue], nil];
        if (map != nil)
            [args addObject:[map indexOfSelectedItem] == 0 ? @"gpt" : @"dos"];
        [self doing:[NSString stringWithFormat:NSLocalizedString(@"Erasing “%@”…", @""), name] args:args
             failed:[NSString stringWithFormat:NSLocalizedString(@"“%@” couldn’t be erased.", @""), name] then:nil];
    }];
}

#pragma mark images

static BOOL readable(Volume *v)
{
    return [@[ @"btrfs", @"ext4", @"ext3", @"ext2", @"vfat", @"exfat", @"ntfs", @"xfs", @"f2fs", @"udf" ] containsObject:v->format ?: @""];
}

// what an image can be made of the selection: words, what argonix-disks calls it, the device, the end of the name
- (NSArray *)imageKinds
{
    Volume *v = [_selected isKindOfClass:[Volume class]] ? _selected : nil;
    Disk *d = v != nil ? [self diskOf:v] : _selected;
    NSMutableArray *kinds = [NSMutableArray array];
    Volume *files = v;

    if (d == nil)
        return kinds;
    if (v == nil) {
        for (Volume *each in d->vols) {
            if ([each->format isEqualToString:@"iso9660"]) {
                [kinds addObject:@[ NSLocalizedString(@"The disc that is on it (.iso)", @""), @"disc", d->bsd, @"iso", NSLocalizedString(@"An exact copy of the disc. A drive it is restored to starts a computer if this one does.", @"") ]];
                break;
            }
            files = [d->vols count] == 1 ? each : nil;
        }
    }
    if ([kinds count] == 0 && files != nil && !files->system && (readable(files) || [files->format isEqualToString:@"iso9660"]))
        [kinds addObject:@[ NSLocalizedString(@"Its files as a disc (.iso)", @""), @"files", files->bsd, @"iso", NSLocalizedString(@"Every computer can open it, and it takes only the room its files need.", @"") ]];
    if (!(v != nil ? v->system || v->container : d->system))
        [kinds addObject:@[ NSLocalizedString(@"Exact copy (.img)", @""), @"exact", v != nil ? v->bsd : d->bsd, @"img", NSLocalizedString(@"All of it, to restore later to a drive that is at least as large.", @"") ]];
    return kinds;
}

- (BOOL)canImage { return [[self imageKinds] count] > 0; }

- (BOOL)canRestore
{
    Volume *v = [_selected isKindOfClass:[Volume class]] ? _selected : nil;
    Disk *d = v != nil ? [self diskOf:v] : _selected;

    return d != nil && !d->readonly && !d->image && (!d->system || (v != nil && !v->system && !v->container));
}

static NSString *timeLeft(double seconds)
{
    if (seconds < 60)
        return NSLocalizedString(@"less than a minute left", @"");
    if (seconds < 90)
        return NSLocalizedString(@"about a minute left", @"");
    return seconds < 5400 ? [NSString stringWithFormat:NSLocalizedString(@"about %d minutes left", @""), (int)round(seconds / 60)] : [NSString stringWithFormat:NSLocalizedString(@"about %d hours left", @""), (int)round(seconds / 3600)];
}

// a copy under a sheet that says how far it is and can stop it
- (void)copying:(NSString *)title args:(NSArray *)args failed:(NSString *)failed stopped:(NSString *)stopped then:(void (^)(void))then
{
    __block BOOL stop = NO;
    __block NSFileHandle *in = nil;
    __block NSTimeInterval began = 0;
    PDSheet *s = [PDSheet showInView:self icon:@"disks" title:title message:NSLocalizedString(@"Getting ready…", @"") field:nil mono:nil buttons:@[ NSLocalizedString(@"Cancel", @"") ] styles:@[ @"" ] done:^(NSInteger i, NSString *f) {
        stop = YES;
        // it ends when nobody holds this any more
        [in closeFile];
    }];

    _busy = YES;
    [s retain];
    [self retain];
    then = [then copy];
    in = [copying(args, ^(NSString *what, double done, double all) {
        NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
        double part = all > 0 ? done / all : 0;
        NSString *does = [what isEqualToString:@"write"] ? NSLocalizedString(@"Writing", @"") : [what isEqualToString:@"check"] ? NSLocalizedString(@"Comparing it with the image", @"") : NSLocalizedString(@"Reading", @"");

        // the clock starts with the copying, not while the password is typed
        if (began == 0 && done > 0)
            began = now;
        NSString *says = [NSString stringWithFormat:@"%@  ·  %d %%", does, (int)(part * 100)];
        if (began > 0 && now - began > 4 && part > .01 && part < 1)
            says = [says stringByAppendingFormat:@"  ·  %@", timeLeft((now - began) / part * (1 - part))];
        [s setMessage:says part:part];
    }, ^(int status, NSString *why) {
        _busy = NO;
        if (!stop)
            [s dismiss];
        [s release];
        [in release];
        [_seen release];
        _seen = nil;
        [self reload];
        if (stop && status != 0) {
            if (stopped != nil)
                [self tell:NSLocalizedString(@"Stopped", @"") text:stopped];
        } else if (status != 0) {
            if ([why rangeOfString:@"dismissed"].location == NSNotFound)
                [self tell:failed text:[why length] > 0 ? why : NSLocalizedString(@"It ended without saying why.", @"")];
        } else
            then();
        [then release];
        [self release];
    }) retain];
}

- (IBAction)makeImage:(id)sender
{
    NSArray *kinds = [self imageKinds];
    NSString *name = [_selected isKindOfClass:[Volume class]] ? ((Volume *)_selected)->name : _selected != nil ? ((Disk *)_selected)->name : nil;

    if ([self taken] || [kinds count] == 0)
        return;
    name = [[name retain] autorelease];
    NSView *form = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 340, 30)] autorelease];
    NSPopUpButton *kind = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(78, 0, 262, 26) pullsDown:NO] autorelease];
    NSMutableString *says = [NSMutableString string];

    label(form, NSLocalizedString(@"Image:", @""), NSMakeRect(0, 5, 70, 18), YES);
    for (NSArray *k in kinds) {
        [kind addItemWithTitle:k[0]];
        [says appendFormat:@"%@%@: %@", [says length] > 0 ? @"\n" : @"", k[0], k[4]];
    }
    [form addSubview:kind];
    [self question:[NSString stringWithFormat:NSLocalizedString(@"Make an image of “%@”", @""), name] text:says form:form
           buttons:@[ NSLocalizedString(@"Cancel", @""), NSLocalizedString(@"Continue…", @"") ] styles:@[ @"", @"go" ] then:^(NSInteger b) {
        NSInteger chosen = [kind indexOfSelectedItem];

        if (b != 1 || chosen < 0)
            return;
        NSArray *k = kinds[chosen];
        NSSavePanel *panel = [NSSavePanel savePanel];

        if ([panel runModalForDirectory:nil file:[[name stringByReplacingOccurrencesOfString:@"/" withString:@"-"] stringByAppendingPathExtension:k[3]]] != NSOKButton)
            return;
        NSString *path = [panel filename];
        if (![[[path pathExtension] lowercaseString] isEqualToString:k[3]])
            path = [path stringByAppendingPathExtension:k[3]];
        [self copying:[NSString stringWithFormat:NSLocalizedString(@"Making an image of “%@”…", @""), name] args:@[ @"image", k[2], path, k[1] ]
               failed:[NSString stringWithFormat:NSLocalizedString(@"There is no image of “%@”.", @""), name] stopped:nil then:^{
            [self tell:NSLocalizedString(@"The image is ready.", @"") text:[NSString stringWithFormat:NSLocalizedString(@"“%@” is in “%@”.", @""), [path lastPathComponent], [[path stringByDeletingLastPathComponent] lastPathComponent]]];
        }];
    }];
}

- (NSString *)chooseImage
{
    NSOpenPanel *panel = [NSOpenPanel openPanel];

    [panel setCanChooseDirectories:NO];
    [panel setCanChooseFiles:YES];
    [panel setAllowsMultipleSelection:NO];
    if ([panel runModalForDirectory:nil file:nil types:@[ @"iso", @"img", @"raw", @"ISO", @"IMG" ]] != NSOKButton || [[panel filenames] count] == 0)
        return nil;
    return [panel filenames][0];
}

- (IBAction)restoreImage:(id)sender
{
    if ([self taken] || ![self canRestore])
        return;
    Volume *v = [_selected isKindOfClass:[Volume class]] ? _selected : nil;
    Disk *d = v != nil ? [self diskOf:v] : _selected;

    // the list may change while the file is chosen
    [[v retain] autorelease];
    [[d retain] autorelease];
    _asking = YES;
    NSString *path = [self chooseImage];
    _asking = NO;
    if (path == nil)
        return;
    BOOL whole = !d->system, iso = [[[path pathExtension] lowercaseString] isEqualToString:@"iso"];
    NSView *form = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 340, 30)] autorelease];
    NSPopUpButton *onto = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(78, 0, 262, 26) pullsDown:NO] autorelease];

    label(form, NSLocalizedString(@"Onto:", @""), NSMakeRect(0, 5, 70, 18), YES);
    if (whole) {
        [onto addItemWithTitle:[NSString stringWithFormat:NSLocalizedString(@"The whole drive, %@", @""), PDBytes(d->size)]];
        [[onto lastItem] setRepresentedObject:d->bsd];
    }
    for (Volume *each in d->table ? d->vols : nil) {
        if (each->system || each->container)
            continue;
        // two volumes may have one name, which addItemWithTitle: would take for the same entry
        [[onto menu] addItemWithTitle:[NSString stringWithFormat:NSLocalizedString(@"Only “%@”, %@", @""), each->name, PDBytes(each->size)] action:NULL keyEquivalent:@""];
        [[onto lastItem] setRepresentedObject:each->bsd];
        // a disc only starts a computer from a whole drive
        if (each == v && !iso)
            [onto selectItem:[onto lastItem]];
    }
    [form addSubview:onto];
    NSString *says = [NSString stringWithFormat:NSLocalizedString(@"Everything on the place you choose here is deleted and replaced by the image. This cannot be undone. The drive is %@ (%@).", @""), d->name, d->bsd];
    // Return does not do it, it takes a click
    [self question:[NSString stringWithFormat:NSLocalizedString(@"Restore “%@” to “%@”?", @""), [path lastPathComponent], whole ? d->name : v->name] text:says form:form
           buttons:@[ NSLocalizedString(@"Cancel", @""), NSLocalizedString(@"Restore", @"") ] styles:@[ @"", @"danger" ] then:^(NSInteger b) {
        NSString *device = [[onto selectedItem] representedObject];

        if (b != 1 || device == nil)
            return;
        [self copying:[NSString stringWithFormat:NSLocalizedString(@"Restoring “%@”…", @""), [path lastPathComponent]] args:@[ @"restore", path, device ]
               failed:NSLocalizedString(@"The image couldn’t be restored.", @"") stopped:NSLocalizedString(@"Only a part of the image is on the drive. Restore it again, or erase the drive to use it for something else.", @"") then:^{
            [self tell:NSLocalizedString(@"The image is on the drive.", @"") text:NSLocalizedString(@"All of it was compared and is right.", @"")];
        }];
    }];
}

- (IBAction)openImage:(id)sender
{
    if ([self taken])
        return;
    _asking = YES;
    NSString *path = [self chooseImage];
    _asking = NO;
    if (path != nil)
        [self doing:[NSString stringWithFormat:NSLocalizedString(@"Opening “%@”…", @""), [path lastPathComponent]] args:@[ @"open", path ]
             failed:[NSString stringWithFormat:NSLocalizedString(@"“%@” couldn’t be opened.", @""), [path lastPathComponent]] then:nil];
}

// one change at a time: a new volume in free space, another size, or one that goes away
- (IBAction)partition:(id)sender
{
    Volume *v = [_selected isKindOfClass:[Volume class]] ? _selected : nil;
    Disk *d = v != nil ? [self diskOf:v] : _selected;

    if ([self taken] || ![self canPartition])
        return;
    NSView *form = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 440, 212)] autorelease];
    PartitionBar *bar = [[[PartitionBar alloc] initWithFrame:NSMakeRect(0, 160, 440, 52)] autorelease];

    bar->disk = [d retain];
    bar->chosen = v;
    for (Volume *m in d->map) {
        if (v == nil && m->empty && (bar->chosen == nil || m->size > bar->chosen->size))
            bar->chosen = m;
    }
    if (bar->chosen == nil)
        bar->chosen = d->map[0];
    [form addSubview:bar];
    label(form, NSLocalizedString(@"Name:", @""), NSMakeRect(0, 125, 70, 18), YES);
    NSTextField *called = field(form, @"", NSMakeRect(78, 122, 362, 24));
    label(form, NSLocalizedString(@"Format:", @""), NSMakeRect(0, 91, 70, 18), YES);
    NSPopUpButton *format = formatMenu(form, @"btrfs", NSMakeRect(78, 86, 362, 26));
    label(form, NSLocalizedString(@"Size:", @""), NSMakeRect(0, 53, 70, 18), YES);
    NSTextField *size = field(form, @"", NSMakeRect(78, 50, 100, 24));
    label(form, @"GB", NSMakeRect(186, 53, 40, 18), NO);
    NSTextField *hint = label(form, @"", NSMakeRect(78, 0, 362, 42), NO);
    [[hint cell] setWraps:YES];
    [hint setTextColor:PDColor(0x6e6e6e, 0xa0a0a0)];

    __block PDSheet *sheet = nil;
    __block double least = 0, most = 0;
    __block PartitionBar *b = bar;
    bar->changed = [^{
        Volume *c = b->chosen;
        NSUInteger i = [d->map indexOfObjectIdenticalTo:c];
        Volume *next = i + 1 < [d->map count] ? d->map[i + 1] : nil;
        BOOL sizes = [@[ @"btrfs", @"ext4", @"ntfs", @"vfat" ] containsObject:c->format ?: @""];

        // smaller only where it is known how full it is, with some room to work in
        least = c->empty ? 0.3 * GB : c->mount != nil ? MAX(c->used * 1.1 + 0.3 * GB, 0.3 * GB) : c->size;
        most = c->size + (!c->empty && next != nil && next->empty ? next->size : 0);
        least = MIN(least, c->size);
        [called setStringValue:c->empty ? NSLocalizedString(@"Untitled", @"") : c->name];
        [called setEditable:c->empty];
        [format setEnabled:c->empty];
        [format selectItemAtIndex:0];
        for (NSUInteger f = 0; f < [formats() count]; f++) {
            if ([formats()[f][0] isEqualToString:c->format])
                [format selectItemAtIndex:f];
        }
        [size setStringValue:sizeText(c->size)];
        [size setEditable:c->empty || sizes];
        [sheet setButton:0 title:NSLocalizedString(@"Delete…", @"") enabled:!c->empty && !c->system && !c->container];
        [sheet setButton:2 title:c->empty ? NSLocalizedString(@"Add", @"") : NSLocalizedString(@"Resize", @"") enabled:c->empty || (sizes && most - least > 1e7)];
        [hint setStringValue:c->empty ? [NSString stringWithFormat:NSLocalizedString(@"Up to %@ GB.", @""), sizeText(most)]
                            : !sizes ? NSLocalizedString(@"The size of this format cannot be changed.", @"")
                            : c->mount == nil ? NSLocalizedString(@"Mount it first to make it smaller.", @"")
                            : [NSString stringWithFormat:NSLocalizedString(@"From %@ to %@ GB. Its files stay, but have a copy of them.", @""), sizeText(least + GB / 100), sizeText(most)]];
    } copy];
    sheet = [self question:[NSString stringWithFormat:NSLocalizedString(@"Partition “%@”", @""), d->name]
                      text:NSLocalizedString(@"Click free space to add a volume, or a volume to resize or delete it. To make room, make a volume smaller first.", @"")
                      form:form buttons:@[ NSLocalizedString(@"Delete…", @""), NSLocalizedString(@"Cancel", @""), NSLocalizedString(@"Resize", @"") ] styles:@[ @"", @"", @"go" ] then:^(NSInteger button) {
        Volume *c = [[b->chosen retain] autorelease];
        double n = [[[size stringValue] stringByReplacingOccurrencesOfString:@"," withString:@"."] doubleValue] * GB;

        if (button == 0) {
            [PDSheet showInView:self icon:@"disks" title:[NSString stringWithFormat:NSLocalizedString(@"Delete “%@”?", @""), c->name]
                        message:[NSString stringWithFormat:NSLocalizedString(@"Everything on this volume (%@, %@) is deleted. This cannot be undone.", @""), PDBytes(c->size), c->bsd] field:nil mono:nil
                        buttons:@[ NSLocalizedString(@"Cancel", @""), NSLocalizedString(@"Delete", @"") ] styles:@[ @"", @"danger" ] done:^(NSInteger i, NSString *f) {
                if (i == 1)
                    [self doing:[NSString stringWithFormat:NSLocalizedString(@"Deleting “%@”…", @""), c->name] args:@[ @"delete", c->bsd ]
                         failed:[NSString stringWithFormat:NSLocalizedString(@"“%@” couldn’t be deleted.", @""), c->name] then:nil];
            }];
            return;
        }
        if (button != 2)
            return;
        // the field shows two places, all of it means all of it
        if (n > most - GB / 50 && n < most + GB / 50)
            n = most;
        if (n < least || n > most) {
            [self tell:NSLocalizedString(@"This size is not possible.", @"") text:[NSString stringWithFormat:NSLocalizedString(@"It can be from %@ to %@ GB.", @""), sizeText(least + GB / 100), sizeText(most)]];
            return;
        }
        NSString *bytes = [NSString stringWithFormat:@"%.0f", n];
        if (c->empty)
            [self doing:[NSString stringWithFormat:NSLocalizedString(@"Adding “%@”…", @""), [called stringValue]]
                   args:@[ @"add", d->bsd, [NSString stringWithFormat:@"%.0f", c->offset], bytes, [[format selectedItem] representedObject], [called stringValue] ]
                 failed:NSLocalizedString(@"The volume couldn’t be added.", @"") then:nil];
        else
            [self doing:[NSString stringWithFormat:NSLocalizedString(@"Resizing “%@”…", @""), c->name] args:@[ @"resize", c->bsd, bytes ]
                 failed:[NSString stringWithFormat:NSLocalizedString(@"The size of “%@” couldn’t be changed.", @""), c->name] then:nil];
    }];
    // now that it has its buttons
    bar->changed();
}

@end
