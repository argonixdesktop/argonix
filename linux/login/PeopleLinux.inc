// PeopleLinux.inc - who can log in on Linux: everyone in the user database with a person's uid and a shell
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// login.defs' own range, 60001 and up are systemd's
#define FIRST_PERSON 1000
#define LAST_PERSON 60000

static NSArray *loadPeople(void)
{
    NSMutableArray *people = [NSMutableArray array];
    struct passwd *pw;

    setpwent();
    while ((pw = getpwent()) != NULL) {
        const char *shell = strrchr(pw->pw_shell, '/');
        NSString *full;
        Person *p;

        if (pw->pw_uid < FIRST_PERSON || pw->pw_uid > LAST_PERSON)
            continue;
        if (shell != NULL && (strcmp(shell, "/nologin") == 0 || strcmp(shell, "/false") == 0))
            continue;
        p = [[[Person alloc] init] autorelease];
        p->account = [[NSString alloc] initWithUTF8String:pw->pw_name];
        // the name comes first in the comment field, office and telephone after it
        full = pw->pw_gecos ? [[[NSString stringWithUTF8String:pw->pw_gecos] componentsSeparatedByString:@","] objectAtIndex:0] : nil;
        p->realName = [([full length] ? full : p->account) copy];
        p->home = [[NSString alloc] initWithUTF8String:pw->pw_dir];
        p->shell = [[NSString alloc] initWithUTF8String:pw->pw_shell];
        p->picture = [[@"/var/lib/AccountsService/icons" stringByAppendingPathComponent:p->account] retain];
        if (access([p->picture fileSystemRepresentation], R_OK) != 0) {
            [p->picture release];
            p->picture = nil;
        }
        p->uid = pw->pw_uid;
        p->gid = pw->pw_gid;
        [people addObject:p];
    }
    endpwent();
    return people;
}
