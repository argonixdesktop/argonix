// Accounts.m - setting up accounts and changing them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "Mail.h"

enum { LIST, CHOOSE, FORM, EDIT, PASSWORD };
enum { NAME, ADDRESS, SECRET, LOGIN, IMAP, IMAP_PORT, SMTP, SMTP_PORT, FIELDS };

@interface AccountView : HitView <NSTextFieldDelegate> {
@public
    int page;
    NSString *provider, *error;
    BOOL manual, busy;
    NSDictionary *account;
    NSTextField *fields[FIELDS];
    NSScrollView *scroll;
    NSTextView *signature;
}
- (void)show:(int)to;
@end

static NSWindow *window;
static AccountView *view;

@implementation AccountView

- (id)initWithFrame:(NSRect)frame
{
    if ((self = [super initWithFrame:frame]) == nil)
        return nil;
    NSArray *hints = @[ L(@"Your name, as others see it"), L(@"name@example.com"), @"", L(@"Usually the email address"), @"imap.example.com", @"993", @"smtp.example.com", @"465" ];
    for (int i = 0; i < FIELDS; i++) {
        fields[i] = [mailField(hints[i], self, i == SECRET) retain];
        [fields[i] setHidden:YES];
        [self addSubview:fields[i]];
    }
    scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 0, 300, 90)];
    [scroll setBorderType:NSNoBorder];
    [scroll setDrawsBackground:NO];
    [scroll setHasVerticalScroller:YES];
    signature = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 300, 90)];
    [signature setRichText:NO];
    [signature setAllowsUndo:YES];
    [signature setDrawsBackground:NO];
    [signature setFont:PDFont(@"Inter-Regular", 13)];
    [scroll setDocumentView:signature];
    [scroll setHidden:YES];
    [self addSubview:scroll];
    return self;
}

- (BOOL)acceptsFirstResponder { return YES; }

- (void)set:(id *)where to:(id)value
{
    [*where autorelease];
    *where = [value copy];
}

- (void)fail:(NSString *)text
{
    busy = NO;
    [self set:&error to:text];
    [self setNeedsDisplay:YES];
}

- (NSArray *)rows
{
    if (page == FORM && [provider isEqualToString:@"caldav"])
        return @[ @(IMAP), @(LOGIN), @(SECRET) ];
    if (page == FORM)
        return manual ? @[ @(NAME), @(ADDRESS), @(SECRET), @(LOGIN), @(IMAP), @(IMAP_PORT), @(SMTP), @(SMTP_PORT) ] : @[ @(NAME), @(ADDRESS), @(SECRET) ];
    return page == EDIT ? @[ @(NAME) ] : page == PASSWORD ? @[ @(SECRET) ] : @[];
}

- (CGFloat)formTop { return page == FORM && ([provider isEqualToString:@"other"] || [provider isEqualToString:@"caldav"]) ? 110 : page == EDIT ? 112 : 214; }

- (NSRect)rectOf:(NSUInteger)i
{
    // a port stands beside its server
    static const int at[] = { 0, 1, 2, 3, 4, 4, 5, 5 };
    CGFloat W = NSWidth([self bounds]);
    NSRect r = NSMakeRect(150, [self formTop] + at[i] * 42, W - 190, 32);

    if (i == IMAP || i == SMTP)
        r.size.width -= 76;
    if (i == IMAP_PORT || i == SMTP_PORT)
        r = NSMakeRect(W - 108, r.origin.y, 68, 32);
    return r;
}

- (void)place
{
    NSArray *rows = [self rows];
    BOOL dark = [[[self window] effectiveAppearance] _isDark];
    NSColor *c = PDFixed(dark ? 0xe8e8ea : 0x1d1d1f);

    for (int i = 0; i < FIELDS; i++) {
        NSUInteger k = [rows indexOfObject:@(i)];

        [fields[i] setHidden:k == NSNotFound];
        [fields[i] setTextColor:c];
        if (k != NSNotFound)
            [fields[i] setFrame:NSOffsetRect(NSInsetRect([self rectOf:k], 10, 6), 0, 0)];
    }
    [signature setTextColor:c];
    [signature setInsertionPointColor:c];
    [scroll setHidden:page != EDIT];
    [scroll setFrame:NSMakeRect(156, 160, NSWidth([self bounds]) - 202, 100)];
    [signature setFrameSize:[scroll contentSize]];
    [self setNeedsDisplay:YES];
}

- (void)viewDidChangeEffectiveAppearance { [self place]; }
- (void)setFrameSize:(NSSize)size { [super setFrameSize:size]; [self place]; }

