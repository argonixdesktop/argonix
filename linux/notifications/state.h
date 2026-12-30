// state.h - what the menu bar and Notification Center tell each other through notify(3)
// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#define NCToggleName "org.puredarwin.NotificationCenter.toggle"
#define NCDisturbName "org.puredarwin.NotificationCenter.donotdisturb"
// its state holds the two bits below
#define NCStateName "org.puredarwin.NotificationCenter.state"
#define NCOpen 1
#define NCDoNotDisturb 2
// Settings changed the preferences below
#define NCPrefsName "org.puredarwin.NotificationCenter.prefs"

// preferences in this domain. Apps is Notification Center's: group to name, desktop or bundle, of the programs that sent some.
// Programs is Settings': group to the choices below. The times are minutes after midnight
#define NCDomain @"org.puredarwin.NotificationCenter"
#define NCApps @"Apps"
#define NCPrograms @"Programs"
#define NCAllow @"allow"
#define NCStyle @"style"
#define NCSound @"sound"
#define NCKeep @"keep"
#define NCThrough @"through"
enum { NCStyleNone, NCStyleBanner, NCStyleAlert };
#define NCScheduled @"QuietScheduled"
#define NCQuietFrom @"QuietFrom"
#define NCQuietTo @"QuietTo"
#define NCQuietFromUsual (22 * 60)
#define NCQuietToUsual (7 * 60)
