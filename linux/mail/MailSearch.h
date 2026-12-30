// MailSearch.h - mail for Lookout, from argonix-maild
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/Foundation.h>
// answers later on the main queue with messages (id, subject, sender, address, date, preview), none without an account
void ArgonMailSearch(NSString *query, int limit, void (^done)(NSArray *messages));
void ArgonMailShow(NSNumber *message);
// events (item, key, title, place, start, end, allday, colour), from now on first
void ArgonCalendarSearch(NSString *query, int limit, void (^done)(NSArray *events));
void ArgonCalendarEvents(time_t start, time_t end, void (^done)(NSArray *events));
// opens Calendar at an event, or at a day without one
void ArgonCalendarShow(NSNumber *item, NSString *key, time_t day);
