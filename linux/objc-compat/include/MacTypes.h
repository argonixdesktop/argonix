// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// MacTypes.h for Argon on Linux: the Carbon scalar types on CoreFoundation's own definitions
#pragma once
// CFBase.h defines the sized integers itself as long as __MACTYPES__ is not, so it comes first
#include <CoreFoundation/CFBase.h>
#ifndef __MACTYPES__
#define __MACTYPES__
typedef SInt16 OSErr;
typedef unsigned long ItemCount;
typedef unsigned long ByteCount;
typedef unsigned long UniCharCount;
typedef char *Ptr;
typedef Ptr *Handle;
typedef long Size;
typedef unsigned char Str255[256];
typedef unsigned char *StringPtr;
typedef const unsigned char *ConstStr255Param;
typedef FourCharCode ResType;
typedef UInt32 TextEncoding;
typedef UInt32 OptionBits;
typedef void *LogicalAddress;
typedef void *PRefCon, *URefCon, *SRefCon;
enum { kUnknownType = 0x3F3F3F3F };
#ifndef noErr
#define noErr 0
#endif
#endif