- (void)show:(int)to
{
    page = to;
    [self set:&error to:nil];
    busy = NO;
    [fields[IMAP] setPlaceholderString:[provider isEqualToString:@"caldav"] ? @"cloud.example.org" : @"imap.example.com"];
    if (to == FORM || to == PASSWORD) {
        manual = NO;
        for (int i = 0; i < FIELDS; i++)
            [fields[i] setStringValue:i == NAME && to == FORM ? NSFullUserName() ?: @"" : @""];
    }
    if (to == EDIT) {
        [fields[NAME] setStringValue:str(account, @"name")];
        [signature setString:str(account, @"signature")];
    }
    [self place];
    [[self window] makeFirstResponder:to == FORM && [provider isEqualToString:@"caldav"] ? fields[IMAP] : to == FORM ? fields[[[fields[NAME] stringValue] length] ? ADDRESS : NAME] : to == PASSWORD ? fields[SECRET] : to == EDIT ? (NSResponder *)fields[NAME] : self];
}

- (void)finished
{
    [fields[SECRET] setStringValue:@""];
    [window close];
    showMainWindow();
}

- (void)add
{
    NSString *address = [[fields[ADDRESS] stringValue] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]], *secret = [fields[SECRET] stringValue];
    NSString *domain = [[[address componentsSeparatedByString:@"@"] lastObject] lowercaseString];
    NSMutableDictionary *p = [NSMutableDictionary dictionary];

    if (busy)
        return;
    [[self window] makeFirstResponder:self];
    if ([provider isEqualToString:@"caldav"]) {
        if ([[fields[IMAP] stringValue] length] == 0 || [[fields[LOGIN] stringValue] length] == 0 || [secret length] == 0) {
            [self fail:L(@"Fill in the server, the user name and the password.")];
            return;
        }
        busy = YES;
        [self set:&error to:nil];
        [self setNeedsDisplay:YES];
        [[MailClient shared] call:@"cal_connect" with:@{ @"url": [fields[IMAP] stringValue], @"login": [fields[LOGIN] stringValue], @"password": secret, @"name": NSFullUserName() ?: @"" } done:^(id result, NSString *e) {
            if (e != nil)
                [self fail:e];
            else
                [self finished];
        }];
        return;
    }
    if ([address rangeOfString:@"@"].location == NSNotFound || [secret length] == 0) {
        [self fail:L(@"Fill in the email address and the password.")];
        return;
    }
    p[@"address"] = address;
    p[@"password"] = secret;
    p[@"name"] = [fields[NAME] stringValue];
    if (manual) {
        if ([[fields[IMAP] stringValue] length] == 0 || [[fields[SMTP] stringValue] length] == 0) {
            [self fail:L(@"Fill in both servers. Your provider's help pages name them.")];
            return;
        }
        p[@"imap_host"] = [fields[IMAP] stringValue];
        p[@"imap_port"] = @([fields[IMAP_PORT] intValue] ?: 993);
        p[@"smtp_host"] = [fields[SMTP] stringValue];
        p[@"smtp_port"] = @([fields[SMTP_PORT] intValue] ?: 465);
        if ([[fields[LOGIN] stringValue] length])
            p[@"login"] = [fields[LOGIN] stringValue];
    } else if ([provider isEqualToString:@"gmail"] && ![@[ @"gmail.com", @"googlemail.com" ] containsObject:domain]) {
        // an address of a company or school that is kept at Google
        [p addEntriesFromDictionary:@{ @"imap_host": @"imap.gmail.com", @"imap_port": @993, @"smtp_host": @"smtp.gmail.com", @"smtp_port": @465, @"provider": @"Gmail",
                                       @"password": [secret stringByReplacingOccurrencesOfString:@" " withString:@""] }];
    }
    busy = YES;
    [self set:&error to:nil];
    [self setNeedsDisplay:YES];
    void (^go)(void) = ^{
        [[MailClient shared] call:@"add_account" with:p done:^(id result, NSString *e) {
            if (e != nil)
                [self fail:e];
            else
                [self finished];
        }];
    };
    if (p[@"imap_host"] != nil) {
        go();
        return;
    }
    [[MailClient shared] call:@"discover" with:@{ @"address": address } done:^(id result, NSString *e) {
        if (e != nil)
            [self fail:e];
        else if (result != nil)
            go();
        else {
            manual = YES;
            [self place];
            [self fail:L(@"The servers of this address could not be found. Fill them in here.")];
        }
    }];
}

