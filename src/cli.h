#pragma once

#include <QStringList>

// Commands that need no window, for scripts and agents:
//   lxplot info <file.gdtf>... [--json]
//   lxplot convert <in.lxplot|in.mvr> <out.lxplot|out.mvr|out.pdf|out.csv>
// Returns -1 when the arguments are not a command, so the window opens.
namespace Cli {
bool isCommand(const QStringList &args);
int run(const QStringList &args);
}
