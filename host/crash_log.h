// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// The logs of a windowed run, kept in the data folder's logs folder for the player to send (RecompLauncher sends the
// newest one with its crash report):
//
// - session.log: what the program prints (stdout), errors.log: its errors (stderr), including SDL's own warnings and
//   errors. The previous run's are kept as session.previous.log and errors.previous.log. Output that already went
//   somewhere (a launcher's pipe, a terminal) still goes there too.
// - crash.log, only when the program stops on a fault: what failed, where (module and offset, then the calls that led
//   there), and the last lines printed before it (the options changed, the display modes, the GPU). The one of an
//   earlier run is kept as crash.previous.log.
#pragma once
#include <string>

namespace x2::crashlog {

// `dir` ends with a separator. Call once, early, before anything is printed that should be kept.
void start(const std::string& dir, const char* version);
// The program is closing normally: what is still on its way to the files is written.
void finish();

} // namespace x2::crashlog
