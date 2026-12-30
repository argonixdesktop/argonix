// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once

// some seconds after the first call, memory that is free goes back to the system. Cheap enough for every turn of an event loop
void argon_memory_rest(void);
