#pragma once

#include <QStringList>

// Commands that need no window, for scripts and agents:
//   rigplan info <file.gdtf>... [--json]
//   rigplan convert <in.rigplan|in.mvr> <out.rigplan|out.mvr|out.pdf|out.csv>
// Returns -1 when the arguments are not a command, so the window opens.
namespace Cli {
bool isCommand(const QStringList &args);
int run(const QStringList &args);
}
