// UpdateState.h - what argonix-update left to be done, for Settings and the menu bar
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#define UPDATE_STATE @"/var/lib/argonix/update/state"
#define UPDATE_AUTO "/var/lib/argonix/update/auto"

static NSDictionary *UpdateFile(NSString *path)
{
    NSData *d = [NSData dataWithContentsOfFile:path];
    id j = d ? [NSJSONSerialization JSONObjectWithData:d options:0 error:NULL] : nil;

    return [j isKindOfClass:[NSDictionary class]] ? j : nil;
}

// "restart", "logout" or nil. A restart does for both, and a log out only counts for the sessions that were there then
static NSString *UpdateNeeds(NSDictionary *state)
{
    NSDictionary *after = [state[@"after"] isKindOfClass:[NSDictionary class]] ? state[@"after"] : nil;
    const char *session = getenv("XDG_SESSION_ID");
    char boot[64] = "";
    // files below /proc/sys have no size, Foundation takes them for empty
    FILE *f = fopen("/proc/sys/kernel/random/boot_id", "r");

    if (f != NULL) {
        if (fgets(boot, sizeof(boot), f) != NULL)
            boot[strcspn(boot, "\n")] = 0;
        fclose(f);
    }
    if (after == nil || ![after[@"boot"] isEqual:[NSString stringWithUTF8String:boot]])
        return nil;
    if ([after[@"need"] isEqual:@"restart"])
        return @"restart";
    if (![after[@"need"] isEqual:@"logout"] || ![after[@"sessions"] isKindOfClass:[NSArray class]] || session == NULL)
        return nil;
    return [after[@"sessions"] containsObject:[NSString stringWithUTF8String:session]] ? @"logout" : nil;
}