- (void)savePassword
{
    if (busy || [[fields[SECRET] stringValue] length] == 0)
        return;
    busy = YES;
    [self set:&error to:nil];
    [self setNeedsDisplay:YES];
    [[MailClient shared] call:@"set_password" with:@{ @"account": account[@"id"], @"password": [fields[SECRET] stringValue] } done:^(id result, NSString *e) {
        if (e != nil)
            [self fail:e];
        else
            [self finished];
    }];
}

- (void)saveEdit
{
    [[self window] makeFirstResponder:self];
    [[MailClient shared] call:@"edit_account" with:@{ @"account": account[@"id"], @"name": [fields[NAME] stringValue], @"signature": [[[signature string] copy] autorelease] } done:^(id result, NSString *e) {
        if (e != nil)
            [self fail:e];
        else
            [self show:LIST];
    }];
}

- (void)removeAccount
{
    [PDSheet showInView:self icon:@"AppIcon" title:L(@"Remove this account?") message:L(@"Its mail and its calendars are taken off this computer. Everything stays on the server of the provider.") field:nil mono:nil
                buttons:@[ L(@"Cancel"), L(@"Remove") ] styles:@[ @"", @"danger" ] done:^(NSInteger i, NSString *f) {
        if (i == 1)
            [[MailClient shared] call:@"remove_account" with:@{ @"account": account[@"id"] } done:^(id result, NSString *e) {
                if (e != nil)
                    [self fail:e];
                else
                    [self show:LIST];
            }];
    }];
}

- (void)return
{
    if (page == FORM)
        [self add];
    else if (page == PASSWORD)
        [self savePassword];
    else if (page == EDIT)
        [self saveEdit];
}

- (void)next:(NSNumber *)from
{
    NSArray *rows = [self rows];
    NSInteger n = [rows count], i = [rows indexOfObject:@([from intValue] % 100)];

    i = (i + ([from intValue] >= 100 ? n - 1 : 1)) % n;
    [[self window] makeFirstResponder:page == EDIT ? (NSResponder *)signature : fields[[rows[i] intValue]]];
}

- (BOOL)control:(NSControl *)control textView:(NSTextView *)text doCommandBySelector:(SEL)s
{
    int f = 0;

    while (f < FIELDS - 1 && control != fields[f])
        f++;
    if (sel_isEqual(s, @selector(insertNewline:)))
        [self performSelector:@selector(return) withObject:nil afterDelay:0];
    else if (sel_isEqual(s, @selector(insertTab:)) || sel_isEqual(s, @selector(insertBacktab:)))
        [self performSelector:@selector(next:) withObject:@(f + (sel_isEqual(s, @selector(insertBacktab:)) ? 100 : 0)) afterDelay:0];
    else
        return NO;
    return YES;
}

#pragma mark drawing

- (void)drawTile:(NSString *)name colour:(unsigned)c in:(NSRect)r
{
    PDFillRounded(r, NSWidth(r) * .26, PDFixed(c));
    glyph(name, NSInsetRect(r, NSWidth(r) * .22, NSWidth(r) * .22), [NSColor whiteColor], 1.5);
}

- (void)card:(NSRect)r
{
    PDFillRounded(NSInsetRect(r, -1, -1), 12, shade(.07));
    PDFillRounded(r, 11, PDColor(0xffffff, 0x2c2c2e));
    if ([self over:r])
        PDFillRounded(r, 11, shade(.035));
}

- (void)drawForm
{
    NSArray *names = @[ L(@"Name"), L(@"Email"), L(@"Password"), L(@"User name"), L(@"Incoming mail"), @"", L(@"Outgoing mail"), @"" ];
    NSArray *rows = [self rows];

    for (NSUInteger k = 0; k < [rows count]; k++) {
        NSRect r = [self rectOf:k];
        int f = [rows[k] intValue];

        PDFillRounded(NSInsetRect(r, -1, -1), 8, shade(.12));
        PDFillRounded(r, 7, PDColor(0xffffff, 0x2c2c2e));
        putRight(f == IMAP && [provider isEqualToString:@"caldav"] ? L(@"Server") : f == SECRET && ![@[ @"other", @"caldav" ] containsObject:provider ?: @"other"] ? L(@"App password") : names[f], 140, NSMinY(r) + 8, plain(13, soft()));
    }
}

