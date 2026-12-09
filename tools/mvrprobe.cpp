// Reads an MVR into a plan with a scratch library and prints a summary;
// with a second argument, writes the plan back out as MVR and PDF.
#include <QCoreApplication>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QTextStream>
#include "library.h"
#include "plan.h"
int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    QTextStream out(stdout);
    QTemporaryDir dir;
    Library library(dir.path());
    Plan plan(&library);
    QObject::connect(&plan, &Plan::notice, [&](const QString &m) { out << "notice: " << m << "\n"; });
    QObject::connect(&plan, &Plan::failed, [&](const QString &m) { out << "failed: " << m << "\n"; });
    if (!plan.importMvr(app.arguments().value(1))) return 1;
    out << "library " << library.count() << " types, conflicts " << plan.conflictCount() << "\n";
    for (const Pipe &p : plan.pipes())
        out << "pipe " << p.name << " " << p.a.x() << "," << p.a.y() << " -> " << p.b.x() << "," << p.b.y() << " h=" << p.height << " len=" << p.length() << "\n";
    int n = 0;
    for (const Fixture &f : plan.fixtures())
        if (n++ < 6) out << "fixture " << f.fixtureId << " " << f.name << " " << f.mode << " " << f.universe << "." << f.address << " fp=" << plan.footprint(f) << " at " << f.pos.x() << "," << f.pos.y() << "," << f.z << " pipe=" << (plan.pipe(f.pipe) ? plan.pipe(f.pipe)->name : "-") << "\n";
    out.flush();
    if (argc > 2) {
        const QString base = app.arguments().value(2);
        plan.autoNumber(101);
        plan.exportMvr(base + ".mvr");
        plan.exportPdf(base + ".pdf");
        plan.save(base + ".rigplan");
        out << "written\n";
    }
}
