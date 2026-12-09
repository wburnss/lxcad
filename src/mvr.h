#pragma once

#include <QString>

class Plan;

// Reading and writing My Virtual Rig scenes (GDTF's companion format), which
// grandMA3, Vectorworks, Capture and others exchange plots in.
class Mvr {
public:
    // Writes the plan, the GDTF files it uses, and a simple model for each
    // pipe. Returns false with `error` set on failure.
    static bool write(const Plan &plan, const QString &path, QString *error);
    // Replaces the plan with the scene's fixtures and trusses. GDTF files
    // inside the scene go into the library. `summary` says what was read.
    static bool read(Plan &plan, const QString &path, QString *error, QString *summary);
};