- (void)drawRect:(NSRect)dirty
{
    NSRect b = [self bounds];
    CGFloat W = NSWidth(b), H = NSHeight(b);
    NSArray *titles = @[ L(@"Accounts"), L(@"Add an Account"), L(@"Add an Account"), str(account, @"address"), L(@"Enter the Password") ];

    [self begin];
    [PDColor(0xf5f5f7, 0x1f1f21) setFill];
    NSRectFill(b);
    putMiddle(titles[page], W / 2, 17, bold(14, ink()));
    if (page == LIST) {
        CGFloat y = 66;

        for (NSDictionary *a in knownAccounts()) {
            NSRect r = NSMakeRect(28, y, W - 56, 60);
            NSString *state = str(a, @"state"), *p = str(a, @"provider");

            [self card:r];
            [self drawTile:[p isEqualToString:@"Gmail"] ? @"mail" : [p isEqualToString:@"iCloud"] ? @"cloud" : @"at" colour:[p isEqualToString:@"Gmail"] ? 0xd9544a : [p isEqualToString:@"iCloud"] ? 0x3d8be0 : 0x6b7280 in:NSMakeRect(42, y + 12, 36, 36)];
            put(str(a, @"address"), 92, y + 12, W - 180, medium(13.5, ink()));
            put([state isEqualToString:@"password"] ? L(@"The password is not accepted any more") : [state isEqualToString:@"offline"] ? L(@"No connection") : [p length] ? p : str(a, @"imap_host"), 92, y + 32, W - 180,
                plain(12, [state isEqualToString:@"password"] ? PDFixed(0xd9443a) : soft()));
            PDDrawGlyph(@"forward", NSMakeRect(W - 58, y + 22, 16, 16), soft());
            [self hit:r do:^{ [self set:&account to:a]; [self show:EDIT]; }];
            y += 70;
        }
        [self button:L(@"Add an Account") at:NSMakePoint(28, y + 6) go:YES do:^{ [self show:CHOOSE]; }];
    } else if (page == CHOOSE) {
        CGFloat y = 74;

        for (NSArray *e in @[ @[ @"gmail", @"Gmail", L(@"With an app password from your Google account"), @"mail", @0xd9544a ], @[ @"icloud", @"iCloud", L(@"With an app-specific password from your Apple account"), @"cloud", @0x3d8be0 ],
                              @[ @"other", L(@"Another Provider"), L(@"The servers are found, or you fill them in"), @"at", @0x6b7280 ], @[ @"caldav", L(@"Calendars Only"), L(@"A CalDAV server, Nextcloud for example"), @"dates", @0x3ca08c ] ]) {
            if ([e[0] isEqualToString:@"caldav"] && !forCalendars())
                break;
            NSRect r = NSMakeRect(28, y, W - 56, 72);

            [self card:r];
            [self drawTile:e[3] colour:[e[4] unsignedIntValue] in:NSMakeRect(44, y + 15, 42, 42)];
            put(e[1], 102, y + 17, W - 180, medium(15, ink()));
            put(e[2], 102, y + 39, W - 180, plain(12.5, soft()));
            PDDrawGlyph(@"forward", NSMakeRect(W - 58, y + 28, 16, 16), soft());
            [self hit:r do:^{ [self set:&provider to:e[0]]; [self show:FORM]; }];
            y += 84;
        }
    } else if (page == FORM || page == PASSWORD) {
        BOOL google = [provider isEqualToString:@"gmail"], apple = [provider isEqualToString:@"icloud"];
        NSString *go = busy ? L(@"Signing In") : page == FORM ? L(@"Sign In") : L(@"Save");

        if (google || apple) {
            NSRect r = NSMakeRect(28, 62, W - 56, 134);
            NSString *link = google ? L(@"Open Google App Passwords") : L(@"Open Your Apple Account");

            PDFillRounded(r, 11, shade(.05));
            putLines(google ? L(@"Google wants a password that is only for this app, not the one you sign in with.\n1.  Two-step verification has to be on in your Google account.\n2.  Create an app password there, name it Mail, and paste its 16 letters below.")
                            : L(@"Apple wants a password that is only for this app, not the one you sign in with.\n1.  Two-factor authentication has to be on in your Apple account.\n2.  Under Sign-In and Security create an app-specific password and paste it below."),
                     NSMakeRect(44, 74, W - 88, 76), plain(12.5, ink()), YES);
            [self button:link at:NSMakePoint(44, 156) go:NO do:^{
                [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:google ? @"https://myaccount.google.com/apppasswords" : @"https://account.apple.com/account/manage"]];
            }];
        } else if (page == PASSWORD)
            putLines([NSString stringWithFormat:L(@"The password of %@ is not accepted any more. Enter the new one."), str(account, @"address")], NSMakeRect(28, 100, W - 56, 80), plain(13, ink()), YES);
        else if ([provider isEqualToString:@"caldav"])
            putLines(L(@"The address your provider names for calendars, such as cloud.example.org. The connection is always encrypted."), NSMakeRect(40, 62, W - 80, 40), plain(12.5, soft()), YES);
        else
            putLines(L(@"The connection to your provider is always encrypted, and the password is kept encrypted on this computer."), NSMakeRect(40, 62, W - 80, 40), plain(12.5, soft()), YES);
        [self drawForm];
        CGFloat y = NSMaxY([self rectOf:[[self rows] count] - 1]) + 14;
        if (error != nil)
            putLines(error, NSMakeRect(150, y, W - 190, 54), plain(12.5, PDFixed(0xd9443a)), YES);
        else if (page == FORM && !manual && [provider isEqualToString:@"other"]) {
            put(L(@"Enter the servers by hand"), 150, y, W - 190, plain(12.5, [NSColor controlAccentColor]));
            [self hit:NSMakeRect(150, y - 3, 200, 22) do:^{ manual = YES; [self place]; }];
        }
        [self button:go at:NSMakePoint(W - 28 - [self widthOfButton:go], H - 46) go:YES do:busy ? nil : ^{ [self return]; }];
        if (page == FORM)
            [self button:L(@"Back") at:NSMakePoint(28, H - 46) go:NO do:^{ [self show:CHOOSE]; }];
    } else {
        [self drawForm];
        putRight(L(@"Signature"), 140, 166, plain(13, soft()));
        PDFillRounded(NSMakeRect(149, 153, W - 188, 114), 8, shade(.12));
        PDFillRounded(NSMakeRect(150, 154, W - 190, 112), 7, PDColor(0xffffff, 0x2c2c2e));
        CGFloat x = 150 + [self button:L(@"Change Password") at:NSMakePoint(150, 286) go:NO do:^{
            NSString *p = str(account, @"provider");
            [self set:&provider to:[p isEqualToString:@"Gmail"] ? @"gmail" : [p isEqualToString:@"iCloud"] ? @"icloud" : @"other"];
            [self show:PASSWORD];
        }] + 8;
        [self button:L(@"Remove Account") at:NSMakePoint(x, 286) go:NO do:^{ [self removeAccount]; }];
        if (error != nil)
            putLines(error, NSMakeRect(150, 328, W - 190, 54), plain(12.5, PDFixed(0xd9443a)), YES);
        [self button:L(@"Save") at:NSMakePoint(W - 28 - [self widthOfButton:L(@"Save")], H - 46) go:YES do:^{ [self saveEdit]; }];
        [self button:L(@"Back") at:NSMakePoint(28, H - 46) go:NO do:^{ [self show:LIST]; }];
    }
}

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    if ([self clickAt:p])
        return;
    if (p.y < BAR_H)
        [[self window] performWindowDragWithEvent:event];
    NSArray *rows = [self rows];
    for (NSUInteger k = 0; k < [rows count]; k++)
        if (NSPointInRect(p, [self rectOf:k]))
            [[self window] makeFirstResponder:fields[[rows[k] intValue]]];
}

@end

@implementation AccountWindow

+ (void)open:(int)page account:(NSDictionary *)account
{
    if (window == nil) {
        window = [PDMakeWindow(NSMakeSize(540, 540), NSMakeSize(540, 540), 0, nil) retain];
        [window setStyleMask:[window styleMask] & ~NSResizableWindowMask];
        if ([window respondsToSelector:@selector(_pdSetTitlebarBandHeight:)])
            [window _pdSetTitlebarBandHeight:BAR_H];
        [window setTitle:L(@"Accounts")];
        [window setAcceptsMouseMovedEvents:YES];
        view = [[AccountView alloc] initWithFrame:[[window contentView] bounds]];
        [window setContentView:view];
    }
    if (account != nil) {
        NSString *p = str(account, @"provider");

        [view set:&view->account to:account];
        [view set:&view->provider to:[p isEqualToString:@"Gmail"] ? @"gmail" : [p isEqualToString:@"iCloud"] ? @"icloud" : @"other"];
    }
    [window makeKeyAndOrderFront:nil];
    [view show:page];
}

+ (void)openAccounts { [self open:[knownAccounts() count] ? LIST : CHOOSE account:nil]; }
+ (void)addAccount { [self open:CHOOSE account:nil]; }
+ (void)fixPassword:(NSDictionary *)account { [self open:PASSWORD account:account]; }
+ (void)accountsChanged { [view setNeedsDisplay:YES]; }

@end
